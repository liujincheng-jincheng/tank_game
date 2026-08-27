#include <SDL3/SDL.h>
#include "config.h"
#include "game.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// stb_truetype
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

// windows.h 中定义的 BYTE，SDL 下用 Uint8 替代
typedef Uint8 BYTE;

// ============================================================================
// SDL 颜色辅助（注意：SDL3 的 SDL_SetRenderDrawColor 用 Uint8 0-255）
// ============================================================================
static void SetColor(SDL_Renderer* r, BYTE red, BYTE green, BYTE blue, BYTE alpha) {
    SDL_SetRenderDrawColor(r, red, green, blue, alpha);
}
static void SetColorRGB(SDL_Renderer* r, BYTE red, BYTE green, BYTE blue) {
    SetColor(r, red, green, blue, 255);
}

static SDL_FColor MakeFColor(BYTE red, BYTE green, BYTE blue, BYTE alpha) {
    return (SDL_FColor){ red / 255.0f, green / 255.0f, blue / 255.0f, alpha / 255.0f };
}

// ============================================================================
// 几何辅助
// ============================================================================
static void FillPolygon4(SDL_Renderer* r, const SDL_FPoint pts[4], SDL_FColor col) {
    SDL_Vertex verts[6] = {
        {{pts[0].x, pts[0].y}, col, {0, 0}},
        {{pts[1].x, pts[1].y}, col, {0, 0}},
        {{pts[2].x, pts[2].y}, col, {0, 0}},
        {{pts[0].x, pts[0].y}, col, {0, 0}},
        {{pts[2].x, pts[2].y}, col, {0, 0}},
        {{pts[3].x, pts[3].y}, col, {0, 0}},
    };
    SDL_RenderGeometry(r, NULL, verts, 6, NULL, 0);
}

static void DrawCircle(SDL_Renderer* r, int cx, int cy, int radius) {
    if (radius <= 0) return;
    int segments = radius * 4;
    if (segments < 12) segments = 12;
    if (segments > 128) segments = 128;
    SDL_FPoint* points = (SDL_FPoint*)alloca((segments + 1) * sizeof(SDL_FPoint));
    for (int i = 0; i <= segments; i++) {
        double angle = 2.0 * PI * i / segments;
        points[i].x = (float)(cx + radius * cos(angle));
        points[i].y = (float)(cy + radius * sin(angle));
    }
    SDL_RenderLines(r, points, segments + 1);
}

static void FillCircle(SDL_Renderer* r, int cx, int cy, int radius) {
    if (radius <= 0) return;
    for (int y = -radius; y <= radius; y++) {
        int x2 = radius * radius - y * y;
        if (x2 < 0) x2 = 0;
        int x = (int)sqrt((double)x2);
        SDL_RenderLine(r, (float)(cx - x), (float)(cy + y), (float)(cx + x), (float)(cy + y));
    }
}

static void DrawEllipse(SDL_Renderer* r, int cx, int cy, int rx, int ry) {
    if (rx <= 0 || ry <= 0) return;
    int segments = (rx + ry) * 2;
    if (segments < 16) segments = 16;
    if (segments > 128) segments = 128;
    SDL_FPoint* points = (SDL_FPoint*)alloca((segments + 1) * sizeof(SDL_FPoint));
    for (int i = 0; i <= segments; i++) {
        double angle = 2.0 * PI * i / segments;
        points[i].x = (float)(cx + rx * cos(angle));
        points[i].y = (float)(cy + ry * sin(angle));
    }
    SDL_RenderLines(r, points, segments + 1);
}

static void FillEllipse(SDL_Renderer* r, int cx, int cy, int rx, int ry) {
    if (rx <= 0 || ry <= 0) return;
    for (int y = -ry; y <= ry; y++) {
        double ratioY = (double)y / ry;
        double xLen = rx * sqrt(1.0 - ratioY * ratioY);
        SDL_RenderLine(r, (float)(cx - xLen), (float)(cy + y), (float)(cx + xLen), (float)(cy + y));
    }
}

// ============================================================================
// 文字渲染（stb_truetype TTF 渲染，支持任意大小/粗体）
// ============================================================================

#define FONT_REGULAR 0
#define FONT_BOLD    1
#define TEXT_CACHE_SIZE 128

static stbtt_fontinfo g_fonts[2];
static unsigned char* g_fontData[2] = { NULL, NULL };
static int g_fontReady[2] = { 0, 0 };

/* UTF-8 解码：返回读取字节数，codepoint 写入 out_cp */
static int utf8_decode(const char* s, int* out_cp) {
    unsigned char c = (unsigned char)s[0];
    if ((c & 0x80) == 0) { *out_cp = c; return 1; }
    if ((c & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
        *out_cp = ((c & 0x1F) << 6) | (s[1] & 0x3F);
        return 2;
    }
    if ((c & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        *out_cp = ((c & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);
        return 3;
    }
    if ((c & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
        *out_cp = ((c & 0x07) << 18) | ((s[1] & 0x3F) << 12) | ((s[2] & 0x3F) << 6) | (s[3] & 0x3F);
        return 4;
    }
    *out_cp = 0xFFFD;
    return 1;
}

static int LoadFontFile(int index, const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    g_fontData[index] = (unsigned char*)malloc((size_t)sz);
    if (!g_fontData[index]) { fclose(f); return 0; }
    if (fread(g_fontData[index], 1, (size_t)sz, f) != (size_t)sz) {
        free(g_fontData[index]); g_fontData[index] = NULL; fclose(f); return 0;
    }
    fclose(f);
    int off = stbtt_GetFontOffsetForIndex(g_fontData[index], 0);
    if (!stbtt_InitFont(&g_fonts[index], g_fontData[index], off)) {
        free(g_fontData[index]); g_fontData[index] = NULL; return 0;
    }
    g_fontReady[index] = 1;
    return 1;
}

void InitFonts(void) {
    /* 优先加载黑体（支持中文+英文+数字），回退到 segoe UI */
    if (!g_fontReady[FONT_REGULAR]) {
        if (!LoadFontFile(FONT_REGULAR, "assets/fonts/simhei.ttf"))
            LoadFontFile(FONT_REGULAR, "assets/fonts/segoeui.ttf");
    }
    if (!g_fontReady[FONT_BOLD]) {
        if (!LoadFontFile(FONT_BOLD, "assets/fonts/simhei.ttf"))
            LoadFontFile(FONT_BOLD, "assets/fonts/segoeuib.ttf");
    }
}

typedef struct {
    char text[256];
    float fontSize;
    int fontIndex;
    SDL_Texture* texture;
    int w, h;
} TextCacheEntry;

static TextCacheEntry g_textCache[TEXT_CACHE_SIZE];
static int g_textCacheCount = 0;

static SDL_Texture* GetTextTextureTTF(SDL_Renderer* r, const char* text,
                                       float fontSize, int fontIndex,
                                       int* outW, int* outH) {
    /* g_textCacheCount 会持续增长（用于环形插入索引），但有效槽位最多只有
       TEXT_CACHE_SIZE 个，查找时必须限制上界，否则会越界读取数组后面的内存。 */
    int lookupCount = g_textCacheCount < TEXT_CACHE_SIZE ? g_textCacheCount : TEXT_CACHE_SIZE;
    for (int i = 0; i < lookupCount; i++) {
        if (g_textCache[i].fontSize == fontSize &&
            g_textCache[i].fontIndex == fontIndex &&
            strcmp(g_textCache[i].text, text) == 0) {
            *outW = g_textCache[i].w;
            *outH = g_textCache[i].h;
            return g_textCache[i].texture;
        }
    }

    stbtt_fontinfo* font = &g_fonts[fontIndex];
    int ascent, descent, lineGap;
    stbtt_GetFontVMetrics(font, &ascent, &descent, &lineGap);
    float scale = stbtt_ScaleForPixelHeight(font, fontSize);

    int totalW = 0;
    int glyphCount = 0;
    int letterSpacing = fontSize >= 16.0f ? 1 : 0;
    int idx = 0;
    while (text[idx]) {
        int cp;
        int bytes = utf8_decode(&text[idx], &cp);
        int aw, lsb;
        stbtt_GetCodepointHMetrics(font, cp, &aw, &lsb);
        totalW += (int)(aw * scale + 0.5f) + letterSpacing;
        glyphCount++;
        idx += bytes;
    }
    if (glyphCount > 0) totalW -= letterSpacing;

    int glyphH = (int)((ascent - descent) * scale + 1.0f);
    int topPad = (int)(ascent * scale + 1.0f);
    int texW = totalW + 4;
    int texH = glyphH + 4;
    if (texW < 1) texW = 1;
    if (texH < 1) texH = 1;

    SDL_Surface* surf = SDL_CreateSurface(texW, texH, SDL_PIXELFORMAT_RGBA8888);
    if (!surf) return NULL;

    const SDL_PixelFormatDetails* fmtDetails = SDL_GetPixelFormatDetails(surf->format);

    int pitch32 = surf->pitch / 4;
    Uint32* px = (Uint32*)surf->pixels;
    for (int i = 0; i < texH; i++) {
        for (int j = 0; j < texW; j++) {
            px[i * pitch32 + j] = 0x00000000u;
        }
    }

    int cursorX = 2;
    int strIdx = 0;
    for (int i = 0; i < glyphCount; i++) {
        int cp;
        int bytes = utf8_decode(&text[strIdx], &cp);
        strIdx += bytes;
        int aw, lsb;
        stbtt_GetCodepointHMetrics(font, cp, &aw, &lsb);

        int gw, gh, ox, oy;
        unsigned char* glyph = stbtt_GetCodepointBitmap(
            font, scale, scale, cp, &gw, &gh, &ox, &oy);

        if (glyph) {
            int xp = cursorX + (int)(lsb * scale + 0.5f);
            int yp = topPad + oy;
            for (int yy = 0; yy < gh; yy++) {
                for (int xx = 0; xx < gw; xx++) {
                    int dx = xp + xx;
                    int dy = yp + yy;
                    if (dx >= 0 && dx < texW && dy >= 0 && dy < texH) {
                        unsigned char a = glyph[yy * gw + xx];
                        if (a > 0) {
                            Uint32 pixel = SDL_MapRGBA(fmtDetails, NULL, 255, 255, 255, a);
                            px[dy * pitch32 + dx] = pixel;
                        }
                    }
                }
            }
            stbtt_FreeBitmap(glyph, NULL);
        }
        cursorX += (int)(aw * scale + 0.5f) + letterSpacing;
    }

    SDL_Texture* tex = SDL_CreateTextureFromSurface(r, surf);
    SDL_DestroySurface(surf);

    if (tex) {
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
        SDL_SetTextureColorMod(tex, 255, 255, 255);
        SDL_SetTextureAlphaMod(tex, 255);
        int idx = g_textCacheCount % TEXT_CACHE_SIZE;
        if (g_textCache[idx].texture) SDL_DestroyTexture(g_textCache[idx].texture);
        strncpy(g_textCache[idx].text, text, sizeof(g_textCache[idx].text) - 1);
        g_textCache[idx].text[sizeof(g_textCache[idx].text) - 1] = '\0';
        g_textCache[idx].fontSize = fontSize;
        g_textCache[idx].fontIndex = fontIndex;
        g_textCache[idx].texture = tex;
        g_textCache[idx].w = texW;
        g_textCache[idx].h = texH;
        g_textCacheCount++;
        *outW = texW;
        *outH = texH;
    }
    return tex;
}

static SDL_Texture* GetTextTextureFallback(SDL_Renderer* r, const char* text, float scale, int* outW, int* outH) {
    int rawW = (int)strlen(text) * 8;
    int rawH = 10;
    int texW = (int)(rawW * scale);
    int texH = (int)(rawH * scale);
    SDL_Surface* surf = SDL_CreateSurface(rawW, rawH, SDL_PIXELFORMAT_RGBA8888);
    if (!surf) return NULL;
    SDL_Renderer* sr = SDL_CreateSoftwareRenderer(surf);
    if (!sr) { SDL_DestroySurface(surf); return NULL; }
    SDL_SetRenderDrawBlendMode(sr, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(sr, 0, 0, 0, 0);
    SDL_RenderClear(sr);
    SDL_SetRenderDrawColor(sr, 255, 255, 255, 255);
    SDL_RenderDebugText(sr, 0, 0, text);
    SDL_RenderPresent(sr);
    SDL_Texture* tex = SDL_CreateTextureFromSurface(r, surf);
    SDL_DestroyRenderer(sr);
    SDL_DestroySurface(surf);
    if (tex) {
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
        SDL_SetTextureColorMod(tex, 255, 255, 255);
        SDL_SetTextureAlphaMod(tex, 255);
        *outW = texW;
        *outH = texH;
    }
    return tex;
}

static void DrawTextScaled(SDL_Renderer* r, float x, float y, const char* text, float scale) {
    if (!text || !*text) return;
    int w, h;
    SDL_Texture* tex;
    if (g_fontReady[FONT_REGULAR]) {
        float size = 12.0f * scale;
        if (size < 10.0f) size = 10.0f;
        tex = GetTextTextureTTF(r, text, size, FONT_REGULAR, &w, &h);
    } else {
        tex = GetTextTextureFallback(r, text, scale, &w, &h);
    }
    if (tex) {
        SDL_FRect dst = { x, y, (float)w, (float)h };
        SDL_RenderTexture(r, tex, NULL, &dst);
    }
}

static void __attribute__((unused)) DrawTextBold(SDL_Renderer* r, float x, float y, const char* text, float scale) {
    if (!text || !*text) return;
    int w, h;
    SDL_Texture* tex;
    if (g_fontReady[FONT_BOLD]) {
        float size = 12.0f * scale;
        if (size < 10.0f) size = 10.0f;
        tex = GetTextTextureTTF(r, text, size, FONT_BOLD, &w, &h);
    } else if (g_fontReady[FONT_REGULAR]) {
        float size = 12.0f * scale;
        if (size < 10.0f) size = 10.0f;
        tex = GetTextTextureTTF(r, text, size, FONT_REGULAR, &w, &h);
    } else {
        tex = GetTextTextureFallback(r, text, scale, &w, &h);
    }
    if (tex) {
        SDL_FRect dst = { x, y, (float)w, (float)h };
        SDL_RenderTexture(r, tex, NULL, &dst);
    }
}

static void DrawTextSmall(SDL_Renderer* r, float x, float y, const char* text) {
    if (!text || !*text) return;
    int w, h;
    SDL_Texture* tex;
    if (g_fontReady[FONT_REGULAR]) {
        tex = GetTextTextureTTF(r, text, 17.0f, FONT_REGULAR, &w, &h);
    } else {
        tex = GetTextTextureFallback(r, text, 1.0f, &w, &h);
    }
    if (tex) {
        SDL_FRect dst = { x, y, (float)w, (float)h };
        SDL_RenderTexture(r, tex, NULL, &dst);
    }
}

// P1：带颜色 + 字号 + 字体索引的通用文字绘制（全局可见，game.h 声明）
//   fontSize: 像素字号（TTF 字体直接用此值，fallback 用 fontSize/12 换算 scale）
//   fontIndex: 0=FONT_REGULAR 1=FONT_BOLD（与内部 g_fonts[] 索引一致）
void DrawTextColored(SDL_Renderer* r, float x, float y, float fontSize, int fontIndex,
                     unsigned char cr, unsigned char cg, unsigned char cb, const char* text) {
    if (!text || !*text) return;
    if (fontIndex < 0) fontIndex = 0;
    if (fontIndex >= 2) fontIndex = 1;  // 最多 FONT_BOLD
    if (fontSize < 8.0f) fontSize = 8.0f;

    int w, h;
    SDL_Texture* tex;
    if (fontIndex == 1 && g_fontReady[FONT_BOLD]) {
        tex = GetTextTextureTTF(r, text, fontSize, FONT_BOLD, &w, &h);
    } else if (g_fontReady[FONT_REGULAR]) {
        tex = GetTextTextureTTF(r, text, fontSize, FONT_REGULAR, &w, &h);
    } else {
        float scale = fontSize / 12.0f;
        if (scale < 0.5f) scale = 0.5f;
        tex = GetTextTextureFallback(r, text, scale, &w, &h);
    }
    if (!tex) return;
    SDL_SetTextureColorMod(tex, cr, cg, cb);
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_FRect dst = { x, y, (float)w, (float)h };
    SDL_RenderTexture(r, tex, NULL, &dst);
    SDL_SetTextureColorMod(tex, 255, 255, 255);  /* 恢复默认，避免影响缓存复用 */
}

static void DrawTitleText(SDL_Renderer* r, float x, float y, const char* text, float scale) {
    int w, h;
    SDL_Texture* tex;
    if (g_fontReady[FONT_BOLD]) {
        float size = 22.0f * scale;
        if (size < 16.0f) size = 16.0f;
        tex = GetTextTextureTTF(r, text, size, FONT_BOLD, &w, &h);
    } else if (g_fontReady[FONT_REGULAR]) {
        float size = 22.0f * scale;
        if (size < 16.0f) size = 16.0f;
        tex = GetTextTextureTTF(r, text, size, FONT_REGULAR, &w, &h);
    } else {
        tex = GetTextTextureFallback(r, text, scale, &w, &h);
    }
    if (!tex) return;

    SDL_FRect textDst = { x, y, (float)w, (float)h };
    SDL_RenderTexture(r, tex, NULL, &textDst);
}

// ============================================================================
// 坦克颜色
// ============================================================================
static void GetTankColorVals(Tank tank, int isPlayer, BYTE* outR, BYTE* outG, BYTE* outB) {
    if (isPlayer) {
        *outR = 40; *outG = 120; *outB = 220;
        return;
    }
    switch (tank.tankType) {
        case TANK_TYPE_NORMAL:  *outR = 80;  *outG = 180; *outB = 90;  break;
        case TANK_TYPE_ELITE:   *outR = 180; *outG = 80;  *outB = 220; break;
        case TANK_TYPE_SCOUT:   *outR = 70;  *outG = 180; *outB = 255; break;
        case TANK_TYPE_SUICIDE: *outR = 230; *outG = 90;  *outB = 30;  break;
        case TANK_TYPE_SLOWER:  *outR = 100; *outG = 220; *outB = 200; break;
        case TANK_TYPE_BARRIER: *outR = 180; *outG = 120; *outB = 220; break;
        case TANK_TYPE_SHIELD:  *outR = 80;  *outG = 200; *outB = 255; break;
        default:                *outR = 220; *outG = 70;  *outB = 40;  break;
    }
}

// ============================================================================
// 坦克预渲染纹理系统（所有坦克类型通用）
// ============================================================================
#define TANK_TEX_SIZE 72
#define PLAYER_TEX_INDEX TANK_TYPE_COUNT  // 玩家坦克使用最后一个索引

static SDL_Texture* g_tankBodyTex[TANK_TYPE_COUNT + 1] = {0};
static SDL_Texture* g_tankTurretTex[TANK_TYPE_COUNT + 1] = {0};

// 精细坦克绘制（适用于离屏预渲染）
static void DrawDetailedTank(SDL_Renderer* r, BYTE baseR, BYTE baseG, BYTE baseB,
                             double cx, double cy, double angle, double turretAngle,
                             int drawBody, int drawTurret) {
    float fr = baseR / 255.0f;
    float fg = baseG / 255.0f;
    float fb = baseB / 255.0f;

    if (drawBody) {
        // ---- 1. 履带 ----
        int trackLen = 34;
        int trackHalfW = 4;
        int trackOffsets[2] = { -14, 14 };

        for (int t = 0; t < 2; t++) {
            int ty = trackOffsets[t];
            double lx[4] = { -trackLen/2.0, trackLen/2.0, trackLen/2.0, -trackLen/2.0 };
            double ly[4] = { ty - trackHalfW, ty - trackHalfW, ty + trackHalfW, ty + trackHalfW };
            SDL_FPoint pts[4];
            for (int k = 0; k < 4; k++) {
                double rx = lx[k] * cos(angle) - ly[k] * sin(angle);
                double ry = lx[k] * sin(angle) + ly[k] * cos(angle);
                pts[k].x = (float)(cx + rx);
                pts[k].y = (float)(cy + ry);
            }
            SDL_FColor darkGray = {0.18f, 0.18f, 0.20f, 1.0f};
            FillPolygon4(r, pts, darkGray);

            // 履带块（横向条纹）
            for (int s = -3; s <= 3; s++) {
                double offset = s * 5.0;
                double sx1 = offset - 2.0;
                double sx2 = offset + 2.0;
                double sy1 = ty - trackHalfW + 1;
                double sy2 = ty + trackHalfW - 1;
                double x1 = cx + (sx1 * cos(angle) - sy1 * sin(angle));
                double y1 = cy + (sx1 * sin(angle) + sy1 * cos(angle));
                double x2 = cx + (sx2 * cos(angle) - sy1 * sin(angle));
                double y2 = cy + (sx2 * sin(angle) + sy1 * cos(angle));
                double x3 = cx + (sx2 * cos(angle) - sy2 * sin(angle));
                double y3 = cy + (sx2 * sin(angle) + sy2 * cos(angle));
                double x4 = cx + (sx1 * cos(angle) - sy2 * sin(angle));
                double y4 = cy + (sx1 * sin(angle) + sy2 * cos(angle));
                SDL_FPoint blockPts[4] = {
                    {(float)x1, (float)y1}, {(float)x2, (float)y2},
                    {(float)x3, (float)y3}, {(float)x4, (float)y4}
                };
                SDL_FColor lightGray = {0.35f, 0.35f, 0.37f, 1.0f};
                FillPolygon4(r, blockPts, lightGray);
            }

            // 履带边缘高光（顶部）
            SetColorRGB(r, 100, 100, 105);
            double topX1 = -(trackLen/2.0) * cos(angle) - (ty - trackHalfW) * sin(angle);
            double topY1 = -(trackLen/2.0) * sin(angle) + (ty - trackHalfW) * cos(angle);
            double topX2 = (trackLen/2.0) * cos(angle) - (ty - trackHalfW) * sin(angle);
            double topY2 = (trackLen/2.0) * sin(angle) + (ty - trackHalfW) * cos(angle);
            SDL_RenderLine(r, (float)(cx + topX1), (float)(cy + topY1),
                              (float)(cx + topX2), (float)(cy + topY2));
            // 底部暗线
            SetColorRGB(r, 50, 50, 55);
            double botX1 = -(trackLen/2.0) * cos(angle) - (ty + trackHalfW) * sin(angle);
            double botY1 = -(trackLen/2.0) * sin(angle) + (ty + trackHalfW) * cos(angle);
            double botX2 = (trackLen/2.0) * cos(angle) - (ty + trackHalfW) * sin(angle);
            double botY2 = (trackLen/2.0) * sin(angle) + (ty + trackHalfW) * cos(angle);
            SDL_RenderLine(r, (float)(cx + botX1), (float)(cy + botY1),
                              (float)(cx + botX2), (float)(cy + botY2));
        }

        // ---- 2. 车身主体（渐变色四边形） ----
        int bodyW = 28, bodyH = 22;
        double bX[4] = { -bodyW/2.0, bodyW/2.0, bodyW/2.0, -bodyW/2.0 };
        double bY[4] = { -bodyH/2.0, -bodyH/2.0, bodyH/2.0, bodyH/2.0 };

        SDL_FColor bodyColors[4] = {
            { fr * 1.0f,  fg * 1.0f,  fb * 1.0f,  1.0f }, // 左上（亮）
            { fr * 0.85f, fg * 0.85f, fb * 0.85f, 1.0f }, // 右上
            { fr * 0.6f,  fg * 0.6f,  fb * 0.6f,  1.0f }, // 右下（暗）
            { fr * 0.75f, fg * 0.75f, fb * 0.75f, 1.0f }  // 左下
        };

        SDL_Vertex verts[4];
        for (int k = 0; k < 4; k++) {
            double rx = bX[k] * cos(angle) - bY[k] * sin(angle);
            double ry = bX[k] * sin(angle) + bY[k] * cos(angle);
            verts[k].position.x = (float)(cx + rx);
            verts[k].position.y = (float)(cy + ry);
            verts[k].color = bodyColors[k];
            verts[k].tex_coord.x = 0.0f;
            verts[k].tex_coord.y = 0.0f;
        }
        SDL_Vertex triVerts[6] = {
            verts[0], verts[1], verts[2],
            verts[0], verts[2], verts[3]
        };
        SDL_RenderGeometry(r, NULL, triVerts, 6, NULL, 0);

        // 车身边框
        BYTE edgeR = baseR * 1.1f > 255 ? 255 : (BYTE)(baseR * 1.1f);
        BYTE edgeG = baseG * 1.1f > 255 ? 255 : (BYTE)(baseG * 1.1f);
        BYTE edgeB = baseB * 1.1f > 255 ? 255 : (BYTE)(baseB * 1.1f);
        SetColorRGB(r, edgeR, edgeG, edgeB);
        SDL_FPoint edgePts[4];
        for (int k = 0; k < 4; k++) {
            edgePts[k].x = verts[k].position.x;
            edgePts[k].y = verts[k].position.y;
        }
        SDL_RenderLines(r, edgePts, 4);

        // 车体前方附加装甲（小亮条）
        double frontX = bodyW/2.0 * cos(angle);
        double frontY = bodyW/2.0 * sin(angle);
        double armorLen = 8;
        double armorWid = 3;
        double aX[4], aY[4];
        aX[0] = frontX - armorLen/2.0 * cos(angle);
        aY[0] = frontY - armorLen/2.0 * sin(angle);
        aX[1] = frontX + armorLen/2.0 * cos(angle);
        aY[1] = frontY + armorLen/2.0 * sin(angle);
        aX[2] = frontX + armorLen/2.0 * cos(angle) + armorWid * (-sin(angle));
        aY[2] = frontY + armorLen/2.0 * sin(angle) + armorWid * cos(angle);
        aX[3] = frontX - armorLen/2.0 * cos(angle) + armorWid * (-sin(angle));
        aY[3] = frontY - armorLen/2.0 * sin(angle) + armorWid * cos(angle);
        SDL_FPoint armorPts[4];
        for (int k = 0; k < 4; k++) {
            armorPts[k].x = (float)(cx + aX[k]);
            armorPts[k].y = (float)(cy + aY[k]);
        }
        FillPolygon4(r, armorPts, MakeFColor(180, 180, 185, 255));
    }

    if (drawTurret) {
        // ---- 3. 炮塔底座（径向渐变圆） ----
        int turretRadius = 12;
        for (int rad = turretRadius; rad > 0; rad -= 2) {
            float t = (float)rad / turretRadius;
            float bright = 0.5f + 0.5f * t;
            BYTE cr = (BYTE)(baseR * bright);
            BYTE cg = (BYTE)(baseG * bright);
            BYTE cb = (BYTE)(baseB * bright);
            SetColorRGB(r, cr, cg, cb);
            FillCircle(r, (int)cx, (int)cy, rad);
        }
        // 边缘描边
        SetColorRGB(r, (BYTE)(baseR * 0.4f), (BYTE)(baseG * 0.4f), (BYTE)(baseB * 0.4f));
        DrawCircle(r, (int)cx, (int)cy, turretRadius);

        // 舱盖
        SetColorRGB(r, 70, 70, 75);
        FillCircle(r, (int)cx, (int)cy, 5);
        SetColorRGB(r, 140, 140, 145);
        DrawCircle(r, (int)cx, (int)cy, 5);
        SetColorRGB(r, 200, 200, 210);
        FillCircle(r, (int)(cx - 2), (int)(cy - 2), 2);

        // 观察窗
        double windowAngle = turretAngle + PI / 4;
        int windowDist = 10;
        int wx = (int)(cx + windowDist * cos(windowAngle));
        int wy = (int)(cy + windowDist * sin(windowAngle));
        SetColorRGB(r, 0, 130, 180);
        FillCircle(r, wx, wy, 3);
        SetColorRGB(r, 180, 220, 255);
        FillCircle(r, wx - 1, wy - 1, 1);

        // ---- 4. 炮管（矩形） ----
        int muzzleStart = 6;
        int muzzleEnd = 24;
        int muzzleWidth = 3;
        double dx = cos(turretAngle);
        double dy = sin(turretAngle);

        double pX[4] = {
            muzzleStart * dx - muzzleWidth * (-dy),
            muzzleEnd   * dx - muzzleWidth * (-dy),
            muzzleEnd   * dx + muzzleWidth * (-dy),
            muzzleStart * dx + muzzleWidth * (-dy)
        };
        double pY[4] = {
            muzzleStart * dy - muzzleWidth * dx,
            muzzleEnd   * dy - muzzleWidth * dx,
            muzzleEnd   * dy + muzzleWidth * dx,
            muzzleStart * dy + muzzleWidth * dx
        };
        SDL_FPoint gunPts[4];
        for (int k = 0; k < 4; k++) {
            gunPts[k].x = (float)(cx + pX[k]);
            gunPts[k].y = (float)(cy + pY[k]);
        }
        FillPolygon4(r, gunPts, MakeFColor(65, 65, 70, 255));
        // 炮管高光线（上边沿）
        SetColorRGB(r, 130, 130, 135);
        SDL_RenderLine(r, (float)(cx + pX[0]), (float)(cy + pY[0]),
                          (float)(cx + pX[1]), (float)(cy + pY[1]));
        // 炮管暗线（下边沿）
        SetColorRGB(r, 25, 25, 30);
        SDL_RenderLine(r, (float)(cx + pX[3]), (float)(cy + pY[3]),
                          (float)(cx + pX[2]), (float)(cy + pY[2]));

        // 炮口
        int mx = (int)(cx + muzzleEnd * dx);
        int my = (int)(cy + muzzleEnd * dy);
        SetColorRGB(r, 35, 35, 40);
        FillCircle(r, mx, my, 4);
        SetColorRGB(r, 90, 90, 95);
        DrawCircle(r, mx, my, 4);
        SetColorRGB(r, 180, 180, 190);
        FillCircle(r, mx - 1, my - 1, 1);
    }
}

// 预渲染单个坦克类型的车身和炮塔纹理
static void PrerenderTankType(SDL_Renderer* r, int index, BYTE baseR, BYTE baseG, BYTE baseB) {
    double fixedAngle = -PI / 2.0;  // 朝上（纹理中的参考角度）
    float halfSize = TANK_TEX_SIZE / 2.0f;

    // 车身纹理
    g_tankBodyTex[index] = SDL_CreateTexture(r,
        SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, TANK_TEX_SIZE, TANK_TEX_SIZE);
    if (g_tankBodyTex[index]) {
        SDL_SetRenderTarget(r, g_tankBodyTex[index]);
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(r, 0, 0, 0, 0);
        SDL_RenderClear(r);
        DrawDetailedTank(r, baseR, baseG, baseB,
            halfSize, halfSize, fixedAngle, fixedAngle, 1, 0);
        SDL_SetRenderTarget(r, NULL);
        SDL_SetTextureBlendMode(g_tankBodyTex[index], SDL_BLENDMODE_BLEND);
    }

    // 炮塔纹理
    g_tankTurretTex[index] = SDL_CreateTexture(r,
        SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, TANK_TEX_SIZE, TANK_TEX_SIZE);
    if (g_tankTurretTex[index]) {
        SDL_SetRenderTarget(r, g_tankTurretTex[index]);
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(r, 0, 0, 0, 0);
        SDL_RenderClear(r);
        DrawDetailedTank(r, baseR, baseG, baseB,
            halfSize, halfSize, fixedAngle, fixedAngle, 0, 1);
        SDL_SetRenderTarget(r, NULL);
        SDL_SetTextureBlendMode(g_tankTurretTex[index], SDL_BLENDMODE_BLEND);
    }
}

// 初始化所有坦克预渲染纹理
void InitPlayerTankTexture(SDL_Renderer* r) {
    // 各坦克类型颜色
    struct { BYTE r, g, b; } colors[TANK_TYPE_COUNT + 1] = {
        {80, 180, 90},    // NORMAL
        {180, 80, 220},   // ELITE
        {70, 180, 255},   // SCOUT
        {230, 90, 30},    // SUICIDE
        {100, 220, 200},  // SLOWER
        {180, 120, 220},  // BARRIER
        {80, 200, 255},   // SHIELD
        {40, 120, 220},   // PLAYER (最后一个)
    };
    for (int i = 0; i <= TANK_TYPE_COUNT; i++) {
        if (!g_tankBodyTex[i]) {
            PrerenderTankType(r, i, colors[i].r, colors[i].g, colors[i].b);
        }
    }
}

// 清理所有坦克预渲染纹理
void CleanupPlayerTankTexture(void) {
    for (int i = 0; i <= TANK_TYPE_COUNT; i++) {
        if (g_tankBodyTex[i]) { SDL_DestroyTexture(g_tankBodyTex[i]); g_tankBodyTex[i] = NULL; }
        if (g_tankTurretTex[i]) { SDL_DestroyTexture(g_tankTurretTex[i]); g_tankTurretTex[i] = NULL; }
    }
}

// ============================================================================
// DrawTank
// ============================================================================
void DrawTank(SDL_Renderer* r, Tank tank, int isPlayer, int enemyIndex) {
    int texIdx = isPlayer ? PLAYER_TEX_INDEX : (int)tank.tankType;
    SDL_Texture* bodyTex = g_tankBodyTex[texIdx];
    SDL_Texture* turretTex = g_tankTurretTex[texIdx];

    // 确保纹理已创建
    if (!bodyTex || !turretTex) {
        InitPlayerTankTexture(r);
        bodyTex = g_tankBodyTex[texIdx];
        turretTex = g_tankTurretTex[texIdx];
    }

    int tx = (int)tank.x;
    int ty = (int)tank.y;
    float size = (float)TANK_TEX_SIZE;
    SDL_FPoint center = { size * 0.5f, size * 0.5f };

    // ---- 自爆坦克预警圈（绘制在车身下方） ----
    if (tank.tankType == TANK_TYPE_SUICIDE && enemyIndex >= 0 && g_game.suicideArmed[enemyIndex]) {
        int fuse = g_game.suicideFuse[enemyIndex];
        double progress = 1.0 - (double)fuse / g_config.tanks[TANK_TYPE_SUICIDE].suicideFuseFrames;
        double pulse = (sin(fuse * 0.5) + 1.0) * 0.5;
        int warnR = (int)(20 + progress * 35 + pulse * 6);
        BYTE wr = 255;
        BYTE wg = (BYTE)(80 + 120 * (1.0 - progress));
        BYTE wb = (BYTE)(40 * (1.0 - progress));
        SetColorRGB(r, wr, wg, wb);
        DrawCircle(r, tx, ty, warnR);
    }

    // ---- 绘制车身（旋转纹理） ----
    double bodyAngleDeg = tank.angle * 180.0 / PI + 90.0;
    SDL_FRect bodyDst = {
        (float)tank.x - size * 0.5f,
        (float)tank.y - size * 0.5f,
        size, size
    };

    // 自爆坦克闪烁效果：叠加白色半透明纹理
    int isFlashing = 0;
    if (tank.tankType == TANK_TYPE_SUICIDE && enemyIndex >= 0 && g_game.suicideArmed[enemyIndex]) {
        int fuse = g_game.suicideFuse[enemyIndex];
        int period = (fuse > 40) ? 6 : (fuse > 20 ? 4 : 2);
        if ((fuse / period) % 2 == 0) {
            isFlashing = 1;
        }
    }

    if (bodyTex) {
        SDL_RenderTextureRotated(r, bodyTex, NULL, &bodyDst, (float)bodyAngleDeg, &center, SDL_FLIP_NONE);
    }

    // 闪烁叠加层
    if (isFlashing && bodyTex) {
        SDL_SetTextureColorMod(bodyTex, 255, 255, 255);
        SDL_SetTextureAlphaMod(bodyTex, 100);
        SDL_RenderTextureRotated(r, bodyTex, NULL, &bodyDst, (float)bodyAngleDeg, &center, SDL_FLIP_NONE);
        SDL_SetTextureColorMod(bodyTex, 255, 255, 255);
        SDL_SetTextureAlphaMod(bodyTex, 255);
    }

    // ---- 绘制炮塔（独立旋转纹理） ----
    double turretAngleDeg = tank.turretAngle * 180.0 / PI + 90.0;
    SDL_FRect turretDst = {
        (float)tank.x - size * 0.5f,
        (float)tank.y - size * 0.5f,
        size, size
    };

    if (turretTex) {
        SDL_RenderTextureRotated(r, turretTex, NULL, &turretDst, (float)turretAngleDeg, &center, SDL_FLIP_NONE);
    }

    // ---- 护盾坦克科技感装饰（叠加在炮塔上方） ----
    if (tank.tankType == TANK_TYPE_SHIELD && !isPlayer) {
        Uint64 tick = SDL_GetTicks();
        double pulse = (sin(tick * 0.005) + 1.0) * 0.5;
        int coreR = 4 + (int)(pulse * 3);
        BYTE coreR_val = (BYTE)(150 + 80 * pulse);
        BYTE coreG_val = 230;
        BYTE coreB_val = 255;
        SetColorRGB(r, coreR_val, coreG_val, coreB_val);
        FillCircle(r, tx, ty, coreR);

        int ringR = 16 + (int)(pulse * 2);
        SetColorRGB(r, 100, 220, 255);
        DrawCircle(r, tx, ty, ringR);
    }

    // ---- P1：减速效果视觉 tint（区分敌我颜色） ----
    if (!isPlayer && enemyIndex >= 0 && enemyIndex < MAX_ENEMIES
        && g_game.enemySlowDebuffTimer[enemyIndex] > 0) {
        // 敌方减速 = 蓝色冰晶色（70, 180, 255）
        int halfSize = TANK_SIZE / 2 + 3;
        Uint64 tick2 = SDL_GetTicks();
        double pulse2 = (sin(tick2 * 0.01) + 1.0) * 0.5;  // 0..1 呼吸脉冲
        BYTE rr = (BYTE)(70 + 60 * pulse2);
        BYTE gg = (BYTE)(180);
        BYTE bb = (BYTE)(255);

        // 外层边框：四角小"冰晶"短线
        SetColorRGB(r, rr, gg, bb);
        int d = halfSize + 2;
        SDL_RenderLine(r, (float)(tx - d), (float)(ty - d + 4), (float)(tx - d),       (float)(ty - d));      // 左上
        SDL_RenderLine(r, (float)(tx - d), (float)(ty - d),     (float)(tx - d + 4),   (float)(ty - d));
        SDL_RenderLine(r, (float)(tx + d), (float)(ty - d + 4), (float)(tx + d),       (float)(ty - d));      // 右上
        SDL_RenderLine(r, (float)(tx + d), (float)(ty - d),     (float)(tx + d - 4),   (float)(ty - d));
        SDL_RenderLine(r, (float)(tx - d), (float)(ty + d - 4), (float)(tx - d),       (float)(ty + d));      // 左下
        SDL_RenderLine(r, (float)(tx - d), (float)(ty + d),     (float)(tx - d + 4),   (float)(ty + d));
        SDL_RenderLine(r, (float)(tx + d), (float)(ty + d - 4), (float)(tx + d),       (float)(ty + d));      // 右下
        SDL_RenderLine(r, (float)(tx + d), (float)(ty + d),     (float)(tx + d - 4),   (float)(ty + d));

        // 半透明圆形光环（暗示"冻结"）
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(r, rr, gg, bb, 45);
        FillCircle(r, tx, ty, halfSize - 2);

        // 右上角显示剩余秒数（蓝色小数字）
        float remainSec = g_game.enemySlowDebuffTimer[enemyIndex] / 60.0f;
        char tm[8];
        snprintf(tm, sizeof(tm), "%.1fs", remainSec);
        DrawTextColored(r, (float)(tx + halfSize - 12), (float)(ty - halfSize - 14),
                        10.0f, 1, rr, gg, bb, tm);
    }
    if (isPlayer) {
        // TODO(P2+): 玩家自身被减速时，用紫色（190, 120, 255）做同样装饰，与敌方蓝色区分。
        //   例：if (g_game.player.slowTimer > 0) { 紫色冰晶+光环 }
    }
}

// ============================================================================
// DrawBullet
// ============================================================================
void DrawBullet(SDL_Renderer* r, Bullet bullet) {
    int size = 3;
    BYTE r_val = 255, g_val = 255, b_val = 0;

    if (bullet.isPlayer) {
        size = 4;
    } else {
        switch (bullet.bulletType) {
            case TANK_TYPE_NORMAL:  r_val = 255; g_val = 200; b_val = 80;  size = 3; break;
            case TANK_TYPE_ELITE:   r_val = 220; g_val = 80;  b_val = 255; size = 5; break;
            case TANK_TYPE_SCOUT:   r_val = 80;  g_val = 200; b_val = 255; size = 2; break;
            case TANK_TYPE_SLOWER:  r_val = 100; g_val = 220; b_val = 200; size = 5; break;
            case TANK_TYPE_SHIELD:  r_val = 120; g_val = 230; b_val = 255; size = 3; break;
            default:                r_val = 255; g_val = 255; b_val = 0;     size = 3; break;
        }
    }

    int bx = (int)bullet.x;
    int by = (int)bullet.y;
    SetColorRGB(r, r_val, g_val, b_val);
    FillCircle(r, bx, by, size);

    if (bullet.isSlow) {
        SetColorRGB(r, 180, 255, 240);
        DrawCircle(r, bx, by, size + 3);
    }
}

// ============================================================================
// DrawExplosion
// ============================================================================
void DrawExplosion(SDL_Renderer* r, double x, double y, int frame, int totalFrames) {
    if (frame < 0 || frame >= totalFrames) return;
    double t = (double)frame / totalFrames;
    int cx = (int)x;
    int cy = (int)y;

    int outerR = (int)(20 + 50 * t);
    BYTE oR = (BYTE)(255 * (1.0 - t * 0.3));
    BYTE oG = (BYTE)(180 * (1.0 - t * 0.8));
    BYTE oB = (BYTE)(40 * (1.0 - t));
    SetColorRGB(r, oR, oG, oB);
    FillCircle(r, cx, cy, outerR);

    int coreR = (int)(15 * (1.0 - t * 0.5));
    if (coreR > 0) {
        SetColorRGB(r, 255, 240, 200);
        FillCircle(r, cx, cy, coreR);
    }
}

// ============================================================================
// DrawSlowZone
// ============================================================================
static void DrawSlowZone(SDL_Renderer* r, double x, double y, double radius, int timer) {
    int cx = (int)x;
    int cy = (int)y;
    int rad = (int)radius;
    double pulse = (sin(timer * 0.15) + 1.0) * 0.5;

    BYTE gR = (BYTE)(60 + 40 * pulse);
    BYTE gG = (BYTE)(200 + 30 * pulse);
    BYTE gB = (BYTE)(180 + 30 * pulse);

    SetColorRGB(r, gR, gG, gB);
    DrawCircle(r, cx, cy, rad);
    SetColorRGB(r, (BYTE)(gR / 3), (BYTE)(gG / 3), (BYTE)(gB / 3));
    FillCircle(r, cx, cy, rad);

    int innerR = (int)(rad * 0.5 * (0.7 + 0.3 * pulse));
    if (innerR > 0) {
        SetColorRGB(r, 180, 255, 240);
        DrawCircle(r, cx, cy, innerR);
        SetColorRGB(r, 80, 200, 180);
        FillCircle(r, cx, cy, innerR);
    }
}

// ============================================================================
// DrawObstacle
// ============================================================================
// 确定性伪随机（基于坐标的哈希，不影响全局 rand 状态）
static unsigned int HashRand(unsigned int* state) {
    *state = *state * 1103515245 + 12345;
    return (*state >> 16) & 0x7FFF;
}

// 生成障碍物固定裂纹（只在首次生成，后续帧直接使用）
static void GenerateObstacleCracks(Obstacle* obs) {
    if (obs->cracksGenerated) return;

    unsigned int seed = (unsigned int)(obs->x * 73856093 + obs->y * 19349663 + obs->width * 83492791);
    int cx = obs->x, cy = obs->y;
    int hw = obs->width / 2, hh = obs->height / 2;

    obs->crackCount = 4 + (int)(HashRand(&seed) % 5);
    if (obs->crackCount > MAX_CRACKS_PER_OBSTACLE) obs->crackCount = MAX_CRACKS_PER_OBSTACLE;

    for (int i = 0; i < obs->crackCount; i++) {
        int angle1 = (int)(HashRand(&seed) % 360);
        int angle2 = angle1 + 30 + (int)(HashRand(&seed) % 60);
        double rad1 = angle1 * PI / 180.0;
        double rad2 = angle2 * PI / 180.0;
        int len1 = 5 + (int)(HashRand(&seed) % 8);
        int len2 = 5 + (int)(HashRand(&seed) % 8);

        obs->crackSeed[i][0] = cx + (int)(hw * cos(rad1) * len1 / 10.0);
        obs->crackSeed[i][1] = cy + (int)(hh * sin(rad1) * len1 / 10.0);
        obs->crackSeed[i][2] = cx + (int)(hw * cos(rad2) * len2 / 10.0);
        obs->crackSeed[i][3] = cy + (int)(hh * sin(rad2) * len2 / 10.0);
    }

    obs->cracksGenerated = 1;
}

// 绘制固定裂纹（基于血量显示部分裂纹）
static void DrawFixedCracks(SDL_Renderer* r, Obstacle obs, int isEllipse) {
    if (obs.health <= 0) return;
    float healthRatio = obs.maxHealth > 0 ? (float)obs.health / (float)obs.maxHealth : 1.0f;
    if (healthRatio >= 1.0f) return;
    if (healthRatio < 0.0f) healthRatio = 0.0f;

    GenerateObstacleCracks(&obs);

    int visibleCount = obs.crackCount;
    if (healthRatio > 0.6f) visibleCount = (int)(obs.crackCount * (1.0 - healthRatio) / 0.4);
    if (visibleCount < 1) visibleCount = 1;

    SetColorRGB(r, 35, 18, 8);
    for (int i = 0; i < visibleCount && i < obs.crackCount; i++) {
        int x1 = obs.crackSeed[i][0], y1 = obs.crackSeed[i][1];
        int x2 = obs.crackSeed[i][2], y2 = obs.crackSeed[i][3];

        for (int off = -1; off <= 1; off++) {
            int dx = off * (y2 - y1) / 12;
            int dy = off * (x2 - x1) / 12;
            SDL_RenderLine(r, (float)(x1 + dx), (float)(y1 + dy),
                              (float)(x2 + dx), (float)(y2 + dy));
        }

        if (i % 2 == 0) {
            int mx = (x1 + x2) / 2 + (int)(obs.crackSeed[i][0] % 5);
            int my = (y1 + y2) / 2 + (int)(obs.crackSeed[i][1] % 5);
            SDL_RenderLine(r, (float)mx, (float)my,
                              (float)(mx + (obs.crackSeed[i][2] % 8 - 4)),
                              (float)(my + (obs.crackSeed[i][3] % 8 - 4)));
        }
    }
}

void DrawObstacle(SDL_Renderer* r, Obstacle obs) {
    if (obs.health <= 0) return;
    int cx = obs.x, cy = obs.y;
    int hw = obs.width / 2, hh = obs.height / 2;

    if (obs.type == 0) {
        SDL_FPoint pts[4] = {
            {(float)(cx - hw), (float)(cy - hh)},
            {(float)(cx + hw), (float)(cy - hh)},
            {(float)(cx + hw), (float)(cy + hh)},
            {(float)(cx - hw), (float)(cy + hh)}
        };
        SDL_FColor colors[4] = {
            {0.6f, 0.35f, 0.15f, 1.0f},
            {0.5f, 0.25f, 0.1f, 1.0f},
            {0.3f, 0.15f, 0.05f, 1.0f},
            {0.4f, 0.2f, 0.08f, 1.0f}
        };
        SDL_Vertex verts[6] = {
            {{pts[0].x, pts[0].y}, colors[0], {0,0}},
            {{pts[1].x, pts[1].y}, colors[1], {0,0}},
            {{pts[2].x, pts[2].y}, colors[2], {0,0}},
            {{pts[0].x, pts[0].y}, colors[0], {0,0}},
            {{pts[2].x, pts[2].y}, colors[2], {0,0}},
            {{pts[3].x, pts[3].y}, colors[3], {0,0}}
        };
        SDL_RenderGeometry(r, NULL, verts, 6, NULL, 0);

        SetColorRGB(r, 80, 40, 20);
        for (int y = -hh + 4; y < hh - 4; y += 6) {
            double wave = 3.0 * sin(y * 0.5);
            SDL_RenderLine(r,
                (float)(cx - hw + 4 + wave), (float)(cy + y),
                (float)(cx + hw - 4 - wave), (float)(cy + y));
        }

        SetColorRGB(r, 100, 110, 120);
        int corner = 8;
        SDL_RenderLine(r, (float)(cx - hw), (float)(cy - hh + corner), (float)(cx - hw + corner), (float)(cy - hh));
        SDL_RenderLine(r, (float)(cx - hw), (float)(cy - hh + 2), (float)(cx - hw + 2), (float)(cy - hh));
        SDL_RenderLine(r, (float)(cx + hw), (float)(cy + hh - corner), (float)(cx + hw - corner), (float)(cy + hh));
        SDL_RenderLine(r, (float)(cx + hw), (float)(cy + hh - 2), (float)(cx + hw - 2), (float)(cy + hh));

        DrawFixedCracks(r, obs, 0);
    } else {
        // 椭圆径向渐变底色
        for (int ring = 0; ring < hw; ring += 2) {
            float t = 1.0f - (float)ring / hw;
            BYTE bright = (BYTE)(60 + 140 * t);
            int rx = hw - ring;
            int ry = (int)(hh * (1.0f - (float)ring / hw));
            if (rx > 0 && ry > 0) {
                SetColorRGB(r, bright, (BYTE)(bright * 0.6), (BYTE)(bright * 0.3));
                FillEllipse(r, cx, cy, rx, ry);
            }
        }

        // 3条铁箍（椭圆弧）
        int numBands = 3;
        int bandWidth = 4;
        for (int b = 0; b < numBands; b++) {
            float yOffset = -hh * 0.6f + b * (hh * 1.2f / (numBands - 1));
            int yCenter = (int)(cy + yOffset);
            for (int dy = -bandWidth/2; dy <= bandWidth/2; dy++) {
                int yLine = yCenter + dy;
                double ratioY = (double)(yLine - cy) / hh;
                if (ratioY < -1.0 || ratioY > 1.0) continue;
                int w = (int)(hw * sqrt(1.0 - ratioY * ratioY));
                int shade = 90 + 20 * (dy + bandWidth/2);
                SetColorRGB(r, (BYTE)shade, (BYTE)(shade + 10), (BYTE)(shade + 20));
                SDL_RenderLine(r, (float)(cx - w), (float)yLine, (float)(cx + w), (float)yLine);
            }

            SetColorRGB(r, 150, 160, 170);
            for (int i = 0; i < 8; i++) {
                double angle = 2.0 * PI * i / 8.0;
                double ex = hw * cos(angle);
                double ey = hh * sin(angle);
                double dyP = ey - yOffset;
                if (fabs(dyP) < bandWidth * 1.5) {
                    int rivX = (int)(cx + ex);
                    int rivY = (int)(cy + ey);
                    FillCircle(r, rivX, rivY, 2);
                }
            }
        }

        DrawFixedCracks(r, obs, 1);
    }
}

// ============================================================================
// DrawPermanentObstacle
// ============================================================================
void DrawPermanentObstacle(SDL_Renderer* r, PermanentObstacle obs) {
    if (obs.destroyed) return;  // P2：被破障装置摧毁的障碍物不再渲染
    int cx = obs.x, cy = obs.y;
    int hw = obs.width / 2, hh = obs.height / 2;

    if (obs.type == 0) {
        SDL_FPoint pts[4] = {
            {(float)(cx - hw), (float)(cy - hh)},
            {(float)(cx + hw), (float)(cy - hh)},
            {(float)(cx + hw), (float)(cy + hh)},
            {(float)(cx - hw), (float)(cy + hh)}
        };
        SDL_FColor colors[4] = {
            {0.5f, 0.55f, 0.6f, 1.0f},
            {0.4f, 0.45f, 0.5f, 1.0f},
            {0.2f, 0.25f, 0.3f, 1.0f},
            {0.3f, 0.35f, 0.4f, 1.0f}
        };
        SDL_Vertex verts[6] = {
            {{pts[0].x, pts[0].y}, colors[0], {0,0}},
            {{pts[1].x, pts[1].y}, colors[1], {0,0}},
            {{pts[2].x, pts[2].y}, colors[2], {0,0}},
            {{pts[0].x, pts[0].y}, colors[0], {0,0}},
            {{pts[2].x, pts[2].y}, colors[2], {0,0}},
            {{pts[3].x, pts[3].y}, colors[3], {0,0}}
        };
        SDL_RenderGeometry(r, NULL, verts, 6, NULL, 0);

        SetColorRGB(r, 180, 200, 220);
        SDL_RenderLine(r, (float)(cx - hw), (float)(cy - hh), (float)(cx + hw), (float)(cy - hh));
        SDL_RenderLine(r, (float)(cx - hw), (float)(cy - hh), (float)(cx - hw), (float)(cy + hh));
        SetColorRGB(r, 40, 50, 60);
        SDL_RenderLine(r, (float)(cx + hw), (float)(cy + hh), (float)(cx - hw), (float)(cy + hh));
        SDL_RenderLine(r, (float)(cx + hw), (float)(cy + hh), (float)(cx + hw), (float)(cy - hh));

        SetColorRGB(r, 70, 80, 90);
        SDL_RenderLine(r, (float)(cx - hw + 6), (float)(cy - hh + 6),
                          (float)(cx + hw - 6), (float)(cy + hh - 6));
        SDL_RenderLine(r, (float)(cx + hw - 6), (float)(cy - hh + 6),
                          (float)(cx - hw + 6), (float)(cy + hh - 6));

        int rivetSize = 3;
        int offset = 6;
        SDL_FPoint rivets[4] = {
            {(float)(cx - hw + offset), (float)(cy - hh + offset)},
            {(float)(cx + hw - offset), (float)(cy - hh + offset)},
            {(float)(cx - hw + offset), (float)(cy + hh - offset)},
            {(float)(cx + hw - offset), (float)(cy + hh - offset)}
        };
        SetColorRGB(r, 150, 170, 190);
        for (int i = 0; i < 4; i++) {
            FillCircle(r, (int)rivets[i].x, (int)rivets[i].y, rivetSize);
            SetColorRGB(r, 60, 70, 80);
            DrawCircle(r, (int)rivets[i].x, (int)rivets[i].y, rivetSize);
        }
    } else {
        for (int ring = 0; ring < hw; ring += 3) {
            float t = 1.0f - (float)ring / hw;
            BYTE bright = (BYTE)(60 + 100 * t);
            int rx = hw - ring;
            int ry = (int)(hh * (1.0f - (float)ring / hw));
            if (rx > 0 && ry > 0) {
                SetColorRGB(r, bright, bright + 20, bright + 40);
                FillEllipse(r, cx, cy, rx, ry);
            }
        }

        SetColorRGB(r, 180, 200, 220);
        for (int ang = -45; ang <= 45; ang += 5) {
            double rad = ang * PI / 180.0;
            int x1 = cx + (int)((hw - 2) * cos(rad));
            int y1 = cy + (int)((hh - 2) * sin(rad));
            int x2 = cx + (int)((hw - 5) * cos(rad));
            int y2 = cy + (int)((hh - 5) * sin(rad));
            SDL_RenderLine(r, (float)x1, (float)y1, (float)x2, (float)y2);
        }

        SetColorRGB(r, 40, 50, 60);
        FillEllipse(r, cx, cy, 6, (int)(6.0f * hh / hw));
        SetColorRGB(r, 80, 90, 100);
        FillEllipse(r, cx - 1, cy - (int)(1.0f * hh / hw), 3, (int)(3.0f * hh / hw));
    }
}

// ============================================================================
// DrawBarrier
// ============================================================================
static void DrawBarrier(SDL_Renderer* r, Barrier* b) {
    if (!b || !b->active) return;
    int cx = (int)b->x, cy = (int)b->y;
    int half = b->size / 2;
    double healthRatio = (double)b->health / b->maxHealth;
    Uint64 now = SDL_GetTicks();

    float pulse = 0.7f + 0.3f * sin(now * 0.005);
    BYTE alpha = (BYTE)(180 * pulse);

    SDL_FPoint pts[4] = {
        {(float)(cx - half), (float)(cy - half)},
        {(float)(cx + half), (float)(cy - half)},
        {(float)(cx + half), (float)(cy + half)},
        {(float)(cx - half), (float)(cy + half)}
    };
    BYTE rCol = (BYTE)(100 + 155 * (1.0 - healthRatio));
    BYTE gCol = (BYTE)(80 + 120 * healthRatio);
    BYTE bCol = (BYTE)(200 + 55 * healthRatio);
    SDL_FColor col1 = {rCol/255.0f, gCol/255.0f, bCol/255.0f, alpha/255.0f};
    SDL_FColor col2 = {rCol/255.0f * 0.6f, gCol/255.0f * 0.6f, bCol/255.0f * 0.6f, alpha/255.0f * 0.8f};

    SDL_Vertex verts[6] = {
        {{pts[0].x, pts[0].y}, col1, {0,0}},
        {{pts[1].x, pts[1].y}, col1, {0,0}},
        {{pts[2].x, pts[2].y}, col2, {0,0}},
        {{pts[0].x, pts[0].y}, col1, {0,0}},
        {{pts[2].x, pts[2].y}, col2, {0,0}},
        {{pts[3].x, pts[3].y}, col2, {0,0}}
    };
    SDL_RenderGeometry(r, NULL, verts, 6, NULL, 0);

    SetColorRGB(r, 200, 230, 255);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_ADD);
    SDL_RenderLine(r, (float)(cx - half + 8), (float)cy, (float)(cx + half - 8), (float)cy);
    SDL_RenderLine(r, (float)cx, (float)(cy - half + 8), (float)cx, (float)(cy + half - 8));
    SDL_RenderLine(r, (float)(cx - half + 8), (float)(cy - half + 8),
                      (float)(cx + half - 8), (float)(cy + half - 8));
    SDL_RenderLine(r, (float)(cx + half - 8), (float)(cy - half + 8),
                      (float)(cx - half + 8), (float)(cy + half - 8));
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);

    SetColorRGB(r, 150, 200, 255);
    for (int i = 0; i < 3; i++) {
        int offset = i;
        SDL_RenderLine(r, (float)(cx - half + offset), (float)(cy - half + offset),
                          (float)(cx + half - offset), (float)(cy - half + offset));
        SDL_RenderLine(r, (float)(cx + half - offset), (float)(cy - half + offset),
                          (float)(cx + half - offset), (float)(cy + half - offset));
        SDL_RenderLine(r, (float)(cx + half - offset), (float)(cy + half - offset),
                          (float)(cx - half + offset), (float)(cy + half - offset));
        SDL_RenderLine(r, (float)(cx - half + offset), (float)(cy + half - offset),
                          (float)(cx - half + offset), (float)(cy - half + offset));
    }

    int diamondSize = (int)(8 * healthRatio);
    if (diamondSize > 0) {
        SDL_FPoint dia[4] = {
            {(float)cx, (float)(cy - diamondSize)},
            {(float)(cx + diamondSize), (float)cy},
            {(float)cx, (float)(cy + diamondSize)},
            {(float)(cx - diamondSize), (float)cy}
        };
        SetColorRGB(r, 255, 255, 255);
        SDL_RenderLines(r, dia, 4);
    }
}

// ============================================================================
// DrawShieldArc
// ============================================================================
static void DrawShieldArc(SDL_Renderer* r, Shield* s) {
    if (!s || !s->active) return;
    if (s->regenTimer > 0) return;

    int cx = (int)s->x;
    int cy = (int)s->y;
    int radius = g_config.tanks[TANK_TYPE_SHIELD].shieldRadius;

    double healthRatio = (double)s->health / s->maxHealth;
    if (healthRatio < 0) healthRatio = 0;

    Uint64 tick = SDL_GetTicks();
    double pulse = (sin((tick + (Uint64)(s->angle * 10)) * 0.008) + 1.0) * 0.5;
    int arcR = radius + (int)(pulse * 2);

    BYTE rr, gg, bb;
    if (healthRatio > 0.5) {
        rr = (BYTE)(100 + 50 * (1.0 - healthRatio) * 2);
        gg = (BYTE)(220 + 35 * healthRatio);
        bb = (BYTE)(240 + 15 * healthRatio);
    } else {
        rr = (BYTE)(200 + 55 * (1.0 - healthRatio) * 2);
        gg = (BYTE)(180 * healthRatio + 40);
        bb = (BYTE)(150 * healthRatio + 30);
    }

    double shieldRad = (double)s->angle * PI / 180.0;
    double halfArcRad = (g_config.tanks[TANK_TYPE_SHIELD].shieldArcAngle / 2.0) * PI / 180.0;
    double startAng = shieldRad - halfArcRad;
    double endAng = shieldRad + halfArcRad;
    double sweepAng = endAng - startAng;
    if (sweepAng < 0) sweepAng += 2.0 * PI;

    // 内弧
    BYTE ir = (BYTE)(rr * 0.6f + 40);
    BYTE ig = (BYTE)(gg * 0.8f + 30);
    BYTE ib = (BYTE)(bb * 0.8f + 30);
    SetColorRGB(r, ir, ig, ib);
    {
        SDL_FPoint arcPts[21];
        for (int k = 0; k <= 20; k++) {
            double t = (double)k / 20.0;
            double a = startAng + sweepAng * t;
            arcPts[k].x = (float)(cx + (arcR + 3) * cos(a));
            arcPts[k].y = (float)(cy + (arcR + 3) * sin(a));
        }
        SDL_RenderLines(r, arcPts, 21);
    }

    // 主弧
    SetColorRGB(r, rr, gg, bb);
    {
        SDL_FPoint arcPts[21];
        for (int k = 0; k <= 20; k++) {
            double t = (double)k / 20.0;
            double a = startAng + sweepAng * t;
            arcPts[k].x = (float)(cx + arcR * cos(a));
            arcPts[k].y = (float)(cy + arcR * sin(a));
        }
        SDL_RenderLines(r, arcPts, 21);
    }
}

// ============================================================================
// P2：DrawPlayerBarrier（玩家投放屏障 — 绿色系）
// ============================================================================
static void DrawPlayerBarrier(SDL_Renderer* r, Barrier* b) {
    if (!b || !b->active) return;
    int cx = (int)b->x, cy = (int)b->y;
    int half = b->size / 2;
    double healthRatio = (double)b->health / b->maxHealth;
    int timerRatio = (int)(b->timer / 60.0);  // 剩余秒数

    // 玩家屏障：青绿色系（区别于敌方紫色）
    BYTE rCol = (BYTE)(60 + 40 * (1.0 - healthRatio));
    BYTE gCol = (BYTE)(200 + 55 * healthRatio);
    BYTE bCol = (BYTE)(140 + 60 * healthRatio);
    Uint64 now = SDL_GetTicks();
    float pulse = 0.6f + 0.4f * sin(now * 0.008);
    BYTE alpha = (BYTE)(200 * pulse);

    SDL_FPoint pts[4] = {
        {(float)(cx - half), (float)(cy - half)},
        {(float)(cx + half), (float)(cy - half)},
        {(float)(cx + half), (float)(cy + half)},
        {(float)(cx - half), (float)(cy + half)}
    };
    SDL_FColor col1 = {rCol/255.0f, gCol/255.0f, bCol/255.0f, alpha/255.0f};
    SDL_FColor col2 = {rCol/255.0f * 0.5f, gCol/255.0f * 0.5f, bCol/255.0f * 0.5f, alpha/255.0f * 0.7f};

    SDL_Vertex verts[6] = {
        {{pts[0].x, pts[0].y}, col1, {0,0}},
        {{pts[1].x, pts[1].y}, col1, {0,0}},
        {{pts[2].x, pts[2].y}, col2, {0,0}},
        {{pts[0].x, pts[0].y}, col1, {0,0}},
        {{pts[2].x, pts[2].y}, col2, {0,0}},
        {{pts[3].x, pts[3].y}, col2, {0,0}}
    };
    SDL_RenderGeometry(r, NULL, verts, 6, NULL, 0);

    // 生命倒计时显示
    char timerText[8];
    snprintf(timerText, sizeof(timerText), "%ds", timerRatio);
    DrawTextColored(r, (float)(cx - 8), (float)(cy + half + 2), 10.0f, 1, 180, 240, 200, timerText);
}

// ============================================================================
// P2：DrawPlayerShield（玩家护盾光环）
// ============================================================================
static void DrawPlayerShield(SDL_Renderer* r) {
    if (!g_game.playerHasShield || g_game.player.shieldHp <= 0) return;

    int cx = (int)g_game.player.x;
    int cy = (int)g_game.player.y;
    int radius = TANK_SIZE + 10;

    Uint64 now = SDL_GetTicks();
    float pulse = 0.7f + 0.3f * sin(now * 0.006);
    BYTE alpha = (BYTE)(160 * pulse);

    // 护盾外圈（蓝色能量护盾风格）
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, 80, 180, 255, alpha);
    DrawCircle(r, cx, cy, radius);

    // 护盾内圈虚线（旋转感）
    SDL_SetRenderDrawColor(r, 140, 220, 255, (BYTE)(alpha * 0.8));
    for (int a = 0; a < 360; a += 15) {
        double rad = a * PI / 180.0;
        int x1 = cx + (int)(cos(rad) * (radius - 3));
        int y1 = cy + (int)(sin(rad) * (radius - 3));
        int x2 = cx + (int)(cos(rad) * (radius + 2));
        int y2 = cy + (int)(sin(rad) * (radius + 2));
        SDL_RenderLine(r, (float)x1, (float)y1, (float)x2, (float)y2);
    }

    // 一击护盾标识（不显示血条，显示 "1 HIT" 标签）
    DrawTextColored(r, (float)(cx - 14), (float)(cy - radius - 10), 8.0f, 1, 140, 220, 255, "SHIELD");

    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
}

// ============================================================================
// P2：DrawTacticalHUD（战术装备状态 HUD）
// ============================================================================
void DrawTacticalHUD(SDL_Renderer* r) {
    // 战术装备槽下方显示状态
    float hudX = (float)WIDTH - 110.0f + 8.0f;
    float hudY = (float)HEIGHT - 110.0f - 48.0f - 6.0f;  // 战术槽下方

    // 当前战术装备类型
    ItemType tact = g_game.equippedTactical;
    if (tact == ITEM_NONE) return;  // 无战术装备不显示

    // 背景面板
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_FRect panel = { hudX, hudY, 48.0f, 40.0f };
    SDL_SetRenderDrawColor(r, 15, 18, 28, 200);
    SDL_RenderFillRect(r, &panel);
    SDL_SetRenderDrawColor(r, 80, 200, 120, 255);
    SDL_RenderRect(r, &panel);

    if (tact == BARRIER_FIXED) {
        // 完好屏障：剩余可投放数 + CD 进度
        int remain = 2 - g_game.playerBarrierCount;
        char txt[16];
        snprintf(txt, sizeof(txt), "x%d", remain);
        DrawTextColored(r, hudX + 4.0f, hudY + 6.0f, 12.0f, 1, 255, 215, 0, txt);
        // 冷却进度条
        if (g_game.playerBarrierCooldown > 0) {
            float cdRatio = 1.0f - (float)g_game.playerBarrierCooldown / 180.0f;
            SDL_FRect cdBar = { hudX + 4.0f, hudY + 24.0f, 40.0f * cdRatio, 4.0f };
            SDL_SetRenderDrawColor(r, 80, 120, 140, 255);
            SDL_RenderFillRect(r, &cdBar);
        } else {
            SDL_SetRenderDrawColor(r, 80, 220, 120, 255);
            SDL_RenderFillRect(r, &(SDL_FRect){hudX + 4.0f, hudY + 24.0f, 40.0f, 4.0f});
        }
        DrawTextColored(r, hudX + 16.0f, hudY + 30.0f, 8.0f, 1, 160, 180, 200, "Q");
    } else if (tact == BARRIER_BROKEN) {
        // 破损屏障：充能数显示
        char txt[16];
        snprintf(txt, sizeof(txt), "%d/3", g_game.tacticalCharges);
        DrawTextColored(r, hudX + 4.0f, hudY + 6.0f, 12.0f, 1, 180, 180, 180, txt);
        // 无 CD → 就绪/耗尽
        if (g_game.tacticalCharges > 0) {
            SDL_SetRenderDrawColor(r, 80, 220, 120, 255);
            SDL_RenderFillRect(r, &(SDL_FRect){hudX + 4.0f, hudY + 24.0f, 40.0f, 4.0f});
            DrawTextColored(r, hudX + 16.0f, hudY + 30.0f, 8.0f, 1, 160, 180, 200, "Q");
        } else {
            DrawTextColored(r, hudX + 6.0f, hudY + 26.0f, 8.0f, 1, 140, 100, 100, "USED");
        }
    } else if (tact == SHIELD_GENERATOR) {
        // 完好护盾防护器：一击护盾 + 再生 CD
        if (g_game.playerHasShield && g_game.player.shieldHp > 0) {
            // 护盾就绪
            SDL_FRect hpBar = { hudX + 4.0f, hudY + 6.0f, 40.0f, 8.0f };
            SDL_SetRenderDrawColor(r, 80, 180, 255, 255);
            SDL_RenderFillRect(r, &hpBar);
            DrawTextColored(r, hudX + 4.0f, hudY + 20.0f, 8.0f, 1, 140, 220, 255, "ACTIVE");
        } else if (g_game.player.shieldRegenTimer > 0) {
            // 再生冷却中
            float cdRatio = 1.0f - (float)g_game.player.shieldRegenTimer / 300.0f;
            SDL_FRect cdBar = { hudX + 4.0f, hudY + 6.0f, 40.0f * cdRatio, 8.0f };
            SDL_SetRenderDrawColor(r, 120, 100, 60, 255);
            SDL_RenderFillRect(r, &cdBar);
            char txt[16];
            int secLeft = g_game.player.shieldRegenTimer / 60 + 1;
            snprintf(txt, sizeof(txt), "%ds", secLeft);
            DrawTextColored(r, hudX + 4.0f, hudY + 20.0f, 8.0f, 1, 255, 200, 120, txt);
        } else {
            DrawTextColored(r, hudX + 8.0f, hudY + 10.0f, 10.0f, 1, 120, 130, 150, "OFF");
        }
    }
}

// ============================================================================
// DrawPlayerHealthBar
// ============================================================================
void DrawPlayerHealthBar(SDL_Renderer* r) {
    char hpText[32];
    int barWidth = 200;
    int barHeight = 16;
    int barX = 20;
    int barY = 30;
    int hpWidth = (int)(g_game.player.health * barWidth / g_game.player.maxHealth);
    if (hpWidth < 0) hpWidth = 0;
    if (hpWidth > barWidth) hpWidth = barWidth;

    SDL_FRect bgRect = { (float)barX, (float)barY, (float)barWidth, (float)barHeight };
    SetColorRGB(r, 80, 80, 80);
    SDL_RenderFillRect(r, &bgRect);

    SDL_FRect hpRect = { (float)barX, (float)barY, (float)hpWidth, (float)barHeight };
    SetColorRGB(r, 40, 220, 80);
    SDL_RenderFillRect(r, &hpRect);

    snprintf(hpText, sizeof(hpText), "HP: %d/%d", g_game.player.health, g_game.player.maxHealth);
    DrawTextSmall(r, 20.0f, 10.0f, hpText);

    /* === 左上 HUD 第 1 行右列：合金锭数值 ===
       与 HP 同行，右侧对齐，260 px 起，金色粗体 */
    char goldText[32];
    snprintf(goldText, sizeof(goldText), "合金锭: %d", g_game.currency);
    float goldX = 260.0f;
    float goldY = 10.0f;
    /* 金色小方块前缀 */
    SDL_FRect goldBox = { goldX - 14.0f, goldY + 3.0f, 10.0f, 10.0f };
    SetColorRGB(r, 255, 205, 50);
    SDL_RenderFillRect(r, &goldBox);
    SetColorRGB(r, 120, 75, 0);
    SDL_RenderRect(r, &goldBox);
    DrawTextBold(r, goldX, goldY, goldText, 1.2f);

    /* === 合金锭增量跳字（绿色 +N，向上漂浮）=== */
    for (int i = 0; i < MAX_FLOAT_TEXTS; i++) {
        if (g_game.currencyFloats[i].active) {
            float alpha = (float)g_game.currencyFloats[i].lifeFrames / 60.0f;  // 1.0→0 渐消
            char ft[16];
            snprintf(ft, sizeof(ft), "+%d", g_game.currencyFloats[i].amount);
            SetColorRGB(r, 60, 255, 90);
            SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
            DrawTextBold(r, (float)g_game.currencyFloats[i].x, (float)g_game.currencyFloats[i].y, ft, 1.15f);
            SetColorRGB(r, 255, 255, 255); (void)alpha;
        }
    }
}

// ============================================================================
// DrawPlayerSpeedStatus — 重量系统 HUD（速度/引擎功率/总重量）
//   在 HP 条下方显示 3 行，仅 PLAYING 状态调用
// ============================================================================
void DrawPlayerSpeedStatus(SDL_Renderer* r) {
    char text[32];
    /* 速度（左列 y=32） */
    snprintf(text, sizeof(text), "SPD: %.1f", g_game.player.effectiveSpeed);
    DrawTextSmall(r, 20.0f, 32.0f, text);
    /* 引擎功率 kW（y=54） */
    snprintf(text, sizeof(text), "ENG: %.0f kW", g_game.player.enginePower);
    DrawTextSmall(r, 20.0f, 54.0f, text);
    /* 总重量（y=76） */
    snprintf(text, sizeof(text), "WGT: %.1ft", g_game.player.totalWeight);
    DrawTextSmall(r, 20.0f, 76.0f, text);

    /* === 右列：BUFF 图标区（与 SPD 同行 y=32，x=260 起）===
       P0 仅 高性能燃油 BUFF_SPEED_MUL_15，橙色火图标 + 剩余秒。 */
    float bx = 260.0f;
    float by = 32.0f;
    for (int i = 0; i < MAX_TEMP_BUFFS; i++) {
        if (!g_game.buffs[i].active) continue;
        if (g_game.buffs[i].type == BUFF_SPEED_MUL_15) {
            int remain = g_game.buffs[i].endFrame - g_game.elapsedFrames;
            if (remain < 0) remain = 0;
            double sec = remain / 60.0;
            /* 橙色方块（火焰视觉） */
            SDL_FRect fb = { bx, by + 2.0f, 10.0f, 10.0f };
            SetColorRGB(r, 255, 140, 40);
            SDL_RenderFillRect(r, &fb);
            SetColorRGB(r, 140, 40, 0);
            SDL_RenderRect(r, &fb);
            char bt[16];
            snprintf(bt, sizeof(bt), "FUEL %.1fs", sec);
            DrawTextBold(r, bx + 14.0f, by, bt, 1.1f);
            bx += 120.0f;  // 下一 BUFF 间距
        }
    }
}

// ============================================================================
// DrawDrops — 地图掉落物渲染 + 拾取范围高亮
//   玩家 PICKUP_RADIUS (80px) 内的掉落物加一圈青色圆环。
// ============================================================================
void DrawDrops(SDL_Renderer* r) {
    double px = g_game.player.x;
    double py = g_game.player.y;

    for (int i = 0; i < MAX_DROP_ITEMS; i++) {
        if (!g_game.drops[i].active) continue;
        ItemType type = g_game.drops[i].type;
        ItemConfig* cfg = &g_itemConfigs[type];
        double dx = g_game.drops[i].x - px;
        double dy = g_game.drops[i].y - py;
        int inRange = (dx*dx + dy*dy <= PICKUP_RADIUS * PICKUP_RADIUS);

        /* === 掉落物主体：16×16 彩色方块（稀有度描边）=== */
        float sz = 16.0f;
        float x1 = (float)g_game.drops[i].x - sz * 0.5f;
        float y1 = (float)g_game.drops[i].y - sz * 0.5f;
        SDL_FRect body = { x1, y1, sz, sz };
        SetColorRGB(r, cfg->r, cfg->g, cfg->b);
        SDL_RenderFillRect(r, &body);
        if (cfg->rarity >= 2) {
            SetColorRGB(r, 255, 255, 120);  /* 稀有种：金边 */
        } else if (cfg->rarity == 1) {
            SetColorRGB(r, 200, 200, 200);
        } else {
            SetColorRGB(r, 90, 90, 90);
        }
        SDL_RenderRect(r, &body);

        /* === 类别符号（中心 1~2px 几何图形，一眼区分）=== */
        float cx = (float)g_game.drops[i].x;
        float cy = (float)g_game.drops[i].y;
        if (cfg->cls == ITEM_CLASS_CURRENCY) {
            /* 合金锭：中心白色小圆（硬币） */
            SetColorRGB(r, 255, 255, 240);
            for (int sy = -2; sy <= 2; sy++) {
                for (int sx = -2; sx <= 2; sx++) {
                    if (sx*sx + sy*sy <= 6) {
                        SDL_FRect p = { cx + sx, cy + sy, 1.0f, 1.0f };
                        SDL_RenderFillRect(r, &p);
                    }
                }
            }
        } else if (cfg->cls == ITEM_CLASS_CONSUMABLE) {
            if (type == CONS_HEAL_S || type == CONS_HEAL_M || type == CONS_HEAL_L) {
                /* 维修包：白色"+"十字 */
                SetColorRGB(r, 255, 255, 255);
                SDL_FRect h = { cx - 4, cy - 1, 8, 2 };
                SDL_RenderFillRect(r, &h);
                SDL_FRect v = { cx - 1, cy - 4, 2, 8 };
                SDL_RenderFillRect(r, &v);
            } else if (type == CONS_SHIELD) {
                /* 能量电池：深蓝色双层方框护盾 */
                SetColorRGB(r, 10, 40, 90);
                SDL_FRect s1 = { cx - 4, cy - 4, 8, 8 };
                SDL_RenderFillRect(r, &s1);
                SetColorRGB(r, 200, 230, 255);
                SDL_FRect s2 = { cx - 3, cy - 3, 6, 6 };
                SDL_RenderRect(r, &s2);
            } else if (type == CONS_SPEED) {
                /* 高性能燃油：白色向上三角火苗 */
                SetColorRGB(r, 255, 255, 200);
                SDL_FRect f1 = { cx - 1, cy - 5, 2, 2 };
                SDL_RenderFillRect(r, &f1);
                SDL_FRect f2 = { cx - 2, cy - 3, 4, 2 };
                SDL_RenderFillRect(r, &f2);
                SDL_FRect f3 = { cx - 3, cy - 1, 6, 2 };
                SDL_RenderFillRect(r, &f3);
            }
        }

        /* === 在玩家拾取范围内 → 画 2 层青色方框高亮（替代圆避免三角近似开销） === */
        if (inRange) {
            float hx = (float)g_game.drops[i].x - 12.0f;
            float hy = (float)g_game.drops[i].y - 12.0f;
            SDL_FRect hBox = { hx, hy, 24.0f, 24.0f };
            SetColorRGB(r, 80, 255, 220);
            SDL_RenderRect(r, &hBox);
            SDL_FRect hIn = { hx + 2, hy + 2, 20.0f, 20.0f };
            SDL_RenderRect(r, &hIn);
        }
    }

    /* === P1：掉落物 Tooltip — 鼠标悬停在掉落物上 12px 内显示简介面板 === */
    {
        int hoverIdx = -1;
        double bestD2 = 12.0 * 12.0;
        double mx = (double)g_game.mouseX;
        double my = (double)g_game.mouseY;
        for (int i = 0; i < MAX_DROP_ITEMS; i++) {
            if (!g_game.drops[i].active) continue;
            double ddx = g_game.drops[i].x - mx;
            double ddy = g_game.drops[i].y - my;
            double d2 = ddx*ddx + ddy*ddy;
            if (d2 < bestD2) { bestD2 = d2; hoverIdx = i; }
        }
        if (hoverIdx >= 0) {
            DropItem* d = &g_game.drops[hoverIdx];
            ItemConfig* c = &g_itemConfigs[d->type];
            /* Tooltip 面板尺寸 & 位置（掉落物右上方，不遮挡物品本身） */
            float panelW = 170.0f;
            float panelH = 78.0f;
            float px = (float)d->x + 14.0f;
            float py = (float)d->y - panelH - 8.0f;
            if (px + panelW > WIDTH)  px = (float)d->x - panelW - 14.0f;  /* 越界贴左侧 */
            if (py < 0)                py = (float)d->y + 14.0f;            /* 顶部越界改下方 */
            /* 半透明深色底 + 白色描边 */
            SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(r, 18, 18, 28, 230);
            SDL_FRect bg = { px, py, panelW, panelH };
            SDL_RenderFillRect(r, &bg);
            SDL_SetRenderDrawColor(r, 220, 220, 240, 255);
            SDL_RenderRect(r, &bg);
            /* 稀有度色条（左侧 3px 竖条） */
            SDL_SetRenderDrawColor(r, c->r, c->g, c->b, 255);
            SDL_FRect bar = { px + 3, py + 6, 3, panelH - 12 };
            SDL_RenderFillRect(r, &bar);
            /* 文字内容 */
            float tx = px + 12;
            DrawTextColored(r, tx, py + 6, 14.0f, 1, 255, 245, 180, c->name); /* 标题金黄色 */
            /* 类别行 */
            const char* clsName = "未知";
            if (c->cls == ITEM_CLASS_CONSUMABLE) clsName = "消耗品 (拾取即用)";
            else if (c->cls == ITEM_CLASS_CURRENCY) clsName = "货币 (直接入账)";
            else if (c->cls == ITEM_CLASS_AMMO) clsName = "弹药 (进背包可堆叠)";
            else if (c->cls == ITEM_CLASS_EQUIPMENT) clsName = "装备";
            DrawTextColored(r, tx, py + 26, 11.0f, 1, 180, 210, 255, clsName);
            /* 数值行 */
            char valLine[64];
            if (c->cls == ITEM_CLASS_CONSUMABLE) {
                if (d->type == CONS_HEAL_S || d->type == CONS_HEAL_M || d->type == CONS_HEAL_L)
                    snprintf(valLine, sizeof(valLine), "恢复生命: +%d HP", c->value);
                else if (d->type == CONS_SHIELD)
                    snprintf(valLine, sizeof(valLine), "护盾值: +%d", c->value);
                else if (d->type == CONS_SPEED)
                    snprintf(valLine, sizeof(valLine), "移速 x1.5 (%d 秒)", c->durationFrames / 60);
                else
                    snprintf(valLine, sizeof(valLine), "数值: %d", c->value);
            } else if (c->cls == ITEM_CLASS_CURRENCY) {
                snprintf(valLine, sizeof(valLine), "合金锭: +%d", c->value);
            } else if (c->cls == ITEM_CLASS_AMMO) {
                if (d->type == AMMO_EXPLOSIVE)      snprintf(valLine, sizeof(valLine), "效果: 命中AOE范围伤害");
                else if (d->type == AMMO_SLOW)      snprintf(valLine, sizeof(valLine), "效果: 命中减速5秒 (x%.1f)", AMMO_SLOW_FACTOR);
                else if (d->type == AMMO_PIERCE)   snprintf(valLine, sizeof(valLine), "效果: 穿透最多%d个敌人", AMMO_MAX_PIERCE);
                else                                 snprintf(valLine, sizeof(valLine), "弹药 1 发 (堆叠 %d)", c->stackMax);
            } else {
                snprintf(valLine, sizeof(valLine), "数值: %d", c->value);
            }
            DrawTextColored(r, tx, py + 44, 11.0f, 1, 240, 240, 240, valLine);
            /* 稀有度行 */
            const char* rareName = "常见";
            if (c->rarity == 1) rareName = "普通";
            else if (c->rarity == 2) rareName = "稀有";
            else if (c->rarity >= 3) rareName = "传说";
            char rareLine[64];
            if (c->weight > 0.01)
                snprintf(rareLine, sizeof(rareLine), "稀有度: %s   重量: %.1f t", rareName, c->weight);
            else
                snprintf(rareLine, sizeof(rareLine), "稀有度: %s", rareName);
            DrawTextColored(r, tx, py + 60, 10.0f, 1, 170, 170, 190, rareLine);
        }
    }
}

// ============================================================================
// DrawEnemyPedia / DrawProfileScreen — 图鉴/养成界面背景清屏
//   实际 UI 由 main.cpp 的 ImGui 窗口绘制（同 DEV_OPTIONS 模式）
// ============================================================================ */
void DrawEnemyPedia(SDL_Renderer* r) {
    SDL_SetRenderDrawColor(r, 30, 30, 40, 255);
    SDL_RenderClear(r);
}

void DrawProfileScreen(SDL_Renderer* r) {
    SDL_SetRenderDrawColor(r, 30, 30, 40, 255);
    SDL_RenderClear(r);
}

// ============================================================================
// P1：右下 HUD — 弹药装备槽绘制（显示当前装备的特殊弹药，右键可卸装）
//   屏幕坐标：右下 (WIDTH - 110, HEIGHT - 110) 起，64x64 大方块
// ============================================================================
void DrawEquippedAmmoHUD(SDL_Renderer* r) {
    float slotX = (float)WIDTH - 110.0f;
    float slotY = (float)HEIGHT - 110.0f;
    float slotW = 64.0f;
    float slotH = 64.0f;

    /* 半透明背景槽 */
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, 15, 18, 28, 210);
    SDL_FRect bg = { slotX, slotY, slotW, slotH };
    SDL_RenderFillRect(r, &bg);
    SDL_SetRenderDrawColor(r, 150, 170, 220, 255);
    SDL_RenderRect(r, &bg);

    /* 标题 "装备弹" */
    DrawTextColored(r, slotX, slotY - 20.0f, 12.0f, 1, 200, 220, 255, "装备弹 [F]");

    ItemType ammo = g_game.equippedAmmo;
    if (ammo == ITEM_NONE) {
        /* 空槽：灰色占位文字 */
        DrawTextColored(r, slotX + 12.0f, slotY + 22.0f, 14.0f, 1, 120, 130, 150, "普通");
        DrawTextColored(r, slotX + 14.0f, slotY + 40.0f, 10.0f, 1, 90, 100, 120, "(标准弹)");
    } else {
        ItemConfig* c = &g_itemConfigs[ammo];
        /* 弹药色块（32x32 居中） */
        float bx = slotX + (slotW - 32.0f) * 0.5f;
        float by = slotY + 8.0f;
        SDL_FRect body = { bx, by, 32.0f, 32.0f };
        SetColorRGB(r, c->r, c->g, c->b);
        SDL_RenderFillRect(r, &body);
        if (c->rarity >= 2) {
            SetColorRGB(r, 255, 255, 120);
        } else if (c->rarity == 1) {
            SetColorRGB(r, 200, 200, 200);
        } else {
            SetColorRGB(r, 100, 100, 100);
        }
        SDL_RenderRect(r, &body);

        /* 弹药类型符号（中心） */
        float cx = bx + 16.0f;
        float cy = by + 16.0f;
        if (ammo == AMMO_EXPLOSIVE) {
            /* 爆炸弹：白色火苗 */
            SetColorRGB(r, 255, 255, 220);
            SDL_FRect f1 = { cx - 1.5f, cy - 10.0f, 3.0f, 3.0f }; SDL_RenderFillRect(r, &f1);
            SDL_FRect f2 = { cx - 3.5f, cy - 6.0f,  7.0f, 3.0f }; SDL_RenderFillRect(r, &f2);
            SDL_FRect f3 = { cx - 6.0f, cy - 2.0f, 12.0f, 3.0f }; SDL_RenderFillRect(r, &f3);
        } else if (ammo == AMMO_SLOW) {
            /* 减速弹：紫色雪花 */
            SetColorRGB(r, 220, 220, 255);
            for (int s = 0; s < 4; s++) {
                float ang = (float)s * 3.14159f / 2.0f;
                float ex = cx + cosf(ang) * 7.0f;
                float ey = cy + sinf(ang) * 7.0f;
                SDL_FRect ln = { fminf(cx,ex)-1, fminf(cy,ey)-1, fabsf(ex-cx)+2, fabsf(ey-cy)+2 };
                SDL_RenderFillRect(r, &ln);
            }
            SDL_FRect dot = { cx - 2, cy - 2, 4, 4 }; SDL_RenderFillRect(r, &dot);
        } else if (ammo == AMMO_PIERCE) {
            /* 穿透弹：绿色向右箭头 */
            SetColorRGB(r, 220, 255, 230);
            SDL_FRect s1 = { cx - 8, cy - 1.5f, 12, 3 }; SDL_RenderFillRect(r, &s1);
            SDL_FRect s2 = { cx + 2, cy - 5,   3, 10 }; SDL_RenderFillRect(r, &s2);
            SDL_FRect s3 = { cx + 5, cy - 3.5f, 3, 7 };  SDL_RenderFillRect(r, &s3);
            SDL_FRect s4 = { cx + 8, cy - 2,   3, 4 };  SDL_RenderFillRect(r, &s4);
        }
        /* 名称（下方） */
        char nm[16];
        snprintf(nm, sizeof(nm), "%s", c->name);
        DrawTextColored(r, slotX + 8.0f, slotY + 44.0f, 11.0f, 1, 255, 255, 255, nm);
    }

    /* 提示行（槽位下方小字） */
    DrawTextColored(r, slotX - 14.0f, slotY + slotH + 6.0f, 9.0f, 1, 140, 150, 180, "右键卸装  B=背包");
}

// ============================================================================
// P2：装备槽 HUD（引擎/武器/战术，弹药槽上方竖排）
// ============================================================================
void DrawEquipmentSlotsHUD(SDL_Renderer* r) {
    /* 坐标与 main.cpp 交互端完全一致 */
    const float p2Size = 48.0f;
    const float p2X = (float)WIDTH - 110.0f + 8.0f;
    /* 三个槽位的 Y 起点（从下到上：战术→武器→引擎） */
    const float tacticalY = (float)HEIGHT - 110.0f - p2Size - 6.0f;
    const float weaponY   = tacticalY - p2Size - 6.0f;
    const float engineY   = weaponY - p2Size - 6.0f;

    const char* slotLabels[3] = { "引擎", "武器", "战术" };
    ItemType   slotItems[3]   = { g_game.equippedEngine, g_game.equippedWeapon, g_game.equippedTactical };
    const float slotYs[3]     = { engineY, weaponY, tacticalY };

    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);

    for (int i = 0; i < 3; i++) {
        float sy = slotYs[i];
        /* 槽背景 */
        SDL_SetRenderDrawColor(r, 15, 18, 28, 210);
        SDL_FRect bg = { p2X, sy, p2Size, p2Size };
        SDL_RenderFillRect(r, &bg);

        /* 槽描边：空槽=暗灰，有装备=稀有度色 */
        ItemType it = slotItems[i];
        if (it == ITEM_NONE) {
            SDL_SetRenderDrawColor(r, 80, 85, 105, 255);
        } else {
            ItemConfig* c = &g_itemConfigs[it];
            if (c->rarity >= 2)       SDL_SetRenderDrawColor(r, 255, 230, 120, 255);
            else if (c->rarity == 1)  SDL_SetRenderDrawColor(r, 200, 200, 200, 255);
            else                        SDL_SetRenderDrawColor(r, 110, 115, 140, 255);
        }
        SDL_RenderRect(r, &bg);

        /* 槽标签（左侧） */
        DrawTextColored(r, p2X - 28.0f, sy + 16.0f, 10.0f, 1, 160, 170, 200, slotLabels[i]);

        if (it != ITEM_NONE) {
            ItemConfig* c = &g_itemConfigs[it];
            /* 装备色块（28x28 居中） */
            float bx = p2X + (p2Size - 28.0f) * 0.5f;
            float by = sy + 6.0f;
            SDL_FRect body = { bx, by, 28.0f, 28.0f };
            SetColorRGB(r, c->r, c->g, c->b);
            SDL_RenderFillRect(r, &body);
            SDL_SetRenderDrawColor(r, 255, 255, 255, 60);
            SDL_RenderRect(r, &body);
            /* 名称（底部缩写） */
            char nm[20];
            snprintf(nm, sizeof(nm), "%s", c->name);
            DrawTextColored(r, p2X + 2.0f, sy + p2Size - 12.0f, 8.0f, 1, 230, 230, 240, nm);
        } else {
            /* 空槽编号 */
            DrawTextColored(r, p2X + 18.0f, sy + 16.0f, 12.0f, 1, 70, 75, 100, "-");
        }
    }
}

// ============================================================================
// UI 绘制
// ============================================================================
static float MeasureTextWidth(const char* text, float fontSize, int fontIndex) {
    if (!text || !*text) return 0.0f;
    if (!g_fontReady[fontIndex]) return (float)strlen(text) * 8.0f;
    stbtt_fontinfo* font = &g_fonts[fontIndex];
    float scale = stbtt_ScaleForPixelHeight(font, fontSize);
    float totalW = 0.0f;
    int letterSpacing = fontSize >= 16.0f ? 1 : 0;
    int count = 0;
    int i = 0;
    while (text[i]) {
        int cp;
        int bytes = utf8_decode(&text[i], &cp);
        int aw, lsb;
        stbtt_GetCodepointHMetrics(font, cp, &aw, &lsb);
        totalW += (float)aw * scale + (float)letterSpacing;
        count++;
        i += bytes;
    }
    if (count > 0) totalW -= (float)letterSpacing;
    return totalW;
}

static void DrawMenuButton(SDL_Renderer* r, int x1, int y1, int x2, int y2, const char* text) {
    SDL_FRect rect = { (float)x1, (float)y1, (float)(x2 - x1), (float)(y2 - y1) };
    SetColorRGB(r, 60, 80, 110);
    SDL_RenderFillRect(r, &rect);
    SetColorRGB(r, 120, 160, 210);
    SDL_RenderRect(r, &rect);

    float size = 15.0f;
    if (g_fontReady[FONT_REGULAR]) {
        float textW = MeasureTextWidth(text, size, FONT_REGULAR);
        float tx = (float)x1 + ((float)(x2 - x1) - textW) * 0.5f;
        float ty = (float)y1 + ((float)(y2 - y1) - size) * 0.5f - 2.0f;
        DrawTextScaled(r, tx, ty, text, 1.5f);
    } else {
        int charW = 12;
        int textW = (int)strlen(text) * charW;
        int tx = x1 + ((x2 - x1) - textW) / 2;
        int ty = y1 + ((y2 - y1) - 15) / 2;
        DrawTextScaled(r, (float)tx, (float)ty, text, 1.5f);
    }
}

static void DrawCenteredText(SDL_Renderer* r, float y, const char* text, float scale) {
    float size = 10.0f * scale;
    if (size < 8.0f) size = 8.0f;
    float textW = g_fontReady[FONT_REGULAR]
        ? MeasureTextWidth(text, size, FONT_REGULAR)
        : (float)strlen(text) * 8.0f * scale;
    DrawTextScaled(r, (float)WIDTH * 0.5f - textW * 0.5f, y, text, scale);
}

static void DrawCenteredTitle(SDL_Renderer* r, float y, const char* text, float scale) {
    float size = 14.0f * scale;
    if (size < 12.0f) size = 12.0f;
    float textW = g_fontReady[FONT_BOLD]
        ? MeasureTextWidth(text, size, FONT_BOLD)
        : (g_fontReady[FONT_REGULAR]
            ? MeasureTextWidth(text, size, FONT_REGULAR)
            : (float)strlen(text) * 8.0f * scale);
    float x = (float)WIDTH * 0.5f - textW * 0.5f;
    DrawTitleText(r, x, y, text, scale);
}

/* ---- 菜单右半区交互底板：点阵 + 鼠标光晕 + 点击涟漪 ---- */
#define RIPPLE_MAX     8
#define RIPPLE_LIFE    1.2f     /* 涟漪存活时间(秒) */
#define RIPPLE_SPEED   300.0f   /* 涟漪扩散速度(像素/秒) */
#define RIPPLE_WIDTH   50.0f    /* 涟漪环宽度 */
#define DOT_SPACING    16       /* 点阵间距(调小后涟漪环扫过更平滑) */
#define GLOW_RADIUS    130.0f   /* 鼠标光晕半径 */

typedef struct {
    float x, y;
    float age;
    int   active;
} Ripple;

static Ripple s_ripples[RIPPLE_MAX];
static Uint64 s_prevTick = 0;

void MenuRippleTrigger(float x, float y) {
    for (int i = 0; i < RIPPLE_MAX; i++) {
        if (!s_ripples[i].active) {
            s_ripples[i].x = x;
            s_ripples[i].y = y;
            s_ripples[i].age = 0.0f;
            s_ripples[i].active = 1;
            return;
        }
    }
}

/* 返回当前是否有正在扩散的涟漪（未结束）。
   主菜单默认降频到 30fps 且仅事件触发重绘，涟漪动画需要持续推进，
   因此主循环在 needRedraw 阶段会调用此函数，强制有涟漪时每帧重绘。 */
int MenuHasActiveRipples(void) {
    for (int i = 0; i < RIPPLE_MAX; i++) {
        if (s_ripples[i].active) return 1;
    }
    return 0;
}

static void DrawMenuDotField(SDL_Renderer* r, int x1, int y1, int x2, int y2) {
    /* 计算帧间隔 dt */
    Uint64 now = SDL_GetTicks();
    float dt = s_prevTick ? (now - s_prevTick) / 1000.0f : 0.016f;
    if (dt > 0.1f) dt = 0.1f;
    s_prevTick = now;

    float mx = (float)g_game.mouseX;
    float my = (float)g_game.mouseY;

    /* 更新涟漪年龄，移除过期涟漪 */
    for (int i = 0; i < RIPPLE_MAX; i++) {
        if (s_ripples[i].active) {
            s_ripples[i].age += dt;
            if (s_ripples[i].age >= RIPPLE_LIFE) s_ripples[i].active = 0;
        }
    }

    /* 遍历点阵，逐点计算亮度 */
    for (int py = y1; py <= y2; py += DOT_SPACING) {
        for (int px = x1; px <= x2; px += DOT_SPACING) {
            float dx = (float)px - mx;
            float dy = (float)py - my;
            float dist = sqrtf(dx * dx + dy * dy);

            float bright = 0.0f;

            /* 鼠标光晕：距离越近越亮 */
            if (dist < GLOW_RADIUS)
                bright += (1.0f - dist / GLOW_RADIUS);

            /* 涟漪环经过的点额外加亮 */
            for (int i = 0; i < RIPPLE_MAX; i++) {
                if (!s_ripples[i].active) continue;
                float rdx = (float)px - s_ripples[i].x;
                float rdy = (float)py - s_ripples[i].y;
                float rdist = sqrtf(rdx * rdx + rdy * rdy);
                float ringR = s_ripples[i].age * RIPPLE_SPEED;
                float diff = fabsf(rdist - ringR);
                if (diff < RIPPLE_WIDTH) {
                    float fade = 1.0f - s_ripples[i].age / RIPPLE_LIFE;
                    bright += (1.0f - diff / RIPPLE_WIDTH) * fade;
                }
            }

            if (bright > 1.0f) bright = 1.0f;

            /* 颜色插值: 暗蓝(15,30,50) → 亮青(60,180,255) */
            Uint8 cr = (Uint8)(15 + 45 * bright);
            Uint8 cg = (Uint8)(30 + 150 * bright);
            Uint8 cb = (Uint8)(50 + 205 * bright);
            Uint8 ca = (Uint8)(70 + 185 * bright);

            SDL_FRect dot = { (float)px - 1.5f, (float)py - 1.5f, 3.0f, 3.0f };
            SetColor(r, cr, cg, cb, ca);
            SDL_RenderFillRect(r, &dot);
        }
    }
}

void DrawMainMenu(SDL_Renderer* r) {
    /* 3D 展示已移到独立选项。主菜单标题和选项全部以屏幕中心对齐。
       全屏点阵底板 + 涟漪保留（现在覆盖整屏）。 */
    const int cx = WIDTH / 2;   // 640，屏幕正中心

    /* 全屏交互点阵底板：鼠标光晕 + 点击涟漪 */
    DrawMenuDotField(r, 0, 0, WIDTH, HEIGHT);

    {
        const char* title = "TANK BATTLE";
        float tSize = 14.0f * 2.2f;
        float titleW = g_fontReady[FONT_BOLD]
            ? MeasureTextWidth(title, tSize, FONT_BOLD)
            : (float)strlen(title) * 8.0f * 2.2f;
        DrawTitleText(r, (float)cx - titleW * 0.5f, 100.0f, title, 2.2f);
    }

    /* 战术 HUD 按钮布局（5~6 个选项，开发者选项仅在 DEBUG 构建可见）
       gap=0：按钮之间无间隙，整个面板内部全填充实，消除中空观感。
       hover 时通过错位高光+暗边模拟立体（右上亮边+左下暗边 = 凹陷/凸起浮雕）。 */
    int btnW = 320;
    int btnH = 52;
    int gap = 0;
    int startY = 215;  /* 删除"选择作战模式"副标题后上移，填补空档 */

    /* 按钮标签动态构建：基础 5 个 + 开发者选项（#ifdef DEBUG 隐藏正式发布） */
    const char* labels[6];
    int btnCount = 0;
    labels[btnCount++] = "无尽模式";
    labels[btnCount++] = "关卡模式";
    labels[btnCount++] = "3D 展示";
    labels[btnCount++] = "敌人图鉴";
    labels[btnCount++] = "养成升级";
#ifdef DEBUG
    labels[btnCount++] = "开发者选项";
#endif

    int panelX1 = cx - btnW / 2 - 30;
    int panelY1 = startY - 30;
    int panelX2 = cx + btnW / 2 + 30;
    int panelY2 = startY + btnCount * btnH + (btnCount - 1) * gap + 30;

    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);

    /* 实色填充面板（边框与按钮之间的区域也填充，消除中空） */
    SetColor(r, 12, 20, 34, 240);
    SDL_FRect panel = { (float)panelX1, (float)panelY1,
                        (float)(panelX2 - panelX1), (float)(panelY2 - panelY1) };
    SDL_RenderFillRect(r, &panel);

    /* 面板外框：双描边（浅色外框 + 深色内缩描边 → 面板整体凹陷立体） */
    SetColor(r, 0, 200, 240, 200);
    SDL_RenderRect(r, &panel);
    SDL_FRect panelInner = { (float)panelX1 + 2, (float)panelY1 + 2,
                             (float)(panelX2 - panelX1) - 4, (float)(panelY2 - panelY1) - 4 };
    SetColor(r, 4, 10, 18, 255);
    SDL_RenderRect(r, &panelInner);
    /* 顶部/底部装饰横条 */
    SetColor(r, 0, 220, 255, 100);
    SDL_RenderLine(r, (float)panelX1 + 12, (float)panelY1 + 1,
                       (float)panelX2 - 12, (float)panelY1 + 1);
    SDL_RenderLine(r, (float)panelX1 + 12, (float)panelY2 - 1,
                       (float)panelX2 - 12, (float)panelY2 - 1);

    int y = startY;
    for (int i = 0; i < btnCount; i++) {
        int bx1 = cx - btnW / 2;
        int bx2 = cx + btnW / 2;
        int hovered = (g_game.mouseX >= bx1 && g_game.mouseX <= bx2 &&
                       g_game.mouseY >= y && g_game.mouseY <= y + btnH);

        if (hovered) {
            /* === hover 立体效果：模拟按钮"凸出来" ===
               基础：深蓝实填
               高光：顶边/右边 2px 亮青色（模拟光源从右上照来的受光面）
               阴影：底边/左边 2px 深暗色（模拟背光面阴影）
               整体形成浮雕凸起感。 */
            SDL_FRect btn = { (float)bx1, (float)y, (float)btnW, (float)btnH };
            SetColor(r, 25, 70, 110, 255);
            SDL_RenderFillRect(r, &btn);
            /* 顶边高光 */
            SDL_FRect topHL = { (float)bx1, (float)y, (float)btnW, 2.0f };
            SetColor(r, 130, 245, 255, 255);
            SDL_RenderFillRect(r, &topHL);
            /* 右边高光 */
            SDL_FRect rtHL = { (float)bx2 - 2.0f, (float)y, 2.0f, (float)btnH };
            SDL_RenderFillRect(r, &rtHL);
            /* 左边阴影 */
            SDL_FRect lfSH = { (float)bx1, (float)y, 2.0f, (float)btnH };
            SetColor(r, 5, 18, 32, 255);
            SDL_RenderFillRect(r, &lfSH);
            /* 底边阴影 */
            SDL_FRect btmSH = { (float)bx1, (float)y + btnH - 2.0f, (float)btnW, 2.0f };
            SDL_RenderFillRect(r, &btmSH);
        } else {
            /* === 常态：填充+分隔线 ===
               间隙 gap=0，相邻按钮靠分隔线区分，不中空。 */
            SDL_FRect btn = { (float)bx1, (float)y, (float)btnW, (float)btnH };
            SetColor(r, 18, 32, 50, 255);
            SDL_RenderFillRect(r, &btn);
            SetColor(r, 0, 90, 115, 160);
            SDL_RenderRect(r, &btn);
            /* 按钮之间 1px 分隔细线（第一颗不画上分隔） */
            if (i > 0) {
                SetColor(r, 0, 140, 170, 90);
                SDL_RenderLine(r, (float)bx1 + 8, (float)y, (float)bx2 - 8, (float)y);
            }
        }

        float fontSize = 18.0f;
        float textW = g_fontReady[FONT_BOLD]
            ? MeasureTextWidth(labels[i], fontSize, FONT_BOLD)
            : (g_fontReady[FONT_REGULAR]
                ? MeasureTextWidth(labels[i], fontSize, FONT_REGULAR)
                : (float)strlen(labels[i]) * 12.0f);
        /* hover 时文字整体微亮 + 轻微右下偏移，配合浮雕形成"抬起来"视觉 */
        float tx = (float)cx - textW * 0.5f + (hovered ? 1.0f : 0.0f);
        float ty = (float)y + ((float)btnH - fontSize) * 0.5f - 2.0f + (hovered ? 1.0f : 0.0f);
        if (hovered) {
            DrawTextBold(r, tx, ty, labels[i], 1.6f);
        } else {
            DrawTextBold(r, tx, ty, labels[i], 1.5f);
        }

        y += btnH + gap;
    }
}

/* 3D 展示页的文字叠加层：操作说明 + 返回提示（放在 graphics.c 里以访问内部字体函数） */
void DrawMenu3DOverlay(SDL_Renderer* r) {
    const char* hint = "鼠标拖动旋转 | 滚轮缩放 | ESC 返回主菜单";
    float fontSize = 17.0f;
    float hintW = g_fontReady[FONT_REGULAR]
        ? MeasureTextWidth(hint, fontSize, FONT_REGULAR)
        : (float)strlen(hint) * 12.0f;
    float hx = (float)WIDTH * 0.5f - hintW * 0.5f;
    float hy = (float)HEIGHT - 50.0f;
    DrawTextSmall(r, hx, hy, hint);
}

void DrawGameOverScreen(SDL_Renderer* r) {
    char text[128];
    DrawCenteredTitle(r, HEIGHT / 2 - 100, "GAME OVER", 2.0f);
    if (g_game.mode == GAME_MODE_ENDLESS) {
        snprintf(text, sizeof(text), "Score: %d", g_game.score);
        DrawCenteredText(r, (float)(HEIGHT / 2 - 40), text, 1.5f);
        snprintf(text, sizeof(text), "High Score: %d", g_game.highScore);
        DrawCenteredText(r, (float)(HEIGHT / 2 - 5), text, 1.5f);
    }
    DrawCenteredText(r, (float)(HEIGHT / 2 + 35), "Press ESC to return to menu", 1.5f);
}

void DrawPauseScreen(SDL_Renderer* r) {
    DrawCenteredTitle(r, HEIGHT / 2 - 60, "PAUSED", 2.0f);
    DrawCenteredText(r, (float)(HEIGHT / 2 + 10), "Press P to continue", 1.5f);
}

void DrawLevelSelect(SDL_Renderer* r) {
    DrawCenteredTitle(r, 40, "LEVEL SELECT", 1.8f);
    int buttonWidth = 320;
    int buttonHeight = 50;
    int x1 = WIDTH / 2 - buttonWidth / 2;
    int x2 = WIDTH / 2 + buttonWidth / 2;

    for (int i = 0; i < g_game.totalLevels; i++) {
        int y1 = 130 + i * 70;
        int y2 = y1 + buttonHeight;
        char text[64];
        snprintf(text, sizeof(text), "Level %d - %s", i + 1, g_game.levels[i].name);
        DrawMenuButton(r, x1, y1, x2, y2, text);
    }
    DrawMenuButton(r, x1, HEIGHT - 80, x2, HEIGHT - 40, "Back to Menu");
}

static void DrawCheckbox(SDL_Renderer* r, int x, int y, int size, int checked, const char* label) {
    SDL_FRect rect = { (float)x, (float)y, (float)size, (float)size };
    if (checked) SetColorRGB(r, 100, 200, 100);
    else SetColorRGB(r, 60, 60, 80);
    SDL_RenderFillRect(r, &rect);
    SetColorRGB(r, 255, 255, 255);
    SDL_RenderRect(r, &rect);

    if (checked) {
        SDL_RenderLine(r, (float)(x + size / 5), (float)(y + size / 2),
                           (float)(x + size / 2 - 2), (float)(y + size * 3 / 4));
        SDL_RenderLine(r, (float)(x + size / 2 - 2), (float)(y + size * 3 / 4),
                           (float)(x + size * 4 / 5), (float)(y + size / 4));
    }

    DrawTextScaled(r, (float)(x + size + 14), (float)(y + 4), label, 1.5f);
}

void DrawDevOptions(SDL_Renderer* r) {
    DrawCenteredTitle(r, 40, "DEVELOPER OPTIONS", 1.8f);
    int checkX = WIDTH / 2 - 200;
    int checkY = HEIGHT / 2 - 40;
    int checkSize = 24;
    DrawCheckbox(r, checkX, checkY, checkSize, g_game.showDebugInfo,
                 "Show Debug Info (score / pressure)");

    int speedBtnY = HEIGHT / 2 + 10;
    int speedBtnW = 56;
    int speedBtnH = 40;
    int speedCenterX = WIDTH / 2;
    int minusX1 = speedCenterX - 260;
    int plusX1 = speedCenterX + 204;

    SetColorRGB(r, 80, 80, 100);
    SDL_FRect minusRect = { (float)minusX1, (float)speedBtnY, (float)speedBtnW, (float)speedBtnH };
    SDL_RenderFillRect(r, &minusRect);
    SDL_FRect plusRect = { (float)plusX1, (float)speedBtnY, (float)speedBtnW, (float)speedBtnH };
    SDL_RenderFillRect(r, &plusRect);
    SetColorRGB(r, 255, 255, 255);
    SDL_RenderRect(r, &minusRect);
    SDL_RenderRect(r, &plusRect);

    float minusW, minusH;
    if (g_fontReady[FONT_REGULAR]) {
        minusW = MeasureTextWidth("-", 18.0f, FONT_REGULAR);
        minusH = 18.0f;
    } else {
        minusW = 12.0f;
        minusH = 15.0f;
    }
    DrawTextScaled(r, (float)minusX1 + ((float)speedBtnW - minusW) * 0.5f,
                   (float)speedBtnY + ((float)speedBtnH - minusH) * 0.5f, "-", 1.5f);
    DrawTextScaled(r, (float)plusX1 + ((float)speedBtnW - minusW) * 0.5f,
                   (float)speedBtnY + ((float)speedBtnH - minusH) * 0.5f, "+", 1.5f);

    char speedText[32];
    snprintf(speedText, sizeof(speedText), "Speed: %.2fx", g_game.gameSpeed);
    float speedFontSize = 18.0f;
    float speedTextW = g_fontReady[FONT_REGULAR]
        ? MeasureTextWidth(speedText, speedFontSize, FONT_REGULAR)
        : (float)strlen(speedText) * 12.0f;
    float speedTextH = g_fontReady[FONT_REGULAR] ? speedFontSize : 15.0f;
    DrawTextScaled(r, speedCenterX - speedTextW * 0.5f,
                   (float)speedBtnY + ((float)speedBtnH - speedTextH) * 0.5f, speedText, 1.5f);

    if (g_game.gameSpeed >= 0.74f && g_game.gameSpeed <= 0.76f) {
        const char* recText = "(Recommended)";
        float recFontSize = 17.0f;
        float recW = g_fontReady[FONT_REGULAR]
            ? MeasureTextWidth(recText, recFontSize, FONT_REGULAR)
            : (float)strlen(recText) * 10.0f;
        DrawTextSmall(r, speedCenterX - recW * 0.5f, (float)(speedBtnY + speedBtnH + 8), recText);
    }

    DrawMenuButton(r, WIDTH / 2 - 160, HEIGHT - 100, WIDTH / 2 + 160, HEIGHT - 60, "Back to Menu");
}

void DrawGameUI(SDL_Renderer* r) {
    char text[128];
    snprintf(text, sizeof(text), "Score: %d  Enemies: %d", g_game.score, g_game.enemyCount);
    DrawTextSmall(r, (float)(WIDTH - 300), 10.0f, text);

    if (g_game.showUnlockMessage && g_game.unlockMessage[0] != '\0') {
        float msgW = g_fontReady[FONT_REGULAR]
            ? MeasureTextWidth(g_game.unlockMessage, 13.0f, FONT_REGULAR)
            : (float)strlen(g_game.unlockMessage) * 8.0f;
        float textX = (float)WIDTH * 0.5f - msgW * 0.5f;
        DrawTextSmall(r, textX, 15.0f, g_game.unlockMessage);
    }

    if (g_game.showDebugInfo && g_game.mode == GAME_MODE_ENDLESS) {
        char dbg[256];
        int y = 55;
        snprintf(dbg, sizeof(dbg), "Score: %d", g_game.score);
        DrawTextSmall(r, 20.0f, (float)y, dbg); y += 20;
        snprintf(dbg, sizeof(dbg), "Pressure: %.1f / %d", GetCurrentPressure(), GetPressureLimit());
        DrawTextSmall(r, 20.0f, (float)y, dbg); y += 20;
        snprintf(dbg, sizeof(dbg), "Enemies: %d / %d", g_game.enemyCount, MAX_ENEMIES);
        DrawTextSmall(r, 20.0f, (float)y, dbg); y += 20;
        snprintf(dbg, sizeof(dbg), "Barriers: %d", CountAllActiveBarriers());
        DrawTextSmall(r, 20.0f, (float)y, dbg); y += 20;

        double factor = GetSpawnSpeedFactor();
        snprintf(dbg, sizeof(dbg), "Spawn factor: %.2fx", factor);
        DrawTextSmall(r, 20.0f, (float)y, dbg); y += 24;

        const char* names[TANK_TYPE_COUNT] = {
            "Normal", "Elite", "Scout", "Suicide", "Slower", "Barrier", "Shield"
        };
        int colName = 20;
        int colN    = 130;
        int colPres = 185;
        int colProb = 310;
        for (int t = 0; t < TANK_TYPE_COUNT; t++) {
            int cnt = CountTankType((TankType)t);
            double pres = CountTypePressure((TankType)t);
            double cap = GetTypePressureCap((TankType)t);
            double prob = GetSpawnProbability((TankType)t);
            snprintf(dbg, sizeof(dbg), "%s", names[t]);
            DrawTextSmall(r, (float)colName, (float)y, dbg);
            snprintf(dbg, sizeof(dbg), "n:%2d", cnt);
            DrawTextSmall(r, (float)colN, (float)y, dbg);
            snprintf(dbg, sizeof(dbg), "pres:%4.1f/%4.1f", pres, cap);
            DrawTextSmall(r, (float)colPres, (float)y, dbg);
            snprintf(dbg, sizeof(dbg), "prob:%5.1f%%", prob * 100.0);
            DrawTextSmall(r, (float)colProb, (float)y, dbg);
            y += 18;
        }
    }
}

void DrawLevelUI(SDL_Renderer* r) {
    char text[128];
    snprintf(text, sizeof(text), "Level %d", g_game.currentLevelIndex + 1);
    DrawTextSmall(r, (float)(WIDTH - 200), 30.0f, text);
}

void DrawEndlessUI(SDL_Renderer* r) {
    DrawTextSmall(r, (float)(WIDTH - 260), 30.0f, "Endless Mode");
}

// ============================================================================
// 双缓冲相关（SDL 自带，此处留空兼容）
// ============================================================================
void InitDoubleBuffer(void* hdc) { (void)hdc; }
void CleanupDoubleBuffer(void) {}
void BeginDoubleBufferDraw(void* hdc) { (void)hdc; }
void EndDoubleBufferDraw(void* hdc) { (void)hdc; }
void DrawUnlockMessageToMemDC(void) {}

// ============================================================================
// DrawGame
// ============================================================================
void DrawGame(SDL_Renderer* r) {
    // 背景
    SetColorRGB(r, 30, 30, 40);
    SDL_RenderClear(r);

    switch (g_game.state) {
        case GAME_STATE_MENU:
            DrawMainMenu(r);
            break;
        case GAME_STATE_OVER:
            DrawGameOverScreen(r);
            break;
        case GAME_STATE_PAUSED:
            DrawPauseScreen(r);
            break;
        case GAME_STATE_LEVEL_SELECT:
            DrawLevelSelect(r);
            break;
        case GAME_STATE_DEV_OPTIONS:
            DrawDevOptions(r);
            break;
        case GAME_STATE_ENEMY_PEDIA:
            DrawEnemyPedia(r);
            break;
        case GAME_STATE_PROFILE:
            DrawProfileScreen(r);
            break;
        case GAME_STATE_LEVEL_COMPLETE:
            DrawCenteredTitle(r, HEIGHT / 2 - 60, "LEVEL COMPLETE", 1.8f);
            DrawCenteredText(r, (float)(HEIGHT / 2 - 10), "Press ESC or click below to return", 1.5f);
            DrawMenuButton(r, WIDTH / 2 - 160, HEIGHT / 2 + 10, WIDTH / 2 + 160, HEIGHT / 2 + 60, "Return to Menu");
            break;
        case GAME_STATE_PLAYING:
        default:
            for (int i = 0; i < MAX_SLOW_ZONES; i++) {
                if (g_game.slowZones[i].active) {
                    DrawSlowZone(r, g_game.slowZones[i].x, g_game.slowZones[i].y,
                                 g_game.slowZones[i].radius, g_game.slowZones[i].timer);
                }
            }
            for (int i = 0; i < PERMANENT_OBSTACLE_COUNT; i++) {
                DrawPermanentObstacle(r, g_game.permanentObstacles[i]);
            }
            for (int i = 0; i < DESTROYABLE_OBSTACLE_COUNT; i++) {
                if (g_game.destroyableObstacles[i].health > 0) {
                    DrawObstacle(r, g_game.destroyableObstacles[i]);
                }
            }
            for (int i = 0; i < MAX_BARRIERS; i++) {
                if (g_game.barriers[i].active) {
                    DrawBarrier(r, &g_game.barriers[i]);
                }
            }
            // P2：玩家投放的屏障（绿色系，区别于敌方紫色）
            for (int i = 0; i < MAX_BARRIERS; i++) {
                if (g_game.playerBarriers[i].active) {
                    DrawPlayerBarrier(r, &g_game.playerBarriers[i]);
                }
            }
            for (int i = 0; i < MAX_BULLETS; i++) {
                if (g_game.bullets[i].active) {
                    DrawBullet(r, g_game.bullets[i]);
                }
            }
            for (int i = 0; i < MAX_SHIELDS_POOL; i++) {
                if (g_game.shields[i].active) {
                    DrawShieldArc(r, &g_game.shields[i]);
                }
            }
            for (int i = 0; i < MAX_ENEMIES; i++) {
                if (g_game.enemies[i].health > 0) {
                    DrawTank(r, g_game.enemies[i], 0, i);
                }
            }
            for (int i = 0; i < MAX_ENEMIES; i++) {
                if (g_game.explosionActive[i] && g_game.suicideExplosionTimer[i] > 0) {
                    int frame = 30 - g_game.suicideExplosionTimer[i];
                    DrawExplosion(r, g_game.explosionX[i], g_game.explosionY[i], frame, 30);
                }
            }
            // P1：爆炸弹命中的弹药爆炸动画（独立于自爆爆炸槽）
            for (int i = 0; i < MAX_AMMO_EXPLOSIONS; i++) {
                if (g_game.ammoExplosions[i].timer > 0) {
                    int totalFrames = 30;
                    int frame = totalFrames - g_game.ammoExplosions[i].timer;
                    DrawExplosion(r, g_game.ammoExplosions[i].x, g_game.ammoExplosions[i].y, frame, totalFrames);
                }
            }
            DrawTank(r, g_game.player, 1, -1);
            // P2：玩家护盾（SHIELD_GENERATOR 激活时渲染）
            if (g_game.playerHasShield && g_game.player.shieldHp > 0) {
                DrawPlayerShield(r);
            }
            DrawDrops(r);
            DrawPlayerHealthBar(r);
            DrawPlayerSpeedStatus(r);
            DrawGameUI(r);
            if (g_game.mode == GAME_MODE_LEVEL) {
                DrawLevelUI(r);
            } else {
                DrawEndlessUI(r);
            }
            // P1：右下 HUD — 弹药装备槽
            DrawEquippedAmmoHUD(r);
            DrawEquipmentSlotsHUD(r);  /* P2：装备槽 */
            DrawTacticalHUD(r);       /* P2：战术装备状态 */
            break;
    }
}

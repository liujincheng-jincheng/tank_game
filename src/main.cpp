#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#ifdef _WIN32
#include <windows.h>
#endif
#include "game.h"
#include "inventory.h"
#include "profile.h"
#include "mini_gl.h"
#include "menu3d.h"
#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"
#include <float.h>
#include "config.h"
#include <math.h>

extern GameContext g_game;

/* AI 可视化开关（在调试面板里切换，覆盖层关闭后也会持续生效） */
static bool s_drawNavGrid    = false;  /* 导航网格 heatmap */
static bool s_drawAIPath     = false;  /* A* 路径线 */
static bool s_drawAIState    = false;  /* 敌人头顶状态标签 */

/* P1：背包 UI 开关（仅 GAME_STATE_PLAYING 内由 B 键切换） */
static bool s_showBackpack   = false;

/* 压力曲线编辑器状态 */
static int  s_curveSelPoint  = 0;     /* 当前选中的控制点索引 */
/* 画布可视范围（可平移 + 缩放）：[scoreMin, scoreMax] × [pressMin, pressMax] */
static int  s_curveScoreMin = 0;
static int  s_curveScoreMax = 12000;
static int  s_curvePressMin = 0;
static int  s_curvePressMax = 20;

/* 压力曲线编辑器面板：左图右表布局，控制点可拖拽/输入/添加/删除/保存重载 */
static void DrawPressureCurveEditor(void) {
    if (!ImGui::CollapsingHeader(u8"压力值曲线编辑器")) return;

    ImGui::TextWrapped(u8"无尽模式：分数 → 总压力上限映射。曲线 < 2 点时回退硬编码。");
    ImGui::TextWrapped(u8"模式: %s  |  控制点数: %d",
        g_config.curveInterpMode == 0 ? u8"阶梯" : u8"线性",
        g_config.curvePointCount);

    /* 模式切换 */
    bool stepMode = (g_config.curveInterpMode == 0);
    if (ImGui::Checkbox(u8"阶梯模式", &stepMode)) {
        g_config.curveInterpMode = stepMode ? 0 : 1;
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80);
    ImGui::DragInt(u8"X 最小", &s_curveScoreMin, 100.0f, 0, 99999);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80);
    ImGui::DragInt(u8"X 最大", &s_curveScoreMax, 100.0f, 2000, 99999);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(60);
    ImGui::DragInt(u8"Y 最小", &s_curvePressMin, 0.5f, 0, 40);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(60);
    ImGui::DragInt(u8"Y 最大", &s_curvePressMax, 0.5f, 5, 50);
    ImGui::SameLine();
    if (ImGui::SmallButton(u8"重置视图")) {
        s_curveScoreMin = 0;
        s_curveScoreMax = 12000;
        s_curvePressMin = 0;
        s_curvePressMax = 20;
    }
    if (s_curveScoreMax - s_curveScoreMin < 500) s_curveScoreMax = s_curveScoreMin + 500;
    if (s_curvePressMax - s_curvePressMin < 5)   s_curvePressMax = s_curvePressMin + 5;
    ImGui::Separator();

    /* 左图右表布局：两个独立 BeginChild 并排，避免 Columns/Table 混用 */
    {
        float totalW = ImGui::GetContentRegionAvail().x;
        float leftW = totalW * 0.50f;   /* 左：曲线画布，占 50% */
        float rightW = totalW - leftW - 6.0f;  /* 右：控制点列表，留 6px 间距 */

        /* ===== 左：曲线画布 ===== */
        ImGui::BeginChild("curveCanvasPanel", ImVec2(leftW, 420), ImGuiChildFlags_Borders);
        {
            ImVec2 canvasSize(520, 380);
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            ImDrawList* dl = ImGui::GetWindowDrawList();

            /* InvisibleButton 既占位又接收鼠标点击；同时声明占用滚轮，阻止父级 BeginChild 滚动 */
            ImGui::InvisibleButton("curveCanvas", canvasSize);
            ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
            ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelX);

            /* ===== 坐标范围变化：滚轮缩放 + 中键/右键平移 ===== */
            {
                /* 中键/右键拖拽平移 */
                static bool  s_panning = false;
                static ImVec2 s_panStart(0, 0);
                static int   s_panScoreMin = 0, s_panScoreMax = 0;
                static int   s_panPressMin = 0, s_panPressMax = 0;
                ImVec2 mp = ImGui::GetMousePos();
                bool inCanvas = (mp.x >= p0.x && mp.x <= p0.x + canvasSize.x &&
                                 mp.y >= p0.y && mp.y <= p0.y + canvasSize.y);
                bool midDown  = ImGui::IsMouseDown(ImGuiMouseButton_Middle);
                bool rgtDown  = ImGui::IsMouseDown(ImGuiMouseButton_Right);

                if ((midDown || rgtDown) && inCanvas && !s_panning) {
                    s_panning = true;
                    s_panStart = mp;
                    s_panScoreMin = s_curveScoreMin;
                    s_panScoreMax = s_curveScoreMax;
                    s_panPressMin = s_curvePressMin;
                    s_panPressMax = s_curvePressMax;
                }
                if (!(midDown || rgtDown)) s_panning = false;

                if (s_panning) {
                    float sRange = (float)(s_panScoreMax - s_panScoreMin);
                    float pRange = (float)(s_panPressMax - s_panPressMin);
                    float dScore = (mp.x - s_panStart.x) / canvasSize.x * sRange;
                    float dPress = (mp.y - s_panStart.y) / canvasSize.y * pRange;
                    /* Y 正方向向下对应压力减小，所以减去 */
                    int nsMin = s_panScoreMin - (int)roundf(dScore);
                    int nsMax = s_panScoreMax - (int)roundf(dScore);
                    int npMin = s_panPressMin + (int)roundf(dPress);
                    int npMax = s_panPressMax + (int)roundf(dPress);
                    if (nsMax - nsMin >= 500) {
                        s_curveScoreMin = (nsMin < 0) ? 0 : nsMin;
                        s_curveScoreMax = (nsMin < 0) ? (s_curveScoreMin + (nsMax - nsMin)) : nsMax;
                    }
                    if (npMax - npMin >= 5) {
                        s_curvePressMin = (npMin < 0) ? 0 : npMin;
                        s_curvePressMax = (npMin < 0) ? (s_curvePressMin + (npMax - npMin)) : npMax;
                    }
                }

                /* 滚轮缩放（以鼠标位置为锚点，按住 Shift 只缩 Y，按住 Ctrl 只缩 X，否则 X+Y 同缩）*/
                if (inCanvas) {
                    float wheel = ImGui::GetIO().MouseWheel;
                    if (wheel != 0.0f) {
                        float k = powf(0.9f, wheel);  /* <1 放大，>1 缩小 */
                        int sRange = s_curveScoreMax - s_curveScoreMin;
                        int pRange = s_curvePressMax - s_curvePressMin;

                        /* 以鼠标在画布中的比例为锚点 */
                        float tScore = (mp.x - p0.x) / canvasSize.x;
                        float tPress = 1.0f - (mp.y - p0.y) / canvasSize.y;
                        if (tScore < 0) tScore = 0; if (tScore > 1) tScore = 1;
                        if (tPress < 0) tPress = 0; if (tPress > 1) tPress = 1;
                        int ancScore = s_curveScoreMin + (int)roundf(tScore * sRange);
                        int ancPress = s_curvePressMin + (int)roundf(tPress * pRange);

                        bool onlyX = ImGui::GetIO().KeyCtrl;
                        bool onlyY = ImGui::GetIO().KeyShift;

                        if (!onlyY) {
                            int newRange = (int)roundf(sRange * k);
                            if (newRange < 500) newRange = 500;
                            if (newRange > 200000) newRange = 200000;
                            int newMin = ancScore - (int)roundf(tScore * newRange);
                            int newMax = newMin + newRange;
                            if (newMin < 0) { newMin = 0; newMax = newRange; }
                            s_curveScoreMin = newMin;
                            s_curveScoreMax = newMax;
                        }
                        if (!onlyX) {
                            int newRange_p = (int)roundf(pRange * k);
                            if (newRange_p < 5)   newRange_p = 5;
                            if (newRange_p > 300) newRange_p = 300;
                            int newMin_p = ancPress - (int)roundf(tPress * newRange_p);
                            int newMax_p = newMin_p + newRange_p;
                            if (newMin_p < 0) { newMin_p = 0; newMax_p = newRange_p; }
                            s_curvePressMin = newMin_p;
                            s_curvePressMax = newMax_p;
                        }
                        /* 消费滚轮事件，阻止传递给父级滚动条 */
                        ImGui::GetIO().MouseWheel = 0.0f;
                    }
                    /* 中键/右键在画布内按下时也消费掉，避免中键触发父级自动滚动 */
                    if (midDown || rgtDown) {
                        ImGui::SetWindowFocus();
                    }
                }
            }

            /* 背景 */
            dl->AddRectFilled(p0, ImVec2(p0.x + canvasSize.x, p0.y + canvasSize.y),
                              IM_COL32(18, 22, 32, 255));
            /* 边框 */
            dl->AddRect(p0, ImVec2(p0.x + canvasSize.x, p0.y + canvasSize.y),
                        IM_COL32(90, 110, 130, 255));

            /* 网格（根据当前范围自动计算主刻度间距） */
            {
                auto niceStep = [](float range, int targetTicks) -> float {
                    float raw = range / targetTicks;
                    float pow10 = powf(10.0f, floorf(log10f(raw)));
                    float norm = raw / pow10;
                    float step;
                    if      (norm < 1.5f) step = 1.0f;
                    else if (norm < 3.0f) step = 2.0f;
                    else if (norm < 7.0f) step = 5.0f;
                    else                  step = 10.0f;
                    return step * pow10;
                };

                int sRange = s_curveScoreMax - s_curveScoreMin;
                int pRange = s_curvePressMax - s_curvePressMin;
                float sStep = niceStep((float)sRange, 10);
                float pStep = niceStep((float)pRange, 8);

                /* X 方向网格 + 数值标签 */
                int sStart = (int)(ceilf((float)s_curveScoreMin / sStep) * sStep);
                for (float v = (float)sStart; v <= s_curveScoreMax + 1e-5f; v += sStep) {
                    float tx = p0.x + (v - s_curveScoreMin) / sRange * canvasSize.x;
                    dl->AddLine(ImVec2(tx, p0.y), ImVec2(tx, p0.y + canvasSize.y),
                                IM_COL32(50, 60, 75, 200));
                    char buf[32];
                    if (sStep >= 1000.0f)
                        snprintf(buf, sizeof(buf), "%.0fk", v / 1000.0f);
                    else
                        snprintf(buf, sizeof(buf), "%.0f", v);
                    dl->AddText(ImVec2(tx + 2, p0.y + canvasSize.y - 16),
                                IM_COL32(130, 150, 170, 220), buf);
                }
                /* Y 方向网格 + 数值标签 */
                int pStart = (int)(ceilf((float)s_curvePressMin / pStep) * pStep);
                for (float v = (float)pStart; v <= s_curvePressMax + 1e-5f; v += pStep) {
                    float ty = p0.y + canvasSize.y - (v - s_curvePressMin) / pRange * canvasSize.y;
                    dl->AddLine(ImVec2(p0.x, ty), ImVec2(p0.x + canvasSize.x, ty),
                                IM_COL32(50, 60, 75, 200));
                    char buf[32];
                    snprintf(buf, sizeof(buf), "%.0f", v);
                    dl->AddText(ImVec2(p0.x + 4, ty - 8),
                                IM_COL32(130, 150, 170, 220), buf);
                }
            }

            /* 坐标轴标签 */
            dl->AddText(ImVec2(p0.x + 4, p0.y + canvasSize.y - 16),
                        IM_COL32(180, 200, 220, 220), u8"分数");
            dl->AddText(ImVec2(p0.x + 4, p0.y + 4),
                        IM_COL32(180, 200, 220, 220), u8"压力");

            /* 坐标转换 lambda（带 Min/Max 范围） */
            float sRange_f = (float)(s_curveScoreMax - s_curveScoreMin);
            float pRange_f = (float)(s_curvePressMax - s_curvePressMin);
            if (sRange_f < 1) sRange_f = 1;
            if (pRange_f < 1) pRange_f = 1;

            auto sx = [&](int s) -> float {
                return p0.x + (float)(s - s_curveScoreMin) / sRange_f * canvasSize.x;
            };
            auto sy = [&](int pr) -> float {
                return p0.y + canvasSize.y - (float)(pr - s_curvePressMin) / pRange_f * canvasSize.y;
            };
            /* 屏幕坐标 → 数据坐标 */
            auto us = [&](float px) -> int {
                float v = (px - p0.x) / canvasSize.x * sRange_f + s_curveScoreMin;
                return (int)roundf(v);
            };
            auto upr = [&](float py) -> int {
                float v = (p0.y + canvasSize.y - py) / canvasSize.y * pRange_f + s_curvePressMin;
                return (int)roundf(v);
            };

            int n = g_config.curvePointCount;
            if (n >= 2 && n <= PRESSURE_CURVE_MAX_POINTS) {
                /* ---------- Phase 2: 拖拽处理 ---------- */
                static int s_dragging = -1;  // 正在拖拽的点索引
                if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                    if (s_dragging < 0) {
                        /* 拖拽刚开始：检测命中点 */
                        ImVec2 mp = ImGui::GetMousePos();
                        for (int i = 0; i < n; i++) {
                            float dx = mp.x - sx(g_config.curvePoints[i].score);
                            float dy = mp.y - sy(g_config.curvePoints[i].pressureLimit);
                            if (dx * dx + dy * dy < 144.0f) {
                                s_dragging = i;
                                s_curveSelPoint = i;
                                break;
                            }
                        }
                    }
                }
                if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    s_dragging = -1;
                }

                if (s_dragging >= 0 && s_dragging < n) {
                    ImVec2 mp = ImGui::GetMousePos();
                    /* 画布内 clamp */
                    float cx = (mp.x < p0.x) ? p0.x : ((mp.x > p0.x + canvasSize.x) ? p0.x + canvasSize.x : mp.x);
                    float cy = (mp.y < p0.y) ? p0.y : ((mp.y > p0.y + canvasSize.y) ? p0.y + canvasSize.y : mp.y);
                    int newScore_ = us(cx);
                    newScore_ = (newScore_ < 0) ? 0 : ((newScore_ > 99999) ? 99999 : newScore_);
                    int newPress_ = upr(cy);
                    newPress_ = (newPress_ < 1) ? 1 : ((newPress_ > 50) ? 50 : newPress_);

                    PressureCurvePoint *pt = &g_config.curvePoints[s_dragging];

                    /* 分数边界保护：不能越过左右邻居 */
                    int loScore = (s_dragging > 0) ? g_config.curvePoints[s_dragging - 1].score + 1 : 0;
                    int hiScore = (s_dragging < n - 1) ? g_config.curvePoints[s_dragging + 1].score - 1 : 99999;
                    newScore_ = (newScore_ < loScore) ? loScore : ((newScore_ > hiScore) ? hiScore : newScore_);

                    if (newScore_ != pt->score || newPress_ != pt->pressureLimit) {
                        pt->score = newScore_;
                        pt->pressureLimit = newPress_;
                    }
                }

                /* 画阶梯/线性曲线 */
                for (int i = 0; i < n; i++) {
                    PressureCurvePoint *pt = &g_config.curvePoints[i];
                    int nextScore = (i + 1 < n) ? g_config.curvePoints[i + 1].score : (s_curveScoreMax > g_config.curvePoints[n-1].score ? s_curveScoreMax : g_config.curvePoints[n-1].score + 1000);
                    int nextPress = (i + 1 < n) ? g_config.curvePoints[i + 1].pressureLimit : pt->pressureLimit;

                    if (g_config.curveInterpMode == 0) {
                        /* 阶梯：水平段 + 垂直跳变 */
                        dl->AddLine(ImVec2(sx(pt->score), sy(pt->pressureLimit)),
                                    ImVec2(sx(nextScore), sy(pt->pressureLimit)),
                                    IM_COL32(100, 200, 255, 255), 2.5f);
                        if (i + 1 < n) {
                            dl->AddLine(ImVec2(sx(nextScore), sy(pt->pressureLimit)),
                                        ImVec2(sx(nextScore), sy(nextPress)),
                                        IM_COL32(100, 200, 255, 255), 2.5f);
                        }
                    } else {
                        /* 线性：直接连点 */
                        if (i + 1 < n) {
                            dl->AddLine(ImVec2(sx(pt->score), sy(pt->pressureLimit)),
                                        ImVec2(sx(nextScore), sy(nextPress)),
                                        IM_COL32(100, 200, 255, 255), 2.5f);
                        }
                    }
                }

                /* ---------- Phase 2: 实时描点（当前分数 × 实际压力） ---------- */
                int curScore = g_game.score;
                int curPressLimit = GetPressureLimitForScore(curScore);
                if (curScore >= s_curveScoreMin && curScore <= s_curveScoreMax &&
                    curPressLimit >= s_curvePressMin && curPressLimit <= s_curvePressMax) {
                    ImVec2 livePt(sx(curScore), sy(curPressLimit));
                    /* 十字准线 */
                    dl->AddLine(ImVec2(livePt.x - 10, livePt.y), ImVec2(livePt.x + 10, livePt.y),
                                IM_COL32(255, 255, 120, 220), 1.5f);
                    dl->AddLine(ImVec2(livePt.x, livePt.y - 10), ImVec2(livePt.x, livePt.y + 10),
                                IM_COL32(255, 255, 120, 220), 1.5f);
                    /* 高亮圆点（脉动光环） */
                    float pulse = 1.0f + 0.25f * sinf((float)(SDL_GetTicks() % 2000) / 2000.0f * 6.2831853f);
                    dl->AddCircle(livePt, 9.0f * pulse, IM_COL32(255, 255, 80, 140), 0, 2.0f);
                    dl->AddCircleFilled(livePt, 5.5f, IM_COL32(255, 255, 120, 255));
                    /* 标签 */
                    char tag[64];
                    snprintf(tag, sizeof(tag), " (%d,%d)", curScore, curPressLimit);
                    dl->AddText(ImVec2(livePt.x + 10, livePt.y - 16),
                                IM_COL32(255, 255, 160, 255), tag);
                }

                /* 当前游戏分数竖线（即使 Y 超出也画） */
                if (curScore >= s_curveScoreMin && curScore <= s_curveScoreMax) {
                    float x = sx(curScore);
                    dl->AddLine(ImVec2(x, p0.y), ImVec2(x, p0.y + canvasSize.y),
                                IM_COL32(255, 255, 100, 120), 1.0f);
                }

                /* 画控制点圆点 */
                for (int i = 0; i < n; i++) {
                    PressureCurvePoint *pt = &g_config.curvePoints[i];
                    ImVec2 c(sx(pt->score), sy(pt->pressureLimit));
                    bool isSel = (i == s_curveSelPoint) || (i == s_dragging);
                    /* 选中外圈（更大 + 高亮色） */
                    if (isSel) {
                        dl->AddCircle(c, 11.0f, IM_COL32(255, 255, 255, 255), 0, 2.5f);
                    }
                    ImU32 color = isSel ? IM_COL32(255, 220, 80, 255) : IM_COL32(255, 80, 80, 255);
                    dl->AddCircleFilled(c, 7.0f, color);
                    dl->AddCircle(c, 7.0f, IM_COL32(255, 255, 255, 255));
                }

                /* 鼠标点击：点选 or 空白处添加点 */
                if (ImGui::IsItemClicked(0) && s_dragging < 0) {
                    ImVec2 mp = ImGui::GetMousePos();
                    bool hitPoint = false;
                    for (int i = 0; i < n; i++) {
                        float dx = mp.x - sx(g_config.curvePoints[i].score);
                        float dy = mp.y - sy(g_config.curvePoints[i].pressureLimit);
                        if (dx * dx + dy * dy < 144.0f) {
                            s_curveSelPoint = i;
                            hitPoint = true;
                            break;
                        }
                    }
                    /* 空白区域：在分数位置插入新点 */
                    if (!hitPoint && n < PRESSURE_CURVE_MAX_POINTS) {
                        int newScore_ = us(mp.x);
                        newScore_ = (newScore_ < 0) ? 0 : ((newScore_ > 99999) ? 99999 : newScore_);
                        int newPress_ = upr(mp.y);
                        newPress_ = (newPress_ < 1) ? 1 : ((newPress_ > 50) ? 50 : newPress_);

                        /* 找到插入位置（保持 score 升序） */
                        int insertAt = 0;
                        while (insertAt < n && g_config.curvePoints[insertAt].score < newScore_)
                            insertAt++;

                        /* 不允许与已有点完全同分 */
                        if (insertAt < n && g_config.curvePoints[insertAt].score == newScore_) {
                            s_curveSelPoint = insertAt;
                        } else if (insertAt > 0 && g_config.curvePoints[insertAt - 1].score == newScore_) {
                            s_curveSelPoint = insertAt - 1;
                        } else {
                            /* 后移 */
                            for (int i = n; i > insertAt; i--)
                                g_config.curvePoints[i] = g_config.curvePoints[i - 1];
                            PressureCurvePoint *np = &g_config.curvePoints[insertAt];
                            np->score = newScore_;
                            np->pressureLimit = newPress_;
                            /* 继承左侧点的 tankCounts（没有则全 -1） */
                            if (insertAt > 0) {
                                for (int tt = 0; tt < TANK_TYPE_COUNT; tt++)
                                    np->tankCounts[tt] = g_config.curvePoints[insertAt - 1].tankCounts[tt];
                            } else {
                                for (int tt = 0; tt < TANK_TYPE_COUNT; tt++)
                                    np->tankCounts[tt] = -1;
                            }
                            g_config.curvePointCount = n + 1;
                            s_curveSelPoint = insertAt;
                        }
                    }
                }
            } else {
                dl->AddText(ImVec2(p0.x + 8, p0.y + 8),
                            IM_COL32(255, 120, 120, 255), u8"曲线点 < 2，已回退硬编码");
            }
        }
        ImGui::EndChild();

        /* ===== 右：控制点列表 ===== */
        ImGui::SameLine();
        ImGui::BeginChild("curveListPanel", ImVec2(rightW, 420), ImGuiChildFlags_Borders);
        {
            int n = g_config.curvePointCount;
            ImGui::Text(u8"控制点列表 (共 %d)", n);
            ImGui::Separator();

            const char* typeNames[] = {u8"普通", u8"精英", u8"侦察", u8"自爆", u8"减速", u8"屏障", u8"护盾"};

            /* 控制点表格（固定行高，配额编辑移到下方固定面板） */
            if (n > 0 && ImGui::BeginTable("curvePoints", 3, ImGuiTableFlags_SizingStretchProp)) {
                for (int i = 0; i < n && i < PRESSURE_CURVE_MAX_POINTS; i++) {
                    ImGui::PushID(i * 100 + 1);
                    ImGui::TableNextRow();

                    /* 列 0: 选中标记 */
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextUnformatted(s_curveSelPoint == i ? u8">" : u8" ");
                    if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                        s_curveSelPoint = i;

                    /* 列 1: 分数 */
                    ImGui::TableSetColumnIndex(1);
                    ImGui::SetNextItemWidth(-1);
                    {
                        char id[64];
                        snprintf(id, sizeof(id), "##score%d", i);
                        ImGui::DragInt(id, &g_config.curvePoints[i].score, 10.0f, 0, 99999);
                        if (ImGui::IsItemActivated()) s_curveSelPoint = i;
                    }
                    ImGui::SameLine();
                    ImGui::TextUnformatted(u8"分");

                    /* 列 2: 压力 */
                    ImGui::TableSetColumnIndex(2);
                    ImGui::SetNextItemWidth(-1);
                    {
                        char id[64];
                        snprintf(id, sizeof(id), "##press%d", i);
                        ImGui::DragInt(id, &g_config.curvePoints[i].pressureLimit, 0.2f, 1, 50);
                        if (ImGui::IsItemActivated()) s_curveSelPoint = i;
                    }
                    ImGui::SameLine();
                    ImGui::TextUnformatted(u8"压");

                    ImGui::PopID();
                }
                ImGui::EndTable();
            }

            /* ---------- Phase 2: 边界保护 + 自动排序 ----------
               DragInt 可能把某点的分数改得比相邻点大/小，导致曲线区间错乱。
               这里检测分数是否非单调递增，若是则重排序，并同步 s_curveSelPoint。 */
            {
                bool needSort = false;
                for (int i = 1; i < n && i < PRESSURE_CURVE_MAX_POINTS; i++) {
                    if (g_config.curvePoints[i].score < g_config.curvePoints[i-1].score) {
                        needSort = true;
                        break;
                    }
                }
                if (needSort) {
                    PressureCurvePoint selBackup = {0};
                    int hasSel = (s_curveSelPoint >= 0 && s_curveSelPoint < n);
                    if (hasSel) selBackup = g_config.curvePoints[s_curveSelPoint];

                    /* 简单冒泡排序（n ≤ 16，无所谓效率） */
                    for (int i = 0; i < n; i++) {
                        for (int j = i + 1; j < n; j++) {
                            if (g_config.curvePoints[j].score < g_config.curvePoints[i].score) {
                                PressureCurvePoint tmp = g_config.curvePoints[i];
                                g_config.curvePoints[i] = g_config.curvePoints[j];
                                g_config.curvePoints[j] = tmp;
                            }
                        }
                    }

                    /* 同步 s_curveSelPoint：按选中点原 score 找新位置 */
                    if (hasSel) {
                        int newIdx = 0, bestDist = 99999999;
                        for (int i = 0; i < n; i++) {
                            int d = abs(g_config.curvePoints[i].score - selBackup.score);
                            if (d < bestDist) { bestDist = d; newIdx = i; }
                        }
                        s_curveSelPoint = newIdx;
                    }
                }
            }

            /* 配额编辑固定面板（选中点时显示，每行紧凑布局） */
            ImGui::Separator();
            if (s_curveSelPoint >= 0 && s_curveSelPoint < n) {
                ImGui::PushID("quotaEditor");
                ImGui::Text(u8"类型配额 (点 %d)：", s_curveSelPoint);
                PressureCurvePoint *pt = &g_config.curvePoints[s_curveSelPoint];

                /* 每行 = 复选框 + 类型名 + DragInt，单行紧凑布局 */
                for (int tt = 0; tt < TANK_TYPE_COUNT; tt++) {
                    ImGui::PushID(tt);

                    bool unlimited = (pt->tankCounts[tt] < 0);

                    /* [ ] 不限 + 类型名 */
                    char chkId[64];
                    snprintf(chkId, sizeof(chkId), "##unlim");
                    if (ImGui::Checkbox(chkId, &unlimited)) {
                        pt->tankCounts[tt] = unlimited ? -1 : 1;
                    }
                    ImGui::SameLine();
                    ImGui::Text("%s", typeNames[tt]);

                    /* DragInt 填剩余宽度 */
                    char drgId[64];
                    snprintf(drgId, sizeof(drgId), "##cap");
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(-1);
                    if (unlimited) {
                        ImGui::BeginDisabled();
                        ImGui::DragInt(drgId, &pt->tankCounts[tt], 0.1f, -1, 20);
                        ImGui::EndDisabled();
                    } else {
                        ImGui::DragInt(drgId, &pt->tankCounts[tt], 0.1f, 0, 20);
                    }

                    ImGui::PopID();
                }
                ImGui::PopID();
            }

            ImGui::Separator();
            /* 添加/删除/排序/重置 */
            {
                ImGui::PushID("curveButtons");
                if (ImGui::Button(u8"添加点")) {
                    if (n < PRESSURE_CURVE_MAX_POINTS) {
                        int insertAt = s_curveSelPoint + 1;
                        if (insertAt > n) insertAt = n;
                        for (int i = n; i > insertAt; i--)
                            g_config.curvePoints[i] = g_config.curvePoints[i - 1];
                        PressureCurvePoint *np = &g_config.curvePoints[insertAt];
                        int baseScore = (insertAt > 0) ? g_config.curvePoints[insertAt - 1].score : 0;
                        int basePress = (insertAt > 0) ? g_config.curvePoints[insertAt - 1].pressureLimit : 5;
                        np->score = baseScore + 1000;
                        np->pressureLimit = basePress;
                        for (int tt = 0; tt < TANK_TYPE_COUNT; tt++) np->tankCounts[tt] = -1;
                        g_config.curvePointCount = n + 1;
                        s_curveSelPoint = insertAt;
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button(u8"删除选中")) {
                    if (n > 2 && s_curveSelPoint < n) {
                        for (int i = s_curveSelPoint; i < n - 1; i++)
                            g_config.curvePoints[i] = g_config.curvePoints[i + 1];
                        g_config.curvePointCount = n - 1;
                        if (s_curveSelPoint >= g_config.curvePointCount)
                            s_curveSelPoint = g_config.curvePointCount - 1;
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button(u8"按分数排序")) {
                    for (int i = 0; i < n; i++) {
                        for (int j = i + 1; j < n; j++) {
                            if (g_config.curvePoints[j].score < g_config.curvePoints[i].score) {
                                PressureCurvePoint tmp = g_config.curvePoints[i];
                                g_config.curvePoints[i] = g_config.curvePoints[j];
                                g_config.curvePoints[j] = tmp;
                            }
                        }
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button(u8"重置为默认")) {
                    InitDefaultConfig();
                    ApplyConfigToGameTables();
                    if (s_curveSelPoint >= g_config.curvePointCount) s_curveSelPoint = 0;
                }
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
    }

    /* 保存/重载在主"配置文件"面板中统一处理，避免重复按钮 ID 冲突 */
    ImGui::Separator();
}

/* ImGui 调试面板：实时显示游戏状态、敌人信息、参数热调整。
   在 DEV_OPTIONS 状态作为主 UI，或在其他状态按 F1 弹出覆盖层。 */
static void DrawImGuiDebugPanel(void) {
    ImGuiIO& io = ImGui::GetIO();

    /* ---- 性能信息 ---- */
    if (ImGui::CollapsingHeader(u8"性能", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::Text("FPS: %.1f", io.Framerate);
        ImGui::Text(u8"帧时间: %.2f ms", 1000.0f / (io.Framerate > 0 ? io.Framerate : 1.0f));
        ImGui::Separator();
    }

    /* ---- 游戏状态 ---- */
    if (ImGui::CollapsingHeader(u8"游戏状态", ImGuiTreeNodeFlags_DefaultOpen)) {
        const char* stateName = GameState_GetStateName(g_game.state);
        const char* modeName = GameState_GetModeName(g_game.mode);
        ImGui::Text(u8"状态: %s", stateName ? stateName : "unknown");
        ImGui::Text(u8"模式: %s", modeName ? modeName : "unknown");
        ImGui::Text(u8"分数: %d   最高: %d", g_game.score, g_game.highScore);
        ImGui::Separator();

        /* 玩家信息 */
        ImGui::Text(u8"玩家: (%.1f, %.1f)  血量=%d/%d  冷却=%d",
                    g_game.player.x, g_game.player.y,
                    g_game.player.health, g_game.player.maxHealth,
                    g_game.player.cooldown);
        ImGui::Separator();
    }

    /* ---- 参数热调整 ---- */
    if (ImGui::CollapsingHeader(u8"参数调整")) {
        ImGui::SliderFloat(u8"游戏速度", &g_game.gameSpeed, 0.25f, 2.0f, "%.2fx");
        ImGui::Checkbox(u8"显示调试信息", (bool*)&g_game.showDebugInfo);
        ImGui::Separator();

        /* 玩家属性直接修改（热调整，改 maxHealth 时同步 health） */
        ImGui::Text(u8"玩家调参:");
        int hp = g_game.player.maxHealth;
        if (ImGui::SliderInt(u8"玩家血量", &hp, 1, 500)) {
            g_game.player.maxHealth = hp;
            g_game.player.health = hp;
        }
        ImGui::SliderInt(u8"玩家速度", &g_game.player.speed, 1, 20);
        ImGui::SliderInt(u8"玩家攻击", &g_game.player.attackPower, 1, 200);
        ImGui::Separator();

        /* 重量系统：引擎等级 + 总重量 → 有效速度（玩家移动实际用 effectiveSpeed） */
        ImGui::Text(u8"重量系统:");
        bool isEndless = (g_game.mode == GAME_MODE_ENDLESS);
        if (isEndless) ImGui::BeginDisabled();
        ImGui::SliderInt(u8"引擎等级", &g_game.player.engineLevel, 0, 6);
        float weight = (float)g_game.player.totalWeight;
        if (ImGui::SliderFloat(u8"总重量(吨)", &weight, 2.5f, 100.0f, "%.1f")) {
            g_game.player.totalWeight = weight;
        }
        if (isEndless) ImGui::EndDisabled();
        ImGui::Text(u8"有效速度: %.2f", g_game.player.effectiveSpeed);
        if (isEndless) {
            ImGui::TextDisabled(u8"(无尽模式锁定: Lv0 / 2.5t / 6.0)");
        }
        ImGui::Separator();

        /* AI 行为参数（直接绑定 g_config，保存后持久化） */
        ImGui::Text(u8"AI 行为:");
        ImGui::SliderInt(u8"安全距离", &g_config.aiSafeDistance, 100, 600);
        ImGui::SliderInt(u8"后撤余量", &g_config.aiRetreatMargin, 0, 100);
        ImGui::SliderInt(u8"出生清除半径", &g_config.aiSpawnClearRadius, 50, 300);
        ImGui::Separator();

        /* 压力系统 */
        ImGui::Text(u8"压力系统:");
        ImGui::SliderInt(u8"上限 (关卡)", &g_config.pressureLimitLevel, 1, 30);
        ImGui::SliderInt(u8"下限 (无尽)", &g_config.pressureLimitMin, 1, 20);
        float sfMin = (float)g_config.spawnSpeedFactorMin;
        if (ImGui::SliderFloat(u8"生成速度因子 下限", &sfMin, 0.1f, 1.0f)) g_config.spawnSpeedFactorMin = sfMin;
        float sfMax = (float)g_config.spawnSpeedFactorMax;
        if (ImGui::SliderFloat(u8"生成速度因子 上限", &sfMax, 1.0f, 3.0f)) g_config.spawnSpeedFactorMax = sfMax;
        ImGui::Separator();
    }

    /* ---- 坦克配置编辑（直接绑定 g_config，Save 后持久化） ---- */
    if (ImGui::CollapsingHeader(u8"坦克配置")) {
        ImGui::PushID("tank_cfg_section");
        const char* typeNames[] = {u8"普通", u8"精英", u8"侦察", u8"自爆", u8"减速", u8"屏障", u8"护盾"};
        for (int t = 0; t < TANK_TYPE_COUNT; t++) {
            if (!ImGui::TreeNode(typeNames[t])) continue;
            TankTypeConfig *tc = &g_config.tanks[t];

            ImGui::SliderInt(u8"速度", &tc->speed, 0, 20);
            ImGui::SliderInt(u8"血量", &tc->health, 1, 500);
            ImGui::SliderInt(u8"攻击", &tc->attack, 0, 200);
            ImGui::SliderInt(u8"冷却", &tc->cooldown, 0, 600);
            ImGui::SliderInt(u8"冷却抖动", &tc->cooldownJitter, 0, 300);
            ImGui::SliderInt(u8"压力值", &tc->pressure, 1, 10);
            ImGui::SliderInt(u8"场上限", &tc->maxOnField, 1, 10);
            ImGui::SliderInt(u8"解锁分数", &tc->spawnScore, 0, 15000);
            ImGui::SliderInt(u8"生成间隔", &tc->spawnInterval, 30, 1200);

            /* 特殊坦克专属参数 */
            if (t == TANK_TYPE_SUICIDE) {
                ImGui::Separator();
                ImGui::SliderInt(u8"起爆后速度", &tc->suicideSpeedArmed, 1, 20);
                ImGui::SliderInt(u8"触发距离", &tc->suicideTriggerDist, 20, 200);
                ImGui::SliderInt(u8"引信时长", &tc->suicideFuseFrames, 10, 120);
                ImGui::SliderInt(u8"爆炸半径", &tc->suicideExplosionRadius, 30, 300);
            }
            if (t == TANK_TYPE_SLOWER) {
                ImGui::Separator();
                ImGui::SliderInt(u8"减速区域半径", &tc->slowerZoneRadius, 20, 200);
                ImGui::SliderInt(u8"减速持续时长", &tc->slowerZoneDuration, 60, 1200);
                float slowF = (float)tc->slowerSlowFactor;
                if (ImGui::SliderFloat(u8"减速系数", &slowF, 0.05f, 1.0f)) tc->slowerSlowFactor = slowF;
                ImGui::SliderInt(u8"弹丸引爆距离", &tc->slowerBulletDetonateDist, 20, 200);
            }
            if (t == TANK_TYPE_BARRIER) {
                ImGui::Separator();
                ImGui::SliderInt(u8"投放半径", &tc->barrierDeployRadius, 20, 200);
                ImGui::SliderInt(u8"投放冷却", &tc->barrierDeployCooldown, 60, 1200);
                ImGui::SliderInt(u8"屏障血量", &tc->barrierHealth, 10, 200);
                ImGui::SliderInt(u8"屏障尺寸", &tc->barrierSize, 16, 96);
                ImGui::SliderInt(u8"屏障持续时长", &tc->barrierDuration, 60, 1800);
            }
            if (t == TANK_TYPE_SHIELD) {
                ImGui::Separator();
                ImGui::SliderInt(u8"护盾血量", &tc->shieldHp, 10, 200);
                ImGui::SliderInt(u8"护盾弧角", &tc->shieldArcAngle, 30, 360);
                ImGui::SliderInt(u8"护盾半径", &tc->shieldRadius, 10, 60);
                ImGui::SliderInt(u8"护盾更新间隔", &tc->shieldUpdateInterval, 1, 120);
                ImGui::SliderInt(u8"护盾再生时间", &tc->shieldRegenFrames, 60, 1800);
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
        ImGui::Separator();
    }

    /* ---- 压力值曲线编辑器（独立 CollapsingHeader，左图右表） ---- */
    DrawPressureCurveEditor();

    /* ---- 配置文件持久化 ---- */
    if (ImGui::CollapsingHeader(u8"配置文件", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped(u8"保存: 将当前配置写入 config.json");
        ImGui::TextWrapped(u8"重载: 重新读取 config.json 并同步到内部表");
        ImGui::Separator();
        if (ImGui::Button(u8"保存到 config.json")) {
            /* 把当前玩家运行时值写回 g_config */
            g_config.playerSpeed  = g_game.player.speed;
            g_config.playerHealth = g_game.player.maxHealth;
            g_config.playerAttack = g_game.player.attackPower;
            /* 同步 g_config 到内部表（g_tankConfigs / g_tankRuntime） */
            ApplyConfigToGameTables();
            if (SaveConfig("config.json")) {
                ImGui::OpenPopup("SaveOK");
            }
        }
        ImGui::SameLine();
        if (ImGui::Button(u8"从 config.json 重载")) {
            if (LoadConfig("config.json")) {
                ApplyConfigToGameTables();
                /* 同步玩家属性到运行时实例 */
                g_game.player.speed       = g_config.playerSpeed;
                g_game.player.maxHealth   = g_config.playerHealth;
                g_game.player.health      = g_config.playerHealth;
                g_game.player.attackPower = g_config.playerAttack;
                ImGui::OpenPopup("ReloadOK");
            }
        }
        ImGui::Separator();
        ImGui::TextWrapped(u8"注意: 坦克配置仅影响新生成的敌人");
        ImGui::TextWrapped(u8"已存在的敌人保持原有数值不变");
        ImGui::Separator();

        /* 弹窗提示 */
        if (ImGui::BeginPopup("SaveOK")) {
            ImGui::Text(u8"已保存到 config.json");
            if (ImGui::Button(u8"确定")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if (ImGui::BeginPopup("ReloadOK")) {
            ImGui::Text(u8"已从 config.json 重载");
            if (ImGui::Button(u8"确定")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }

    /* ---- 养成数据持久化（profile.json：引擎等级/总重量）---- */
    if (ImGui::CollapsingHeader(u8"养成数据", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped(u8"保存: 将当前引擎等级/总重量写入 profile.json（关卡模式养成进度）");
        ImGui::TextWrapped(u8"重载: 重新读取 profile.json（无尽模式不影响，仍锁定空车）");
        ImGui::Separator();
        if (ImGui::Button(u8"保存到 profile.json")) {
            /* 把当前玩家运行时值写回 g_profile */
            g_profile.engineLevel = g_game.player.engineLevel;
            g_profile.totalWeight = g_game.player.totalWeight;
            if (SaveProfile("profile.json")) {
                ImGui::OpenPopup("ProfileSaveOK");
            }
        }
        ImGui::SameLine();
        if (ImGui::Button(u8"从 profile.json 重载")) {
            if (LoadProfile("profile.json")) {
                /* 关卡模式：同步到玩家运行时；无尽模式：忽略（保持锁定） */
                if (g_game.mode == GAME_MODE_LEVEL) {
                    g_game.player.engineLevel = g_profile.engineLevel;
                    g_game.player.totalWeight = g_profile.totalWeight;
                    /* effectiveSpeed 由下帧 UpdatePlayerEffectiveSpeed 重算 */
                }
                ImGui::OpenPopup("ProfileReloadOK");
            }
        }
        ImGui::Separator();
        ImGui::Text(u8"当前存档: 引擎 Lv%d / 重量 %.1ft", g_profile.engineLevel, g_profile.totalWeight);

        if (ImGui::BeginPopup("ProfileSaveOK")) {
            ImGui::Text(u8"已保存到 profile.json");
            if (ImGui::Button(u8"确定")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if (ImGui::BeginPopup("ProfileReloadOK")) {
            ImGui::Text(u8"已从 profile.json 重载");
            if (ImGui::Button(u8"确定")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }

    /* ---- 敌人信息 ---- */
    if (ImGui::CollapsingHeader(u8"敌人信息")) {
        ImGui::Text(u8"数量: %d / %d", g_game.enemyCount, MAX_ENEMIES);
        ImGui::Text(u8"压力: %.1f / %d", GetCurrentPressure(), GetPressureLimit());
        ImGui::Separator();

        /* 各类型敌人数量统计 */
        const char* typeNames2[] = {u8"普通", u8"精英", u8"侦察", u8"自爆", u8"减速", u8"屏障", u8"护盾"};
        for (int t = 0; t < TANK_TYPE_COUNT; t++) {
            int cnt = CountTankType((TankType)t);
            double prob = GetSpawnProbability((TankType)t);
            const TankConfig* cfg = GetTankConfig((TankType)t);
            ImGui::Text(u8"[%s] 数量=%d  压力=%.1f  概率=%.1f%%  解锁=%d  上限=%d",
                        typeNames2[t], cnt,
                        cfg ? (double)cfg->pressure : 0.0,
                        prob * 100.0,
                        cfg ? cfg->spawnScore : 0,
                        cfg ? cfg->maxOnField : 0);
        }
        ImGui::Separator();

        /* 每个敌人的详细信息（可展开列表） */
        if (ImGui::TreeNode(u8"敌人列表")) {
            for (int i = 0; i < g_game.enemyCount; i++) {
                Tank* e = &g_game.enemies[i];
                ImGui::Text(u8"[%d] %s  血量=%d/%d  位置=(%.0f,%.0f)  冷却=%d",
                            i,
                            e->tankType < TANK_TYPE_COUNT ? typeNames2[e->tankType] : "?",
                            e->health, e->maxHealth,
                            e->x, e->y,
                            e->cooldown);
            }
            ImGui::TreePop();
        }
        ImGui::Separator();
    }

    /* ---- 生成系统 ---- */
    if (ImGui::CollapsingHeader(u8"生成系统")) {
        ImGui::Text(u8"生成速度因子: %.2f", GetSpawnSpeedFactor());
        ImGui::Text(u8"解锁: 精英=%d 侦察=%d 自爆=%d 减速=%d 屏障=%d 护盾=%d",
                    g_game.eliteUnlocked, g_game.scoutUnlocked,
                    g_game.suicideUnlocked, g_game.slowerUnlocked,
                    g_game.barrierUnlocked, g_game.shieldUnlocked);
        if (g_game.newlyUnlockedType < TANK_TYPE_COUNT) {
            ImGui::Text(u8"新解锁: 类型=%d", g_game.newlyUnlockedType);
        }
        ImGui::Separator();

        /* 手动生成敌人（上帝模式：无视分数/解锁/数量上限） */
        if (ImGui::TreeNode(u8"手动生成 (上帝模式)")) {
            if (ImGui::Button(u8"普通"))  GodSpawnTank(TANK_TYPE_NORMAL);
            ImGui::SameLine();
            if (ImGui::Button(u8"精英"))   GodSpawnTank(TANK_TYPE_ELITE);
            ImGui::SameLine();
            if (ImGui::Button(u8"侦察"))   GodSpawnTank(TANK_TYPE_SCOUT);
            if (ImGui::Button(u8"自爆")) GodSpawnTank(TANK_TYPE_SUICIDE);
            ImGui::SameLine();
            if (ImGui::Button(u8"减速"))  GodSpawnTank(TANK_TYPE_SLOWER);
            ImGui::SameLine();
            if (ImGui::Button(u8"屏障")) GodSpawnTank(TANK_TYPE_BARRIER);
            if (ImGui::Button(u8"护盾"))  GodSpawnTank(TANK_TYPE_SHIELD);
            ImGui::TreePop();
        }
        ImGui::Separator();
    }

    /* ---- 解锁状态强制切换（调试用） ---- */
    if (ImGui::CollapsingHeader(u8"强制解锁")) {
        ImGui::PushID("force_unlock_section");
        ImGui::Checkbox(u8"精英",   (bool*)&g_game.eliteUnlocked);
        ImGui::Checkbox(u8"侦察",   (bool*)&g_game.scoutUnlocked);
        ImGui::Checkbox(u8"自爆", (bool*)&g_game.suicideUnlocked);
        ImGui::Checkbox(u8"减速",  (bool*)&g_game.slowerUnlocked);
        ImGui::Checkbox(u8"屏障", (bool*)&g_game.barrierUnlocked);
        ImGui::Checkbox(u8"护盾",  (bool*)&g_game.shieldUnlocked);
        ImGui::PopID();
        ImGui::Separator();
    }

    /* ---- P3：掉落权重调试面板（已持久化到 config.json） ---- */
    if (ImGui::CollapsingHeader(u8"掉落物 & 权重")) {
        ImGui::TextWrapped(u8"按坦克类型调节各物品掉落权重（非绝对概率）。基数 100，各条目权重累积抽取，总权重超出 100 部分被截断。剩余 (100-总权重) = 不掉落。改动直接写入 g_config，点击下方【保存到 config.json】可持久化。");
        ImGui::Separator();
        for (int tt = 0; tt < TANK_TYPE_COUNT; tt++) {
            const char* tn = DropLoot_GetTankTypeName(tt);
            int total = DropLoot_GetTotal(tt);
            int noDrop = 100 - total;
            if (noDrop < 0) noDrop = 0;
            char header[128];
            snprintf(header, sizeof(header), "%s  (总权重 %d / 不掉 %d%%)",
                     tn ? tn : "?", total, noDrop);
            if (ImGui::TreeNode((void*)(intptr_t)tt, "%s", header)) {
                int n = DropLoot_GetEntryCount(tt);
                if (n <= 0) {
                    ImGui::TextDisabled(u8"无掉落配置");
                } else {
                    for (int i = 0; i < n; i++) {
                        int itype = 0, prob = 0;
                        if (!DropLoot_GetEntry(tt, i, &itype, &prob)) continue;
                        ItemType it = (ItemType)itype;
                        const char* iname = "?";
                        if (it > ITEM_NONE && it < ITEM_TYPE_COUNT) {
                            iname = g_itemConfigs[it].name;
                        }
                        // 动态上限：100 - 其他条目权重之和，防止总权重超限
                        int otherWeight = 0;
                        for (int j = 0; j < n; j++) {
                            if (j == i) continue;
                            int ot2 = 0, op2 = 0;
                            if (DropLoot_GetEntry(tt, j, &ot2, &op2)) otherWeight += op2;
                        }
                        int maxAllowed = 100 - otherWeight;
                        if (maxAllowed < 0) maxAllowed = 0;
                        ImGui::PushID(tt * 100 + i);
                        if (ImGui::SliderInt(iname, &prob, 0, maxAllowed, u8"权重 %d")) {
                            DropLoot_SetProb(tt, i, prob);
                        }
                        // 颜色小方块（拿配置色显示）
                        if (it > ITEM_NONE && it < ITEM_TYPE_COUNT) {
                            ItemConfig* cfg = &g_itemConfigs[it];
                            ImGui::SameLine();
                            ImVec4 col(cfg->r / 255.0f, cfg->g / 255.0f, cfg->b / 255.0f, 1.0f);
                            ImGui::ColorButton("##c", col, ImGuiColorEditFlags_NoTooltip, ImVec2(14, 14));
                        }
                        ImGui::PopID();
                    }
                }
                ImGui::TreePop();
                ImGui::Separator();
            }
        }
        // 背包 & 装备槽 只读信息
        ImGui::Text(u8"背包: %d / %d 格",
                    [&]() {
                        int used = 0;
                        for (int i = 0; i < MAX_BACKPACK_SLOTS; i++) {
                            if (g_game.backpack[i].count > 0 && g_game.backpack[i].type != ITEM_NONE) used++;
                        }
                        return used;
                    }(),
                    MAX_BACKPACK_SLOTS);
        const char* eq = u8"普通弹";
        if (g_game.equippedAmmo != ITEM_NONE && g_game.equippedAmmo < ITEM_TYPE_COUNT) {
            eq = g_itemConfigs[g_game.equippedAmmo].name;
        }
        ImGui::Text(u8"装备槽: %s  (已装备 %s)", eq,
                    (g_game.equippedAmmo != ITEM_NONE) ? u8"1 发 (发射后自动卸装)" : u8"— 标准弹");
        ImGui::Text(u8"玩家总重量: %.2f t   有效速度: %.2f",
                    g_game.player.totalWeight, g_game.player.effectiveSpeed);
        ImGui::Separator();
    }

    /* ---- AI 可视化 ---- */
    if (ImGui::CollapsingHeader(u8"AI 可视化")) {
        ImGui::Checkbox(u8"导航网格 (热力图)", &s_drawNavGrid);
        ImGui::Checkbox(u8"A* 路径线",      &s_drawAIPath);
        ImGui::Checkbox(u8"AI 状态标签",    &s_drawAIState);
        ImGui::Separator();
        ImGui::TextWrapped(u8"导航网格: 白色=可通行, 黑色=阻挡.");
        ImGui::TextWrapped(u8"路径线: 黄色=规划路线, 红点=当前目标.");
        ImGui::TextWrapped(u8"状态: 直行/沿墙/逃脱 显示在敌人上方.");
        ImGui::Separator();
    }

    /* ---- 帮助 ---- */
    if (ImGui::CollapsingHeader(u8"帮助")) {
        ImGui::TextWrapped(u8"F1: 随时切换此调试面板.");
        ImGui::TextWrapped(u8"ESC: 从大多数状态返回菜单.");
        ImGui::TextWrapped(u8"拖动菜单左半区旋转 3D 模型.");
        ImGui::TextWrapped(u8"在左半区滚轮缩放 3D 模型.");
    }
}

/* 在游戏画面上叠加 AI 可视化（nav grid / path / state）。
   使用 ImGui 的 BackgroundDrawList，绘制在 SDL 场景之上、ImGui 窗口之下。 */
static void DrawAIVisualization(void) {
    /* 仅在游戏内（PLAYING / PAUSED / OVER）有意义 */
    if (g_game.state != GAME_STATE_PLAYING &&
        g_game.state != GAME_STATE_PAUSED  &&
        g_game.state != GAME_STATE_OVER) {
        return;
    }
    if (!s_drawNavGrid && !s_drawAIPath && !s_drawAIState) return;

    ImDrawList* dl = ImGui::GetBackgroundDrawList();

    /* ---- 导航网格 heatmap ---- */
    if (s_drawNavGrid) {
        int cell = NavDebug_GetCellSize();
        int cols = NavDebug_GetCols();
        int rows = NavDebug_GetRows();
        const unsigned char* grid = NavDebug_GetGrid();
        if (grid && cell > 0 && cols > 0 && rows > 0) {
            for (int r = 0; r < rows; r++) {
                for (int c = 0; c < cols; c++) {
                    ImU32 col = grid[r * cols + c] ? IM_COL32(0, 0, 0, 200)    /* 阻挡=黑 */
                                                   : IM_COL32(255, 255, 255, 40); /* 可走=淡白 */
                    dl->AddRectFilled(ImVec2((float)(c * cell), (float)(r * cell)),
                                      ImVec2((float)((c + 1) * cell), (float)((r + 1) * cell)),
                                      col);
                }
            }
            /* 网格线 */
            for (int c = 0; c <= cols; c++) {
                dl->AddLine(ImVec2((float)(c * cell), 0), ImVec2((float)(c * cell), (float)HEIGHT),
                            IM_COL32(80, 80, 80, 60));
            }
            for (int r = 0; r <= rows; r++) {
                dl->AddLine(ImVec2(0, (float)(r * cell)), ImVec2((float)WIDTH, (float)(r * cell)),
                            IM_COL32(80, 80, 80, 60));
            }
        }
    }

    /* ---- A* 路径线 ---- */
    if (s_drawAIPath) {
        for (int i = 0; i < g_game.enemyCount; i++) {
            int len = 0, pos = 0;
            const int *px = NULL, *py = NULL;
            int usePath = NavDebug_GetEnemyPath(i, &len, &pos, &px, &py);
            if (!usePath || len <= 0 || !px || !py) continue;

            /* 起点连到敌人当前位置 */
            dl->AddLine(ImVec2((float)g_game.enemies[i].x, (float)g_game.enemies[i].y),
                        ImVec2((float)px[0], (float)py[0]),
                        IM_COL32(255, 255, 0, 220), 2.0f);

            /* 路径点依次连线 */
            for (int p = 0; p < len - 1; p++) {
                dl->AddLine(ImVec2((float)px[p], (float)py[p]),
                            ImVec2((float)px[p + 1], (float)py[p + 1]),
                            IM_COL32(255, 255, 0, 220), 2.0f);
            }

            /* 当前目标点用红圆圈标出 */
            if (pos >= 0 && pos < len) {
                dl->AddCircleFilled(ImVec2((float)px[pos], (float)py[pos]),
                                    5.0f, IM_COL32(255, 40, 40, 255));
            }
        }
    }

    /* ---- AI 状态标签 ---- */
    if (s_drawAIState) {
        const char* stateNames[] = {"Direct", "Wall", "Escape"};
        for (int i = 0; i < g_game.enemyCount; i++) {
            int ws = NavDebug_GetWallState(i);
            const char* name = (ws >= 0 && ws < 3) ? stateNames[ws] : "?";
            /* 敌人头顶 28 像素处显示状态 */
            ImVec2 pos((float)g_game.enemies[i].x - 18, (float)g_game.enemies[i].y - 32);
            /* 背景框 + 文字 */
            ImU32 bgCol = (ws == 0) ? IM_COL32(40, 180, 40, 200)   /* 直走=绿 */
                          : (ws == 1) ? IM_COL32(180, 140, 40, 200) /* 沿墙=橙 */
                                      : IM_COL32(220, 40, 40, 200); /* 挣脱=红 */
            dl->AddRectFilled(pos, ImVec2(pos.x + 36, pos.y + 14), bgCol);
            dl->AddText(ImVec2(pos.x + 3, pos.y + 1), IM_COL32(255, 255, 255, 255), name);
        }
    }
}

static void UpdateGameLogic(void) {
    if (g_game.gameOver || g_game.paused) return;
    if (g_game.state != GAME_STATE_PLAYING) return;

    // 重量系统：每帧计算玩家有效速度（无尽模式锁定 6.0，关卡模式按公式）
    // 必须在玩家移动逻辑之前调用，确保 effectiveSpeed 是最新值
    UpdatePlayerEffectiveSpeed();

    double dx = 0, dy = 0;
    const bool* keys = SDL_GetKeyboardState(NULL);
    if (keys[SDL_SCANCODE_W]) dy -= 1;
    if (keys[SDL_SCANCODE_S]) dy += 1;
    if (keys[SDL_SCANCODE_A]) dx -= 1;
    if (keys[SDL_SCANCODE_D]) dx += 1;

    if (dx != 0 || dy != 0) {
        double len = sqrt(dx*dx + dy*dy);
        double playerSpeed = g_game.player.effectiveSpeed * GetPlayerSpeedInSlowZone() * GetPlayerBuffSpeedMultiplier();
        dx = dx / len * playerSpeed;
        dy = dy / len * playerSpeed;

        double oldPx = g_game.player.x;
        double oldPy = g_game.player.y;
        g_game.player.x += dx;
        g_game.player.y += dy;
        double nx, ny;
        if (GetCircleCollisionNormal(&g_game.player, &nx, &ny)) {
            g_game.player.x = oldPx;
            g_game.player.y = oldPy;
            double dot = dx * nx + dy * ny;
            dx = dx - dot * nx;
            dy = dy - dot * ny;
        } else {
            g_game.player.x = oldPx;
            g_game.player.y = oldPy;
        }

        g_game.player.x += dx;
        if (CheckRectObstacleCollision(g_game.player)) {
            g_game.player.x -= dx;
            dx = 0;
        }
        g_game.player.y += dy;
        if (CheckRectObstacleCollision(g_game.player)) {
            g_game.player.y -= dy;
            dy = 0;
        }

        ResolveCirclePenetration(&g_game.player);

        double actualLen = sqrt(dx*dx + dy*dy);
        if (actualLen > 0.5) {
            g_game.player.angle = atan2(dy, dx);
        }
    }

    if (g_game.player.x < TANK_SIZE) g_game.player.x = TANK_SIZE;
    if (g_game.player.x > WIDTH - TANK_SIZE) g_game.player.x = WIDTH - TANK_SIZE;
    if (g_game.player.y < TANK_SIZE) g_game.player.y = TANK_SIZE;
    if (g_game.player.y > HEIGHT - TANK_SIZE) g_game.player.y = HEIGHT - TANK_SIZE;

    UpdateBullets();
    UpdateEnemies();
    UpdateAmmoExplosions();  // P1：弹药爆炸动画计时器推进（爆炸弹命中AOE视觉）
    UpdateTacticalEquipment();  // P2：战术装备每帧推进（屏障计时、护盾再生）
    CheckCollisions();

    if (g_game.player.cooldown > 0) g_game.player.cooldown--;

    if (g_game.mode == GAME_MODE_ENDLESS) {
        CheckEndlessWinCondition();
    } else {
        static int debugCounter = 0;
        debugCounter++;
        CheckLevelWinCondition();
    }

    UpdateUnlockMessage();

    // 掉落物系统：BUFF 过期检测 + 掉落物倒计时 + 帧计数推进
    UpdateBuffs();
    UpdateDrops();
}

int main(int argc, char* argv[]) {
#ifdef _WIN32
    /* 设置控制台输出为 UTF-8，修复 printf 中文乱码 */
    SetConsoleOutputCP(CP_UTF8);
#endif

    /* 强制 SDL_Renderer 使用 OpenGL 后端：
       3D 菜单需要 GL context，SDL 自动创建的 GL context 方便与 Menu3D 共享窗口。
       GPU 占用优化：非菜单状态使用 30fps 渲染，菜单状态 60fps。 */
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengl");

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }

    /* 不强制 Core Profile：让 SDL 选择兼容上下文，
       既支持 SDL 的 2D 渲染，也支持我们的 3.3 GLSL 着色器 */
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    float windowScale = 1.25f;

    SDL_DisplayID display = SDL_GetDisplayForWindow(NULL);
    SDL_Rect usable = { 0, 0, 0, 0 };
    if (display) SDL_GetDisplayUsableBounds(display, &usable);

    int targetW = (int)(WIDTH * windowScale);
    int targetH = (int)(HEIGHT * windowScale);
    int winW = targetW;
    int winH = targetH;
    if (usable.w > 0 && usable.h > 0) {
        float maxW = (float)usable.w * 0.9f;
        float maxH = (float)usable.h * 0.9f;
        if (targetW > maxW || targetH > maxH) {
            float fit = (maxW / targetW < maxH / targetH) ? maxW / targetW : maxH / targetH;
            windowScale = fit;
            winW = (int)(WIDTH * windowScale);
            winH = (int)(HEIGHT * windowScale);
        }
    }

    SDL_Window* window = SDL_CreateWindow("Tank Battle", winW, winH,
                                          SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
    if (!window) {
        SDL_Log("CreateWindow failed: %s", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    /* SDL_Renderer 使用 opengl 后端时会自动创建 GL context，
       不再手动创建以避免双 context 冲突 */
    SDL_Renderer* renderer = SDL_CreateRenderer(window, NULL);
    if (!renderer) {
        SDL_Log("CreateRenderer failed: %s", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    SDL_Log("SDL_Renderer driver: %s", SDL_GetRendererName(renderer));

    /* SDL_Renderer 已建立 current GL context，现在加载 GL 函数 */
    if (mini_gl_init() != 0) {
        SDL_Log("Failed to load OpenGL functions");
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    const GLubyte* rendererName = glGetString(GL_RENDERER);
    const GLubyte* versionStr   = glGetString(GL_VERSION);
    SDL_Log("GL Renderer: %s", rendererName ? (const char*)rendererName : "unknown");
    SDL_Log("GL Version:  %s", versionStr ? (const char*)versionStr : "unknown");

    SDL_SetRenderLogicalPresentation(renderer, WIDTH, HEIGHT, SDL_LOGICAL_PRESENTATION_LETTERBOX);

    /* Menu3D 在独立的 GL 上下文中渲染，不干扰 SDL_Renderer 的状态 */
    if (Menu3D_Init(renderer) != 0) {
        SDL_Log("Menu3D_Init failed");
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    /* ImGui 初始化：用 SDL_Renderer 后端，避免与 Menu3D 的 GL 上下文冲突。
       ImGui 仅用于调试面板（开发者选项），主菜单和游戏内 HUD 仍手绘。 */
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = NULL;  /* 不写 imgui.ini 到磁盘 */

    /* 加载中文字体（黑体），支持调试面板中文显示 */
    {
        ImFontConfig cfg;
        cfg.OversampleH = 2;
        cfg.OversampleV = 1;
        /* 中文 Glyph Range：常用汉字 + 标点 + ASCII + 箭头 */
        static const ImWchar ranges[] = {
            0x0020, 0x00FF, /* ASCII + Latin-1 */
            0x2000, 0x206F, /* 通用标点 */
            0x2100, 0x21FF, /* 箭头符号 */
            0x3000, 0x30FF, /* CJK 标点 + 日文假名 */
            0x4E00, 0x9FFF, /* CJK 统一汉字 */
            0xFF00, 0xFFEF, /* 全角符号 */
            0,
        };
        io.Fonts->AddFontFromFileTTF("assets/fonts/simhei.ttf", 18.0f, &cfg, ranges);
    }

    ImGui::StyleColorsDark();
    if (!ImGui_ImplSDL3_InitForSDLRenderer(window, renderer) ||
        !ImGui_ImplSDLRenderer3_Init(renderer)) {
        SDL_Log("ImGui init failed");
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    GameState_Init();
    InitLevels();
    GameState_ApplyCommandLineArgs(argc, argv);
    InitFonts();
    InitPlayerTankTexture(renderer);
    srand((unsigned int)time(NULL));

    // 加载 JSON 配置（文件不存在或损坏时自动创建默认配置）
    LoadConfig("config.json");
    // 把配置同步到各模块内部的表（g_tankConfigs / g_tankRuntime 等）
    ApplyConfigToGameTables();

    // 加载玩家养成数据（引擎等级/总重量，关卡模式继承，无尽模式忽略）
    // 文件不存在或损坏时自动创建默认（engineLevel=0 / totalWeight=2.5）
    LoadProfile("profile.json");

    // 加载合金锭存档（关卡模式直接继承；无尽模式本局独立，结束统一累加）
    LoadInventory("inventory.json");

    int running = 1;

    /* 3D 视角拖动状态（仅 GAME_STATE_MENU_3D 使用，原主菜单已改为静态） */
    static bool  s_dragging = false;
    static float s_lastDragX = 0.0f;
    static float s_lastDragY = 0.0f;

    /* F1 切换全局 ImGui 调试覆盖层；DEV_OPTIONS 状态默认显示 */
    static bool s_showImGuiDebug = false;

    const double FIXED_DT = 1.0 / 60.0;
    double accumulator = 0.0;
    Uint64 lastTime = SDL_GetPerformanceCounter();
    Uint64 freq = SDL_GetPerformanceFrequency();

    while (running) {
        Uint64 now = SDL_GetPerformanceCounter();
        double frameTime = (double)(now - lastTime) / (double)freq;
        lastTime = now;
        if (frameTime > 0.25) frameTime = 0.25;

        bool needRedraw = false;

        /* 持续动画的状态总是需要重绘：
           - MENU_3D：3D 坦克自转 + 点阵光晕/涟漪
           - PLAYING(非暂停/非结束)：游戏逻辑持续更新
           - DEV_OPTIONS 或 s_showImGuiDebug：ImGui 即时模式需要持续响应
           - MENU：只有主菜单有正在扩散的涟漪时，每帧重绘推进动画（涟漪最长 1.2s）
           其他静态 UI 状态（关卡选择/暂停/结束）仅在输入时重绘 */
        if (g_game.state == GAME_STATE_MENU_3D) {
            needRedraw = true;
        } else if (g_game.state == GAME_STATE_PLAYING && !g_game.paused && !g_game.gameOver) {
            needRedraw = true;
        } else if (g_game.state == GAME_STATE_DEV_OPTIONS ||
                   g_game.state == GAME_STATE_ENEMY_PEDIA ||
                   g_game.state == GAME_STATE_PROFILE ||
                   s_showImGuiDebug) {
            needRedraw = true;
        } else if (g_game.state == GAME_STATE_MENU && MenuHasActiveRipples()) {
            needRedraw = true;
        } else if ((s_drawNavGrid || s_drawAIPath || s_drawAIState) &&
                   (g_game.state == GAME_STATE_PAUSED || g_game.state == GAME_STATE_OVER)) {
            /* AI 可视化在暂停/结束时也需重绘，方便静态观察 */
            needRedraw = true;
        }

        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            /* ImGui 优先处理事件（鼠标/键盘输入到调试面板） */
            ImGui_ImplSDL3_ProcessEvent(&e);
            needRedraw = true;  /* 任何输入事件都触发重绘 */
            switch (e.type) {
                case SDL_EVENT_QUIT:
                    running = 0;
                    break;

                case SDL_EVENT_WINDOW_RESIZED:
                    break;

                case SDL_EVENT_MOUSE_MOTION: {
                    float mx, my;
                    SDL_RenderCoordinatesFromWindow(renderer, e.motion.x, e.motion.y, &mx, &my);
                    /* 3D 视角拖动：仅在 3D 展示页拖动。用本帧位移增量驱动相机。 */
                    if (s_dragging && g_game.state == GAME_STATE_MENU_3D) {
                        Menu3D_MouseDrag(mx - s_lastDragX, my - s_lastDragY);
                    }
                    s_lastDragX = mx;
                    s_lastDragY = my;
                    g_game.mouseX = (int)mx;
                    g_game.mouseY = (int)my;
                    if (g_game.state == GAME_STATE_PLAYING) {
                        double dx = g_game.mouseX - g_game.player.x;
                        double dy = g_game.mouseY - g_game.player.y;
                        if (dx != 0 || dy != 0) {
                            g_game.player.turretAngle = atan2(dy, dx);
                        }
                    }
                    break;
                }

                case SDL_EVENT_MOUSE_BUTTON_DOWN: {
                    /* ImGui 捕获鼠标时（调试面板/覆盖层上的点击），不触发游戏逻辑 */
                    if (ImGui::GetIO().WantCaptureMouse) break;
                    float mx_f, my_f;
                    SDL_RenderCoordinatesFromWindow(renderer, e.button.x, e.button.y, &mx_f, &my_f);
                    int mouseX = (int)mx_f;
                    int mouseY = (int)my_f;

                    /* =========================================================
                     * P1：背包 / 装备槽 鼠标交互坐标常量（与绘制端完全一致）
                     *   装备槽：slotX = WIDTH-110, slotY = HEIGHT-110, 64x64
                     *   背 包 ：panelX = WIDTH - 360 - 6（右侧贴边 6px）
                     *           panelY = (HEIGHT - 180) / 2（垂直居中）
                     *           5 格横排，每格 cell=54，间距 10，左上角 cell=(panelX+14, panelY+48)
                     * ========================================================= */
                    const int eqX1 = WIDTH - 110, eqY1 = HEIGHT - 110;
                    const int eqX2 = eqX1 + 64,          eqY2 = eqY1 + 64;
                    /* P2：装备槽（引擎/武器/战术）坐标，弹药槽上方竖排，48x48，间距 6px */
                    const int p2EqSize = 48;
                    const int p2EqX1 = WIDTH - 110 + 8;   /* 与弹药槽水平居中对齐 */
                    const int p2EqX2 = p2EqX1 + p2EqSize;
                    const int p2TacticalY1 = HEIGHT - 110 - p2EqSize - 6;
                    const int p2WeaponY1   = p2TacticalY1 - p2EqSize - 6;
                    const int p2EngineY1   = p2WeaponY1 - p2EqSize - 6;
                    const int bpPanelX = WIDTH - 360 - 6;
                    const int bpPanelY = (HEIGHT - 180) / 2;
                    const int bpCell0X = bpPanelX + 14;
                    const int bpCell0Y = bpPanelY + 48;
                    const int bpCellW  = 54;
                    const int bpCellGap = 10;

                    /* ---------- 右键（button==3）：装备槽卸装 / 背包丢弃 ---------- */
                    if (e.button.button == 3) {
                        if (g_game.state == GAME_STATE_PLAYING && !g_game.paused) {
                            /* 1. 弹药槽右键：卸回背包 */
                            if (mouseX >= eqX1 && mouseX <= eqX2 && mouseY >= eqY1 && mouseY <= eqY2) {
                                (void)BackPack_UnequipAmmoToBag();
                            }
                            /* P2：装备槽右键 → 卸回背包 */
                            else if (mouseX >= p2EqX1 && mouseX <= p2EqX2) {
                                if (mouseY >= p2EngineY1 && mouseY < p2EngineY1 + p2EqSize) {
                                    (void)BackPack_UnequipItemToBag(0);  /* 引擎槽 */
                                } else if (mouseY >= p2WeaponY1 && mouseY < p2WeaponY1 + p2EqSize) {
                                    (void)BackPack_UnequipItemToBag(1);  /* 武器槽 */
                                } else if (mouseY >= p2TacticalY1 && mouseY < p2TacticalY1 + p2EqSize) {
                                    (void)BackPack_UnequipItemToBag(2);  /* 战术槽 */
                                }
                            }
                            /* 2. 背包打开：右键背包格 → 丢弃 1 个（不移回） */
                            else if (s_showBackpack) {
                                for (int s = 0; s < MAX_BACKPACK_SLOTS; s++) {
                                    int cx1 = bpCell0X + s * (bpCellW + bpCellGap);
                                    int cx2 = cx1 + bpCellW;
                                    int cy1 = bpCell0Y;
                                    int cy2 = cy1 + bpCellW;
                                    if (mouseX >= cx1 && mouseX <= cx2 && mouseY >= cy1 && mouseY <= cy2) {
                                        /* 丢弃 1 个：直接 RemoveAt，不尝试回包 */
                                        (void)BackPack_RemoveAt(s, 1);
                                        break;
                                    }
                                }
                            }
                        }
                        break;  /* 右键不触发其他任何逻辑 */
                    }

                    /* ---------- 左键（button==1）：原有逻辑 + 背包格装弹 ---------- */
                    if (e.button.button != 1) break;

                    /* 3D 展示页：全屏按下都可以拖动，不再分左右半区 */
                    if (g_game.state == GAME_STATE_MENU_3D) {
                        s_dragging = true;
                        s_lastDragX = mx_f;
                        s_lastDragY = my_f;
                        Menu3D_MouseButton(true);
                    }

                    if (g_game.state == GAME_STATE_MENU) {
                        /* 主菜单：全屏点阵都可以触发涟漪效果（除非正好点中按钮）。
                           坐标常量必须与 graphics.c DrawMainMenu 字面完全一致（gap=0, startY=215）。 */
                        int cx = WIDTH / 2;  /* 与 DrawMainMenu 对齐：屏幕正中心 */
                        int btnW = 320;
                        int btnH = 52;
                        int gap = 0;
                        int startY = 215;

                        int endlessX1 = cx - btnW / 2;
                        int endlessX2 = cx + btnW / 2;
                        int endlessY1 = startY;
                        int endlessY2 = startY + btnH;

                        int levelY1 = endlessY2 + gap;
                        int levelY2 = levelY1 + btnH;

                        int menu3dY1 = levelY2 + gap;
                        int menu3dY2 = menu3dY1 + btnH;

                        int pediaY1 = menu3dY2 + gap;
                        int pediaY2 = pediaY1 + btnH;

                        int profileY1 = pediaY2 + gap;
                        int profileY2 = profileY1 + btnH;

                        int devY1 = profileY2 + gap;
                        int devY2 = devY1 + btnH;

                        bool hitBtn = false;
                        if (mouseX >= endlessX1 && mouseX <= endlessX2 && mouseY >= endlessY1 && mouseY <= endlessY2) {
                            InitEndlessGame();
                            hitBtn = true;
                        } else if (mouseX >= endlessX1 && mouseX <= endlessX2 && mouseY >= levelY1 && mouseY <= levelY2) {
                            if (g_game.totalLevels == 0) InitLevels();
                            g_game.mode = GAME_MODE_LEVEL;
                            g_game.state = GAME_STATE_LEVEL_SELECT;
                            hitBtn = true;
                        } else if (mouseX >= endlessX1 && mouseX <= endlessX2 && mouseY >= menu3dY1 && mouseY <= menu3dY2) {
                            /* 3D 展示页（独立选项） */
                            g_game.state = GAME_STATE_MENU_3D;
                            hitBtn = true;
                        } else if (mouseX >= endlessX1 && mouseX <= endlessX2 && mouseY >= pediaY1 && mouseY <= pediaY2) {
                            /* 敌人图鉴 */
                            g_game.state = GAME_STATE_ENEMY_PEDIA;
                            hitBtn = true;
                        } else if (mouseX >= endlessX1 && mouseX <= endlessX2 && mouseY >= profileY1 && mouseY <= profileY2) {
                            /* 养成升级 */
                            g_game.state = GAME_STATE_PROFILE;
                            hitBtn = true;
                        }
#ifdef DEBUG
                        else if (mouseX >= endlessX1 && mouseX <= endlessX2 && mouseY >= devY1 && mouseY <= devY2) {
                            g_game.state = GAME_STATE_DEV_OPTIONS;
                            hitBtn = true;
                        }
#endif
                        /* 没点中按钮 → 全屏触发涟漪 */
                        if (!hitBtn) {
                            MenuRippleTrigger(mx_f, my_f);
                        }
                    } else if (g_game.state == GAME_STATE_DEV_OPTIONS) {
                        /* DEV_OPTIONS 的 UI 完全由 ImGui 绘制和处理，
                           这里不再做坐标判定（旧手绘逻辑已移除） */
                    } else if (g_game.state == GAME_STATE_LEVEL_SELECT) {
                        int buttonX1 = WIDTH / 2 - 160;
                        int buttonX2 = WIDTH / 2 + 160;
                        int buttonHeight = 50;

                        for (int i = 0; i < g_game.totalLevels; i++) {
                            int buttonY = 130 + i * 70;
                            if (mouseY >= buttonY && mouseY <= buttonY + buttonHeight &&
                                mouseX >= buttonX1 && mouseX <= buttonX2) {
                                if (g_game.levels[i].unlocked) {
                                    InitLevelGame(i);
                                } else {
                                    // level locked, do nothing
                                }
                                break;
                            }
                        }

                        if (mouseY >= HEIGHT - 80 && mouseY <= HEIGHT - 40 &&
                            mouseX >= buttonX1 && mouseX <= buttonX2) {
                            g_game.state = GAME_STATE_MENU;
                            ResetPlayerToConfig();
                        }
                    } else if (g_game.state == GAME_STATE_LEVEL_COMPLETE) {
                        if (mouseX >= WIDTH / 2 - 160 && mouseX <= WIDTH / 2 + 160 &&
                            mouseY >= HEIGHT / 2 + 10 && mouseY <= HEIGHT / 2 + 60) {
                            g_game.state = GAME_STATE_MENU;
                            g_game.paused = 0;
                            g_game.gameOver = 0;
                            ResetPlayerToConfig();
                        }
                    } else if (g_game.state == GAME_STATE_PLAYING && !g_game.paused) {
                        double dx = mouseX - g_game.player.x;
                        double dy = mouseY - g_game.player.y;
                        double angle = atan2(dy, dx);
                        g_game.player.turretAngle = angle;

                        /* P1/P2：背包打开 → 左键背包格装弹/装备（优先于拾取/射击） */
                        int handledByBag = 0;
                        if (s_showBackpack) {
                            for (int s = 0; s < MAX_BACKPACK_SLOTS; s++) {
                                int cx1 = bpCell0X + s * (bpCellW + bpCellGap);
                                int cx2 = cx1 + bpCellW;
                                int cy1 = bpCell0Y;
                                int cy2 = cy1 + bpCellW;
                                if (mouseX >= cx1 && mouseX <= cx2 && mouseY >= cy1 && mouseY <= cy2) {
                                    ItemType t = g_game.backpack[s].type;
                                    if (t != ITEM_NONE) {
                                        if (g_itemConfigs[t].cls == ITEM_CLASS_AMMO) {
                                            (void)BackPack_EquipAmmoFromSlot(s);
                                        } else if (g_itemConfigs[t].cls == ITEM_CLASS_EQUIPMENT) {
                                            (void)BackPack_EquipItemFromSlot(s);
                                        }
                                    }
                                    handledByBag = 1;
                                    break;
                                }
                            }
                        }

                        if (!handledByBag) {
                            /* 先尝试拾取掉落物：拾取成功则不开火（避免误射），拾取失败才正常射击 */
                            int picked = TryPickUpDrop(g_game.player.x, g_game.player.y,
                                                       (double)mouseX, (double)mouseY, NULL);
                            if (!picked && g_game.player.cooldown <= 0) {
                                FireBullet(&g_game.player, 1);
                                g_game.player.cooldown = (int)(15.0 / GetEngineFireRateMultiplier());
                            }
                        }
                    }
                    break;
                }

                case SDL_EVENT_MOUSE_BUTTON_UP:
                    /* 释放左键 → 结束 3D 视角拖动，恢复自动公转 */
                    if (e.button.button == 1 && s_dragging) {
                        s_dragging = false;
                        Menu3D_MouseButton(false);
                    }
                    break;

                case SDL_EVENT_MOUSE_WHEEL:
                    /* 3D 展示页滚轮 → 3D 视角缩放（全屏生效，不再分左右半区） */
                    if (g_game.state == GAME_STATE_MENU_3D) {
                        Menu3D_MouseWheel(e.wheel.y);
                    }
                    break;

                case SDL_EVENT_KEY_DOWN: {
                    switch (e.key.key) {
                        case SDLK_F1:
                            /* F1 切换 ImGui 调试覆盖层（任意状态可用） */
                            s_showImGuiDebug = !s_showImGuiDebug;
                            break;
                        case SDLK_SPACE:
                            if (g_game.state == GAME_STATE_MENU) {
                                g_game.state = GAME_STATE_PLAYING;
                            } else if (g_game.state == GAME_STATE_PLAYING && !g_game.paused && g_game.player.cooldown <= 0 && !s_showBackpack) {
                                FireBullet(&g_game.player, 1);
                                g_game.player.cooldown = (int)(15.0 / GetEngineFireRateMultiplier());
                            }
                            break;
                        case SDLK_P:
                            if (g_game.state == GAME_STATE_PLAYING) {
                                g_game.paused = !g_game.paused;
                            }
                            break;
                        case SDLK_B:
                            /* P1：B 键切换背包 UI（游戏中即可，暂停时也允许查看背包） */
                            if (g_game.state == GAME_STATE_PLAYING) {
                                s_showBackpack = !s_showBackpack;
                            }
                            break;
                        case SDLK_F:
                            /* P1：F 键快速装弹（背包中找第一颗弹药装入装备槽） */
                            if (g_game.state == GAME_STATE_PLAYING && !g_game.paused && !s_showBackpack) {
                                (void)BackPack_QuickEquipFirstAmmo();
                            }
                            break;
                        case SDLK_Q:
                            /* P2：Q 键在鼠标指向位置投放战术屏障 */
                            if (g_game.state == GAME_STATE_PLAYING && !g_game.paused) {
                                (void)DeployPlayerBarrier((double)g_game.mouseX, (double)g_game.mouseY);
                            }
                            break;
                        case SDLK_ESCAPE:
                            /* P1：背包开着 → ESC 先关背包，不返回菜单 */
                            if (s_showBackpack) {
                                s_showBackpack = false;
                                break;
                            }
                            if (g_game.state == GAME_STATE_PLAYING || g_game.state == GAME_STATE_PAUSED ||
                                g_game.state == GAME_STATE_OVER || g_game.state == GAME_STATE_LEVEL_SELECT ||
                                g_game.state == GAME_STATE_LEVEL_COMPLETE || g_game.state == GAME_STATE_DEV_OPTIONS ||
                                g_game.state == GAME_STATE_MENU_3D || g_game.state == GAME_STATE_ENEMY_PEDIA ||
                                g_game.state == GAME_STATE_PROFILE) {
                                g_game.state = GAME_STATE_MENU;
                                g_game.paused = 0;
                                g_game.gameOver = 0;
                                ResetPlayerToConfig();
                            }
                            break;
                    }
                    break;
                }
            }
        }

        accumulator += frameTime * (double)g_game.gameSpeed;
        while (accumulator >= FIXED_DT) {
            UpdateGameLogic();
            accumulator -= FIXED_DT;
        }

        /* 仅在需要时渲染，避免静态 UI 状态的无效重绘降低 GPU 占用 */
        if (needRedraw) {
            if (g_game.state == GAME_STATE_MENU) {
                /* 主菜单已改为纯静态 UI（无 3D 背景）。3D 背景已移到独立的 MENU_3D 选项。 */
                SDL_SetRenderDrawColor(renderer, 20, 22, 32, 255);
                SDL_RenderClear(renderer);
                DrawMainMenu(renderer);
            } else if (g_game.state == GAME_STATE_MENU_3D) {
                /* 3D 展示页：更新 3D 动画 + 渲染 FBO 背景 + 覆盖说明/返回提示 */
                Menu3D_Update((float)frameTime);
                SDL_SetRenderDrawColor(renderer, 20, 22, 32, 255);
                SDL_RenderClear(renderer);

                SDL_Texture* menuBg = Menu3D_Render(renderer);
                if (menuBg) {
                    SDL_RenderTexture(renderer, menuBg, NULL, NULL);
                }

                DrawMenu3DOverlay(renderer);
            } else if (g_game.state == GAME_STATE_DEV_OPTIONS) {
                /* 开发者选项：用 ImGui 完全替代手绘 UI */
                SDL_SetRenderDrawColor(renderer, 30, 30, 40, 255);
                SDL_RenderClear(renderer);
            } else if (g_game.state == GAME_STATE_ENEMY_PEDIA) {
                /* 敌人图鉴：清屏，UI 由 ImGui 窗口绘制 */
                DrawEnemyPedia(renderer);
            } else if (g_game.state == GAME_STATE_PROFILE) {
                /* 养成升级：清屏，UI 由 ImGui 窗口绘制 */
                DrawProfileScreen(renderer);
            } else {
                SDL_SetRenderDrawColor(renderer, 30, 30, 40, 255);
                SDL_RenderClear(renderer);
                DrawGame(renderer);

                /* ============================================================
                 * P1：背包 UI 面板（5 格半透明，右侧贴边）
                 *   尺寸：360×180；5 格 54×54 横排，间距 10，左内边距 14
                 *   顶部标题行 46px，底部提示行 24px；不透明度降低到 170
                 * ============================================================ */
                if (s_showBackpack && g_game.state == GAME_STATE_PLAYING) {
                    const int bpW = 360;
                    const int bpH = 180;
                    const int bpX = WIDTH - bpW - 6;            // 右侧贴边 6px
                    const int bpY = (HEIGHT - bpH) / 2;          // 垂直居中
                    const int cellW = 54;
                    const int cellGap = 10;
                    const int cell0X = bpX + 14;
                    const int cell0Y = bpY + 48;
                    const Uint8 bgAlpha = 170;                    // 降不透明度：原235→170

                    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
                    /* 背景 */
                    SDL_SetRenderDrawColor(renderer, 14, 16, 26, bgAlpha);
                    SDL_FRect bgR = { (float)bpX, (float)bpY, (float)bpW, (float)bpH };
                    SDL_RenderFillRect(renderer, &bgR);
                    /* 外描边 */
                    SDL_SetRenderDrawColor(renderer, 180, 200, 240, 255);
                    SDL_RenderRect(renderer, &bgR);
                    /* 顶部高亮色条 */
                    SDL_SetRenderDrawColor(renderer, 80, 130, 220, 255);
                    SDL_FRect topBar = { (float)bpX + 4, (float)bpY + 4, (float)bpW - 8, 2.0f };
                    SDL_RenderFillRect(renderer, &topBar);

                    /* 标题 "背包 (5 格)" 右上角 "B 关闭" */
                    {

                        DrawTextColored(renderer, (float)bpX + 14, (float)bpY + 12, 16.0f, 1,
                                    255, 235, 160, "背包 [5 格]");
                        DrawTextColored(renderer, (float)bpX + bpW - 100, (float)bpY + 16, 11.0f, 1,
                                    180, 190, 220, "[ B ] 关闭");
                    }

                    /* 5 个背包格 */
                    for (int s = 0; s < MAX_BACKPACK_SLOTS; s++) {
                        int cx = cell0X + s * (cellW + cellGap);
                        int cy = cell0Y;
                        SDL_FRect cellR = { (float)cx, (float)cy, (float)cellW, (float)cellW };
                        /* 槽底 */
                        SDL_SetRenderDrawColor(renderer, 28, 32, 48, 255);
                        SDL_RenderFillRect(renderer, &cellR);
                        /* 槽描边：空槽=暗灰；有物品=稀有度色 */
                        ItemType t = g_game.backpack[s].type;
                        int cnt = g_game.backpack[s].count;
                        if (t == ITEM_NONE || cnt <= 0) {
                            SDL_SetRenderDrawColor(renderer, 80, 85, 105, 255);
                        } else {
                            ItemConfig* cc = &g_itemConfigs[t];
                            if (cc->rarity >= 2)       SDL_SetRenderDrawColor(renderer, 255, 230, 120, 255);
                            else if (cc->rarity == 1)  SDL_SetRenderDrawColor(renderer, 200, 200, 200, 255);
                            else                        SDL_SetRenderDrawColor(renderer, 110, 115, 140, 255);
                        }
                        SDL_RenderRect(renderer, &cellR);

                        if (t != ITEM_NONE && cnt > 0) {
                            ItemConfig* cc = &g_itemConfigs[t];
                            /* 物品色块（适配 54 单元格 → 34x34 居中，cy+10） */
                            const int iconS = 34;
                            SDL_FRect iconR = { (float)cx + (cellW - iconS) / 2, (float)cy + 6, (float)iconS, (float)iconS };
                            SDL_SetRenderDrawColor(renderer, cc->r, cc->g, cc->b, 255);
                            SDL_RenderFillRect(renderer, &iconR);
                            SDL_SetRenderDrawColor(renderer, 255, 255, 255, 60);
                            SDL_RenderRect(renderer, &iconR);

                            /* 物品类型中心符号（相对 icon 中心 cx+cellW/2, cy+6+iconS/2 ≈ cy+23） */
                            float icx = (float)cx + cellW / 2.0f;
                            float icy = (float)cy + 23.0f;
                            if (cc->cls == ITEM_CLASS_AMMO) {
                                if (t == AMMO_EXPLOSIVE) {
                                    SDL_SetRenderDrawColor(renderer, 255, 255, 220, 255);
                                    SDL_FRect f1 = { icx-1.7f, icy-10.0f, 3.4f, 3.4f }; SDL_RenderFillRect(renderer, &f1);
                                    SDL_FRect f2 = { icx-4.3f, icy-6.5f,  8.6f, 3.4f }; SDL_RenderFillRect(renderer, &f2);
                                    SDL_FRect f3 = { icx-7.7f, icy-3.0f, 15.4f, 3.4f }; SDL_RenderFillRect(renderer, &f3);
                                } else if (t == AMMO_SLOW) {
                                    SDL_SetRenderDrawColor(renderer, 220, 220, 255, 255);
                                    for (int sa = 0; sa < 4; sa++) {
                                        float ang = (float)sa * 3.14159f / 2.0f;
                                        float ex = icx + cosf(ang) * 7.2f;
                                        float ey = icy + sinf(ang) * 7.2f;
                                        SDL_FRect ln = { fminf(icx,ex)-1.5f, fminf(icy,ey)-1.5f, fabsf(ex-icx)+3.0f, fabsf(ey-icy)+3.0f };
                                        SDL_RenderFillRect(renderer, &ln);
                                    }
                                    SDL_FRect dot = { icx-2.2f, icy-2.2f, 4.4f, 4.4f }; SDL_RenderFillRect(renderer, &dot);
                                } else if (t == AMMO_PIERCE) {
                                    SDL_SetRenderDrawColor(renderer, 220, 255, 230, 255);
                                    SDL_FRect s1 = { icx-10.0f, icy-1.7f, 14.0f, 3.4f }; SDL_RenderFillRect(renderer, &s1);
                                    SDL_FRect s2 = { icx+3.0f,  icy-5.7f, 2.8f, 11.4f }; SDL_RenderFillRect(renderer, &s2);
                                    SDL_FRect s3 = { icx+5.8f,  icy-4.0f, 2.8f, 7.2f  }; SDL_RenderFillRect(renderer, &s3);
                                    SDL_FRect s4 = { icx+8.6f,  icy-2.3f, 2.8f, 4.6f  }; SDL_RenderFillRect(renderer, &s4);
                                }
                            }
                            /* 堆叠计数（右下角） */
                            char nbuf[8];
                            snprintf(nbuf, sizeof(nbuf), "x%d", cnt);
                            {
        
                                DrawTextColored(renderer, (float)cx + cellW - 24, (float)cy + cellW - 16, 11.0f, 1,
                                            255, 255, 255, nbuf);
                            }
                            /* 名称（槽下方） */
                            {
        
                                DrawTextColored(renderer, (float)cx + 2, (float)cy + cellW + 2, 9.0f, 1,
                                            230, 230, 240, cc->name);
                            }
                        } else {
                            /* 空槽编号（1~5） */
                            char slotLabel[8];
                            snprintf(slotLabel, sizeof(slotLabel), "%d", s + 1);
                            {
        
                                DrawTextColored(renderer, (float)cx + 22, (float)cy + 18, 15.0f, 1,
                                            80, 85, 110, slotLabel);
                            }
                        }
                    }

                    /* 底部提示行 */
                    {

                        DrawTextColored(renderer, (float)bpX + 12, (float)bpY + bpH - 22, 10.0f, 1,
                                    170, 180, 210, "左键: 装弹  右键: 丢弃  [F]: 快速装弹  [右键装备槽]: 卸回");
                    }
                }
            }

            /* ImGui 帧构建：在 SDL 场景绘制完成后、Present 之前 */
            ImGui_ImplSDLRenderer3_NewFrame();
            ImGui_ImplSDL3_NewFrame();
            ImGui::NewFrame();

            /* 在 SDL 场景之上叠加 AI 可视化（nav grid / path / state） */
            DrawAIVisualization();

            /* DEV_OPTIONS 状态：绘制完整调试面板作为主 UI */
            if (g_game.state == GAME_STATE_DEV_OPTIONS) {
                ImGui::SetNextWindowPos(ImVec2(0, 0));
                ImGui::SetNextWindowSize(ImVec2((float)WIDTH, (float)HEIGHT));
                ImGui::Begin(u8"开发者选项", NULL,
                             ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBringToFrontOnFocus);
                DrawImGuiDebugPanel();
                if (ImGui::Button(u8"返回菜单", ImVec2(200, 40))) {
                    g_game.state = GAME_STATE_MENU;
                    ResetPlayerToConfig();
                }
                ImGui::End();
            } else if (s_showImGuiDebug) {
                /* F1 调试覆盖层：限制最大高度，超出时自动滚动 */
                ImGui::SetNextWindowPos(ImVec2((float)WIDTH - 360, 10), ImGuiCond_FirstUseEver);
                ImGui::SetNextWindowSizeConstraints(
                    ImVec2(0, 200), ImVec2(FLT_MAX, (float)HEIGHT - 20));
                ImGui::Begin(u8"调试面板", &s_showImGuiDebug,
                             ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoCollapse |
                             ImGuiWindowFlags_HorizontalScrollbar);
                DrawImGuiDebugPanel();
                ImGui::End();
            }

            /* === 敌人图鉴：PVZ 式（上方 Tab + 详情卡片）===
               战斗属性从 g_config.tanks[type] 读取，展示属性用硬编码表（仅 UI，不影响逻辑） */
            if (g_game.state == GAME_STATE_ENEMY_PEDIA) {
                ImGui::SetNextWindowPos(ImVec2(0, 0));
                ImGui::SetNextWindowSize(ImVec2((float)WIDTH, (float)HEIGHT));
                ImGui::Begin(u8"敌人图鉴", NULL,
                             ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBringToFrontOnFocus);

                /* 图鉴展示数据表（硬编码，仅 UI 显示，不参与游戏逻辑）*/
                static struct {
                    const char* name; const char* desc;
                    double weight; int power; char mobility;
                } s_pedia[] = {
                    {u8"普通坦克", u8"基础单位，均衡型",        3.0,  80, 'C'},
                    {u8"精英坦克", u8"高血量重火力",          8.0, 150, 'D'},
                    {u8"侦察坦克", u8"高速机动闪避",          2.0,  60, 'S'},
                    {u8"自爆坦克", u8"引信激活冲撞自爆",      4.5,  90, 'B'},
                    {u8"减速坦克", u8"中距支援，减速弹",      6.0, 120, 'D'},
                    {u8"屏障坦克", u8"投放屏障阻挡",          7.0, 130, 'D'},
                    {u8"护盾坦克", u8"护盾友军，极慢漂移",    9.0, 160, 'E'},
                };
                static int s_pediaSel = 0;

                if (ImGui::Button(u8"返回菜单", ImVec2(200, 36))) {
                    g_game.state = GAME_STATE_MENU;
                }
                ImGui::Separator();

                /* 上方横向 Tab 选项卡 */
                if (ImGui::BeginTabBar("EnemyPediaTabs")) {
                    for (int t = 0; t < 7; t++) {
                        if (ImGui::BeginTabItem(s_pedia[t].name)) {
                            s_pediaSel = t;
                            ImGui::EndTabItem();
                        }
                    }
                    ImGui::EndTabBar();
                }

                ImGui::Separator();
                ImGui::Spacing();

                /* 详情卡片 */
                int t = s_pediaSel;
                const TankTypeConfig* tc = &g_config.tanks[t];

                ImGui::Text(u8"【%s】", s_pedia[t].name);
                ImGui::Separator();

                /* 战斗属性（从 g_config.tanks[type] 读取）*/
                ImGui::Text(u8"=== 战斗属性 ===");
                ImGui::Text(u8"速度: %d    血量: %d    攻击: %d", tc->speed, tc->health, tc->attack);
                ImGui::Text(u8"射击冷却: %d 帧 (抖动 ±%d)", tc->cooldown, tc->cooldownJitter);
                ImGui::Text(u8"压力值: %d    解锁分数: %d    场上限: %d",
                             tc->pressure, tc->spawnScore, tc->maxOnField);

                /* 特殊属性 */
                ImGui::Spacing();
                ImGui::Text(u8"=== 特殊属性 ===");
                switch (t) {
                    case TANK_TYPE_SUICIDE:
                        ImGui::Text(u8"引信: %d 帧    爆炸半径: %d    触发距离: %d",
                                     tc->suicideFuseFrames, tc->suicideExplosionRadius, tc->suicideTriggerDist);
                        break;
                    case TANK_TYPE_SLOWER:
                        ImGui::Text(u8"减速区: 半径 %d    持续 %d 帧    减速系数 %.2f",
                                     tc->slowerZoneRadius, tc->slowerZoneDuration, tc->slowerSlowFactor);
                        break;
                    case TANK_TYPE_BARRIER:
                        ImGui::Text(u8"屏障: 血量 %d    尺寸 %d    持续 %d 帧    投放半径 %d",
                                     tc->barrierHealth, tc->barrierSize, tc->barrierDuration, tc->barrierDeployRadius);
                        break;
                    case TANK_TYPE_SHIELD:
                        ImGui::Text(u8"护盾: 血量 %d    弧度 %d°    半径 %d    更新间隔 %d 帧",
                                     tc->shieldHp, tc->shieldArcAngle, tc->shieldRadius, tc->shieldUpdateInterval);
                        break;
                    default: break;
                }

                ImGui::Spacing();
                ImGui::Separator();

                /* 展示属性（硬编码表，仅 UI）*/
                ImGui::Text(u8"=== 展示属性 ===");
                ImGui::Text(u8"引擎功率: %d kW", s_pedia[t].power);
                ImGui::Text(u8"车重: %.1f 吨", s_pedia[t].weight);
                ImGui::Text(u8"机动评级: %c 级", s_pedia[t].mobility);
                ImGui::TextWrapped(u8"能力: %s", s_pedia[t].desc);

                ImGui::End();
            }

            /* === 养成升级：右侧悬浮面板（宽度 ≤500px），中间留空给未来 3D 模型 === */
            if (g_game.state == GAME_STATE_PROFILE) {
                ImGui::SetNextWindowPos(ImVec2((float)(WIDTH - 500), 0));
                ImGui::SetNextWindowSize(ImVec2(500, (float)HEIGHT));
                ImGui::Begin(u8"养成升级", NULL,
                             ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBringToFrontOnFocus);

                ImGui::Text(u8"引擎升级系统");
                ImGui::Separator();

                /* 当前状态 */
                ImGui::Text(u8"当前引擎等级: Lv%d", g_profile.engineLevel);
                ImGui::Text(u8"当前总重量: %.1f 吨", g_profile.totalWeight);
                double power = 100.0 + g_profile.engineLevel * 10.0;
                ImGui::Text(u8"当前引擎功率: %.0f kW", power);
                ImGui::Separator();

                /* 升级按钮（当前阶段无消耗，直接 +1 保存，方便测试）*/
                if (g_profile.engineLevel < 6) {
                    if (ImGui::Button(u8"升级引擎 (+1)", ImVec2(-1, 40))) {
                        g_profile.engineLevel++;
                        SaveProfile("profile.json");
                        /* 同步到运行时（关卡模式有效；无尽模式由 InitEndlessGame 锁定）*/
                        g_game.player.engineLevel = g_profile.engineLevel;
                    }
                    /* TODO: 消耗系统预留（金币/分数），暂不实现 */
                } else {
                    ImGui::TextDisabled(u8"已满级 (Lv6)");
                }

                if (ImGui::Button(u8"重置引擎 → Lv0", ImVec2(-1, 36))) {
                    g_profile.engineLevel = 0;
                    SaveProfile("profile.json");
                    g_game.player.engineLevel = 0;
                }

                ImGui::Separator();
                ImGui::Text(u8"速度预览（空车 2.5t，基础速度 %d）:", g_config.playerSpeed);
                for (int lv = 0; lv <= 6; lv++) {
                    double p = 100.0 + lv * 10.0;
                    double base = (double)g_config.playerSpeed;
                    double v = base * (1.0 + (p - 100.0) / 200.0);
                    if (v < 1.5) v = 1.5;
                    if (v > 10.0) v = 10.0;
                    const char* mark = (lv == g_profile.engineLevel) ? "  <- 当前" : "";
                    ImGui::Text(u8"  Lv%d  功率 %.0f kW  ->  速度 %.2f%s", lv, p, v, mark);
                }

                ImGui::Separator();
                ImGui::TextWrapped(u8"无尽模式不受养成影响：强制 Lv0 / 2.5t / 6.0");
                ImGui::Spacing();

                if (ImGui::Button(u8"返回菜单", ImVec2(-1, 40))) {
                    g_game.state = GAME_STATE_MENU;
                }

                ImGui::End();
            }

            ImGui::Render();
            ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);

            SDL_RenderPresent(renderer);
        }

        /* 纯静态 UI 状态（主菜单/关卡选择/暂停等）限制到 30fps，降低 GPU 占用。
           3D 展示页 / 游戏进行中 / 游戏结束 保持 60fps 流畅度。 */
        {
            int fpsLimit = 30;
            if (g_game.state == GAME_STATE_MENU_3D ||
                g_game.state == GAME_STATE_PLAYING ||
                g_game.state == GAME_STATE_PAUSED ||
                g_game.state == GAME_STATE_OVER) {
                fpsLimit = 60;
            }
            Uint64 frameDur = freq / (Uint64)fpsLimit;
            Uint64 elapsed = SDL_GetPerformanceCounter() - now;
            if (elapsed < frameDur) {
                SDL_Delay((Uint32)((frameDur - elapsed) * 1000 / freq));
            }
        }
    }

    Menu3D_Cleanup();

    /* ImGui 清理 */
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();

    CleanupPlayerTankTexture();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}

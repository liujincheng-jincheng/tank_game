/*
 * menu3d.c - 3D 战术 HUD 风格主菜单背景渲染
 * 使用 OpenGL 3.3 Core 将 3D 坦克场景渲染到离屏 FBO，
 * 通过 glReadPixels + SDL_UpdateTexture 传给 SDL_Renderer 绘制。
 */

#include <SDL3/SDL.h>
#include "menu3d.h"
#include "mini_gl.h"
#include "linmath.h"
#include "game.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TAU 6.283185307f

/* ---- 着色器 ---- */
static const char* vs_src =
    "#version 330 core\n"
    "layout(location = 0) in vec3 aPos;\n"
    "layout(location = 1) in vec3 aNormal;\n"
    "layout(location = 2) in vec3 aColor;\n"
    "uniform mat4 uMVP;\n"
    "uniform mat3 uNormalMat;\n"
    "uniform vec3 uLightDir;\n"
    "uniform vec3 uAmbient;\n"
    "out vec3 vColor;\n"
    "void main() {\n"
    "    vec3 N = normalize(uNormalMat * aNormal);\n"
    "    float diff = max(dot(N, -normalize(uLightDir)), 0.0);\n"
    "    vColor = aColor * (uAmbient + vec3(diff * 0.65));\n"
    "    gl_Position = uMVP * vec4(aPos, 1.0);\n"
    "}\n";

static const char* fs_src =
    "#version 330 core\n"
    "in vec3 vColor;\n"
    "out vec4 FragColor;\n"
    "void main() {\n"
    "    FragColor = vec4(vColor, 1.0);\n"
    "}\n";

/* ---- 地面着色器：独立 program，走自发光（不走 diffuse 光照）
 *   顶点：uTime 驱动 sin/cos 波动（呼吸起伏），坦克下方 1.8 半径内压平防穿插
 *   片段：径向渐变(青蓝→紫粉) + 棋盘亮斑 + 中心辉光脉动 ---- */
static const char* ground_vs_src =
    "#version 330 core\n"
    "layout(location = 0) in vec3 aPos;\n"
    "layout(location = 1) in vec3 aNormal;\n"   /* 复用 mesh 布局，地面不用 normal */
    "layout(location = 2) in vec3 aColor;\n"
    "uniform mat4 uMVP;\n"
    "uniform float uTime;\n"
    "out vec3 vColor;\n"
    "out vec2 vWorldXZ;\n"
    "void main() {\n"
    "    float dist = length(aPos.xz);\n"
    "    float flatten = smoothstep(0.0, 1.8, dist);\n"  /* 坦克下方压平 */
    "    float wave = 0.06 * sin(uTime * 1.5 + aPos.x * 0.4)\n"
    "               * cos(uTime * 1.2 + aPos.z * 0.4);\n"
    "    vec3 p = vec3(aPos.x, aPos.y + wave * flatten, aPos.z);\n"
    "    vColor = aColor;\n"
    "    vWorldXZ = aPos.xz;\n"
    "    gl_Position = uMVP * vec4(p, 1.0);\n"
    "}\n";

static const char* ground_fs_src =
    "#version 330 core\n"
    "in vec3 vColor;\n"
    "in vec2 vWorldXZ;\n"
    "uniform float uTime;\n"
    "out vec4 FragColor;\n"
    "void main() {\n"
    "    float dist = length(vWorldXZ);\n"
    "    float t = clamp(dist / 12.0, 0.0, 1.0);\n"
    "    /* 中心青蓝 → 边缘紫粉渐变 */\n"
    "    vec3 cCenter = vec3(0.35, 0.62, 0.80);\n"
    "    vec3 cEdge   = vec3(0.55, 0.20, 0.65);\n"
    "    vec3 base = mix(cCenter, cEdge, t);\n"
    "    /* 棋盘亮斑 */\n"
    "    float cx = floor(vWorldXZ.x * 0.5);\n"
    "    float cz = floor(vWorldXZ.y * 0.5);\n"
    "    float checker = mod(cx + cz, 2.0);\n"
    "    /* 中心辉光脉动 */\n"
    "    float glow = exp(-dist * 0.35) * (0.5 + 0.5 * sin(uTime * 2.0));\n"
    "    /* 整体脉动 */\n"
    "    float pulse = 0.85 + 0.15 * sin(uTime * 1.8);\n"
    "    vec3 col = base * pulse + glow * vec3(0.30, 0.60, 0.80)\n"
    "             + checker * 0.10 * vec3(0.5, 0.7, 1.0);\n"
    "    FragColor = vec4(col, 1.0);\n"
    "}\n";

/* ---- 光环着色器：TRIANGLE_STRIP 环面，smoothstep 边缘淡出 + 脉动 ---- */
static const char* halo_vs_src =
    "#version 330 core\n"
    "layout(location = 0) in vec3 aPos;\n"
    "layout(location = 1) in float aT;\n"   /* 0=内 1=外 */
    "uniform mat4 uMVP;\n"
    "out float vT;\n"
    "void main() {\n"
    "    vT = aT;\n"
    "    gl_Position = uMVP * vec4(aPos, 1.0);\n"
    "}\n";

static const char* halo_fs_src =
    "#version 330 core\n"
    "in float vT;\n"
    "uniform float uTime;\n"
    "out vec4 FragColor;\n"
    "void main() {\n"
    "    /* 内外缘都淡出，中间最亮 */\n"
    "    float edge = smoothstep(0.0, 0.3, vT) * (1.0 - smoothstep(0.7, 1.0, vT));\n"
    "    float pulse = 0.6 + 0.4 * sin(uTime * 2.5);\n"
    "    vec3 col = vec3(0.30, 0.80, 1.00);\n"  /* 科技青蓝 */
    "    FragColor = vec4(col, edge * pulse * 0.6);\n"
    "}\n";

/* ---- Mesh builder（带索引的三角网格） ---- */
typedef struct {
    float *verts; /* pos(3) normal(3) color(3) */
    unsigned int *indices;
    int v_count, v_cap;
    int i_count, i_cap;
} Mesh;

static void mesh_init(Mesh *m) {
    m->v_cap = 2048;
    m->i_cap = 4096;
    m->verts = (float*)malloc(m->v_cap * 9 * sizeof(float));
    m->indices = (unsigned int*)malloc(m->i_cap * sizeof(unsigned int));
    m->v_count = 0;
    m->i_count = 0;
}

static void mesh_free(Mesh *m) {
    free(m->verts);
    free(m->indices);
}

static int mesh_push_vertex(Mesh *m, float x, float y, float z,
                            float nx, float ny, float nz,
                            float r, float g, float b) {
    if (m->v_count >= m->v_cap) {
        m->v_cap *= 2;
        m->verts = (float*)realloc(m->verts, m->v_cap * 9 * sizeof(float));
    }
    int idx = m->v_count;
    float *v = &m->verts[idx * 9];
    v[0] = x;  v[1] = y;  v[2] = z;
    v[3] = nx; v[4] = ny; v[5] = nz;
    v[6] = r;  v[7] = g;  v[8] = b;
    m->v_count++;
    return idx;
}

static void mesh_push_tri(Mesh *m, int a, int b, int c) {
    if (m->i_count + 3 > m->i_cap) {
        m->i_cap *= 2;
        m->indices = (unsigned int*)realloc(m->indices, m->i_cap * sizeof(unsigned int));
    }
    m->indices[m->i_count++] = a;
    m->indices[m->i_count++] = b;
    m->indices[m->i_count++] = c;
}

static void mesh_transform_range(Mesh *m, int start, mat4x4 T) {
    for (int i = start; i < m->v_count; i++) {
        float *v = &m->verts[i * 9];
        vec4 p4 = {v[0], v[1], v[2], 1.0f};
        vec4 r4;
        mat4x4_mul_vec4(r4, T, p4);
        v[0] = r4[0]; v[1] = r4[1]; v[2] = r4[2];

        vec4 n4 = {v[3], v[4], v[5], 0.0f};
        mat4x4_mul_vec4(r4, T, n4);
        v[3] = r4[0]; v[4] = r4[1]; v[5] = r4[2];
    }
}

static void mesh_add_box(Mesh *m, float w, float h, float d,
                         float r, float g, float b, mat4x4 T) {
    float x = w * 0.5f, y = h * 0.5f, z = d * 0.5f;
    int base = m->v_count;

    struct { float p[4][3]; float n[3]; } faces[6] = {
        { /* 前 +Z */ {{-x,-y,z},{x,-y,z},{x,y,z},{-x,y,z}}, {0,0,1} },
        { /* 后 -Z */ {{x,-y,-z},{-x,-y,-z},{-x,y,-z},{x,y,-z}}, {0,0,-1} },
        { /* 右 +X */ {{x,-y,z},{x,-y,-z},{x,y,-z},{x,y,z}}, {1,0,0} },
        { /* 左 -X */ {{-x,-y,-z},{-x,-y,z},{-x,y,z},{-x,y,-z}}, {-1,0,0} },
        { /* 顶 +Y */ {{-x,y,z},{x,y,z},{x,y,-z},{-x,y,-z}}, {0,1,0} },
        { /* 底 -Y */ {{-x,-y,-z},{x,-y,-z},{x,-y,z},{-x,-y,z}}, {0,-1,0} },
    };

    for (int f = 0; f < 6; f++) {
        int idx = m->v_count;
        for (int v = 0; v < 4; v++) {
            mesh_push_vertex(m,
                faces[f].p[v][0], faces[f].p[v][1], faces[f].p[v][2],
                faces[f].n[0], faces[f].n[1], faces[f].n[2],
                r, g, b);
        }
        mesh_push_tri(m, idx, idx + 1, idx + 2);
        mesh_push_tri(m, idx, idx + 2, idx + 3);
    }

    mesh_transform_range(m, base, T);
}

static void mesh_add_cylinder(Mesh *m, float radius, float height, int segments,
                              float r, float g, float b, mat4x4 T) {
    int base = m->v_count;
    float hh = height * 0.5f;

    int bottom_center = mesh_push_vertex(m, 0.0f, -hh, 0.0f, 0.0f, -1.0f, 0.0f, r, g, b);
    int top_center    = mesh_push_vertex(m, 0.0f,  hh, 0.0f, 0.0f,  1.0f, 0.0f, r, g, b);

    int *bottom_circ = (int*)malloc(segments * sizeof(int));
    int *top_circ    = (int*)malloc(segments * sizeof(int));
    int *side_bot    = (int*)malloc(segments * sizeof(int));
    int *side_top    = (int*)malloc(segments * sizeof(int));

    for (int i = 0; i < segments; i++) {
        float ang = TAU * i / segments;
        float x = cosf(ang) * radius;
        float z = sinf(ang) * radius;
        bottom_circ[i] = mesh_push_vertex(m, x, -hh, z, 0.0f, -1.0f, 0.0f, r, g, b);

        float nx = x, nz = z;
        float len = sqrtf(nx * nx + nz * nz);
        if (len > 0.0001f) { nx /= len; nz /= len; }
        side_bot[i] = mesh_push_vertex(m, x, -hh, z, nx, 0.0f, nz, r, g, b);
    }

    for (int i = 0; i < segments; i++) {
        float ang = TAU * i / segments;
        float x = cosf(ang) * radius;
        float z = sinf(ang) * radius;
        top_circ[i] = mesh_push_vertex(m, x, hh, z, 0.0f, 1.0f, 0.0f, r, g, b);

        float nx = x, nz = z;
        float len = sqrtf(nx * nx + nz * nz);
        if (len > 0.0001f) { nx /= len; nz /= len; }
        side_top[i] = mesh_push_vertex(m, x, hh, z, nx, 0.0f, nz, r, g, b);
    }

    for (int i = 0; i < segments; i++) {
        int next = (i + 1) % segments;
        mesh_push_tri(m, bottom_center, bottom_circ[next], bottom_circ[i]);
        mesh_push_tri(m, top_center, top_circ[i], top_circ[next]);
        mesh_push_tri(m, side_bot[i], side_bot[next], side_top[i]);
        mesh_push_tri(m, side_bot[next], side_top[next], side_top[i]);
    }

    free(bottom_circ); free(top_circ); free(side_bot); free(side_top);
    mesh_transform_range(m, base, T);
}

static void mesh_add_slope(Mesh *m, float r, float g, float b, mat4x4 T) {
    int base = m->v_count;
    vec3 v0 = {-1.0f, 0.7f, -1.6f};
    vec3 v1 = { 1.0f, 0.7f, -1.6f};
    vec3 v2 = { 1.0f, 1.0f, -2.1f};
    vec3 v3 = {-1.0f, 1.0f, -2.1f};

    vec3 e1, e2, n;
    vec3_sub(e1, v1, v0);
    vec3_sub(e2, v2, v0);
    vec3_mul_cross(n, e1, e2);
    vec3_norm(n, n);

    mesh_push_vertex(m, v0[0], v0[1], v0[2], n[0], n[1], n[2], r, g, b);
    mesh_push_vertex(m, v1[0], v1[1], v1[2], n[0], n[1], n[2], r, g, b);
    mesh_push_vertex(m, v2[0], v2[1], v2[2], n[0], n[1], n[2], r, g, b);
    mesh_push_vertex(m, v0[0], v0[1], v0[2], n[0], n[1], n[2], r, g, b);
    mesh_push_vertex(m, v2[0], v2[1], v2[2], n[0], n[1], n[2], r, g, b);
    mesh_push_vertex(m, v3[0], v3[1], v3[2], n[0], n[1], n[2], r, g, b);

    mesh_push_tri(m, base, base + 1, base + 2);
    mesh_push_tri(m, base + 3, base + 4, base + 5);
    mesh_transform_range(m, base, T);
}

static void build_tank(Mesh *m) {
    mat4x4 T;

    /* 车身 */
    mat4x4_identity(T);
    mat4x4_translate_in_place(T, 0.0f, 0.4f, 0.0f);
    mesh_add_box(m, 2.0f, 0.6f, 3.2f, 0.22f, 0.28f, 0.22f, T);

    /* 前装甲坡面 */
    mat4x4_identity(T);
    mesh_add_slope(m, 0.22f, 0.28f, 0.22f, T);

    /* 履带 */
    mat4x4_identity(T);
    mat4x4_translate_in_place(T, -1.05f, 0.28f, 0.0f);
    mesh_add_box(m, 0.35f, 0.55f, 3.6f, 0.13f, 0.13f, 0.13f, T);

    mat4x4_identity(T);
    mat4x4_translate_in_place(T, 1.05f, 0.28f, 0.0f);
    mesh_add_box(m, 0.35f, 0.55f, 3.6f, 0.13f, 0.13f, 0.13f, T);

    /* 负重轮 */
    float wheel_z[5] = {-1.2f, -0.6f, 0.0f, 0.6f, 1.2f};
    for (int i = 0; i < 5; i++) {
        mat4x4_identity(T);
        mat4x4_translate_in_place(T, -1.05f, 0.22f, wheel_z[i]);
        mat4x4_rotate_X(T, T, 3.14159f / 2.0f);
        mesh_add_cylinder(m, 0.22f, 0.1f, 12, 0.13f, 0.13f, 0.13f, T);

        mat4x4_identity(T);
        mat4x4_translate_in_place(T, 1.05f, 0.22f, wheel_z[i]);
        mat4x4_rotate_X(T, T, 3.14159f / 2.0f);
        mesh_add_cylinder(m, 0.22f, 0.1f, 12, 0.13f, 0.13f, 0.13f, T);
    }

    /* 炮塔座（近似圆台用圆柱） */
    mat4x4_identity(T);
    mat4x4_translate_in_place(T, 0.0f, 0.95f, 0.0f);
    mesh_add_cylinder(m, 0.7f, 0.35f, 16, 0.20f, 0.26f, 0.20f, T);

    /* 炮塔顶 */
    mat4x4_identity(T);
    mat4x4_translate_in_place(T, 0.0f, 1.32f, -0.1f);
    mesh_add_box(m, 0.9f, 0.4f, 1.3f, 0.20f, 0.26f, 0.20f, T);

    /* 炮管 */
    mat4x4_identity(T);
    mat4x4_translate_in_place(T, 0.0f, 1.32f, -1.65f);
    mat4x4_rotate_X(T, T, 3.14159f / 2.0f);
    mesh_add_cylinder(m, 0.09f, 2.0f, 12, 0.10f, 0.10f, 0.10f, T);

    /* 炮口制退器 */
    mat4x4_identity(T);
    mat4x4_translate_in_place(T, 0.0f, 1.32f, -2.7f);
    mat4x4_rotate_X(T, T, 3.14159f / 2.0f);
    mesh_add_cylinder(m, 0.12f, 0.15f, 12, 0.10f, 0.10f, 0.10f, T);

    /* 舱盖 */
    mat4x4_identity(T);
    mat4x4_translate_in_place(T, 0.2f, 1.55f, 0.2f);
    mesh_add_cylinder(m, 0.12f, 0.08f, 12, 0.16f, 0.16f, 0.16f, T);

    /* 指挥舱盖 */
    mat4x4_identity(T);
    mat4x4_translate_in_place(T, -0.25f, 1.56f, -0.3f);
    mesh_add_cylinder(m, 0.15f, 0.06f, 12, 0.16f, 0.16f, 0.16f, T);
}

/* ---- 构建实心地面平面（带径向渐变顶点色，替换原来的线段网格） ---- */
static void build_ground_plane(Mesh *m, float halfSize)
{
    /* 20×20 细分网格，让顶点着色器波动产生平滑起伏（4 顶点无法体现波动） */
    const int N = 20;
    int base = m->v_count;

    /* 中心色 (亮科技青蓝) 和 边缘色 (中蓝)，作为顶点基础色；
       片段着色器会再叠加紫粉渐变和棋盘亮斑 */
    float cCenter[3] = {0.35f, 0.62f, 0.80f};
    float cEdge[3]   = {0.10f, 0.22f, 0.38f};

    /* 生成 (N+1)×(N+1) 顶点网格 */
    for (int iz = 0; iz <= N; iz++) {
        for (int ix = 0; ix <= N; ix++) {
            float x = -halfSize + (2.0f * halfSize) * ix / N;
            float z = -halfSize + (2.0f * halfSize) * iz / N;
            float dist = sqrtf(x * x + z * z) / (halfSize * 1.4142f);
            if (dist > 1.0f) dist = 1.0f;
            float t = dist;
            float r = cCenter[0] * (1.0f - t) + cEdge[0] * t;
            float g = cCenter[1] * (1.0f - t) + cEdge[1] * t;
            float b = cCenter[2] * (1.0f - t) + cEdge[2] * t;
            /* normal=(0,1,0) 朝上（地面走自发光，normal 实际不用，仅保留 mesh 布局）；
               稍微下沉避免和坦克履带底面 z-fighting */
            mesh_push_vertex(m, x, -0.01f, z, 0.0f, 1.0f, 0.0f, r, g, b);
        }
    }

    /* 每个网格单元拆成两个三角形 */
    for (int iz = 0; iz < N; iz++) {
        for (int ix = 0; ix < N; ix++) {
            int i00 = base + iz * (N + 1) + ix;
            int i10 = i00 + 1;
            int i01 = i00 + (N + 1);
            int i11 = i01 + 1;
            mesh_push_tri(m, i00, i10, i11);
            mesh_push_tri(m, i00, i11, i01);
        }
    }
}

/* ---- 上传到 GPU ---- */
static void upload_mesh(GLuint *vao, GLuint *vbo, GLuint *ebo, Mesh *m) {
    glGenVertexArrays(1, vao);
    glGenBuffers(1, vbo);
    glGenBuffers(1, ebo);

    glBindVertexArray(*vao);
    glBindBuffer(GL_ARRAY_BUFFER, *vbo);
    glBufferData(GL_ARRAY_BUFFER, m->v_count * 9 * sizeof(float), m->verts, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, *ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, m->i_count * sizeof(unsigned int), m->indices, GL_STATIC_DRAW);

    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 9 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 9 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, 9 * sizeof(float), (void*)(6 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glBindVertexArray(0);
}

/* ---- 着色器辅助 ---- */
static GLuint compile_shader(GLenum type, const char* src)
{
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(sh, sizeof(log), NULL, log);
        SDL_Log("Menu3D shader compile error: %s", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

static GLuint link_program(GLuint vs, GLuint fs)
{
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetProgramInfoLog(prog, sizeof(log), NULL, log);
        SDL_Log("Menu3D program link error: %s", log);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

/* ---- 模块全局状态 ---- */
static GLuint g_prog = 0;
static GLint g_loc_mvp = -1;
static GLint g_loc_norm = -1;
static GLint g_loc_light = -1;
static GLint g_loc_amb = -1;

static GLuint g_tank_vao = 0, g_tank_vbo = 0, g_tank_ebo = 0;
static int g_tank_i_count = 0;
static GLuint g_ground_vao = 0, g_ground_vbo = 0, g_ground_ebo = 0;
static int g_ground_i_count = 0;

/* 地面独立 program（带 uTime 波动 + 自发光渐变，不走光照） */
static GLuint g_ground_prog = 0;
static GLint  g_ground_loc_mvp = -1;
static GLint  g_ground_loc_time = -1;

/* 光环：TRIANGLE_STRIP 环面，半透明加性混合 */
static GLuint g_halo_vao = 0, g_halo_vbo = 0;
static int g_halo_v_count = 0;
static GLuint g_halo_prog = 0;
static GLint  g_halo_loc_mvp = -1;
static GLint  g_halo_loc_time = -1;
static float g_halo_angle = 0.0f;   /* 光环自转角度 */

/* 全局时间（秒），驱动所有 uTime 着色器动画 */
static float g_time = 0.0f;

/* ---- 构建光环：TRIANGLE_STRIP 环面（annulus），替代 GL_LINE_LOOP
 *   环面在 XZ 平面（y=0），内半径 R_in，外半径 R_out，N 段
 *   顶点属性：pos(3) + t(1)（t=0 内缘，t=1 外缘） ---- */
static void build_halo_ring(float rIn, float rOut, int segments)
{
    /* 2*segments 个顶点（每段内/外两个），TRIANGLE_STRIP 直接绘制 */
    int vCount = segments * 2;
    float *verts = (float*)malloc(vCount * 4 * sizeof(float));
    for (int i = 0; i < segments; i++) {
        float ang = (float)i / segments * TAU;
        float cx = cosf(ang), sz = sinf(ang);
        /* 内点 (t=0) */
        verts[(i * 2 + 0) * 4 + 0] = cx * rIn;
        verts[(i * 2 + 0) * 4 + 1] = 0.0f;
        verts[(i * 2 + 0) * 4 + 2] = sz * rIn;
        verts[(i * 2 + 0) * 4 + 3] = 0.0f;
        /* 外点 (t=1) */
        verts[(i * 2 + 1) * 4 + 0] = cx * rOut;
        verts[(i * 2 + 1) * 4 + 1] = 0.0f;
        verts[(i * 2 + 1) * 4 + 2] = sz * rOut;
        verts[(i * 2 + 1) * 4 + 3] = 1.0f;
    }
    glGenVertexArrays(1, &g_halo_vao);
    glGenBuffers(1, &g_halo_vbo);
    glBindVertexArray(g_halo_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_halo_vbo);
    glBufferData(GL_ARRAY_BUFFER, vCount * 4 * sizeof(float), verts, GL_STATIC_DRAW);
    /* pos */
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    /* t */
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);
    g_halo_v_count = vCount;
    free(verts);
}

/* 轨道相机参数：水平偏航 + 垂直俯仰 + 距离缩放，支持鼠标拖动/滚轮交互 */
static float g_cam_yaw    = 0.0f;   /* 水平旋转角(弧度)，未拖动时自动公转 */
static float g_cam_pitch  = 0.624f; /* 俯仰角(弧度)，约 35.7° 对应初始视高 3.8/6.5 */
static float g_cam_radius = 5.5f;   /* 相机到目标距离，滚轮缩放（独立页面更靠近坦克） */
static bool  g_cam_dragging = false; /* 鼠标拖动期间暂停自动公转 */
static float g_tank_angle = 0.0f;

/* 离屏渲染目标 */
static GLuint g_fbo = 0;
static GLuint g_glTex = 0;       /* 自有的 GL 纹理，作为 FBO 颜色附件 */
static GLuint g_depthRBO = 0;
static int g_texW = 1280;
static int g_texH = 720;

/* SDL 纹理：通过 glReadPixels + SDL_UpdateTexture 从 FBO 拷贝数据 */
static SDL_Texture* g_sdlTex = NULL;
static unsigned char* g_pixelBuf = NULL;  /* CPU 中转像素缓冲 */

/* 独立的 GL 上下文，用于隔离 Menu3D 的 GL 状态，避免破坏 SDL_Renderer
   (opengl 后端) 的内部 drawstate 缓存。所有 Menu3D 的 GL 对象都创建在
   g_menuCtx 中；SDL_Renderer 使用 g_mainCtx。两者通过 glReadPixels +
   SDL_UpdateTexture 经 CPU 传递像素，无需共享 GL 对象。 */
static SDL_Window*   g_window  = NULL;
static SDL_GLContext g_mainCtx = NULL;  /* SDL_Renderer 拥有的上下文 */
static SDL_GLContext g_menuCtx = NULL;  /* Menu3D 专用的隔离上下文 */

/* ---- 初始化 ---- */
int Menu3D_Init(SDL_Renderer* renderer)
{
    if (!renderer) return -1;

    g_window = SDL_GetRenderWindow(renderer);
    if (!g_window) {
        SDL_Log("Menu3D: SDL_GetRenderWindow failed: %s", SDL_GetError());
        return -1;
    }

    /* 保存 SDL_Renderer (opengl 后端) 已建立并设为 current 的 GL 上下文。
       之后所有 Menu3D 的 GL 调用都切换到 g_menuCtx 上执行，g_mainCtx 的
       实际 GL 状态从不被触碰，因此 SDL 的 drawstate 缓存始终保持一致，
       不再出现黑屏。WGL 下同一像素格式的扩展函数指针跨上下文通用，
       故 mini_gl_init() 在 g_mainCtx 上加载的指针对 g_menuCtx 同样有效。 */
    g_mainCtx = SDL_GL_GetCurrentContext();
    if (!g_mainCtx) {
        SDL_Log("Menu3D: no current GL context from SDL_Renderer");
        return -1;
    }

    g_menuCtx = SDL_GL_CreateContext(g_window);
    if (!g_menuCtx) {
        SDL_Log("Menu3D: SDL_GL_CreateContext failed: %s", SDL_GetError());
        return -1;
    }
    if (!SDL_GL_MakeCurrent(g_window, g_menuCtx)) {
        SDL_Log("Menu3D: MakeCurrent(menuCtx) failed: %s", SDL_GetError());
        SDL_GL_DestroyContext(g_menuCtx);
        g_menuCtx = NULL;
        return -1;
    }

    /* —— 以下 GL 对象均创建在 g_menuCtx 中，与 g_mainCtx 完全隔离 —— */

    /* 自有的 GL 纹理作为 FBO 颜色附件 */
    glGenTextures(1, &g_glTex);
    glBindTexture(GL_TEXTURE_2D, g_glTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, g_texW, g_texH, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);

    /* 深度缓冲 */
    glGenRenderbuffers(1, &g_depthRBO);
    glBindRenderbuffer(GL_RENDERBUFFER, g_depthRBO);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, g_texW, g_texH);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);

    /* FBO（g_menuCtx 是全新上下文，默认 FBO 绑定为 0，无需保存/恢复） */
    glGenFramebuffers(1, &g_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_glTex, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, g_depthRBO);
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        SDL_Log("Menu3D: FBO incomplete: 0x%x", status);
        Menu3D_Cleanup();
        return -1;
    }

    /* 编译着色器 */
    GLuint vs = compile_shader(GL_VERTEX_SHADER, vs_src);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fs_src);
    if (!vs || !fs) {
        Menu3D_Cleanup();
        return -1;
    }
    g_prog = link_program(vs, fs);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!g_prog) {
        Menu3D_Cleanup();
        return -1;
    }
    g_loc_mvp   = glGetUniformLocation(g_prog, "uMVP");
    g_loc_norm  = glGetUniformLocation(g_prog, "uNormalMat");
    g_loc_light = glGetUniformLocation(g_prog, "uLightDir");
    g_loc_amb   = glGetUniformLocation(g_prog, "uAmbient");

    /* 地面独立 program（带 uTime 波动 + 自发光渐变） */
    {
        GLuint gvs = compile_shader(GL_VERTEX_SHADER, ground_vs_src);
        GLuint gfs = compile_shader(GL_FRAGMENT_SHADER, ground_fs_src);
        if (!gvs || !gfs) { Menu3D_Cleanup(); return -1; }
        g_ground_prog = link_program(gvs, gfs);
        glDeleteShader(gvs);
        glDeleteShader(gfs);
        if (!g_ground_prog) { Menu3D_Cleanup(); return -1; }
        g_ground_loc_mvp  = glGetUniformLocation(g_ground_prog, "uMVP");
        g_ground_loc_time = glGetUniformLocation(g_ground_prog, "uTime");
    }

    /* 光环 program */
    {
        GLuint hvs = compile_shader(GL_VERTEX_SHADER, halo_vs_src);
        GLuint hfs = compile_shader(GL_FRAGMENT_SHADER, halo_fs_src);
        if (!hvs || !hfs) { Menu3D_Cleanup(); return -1; }
        g_halo_prog = link_program(hvs, hfs);
        glDeleteShader(hvs);
        glDeleteShader(hfs);
        if (!g_halo_prog) { Menu3D_Cleanup(); return -1; }
        g_halo_loc_mvp  = glGetUniformLocation(g_halo_prog, "uMVP");
        g_halo_loc_time = glGetUniformLocation(g_halo_prog, "uTime");
    }

    /* 构建并上传坦克网格 */
    Mesh tank;
    mesh_init(&tank);
    build_tank(&tank);
    upload_mesh(&g_tank_vao, &g_tank_vbo, &g_tank_ebo, &tank);
    g_tank_i_count = tank.i_count;
    SDL_Log("Menu3D: tank mesh %d vertices, %d indices", tank.v_count, tank.i_count);
    mesh_free(&tank);

    /* 构建并上传实心地面平面（20×20 网格，让顶点波动生效） */
    Mesh ground;
    mesh_init(&ground);
    build_ground_plane(&ground, 15.0f);
    upload_mesh(&g_ground_vao, &g_ground_vbo, &g_ground_ebo, &ground);
    g_ground_i_count = ground.i_count;
    SDL_Log("Menu3D: ground plane %d vertices, %d indices", ground.v_count, ground.i_count);
    mesh_free(&ground);

    /* 光环环面：内 1.8 外 2.3，64 段（坦克头顶科技光环） */
    build_halo_ring(1.8f, 2.3f, 64);

    g_cam_yaw = 0.0f;
    g_cam_pitch = 0.55f;  /* 约 31.5°，天空与地面均可见，方板边缘进入视野 */
    g_cam_radius = 7.0f;  /* 独立全屏 3D 页：更靠近坦克，让模型占满画面 */
    g_cam_dragging = false;
    g_tank_angle = 0.0f;

    /* —— 切回 g_mainCtx，在其上创建 SDL_Texture 与像素缓冲
       （SDL_Texture 内部的 GL 纹理必须归属 SDL_Renderer 的上下文）—— */
    if (!SDL_GL_MakeCurrent(g_window, g_mainCtx)) {
        SDL_Log("Menu3D: MakeCurrent(mainCtx) failed: %s", SDL_GetError());
        Menu3D_Cleanup();
        return -1;
    }

    /* STREAMING SDL 纹理，ARGB8888 匹配 GL_BGRA + GL_UNSIGNED_BYTE 回读字节序 */
    g_sdlTex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
                                  SDL_TEXTUREACCESS_STREAMING, g_texW, g_texH);
    if (!g_sdlTex) {
        SDL_Log("Menu3D: Failed to create SDL texture: %s", SDL_GetError());
        Menu3D_Cleanup();
        return -1;
    }
    SDL_SetTextureScaleMode(g_sdlTex, SDL_SCALEMODE_LINEAR);

    /* CPU 中转像素缓冲（4 字节/像素） */
    g_pixelBuf = (unsigned char*)malloc((size_t)g_texW * g_texH * 4);
    if (!g_pixelBuf) {
        SDL_Log("Menu3D: Failed to allocate pixel buffer");
        Menu3D_Cleanup();
        return -1;
    }

    SDL_Log("Menu3D: initialized with dedicated GL context (main=%p menu=%p)",
            (void*)g_mainCtx, (void*)g_menuCtx);
    return 0;
}

void Menu3D_Cleanup(void)
{
    /* GL 对象必须在使用它们的 g_menuCtx 上删除 */
    if (g_menuCtx && g_window) {
        SDL_GL_MakeCurrent(g_window, g_menuCtx);
    }

    if (g_fbo) { glDeleteFramebuffers(1, &g_fbo); g_fbo = 0; }
    if (g_glTex) { glDeleteTextures(1, &g_glTex); g_glTex = 0; }
    if (g_depthRBO) { glDeleteRenderbuffers(1, &g_depthRBO); g_depthRBO = 0; }

    if (g_tank_vao) {
        glDeleteVertexArrays(1, &g_tank_vao);
        glDeleteBuffers(1, &g_tank_vbo);
        glDeleteBuffers(1, &g_tank_ebo);
        g_tank_vao = g_tank_vbo = g_tank_ebo = 0;
    }
    if (g_ground_vao) {
        glDeleteVertexArrays(1, &g_ground_vao);
        glDeleteBuffers(1, &g_ground_vbo);
        glDeleteBuffers(1, &g_ground_ebo);
        g_ground_vao = g_ground_vbo = g_ground_ebo = 0;
    }
    if (g_halo_vao) {
        glDeleteVertexArrays(1, &g_halo_vao);
        glDeleteBuffers(1, &g_halo_vbo);
        g_halo_vao = g_halo_vbo = 0;
    }
    if (g_prog) { glDeleteProgram(g_prog); g_prog = 0; }
    if (g_ground_prog) { glDeleteProgram(g_ground_prog); g_ground_prog = 0; }
    if (g_halo_prog) { glDeleteProgram(g_halo_prog); g_halo_prog = 0; }

    /* 销毁 Menu3D 专用上下文，恢复 SDL_Renderer 的 g_mainCtx 为 current */
    if (g_menuCtx) {
        if (g_window && g_mainCtx) SDL_GL_MakeCurrent(g_window, g_mainCtx);
        SDL_GL_DestroyContext(g_menuCtx);
        g_menuCtx = NULL;
    }

    /* SDL_Texture / 像素缓冲属于 g_mainCtx / CPU */
    if (g_pixelBuf) { free(g_pixelBuf); g_pixelBuf = NULL; }
    if (g_sdlTex) { SDL_DestroyTexture(g_sdlTex); g_sdlTex = NULL; }
}

void Menu3D_Update(float dt)
{
    /* 全局时间始终累加（拖动时地面/光环动画也不停，只暂停相机和坦克自转） */
    g_time += dt;
    g_halo_angle += dt * 0.8f;   /* 光环自转，较慢 */

    /* 拖动期间暂停相机公转与坦克自转，使地面与坦克保持相对静止 */
    if (!g_cam_dragging) {
        g_cam_yaw    += dt * 0.4f;
        g_tank_angle += dt * 0.25f;
    }
}

void Menu3D_MouseButton(bool pressed)
{
    g_cam_dragging = pressed;
}

void Menu3D_MouseDrag(float dx, float dy)
{
    if (!g_cam_dragging) return;
    /* 水平拖动 dx → 偏航；垂直拖动 dy → 俯仰。
       SDL 坐标系原点在左上，dy>0 表示鼠标向下移：
       dy > 0 (鼠标下拖) → pitch 增大 → eye 变高 → 俯视坦克 ✓
       dy < 0 (鼠标上拖) → pitch 减小 → eye 变低 → 平视坦克 ✓ */
    g_cam_yaw   += dx * 0.01f;
    g_cam_pitch += dy * 0.01f;
    if (g_cam_pitch < 0.15f) g_cam_pitch = 0.15f;  /* 避免贴近地面 */
    if (g_cam_pitch > 1.40f) g_cam_pitch = 1.40f;  /* 避免正顶俯视奇异性 */
}

void Menu3D_MouseWheel(float y)
{
    /* 滚轮向上(y>0) → 放大 → 减小相机距离。
       全屏页允许更近/更广的缩放范围，坦克可以占满整个画面。 */
    g_cam_radius -= y * 0.5f;
    if (g_cam_radius < 1.8f)  g_cam_radius = 1.8f;
    if (g_cam_radius > 14.0f) g_cam_radius = 14.0f;
}

/* 计算 3x3 normal matrix = transpose(inverse(mat3(mv))) */
static void compute_normal_matrix_from_mv(mat4x4 mv, float out9[9])
{
    /* 只对 3x3 左上角求逆转置，简单起见我们用伴随矩阵法 */
    float a = mv[0][0], b = mv[0][1], c = mv[0][2];
    float d = mv[1][0], e = mv[1][1], f = mv[1][2];
    float g = mv[2][0], h = mv[2][1], i = mv[2][2];

    float det = a*(e*i - f*h) - b*(d*i - f*g) + c*(d*h - e*g);
    if (det < 1e-8f && det > -1e-8f) det = 1.0f;
    float invDet = 1.0f / det;

    /* 逆 = adj / det,  转置逆 = 逆^T = 伴随矩阵元素位置调换 / det
       直接计算 out9 = transpose(inverse(3x3)) */
    float inv[9];
    inv[0] =  (e*i - f*h) * invDet;
    inv[1] = -(b*i - c*h) * invDet;
    inv[2] =  (b*f - c*e) * invDet;
    inv[3] = -(d*i - f*g) * invDet;
    inv[4] =  (a*i - c*g) * invDet;
    inv[5] = -(a*f - c*d) * invDet;
    inv[6] =  (d*h - e*g) * invDet;
    inv[7] = -(a*h - b*g) * invDet;
    inv[8] =  (a*e - b*d) * invDet;

    /* 转置 */
    out9[0] = inv[0]; out9[1] = inv[3]; out9[2] = inv[6];
    out9[3] = inv[1]; out9[4] = inv[4]; out9[5] = inv[7];
    out9[6] = inv[2]; out9[7] = inv[5]; out9[8] = inv[8];
}

/* 渲染 3D 场景到离屏 FBO，通过 glReadPixels 回读后更新 SDL 纹理。
   全程在 g_menuCtx 上执行；g_mainCtx 的 GL 状态不被触碰。 */
SDL_Texture* Menu3D_Render(SDL_Renderer* renderer)
{
    (void)renderer;
    if (!g_sdlTex || !g_fbo || !g_prog || !g_pixelBuf || !g_menuCtx || !g_window)
        return NULL;

    /* 切换到 Menu3D 专用上下文渲染 3D 场景 */
    if (!SDL_GL_MakeCurrent(g_window, g_menuCtx)) {
        SDL_Log("Menu3D: MakeCurrent(menuCtx) render failed: %s", SDL_GetError());
        return NULL;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    /* 3D 展示独立页：渲染到 FBO 全尺寸 (1280×720)，坦克占满整个画面 */
    glViewport(0, 0, g_texW, g_texH);

    glEnable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_TRUE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    glClearColor(0.027f, 0.035f, 0.051f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    mat4x4 view, proj;
    /* 轨道相机：eye 绕 center（坦克几何中心）做球坐标公转。
       坦克模型最高点 y≈1.62，最低点 y≈0.01，几何中心约 y=0.85。
       将 center 提到 y=0.95，炮塔在视觉中心，旋转时坦克不偏出。 */
    float cp = cosf(g_cam_pitch);
    vec3 center = {0.0f, 0.95f, 0.0f};
    vec3 eye = {center[0] + cp * cosf(g_cam_yaw) * g_cam_radius,
                center[1] + sinf(g_cam_pitch) * g_cam_radius,
                center[2] + cp * sinf(g_cam_yaw) * g_cam_radius};
    vec3 up = {0.0f, 1.0f, 0.0f};
    mat4x4_look_at(view, eye, center, up);
    /* 全屏宽高比 + 更大 FOV (55°)，让坦克更占画面 */
    mat4x4_perspective(proj, 55.0f * 3.14159f / 180.0f,
                       (float)g_texW / (float)g_texH, 0.1f, 100.0f);
    /* FBO 原点在左下，glReadPixels 也从左下回读；
       翻转投影 Y 轴使回读后的像素行序与 SDL（左上为原点）一致 */
    proj[1][0] *= -1.0f; proj[1][1] *= -1.0f; proj[1][2] *= -1.0f; proj[1][3] *= -1.0f;

    /* ===== 不透明 pass：地面（ground_prog，自发光 + uTime 波动） ===== */
    {
        glUseProgram(g_ground_prog);
        glUniform1f(g_ground_loc_time, g_time);
        mat4x4 model, mv, mvp;
        mat4x4_identity(model);
        mat4x4_mul(mv, view, model);
        mat4x4_mul(mvp, proj, mv);
        glUniformMatrix4fv(g_ground_loc_mvp, 1, GL_FALSE, &mvp[0][0]);
        glBindVertexArray(g_ground_vao);
        glDrawElements(GL_TRIANGLES, g_ground_i_count, GL_UNSIGNED_INT, (void*)0);
    }

    /* ===== 不透明 pass：坦克（g_prog，带光照） ===== */
    {
        glUseProgram(g_prog);
        glUniform3f(g_loc_light, 0.35f, -0.75f, -0.55f);
        mat4x4 model, mv, mvp;
        mat4x4_identity(model);
        mat4x4_rotate_Y(model, model, g_tank_angle);
        mat4x4_mul(mv, view, model);
        mat4x4_mul(mvp, proj, mv);
        glUniformMatrix4fv(g_loc_mvp, 1, GL_FALSE, &mvp[0][0]);
        float norm3[9];
        compute_normal_matrix_from_mv(mv, norm3);
        glUniformMatrix3fv(g_loc_norm, 1, GL_FALSE, norm3);
        glUniform3f(g_loc_amb, 0.18f, 0.20f, 0.22f);
        glBindVertexArray(g_tank_vao);
        glDrawElements(GL_TRIANGLES, g_tank_i_count, GL_UNSIGNED_INT, (void*)0);
    }

    /* ===== 半透明 pass：光环 + 粒子（加性混合，关深度写） =====
       Intel 核显对状态泄漏敏感，必须在此开启、在末尾严格复位 */
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);   /* 加性混合，发光感 */
    glDepthMask(GL_FALSE);               /* 半透明物体不写深度，避免互相遮挡 */

    /* 光环：坦克头顶（y=2.0），绕 Y 旋转 + 绕 X 倾斜 0.4 弧度，产生飞碟效果 */
    {
        glUseProgram(g_halo_prog);
        glUniform1f(g_halo_loc_time, g_time);
        mat4x4 model, m1, m2, mv, mvp;
        mat4x4_translate(m1, 0.0f, 2.0f, 0.0f);     /* 平移到头顶 */
        mat4x4_rotate_Y(m2, m1, g_halo_angle);       /* 绕世界 Y 旋转 */
        mat4x4_rotate_X(model, m2, 0.4f);             /* 绕 X 倾斜，让旋转可见 */
        mat4x4_mul(mv, view, model);
        mat4x4_mul(mvp, proj, mv);
        glUniformMatrix4fv(g_halo_loc_mvp, 1, GL_FALSE, &mvp[0][0]);
        glBindVertexArray(g_halo_vao);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, g_halo_v_count);
    }

    /* ===== 状态复位（切回 g_mainCtx 前必须清理 GL 状态） ===== */
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glBindVertexArray(0);
    glUseProgram(0);

    /* 将 FBO 颜色缓冲回读到 CPU 缓冲 */
    glReadPixels(0, 0, g_texW, g_texH, GL_BGRA, GL_UNSIGNED_BYTE, g_pixelBuf);

    /* 切回 SDL_Renderer 的上下文，更新 SDL 纹理。
       返回后 SDL_Renderer 在 g_mainCtx 上继续 2D 绘制，状态未被破坏。 */
    if (!SDL_GL_MakeCurrent(g_window, g_mainCtx)) {
        SDL_Log("Menu3D: MakeCurrent(mainCtx) render failed: %s", SDL_GetError());
        return NULL;
    }
    SDL_UpdateTexture(g_sdlTex, NULL, g_pixelBuf, g_texW * 4);

    return g_sdlTex;
}

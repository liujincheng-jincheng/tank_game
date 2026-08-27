#ifndef MENU3D_H
#define MENU3D_H

#ifdef __cplusplus
extern "C" {
#endif

#include <SDL3/SDL.h>

/* 初始化 3D 主菜单渲染系统（创建离屏目标纹理和 FBO）
 * 必须在 SDL 创建 OpenGL 上下文并调用 mini_gl_init() 之后调用 */
int Menu3D_Init(SDL_Renderer* renderer);

/* 清理 3D 菜单资源 */
void Menu3D_Cleanup(void);

/* 每帧更新动画（dt 为秒） */
void Menu3D_Update(float dt);

/* 鼠标交互（仅菜单状态调用）：
 *   MouseButton — 左键按下=true 开始拖动(暂停自动公转)，释放=false
 *   MouseDrag   — 拖动像素增量，水平改偏航、垂直改俯仰
 *   MouseWheel  — 滚轮 y>0 放大、y<0 缩小 */
void Menu3D_MouseButton(bool pressed);
void Menu3D_MouseDrag(float dx, float dy);
void Menu3D_MouseWheel(float y);

/* 将 3D 场景渲染到内部 SDL_Texture 并返回；调用者用 SDL_Renderer 贴图后再绘制 UI */
SDL_Texture* Menu3D_Render(SDL_Renderer* renderer);

#ifdef __cplusplus
}
#endif

#endif /* MENU3D_H */

#ifndef MINI_GL_H
#define MINI_GL_H

/*
 * mini_gl.h - OpenGL 3.3 Core 函数加载器
 * 用 SDL_GL_GetProcAddress 手动加载现代 GL 函数，不需要 glad/glew
 * 只包含坦克菜单所需函数，按需扩展
 */

#ifdef __cplusplus
extern "C" {
#endif

#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>

/* ---- 函数指针类型定义 ---- */

/* 着色器 */
typedef GLuint (APIENTRY *PFN_glCreateShader)(GLenum);
typedef void (APIENTRY *PFN_glDeleteShader)(GLuint);
typedef void (APIENTRY *PFN_glShaderSource)(GLuint, GLsizei, const GLchar *const*, const GLint*);
typedef void (APIENTRY *PFN_glCompileShader)(GLuint);
typedef void (APIENTRY *PFN_glGetShaderiv)(GLuint, GLenum, GLint*);
typedef void (APIENTRY *PFN_glGetShaderInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*);

/* 程序 */
typedef GLuint (APIENTRY *PFN_glCreateProgram)(void);
typedef void (APIENTRY *PFN_glDeleteProgram)(GLuint);
typedef void (APIENTRY *PFN_glAttachShader)(GLuint, GLuint);
typedef void (APIENTRY *PFN_glLinkProgram)(GLuint);
typedef void (APIENTRY *PFN_glUseProgram)(GLuint);
typedef void (APIENTRY *PFN_glGetProgramiv)(GLuint, GLenum, GLint*);
typedef void (APIENTRY *PFN_glGetProgramInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*);
typedef GLint (APIENTRY *PFN_glGetAttribLocation)(GLuint, const GLchar*);
typedef GLint (APIENTRY *PFN_glGetUniformLocation)(GLuint, const GLchar*);

/* Uniform */
typedef void (APIENTRY *PFN_glUniformMatrix4fv)(GLint, GLsizei, GLboolean, const GLfloat*);
typedef void (APIENTRY *PFN_glUniformMatrix3fv)(GLint, GLsizei, GLboolean, const GLfloat*);
typedef void (APIENTRY *PFN_glUniform3f)(GLint, GLfloat, GLfloat, GLfloat);
typedef void (APIENTRY *PFN_glUniform1f)(GLint, GLfloat);
typedef void (APIENTRY *PFN_glUniform1i)(GLint, GLint);

/* OpenGL 1.1+ state helpers (not exported by opengl32.lib on Windows) */
typedef void (APIENTRY *PFN_miniglActiveTexture)(GLenum);
typedef void (APIENTRY *PFN_miniglBlendFuncSeparate)(GLenum, GLenum, GLenum, GLenum);
typedef void (APIENTRY *PFN_miniglBlendEquationSeparate)(GLenum, GLenum);

/* VAO / VBO */
typedef void (APIENTRY *PFN_glGenVertexArrays)(GLsizei, GLuint*);
typedef void (APIENTRY *PFN_glDeleteVertexArrays)(GLsizei, const GLuint*);
typedef void (APIENTRY *PFN_glBindVertexArray)(GLuint);
typedef void (APIENTRY *PFN_glGenBuffers)(GLsizei, GLuint*);
typedef void (APIENTRY *PFN_glDeleteBuffers)(GLsizei, const GLuint*);
typedef void (APIENTRY *PFN_glBindBuffer)(GLenum, GLuint);
typedef void (APIENTRY *PFN_glBufferData)(GLenum, GLsizeiptr, const void*, GLenum);
typedef void (APIENTRY *PFN_glEnableVertexAttribArray)(GLuint);
typedef void (APIENTRY *PFN_glDisableVertexAttribArray)(GLuint);
typedef void (APIENTRY *PFN_glVertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);

/* FBO */
typedef void (APIENTRY *PFN_glGenFramebuffers)(GLsizei, GLuint*);
typedef void (APIENTRY *PFN_glDeleteFramebuffers)(GLsizei, const GLuint*);
typedef void (APIENTRY *PFN_glBindFramebuffer)(GLenum, GLuint);
typedef void (APIENTRY *PFN_glFramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
typedef GLenum (APIENTRY *PFN_glCheckFramebufferStatus)(GLenum);

/* Renderbuffer */
typedef void (APIENTRY *PFN_glGenRenderbuffers)(GLsizei, GLuint*);
typedef void (APIENTRY *PFN_glDeleteRenderbuffers)(GLsizei, const GLuint*);
typedef void (APIENTRY *PFN_glBindRenderbuffer)(GLenum, GLuint);
typedef void (APIENTRY *PFN_glRenderbufferStorage)(GLenum, GLenum, GLsizei, GLsizei);
typedef void (APIENTRY *PFN_glFramebufferRenderbuffer)(GLenum, GLenum, GLenum, GLuint);

/* 绘制（glDrawArrays/glDrawElements 是 GL 1.1 函数，opengl32.lib 直接链接） */

/* ---- 全局函数指针 ---- */

/* 着色器 */
extern PFN_glCreateShader      glCreateShader;
extern PFN_glDeleteShader     glDeleteShader;
extern PFN_glShaderSource     glShaderSource;
extern PFN_glCompileShader    glCompileShader;
extern PFN_glGetShaderiv      glGetShaderiv;
extern PFN_glGetShaderInfoLog glGetShaderInfoLog;

/* 程序 */
extern PFN_glCreateProgram       glCreateProgram;
extern PFN_glDeleteProgram       glDeleteProgram;
extern PFN_glAttachShader        glAttachShader;
extern PFN_glLinkProgram         glLinkProgram;
extern PFN_glUseProgram          glUseProgram;
extern PFN_glGetProgramiv       glGetProgramiv;
extern PFN_glGetProgramInfoLog   glGetProgramInfoLog;
extern PFN_glGetAttribLocation   glGetAttribLocation;
extern PFN_glGetUniformLocation  glGetUniformLocation;

/* Uniform */
extern PFN_glUniformMatrix4fv glUniformMatrix4fv;
extern PFN_glUniformMatrix3fv glUniformMatrix3fv;
extern PFN_glUniform3f        glUniform3f;
extern PFN_glUniform1f         glUniform1f;
extern PFN_glUniform1i         glUniform1i;

/* OpenGL 1.1+ state helpers */
extern PFN_miniglActiveTexture      miniglActiveTexture;
extern PFN_miniglBlendFuncSeparate  miniglBlendFuncSeparate;
extern PFN_miniglBlendEquationSeparate miniglBlendEquationSeparate;

/* VAO / VBO */
extern PFN_glGenVertexArrays     glGenVertexArrays;
extern PFN_glDeleteVertexArrays  glDeleteVertexArrays;
extern PFN_glBindVertexArray     glBindVertexArray;
extern PFN_glGenBuffers          glGenBuffers;
extern PFN_glDeleteBuffers       glDeleteBuffers;
extern PFN_glBindBuffer          glBindBuffer;
extern PFN_glBufferData          glBufferData;
extern PFN_glEnableVertexAttribArray  glEnableVertexAttribArray;
extern PFN_glDisableVertexAttribArray glDisableVertexAttribArray;
extern PFN_glVertexAttribPointer     glVertexAttribPointer;

/* FBO */
extern PFN_glGenFramebuffers      glGenFramebuffers;
extern PFN_glDeleteFramebuffers   glDeleteFramebuffers;
extern PFN_glBindFramebuffer      glBindFramebuffer;
extern PFN_glFramebufferTexture2D glFramebufferTexture2D;
extern PFN_glCheckFramebufferStatus glCheckFramebufferStatus;

/* Renderbuffer */
extern PFN_glGenRenderbuffers      glGenRenderbuffers;
extern PFN_glDeleteRenderbuffers   glDeleteRenderbuffers;
extern PFN_glBindRenderbuffer      glBindRenderbuffer;
extern PFN_glRenderbufferStorage   glRenderbufferStorage;
extern PFN_glFramebufferRenderbuffer glFramebufferRenderbuffer;

/* 加载所有函数指针，返回 0 成功，-1 失败 */
int mini_gl_init(void);

#ifdef __cplusplus
}
#endif

#endif /* MINI_GL_H */

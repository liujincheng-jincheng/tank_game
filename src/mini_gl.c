/*
 * mini_gl.c - OpenGL 3.3 Core 函数加载实现
 * 用 SDL_GL_GetProcAddress 逐个加载函数指针
 */

#include "mini_gl.h"

/* 着色器 */
PFN_glCreateShader      glCreateShader;
PFN_glDeleteShader     glDeleteShader;
PFN_glShaderSource     glShaderSource;
PFN_glCompileShader    glCompileShader;
PFN_glGetShaderiv      glGetShaderiv;
PFN_glGetShaderInfoLog glGetShaderInfoLog;

/* 程序 */
PFN_glCreateProgram       glCreateProgram;
PFN_glDeleteProgram       glDeleteProgram;
PFN_glAttachShader        glAttachShader;
PFN_glLinkProgram         glLinkProgram;
PFN_glUseProgram          glUseProgram;
PFN_glGetProgramiv       glGetProgramiv;
PFN_glGetProgramInfoLog   glGetProgramInfoLog;
PFN_glGetAttribLocation   glGetAttribLocation;
PFN_glGetUniformLocation  glGetUniformLocation;

/* Uniform */
PFN_glUniformMatrix4fv glUniformMatrix4fv;
PFN_glUniformMatrix3fv glUniformMatrix3fv;
PFN_glUniform3f        glUniform3f;
PFN_glUniform1f         glUniform1f;
PFN_glUniform1i         glUniform1i;

/* OpenGL 1.1+ state helpers */
PFN_miniglActiveTexture      miniglActiveTexture;
PFN_miniglBlendFuncSeparate  miniglBlendFuncSeparate;
PFN_miniglBlendEquationSeparate miniglBlendEquationSeparate;

/* VAO / VBO */
PFN_glGenVertexArrays     glGenVertexArrays;
PFN_glDeleteVertexArrays  glDeleteVertexArrays;
PFN_glBindVertexArray     glBindVertexArray;
PFN_glGenBuffers          glGenBuffers;
PFN_glDeleteBuffers       glDeleteBuffers;
PFN_glBindBuffer          glBindBuffer;
PFN_glBufferData          glBufferData;
PFN_glEnableVertexAttribArray  glEnableVertexAttribArray;
PFN_glDisableVertexAttribArray glDisableVertexAttribArray;
PFN_glVertexAttribPointer     glVertexAttribPointer;

/* FBO */
PFN_glGenFramebuffers      glGenFramebuffers;
PFN_glDeleteFramebuffers   glDeleteFramebuffers;
PFN_glBindFramebuffer      glBindFramebuffer;
PFN_glFramebufferTexture2D glFramebufferTexture2D;
PFN_glCheckFramebufferStatus glCheckFramebufferStatus;

/* Renderbuffer */
PFN_glGenRenderbuffers      glGenRenderbuffers;
PFN_glDeleteRenderbuffers   glDeleteRenderbuffers;
PFN_glBindRenderbuffer      glBindRenderbuffer;
PFN_glRenderbufferStorage   glRenderbufferStorage;
PFN_glFramebufferRenderbuffer glFramebufferRenderbuffer;

/* 用宏简化加载代码 */
#define LOAD(name) \
    name = (PFN_##name)SDL_GL_GetProcAddress(#name); \
    if (!name) { SDL_Log("Failed to load GL function: %s", #name); return -1; }

int mini_gl_init(void)
{
    /* 着色器 */
    LOAD(glCreateShader)
    LOAD(glDeleteShader)
    LOAD(glShaderSource)
    LOAD(glCompileShader)
    LOAD(glGetShaderiv)
    LOAD(glGetShaderInfoLog)

    /* 程序 */
    LOAD(glCreateProgram)
    LOAD(glDeleteProgram)
    LOAD(glAttachShader)
    LOAD(glLinkProgram)
    LOAD(glUseProgram)
    LOAD(glGetProgramiv)
    LOAD(glGetProgramInfoLog)
    LOAD(glGetAttribLocation)
    LOAD(glGetUniformLocation)

    /* Uniform */
    LOAD(glUniformMatrix4fv)
    LOAD(glUniformMatrix3fv)
    LOAD(glUniform3f)
    LOAD(glUniform1f)
    LOAD(glUniform1i)

    /* OpenGL 1.1+ state helpers（必须用原始 GL 函数名加载） */
    miniglActiveTexture = (PFN_miniglActiveTexture)SDL_GL_GetProcAddress("glActiveTexture");
    if (!miniglActiveTexture) { SDL_Log("Failed to load GL function: glActiveTexture"); return -1; }
    miniglBlendFuncSeparate = (PFN_miniglBlendFuncSeparate)SDL_GL_GetProcAddress("glBlendFuncSeparate");
    if (!miniglBlendFuncSeparate) { SDL_Log("Failed to load GL function: glBlendFuncSeparate"); return -1; }
    miniglBlendEquationSeparate = (PFN_miniglBlendEquationSeparate)SDL_GL_GetProcAddress("glBlendEquationSeparate");
    if (!miniglBlendEquationSeparate) { SDL_Log("Failed to load GL function: glBlendEquationSeparate"); return -1; }

    /* VAO / VBO */
    LOAD(glGenVertexArrays)
    LOAD(glDeleteVertexArrays)
    LOAD(glBindVertexArray)
    LOAD(glGenBuffers)
    LOAD(glDeleteBuffers)
    LOAD(glBindBuffer)
    LOAD(glBufferData)
    LOAD(glEnableVertexAttribArray)
    LOAD(glDisableVertexAttribArray)
    LOAD(glVertexAttribPointer)

    /* FBO */
    LOAD(glGenFramebuffers)
    LOAD(glDeleteFramebuffers)
    LOAD(glBindFramebuffer)
    LOAD(glFramebufferTexture2D)
    LOAD(glCheckFramebufferStatus)

    /* Renderbuffer */
    LOAD(glGenRenderbuffers)
    LOAD(glDeleteRenderbuffers)
    LOAD(glBindRenderbuffer)
    LOAD(glRenderbufferStorage)
    LOAD(glFramebufferRenderbuffer)

    return 0;
}

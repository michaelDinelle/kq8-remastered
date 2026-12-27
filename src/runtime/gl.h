// OpenGL 4.1 on a computer, OpenGL ES 3 on an iPad. They differ in a few names; everything else is written for both.
#pragma once
#include "platform.h"
#define GL_SILENCE_DEPRECATION
#define GLES_SILENCE_DEPRECATION
#if TARGET_OS_IPHONE
#include <OpenGLES/ES3/gl.h>
#include <OpenGLES/ES3/glext.h>
#define GLSL "#version 300 es\nprecision highp float; precision highp int; precision highp sampler2D;\n"
#define glClearDepth glClearDepthf
#elif defined(__APPLE__)
#include <OpenGL/gl3.h>
#define GLSL "#version 410 core\n"
#else
#include <SDL3/SDL_opengl.h>
#define GLSL "#version 410 core\n"
// Elsewhere only what OpenGL could do in 1997 can be linked; the rest is asked for once there is a window.
#define GL_NEWER(X)                                                                                                    \
    X(ACTIVETEXTURE, ActiveTexture)                                                                                    \
    X(ATTACHSHADER, AttachShader) X(BINDBUFFER, BindBuffer) X(BINDFRAMEBUFFER, BindFramebuffer)                        \
        X(BINDVERTEXARRAY, BindVertexArray) X(BLENDEQUATION, BlendEquation) X(BLENDFUNCSEPARATE, BlendFuncSeparate)    \
            X(BLITFRAMEBUFFER, BlitFramebuffer) X(BUFFERDATA, BufferData) X(COMPILESHADER, CompileShader)              \
                X(CREATEPROGRAM, CreateProgram) X(CREATESHADER, CreateShader)                                          \
                    X(DELETEFRAMEBUFFERS, DeleteFramebuffers) X(ENABLEVERTEXATTRIBARRAY, EnableVertexAttribArray)      \
                        X(FRAMEBUFFERTEXTURE2D, FramebufferTexture2D) X(GENBUFFERS, GenBuffers)                        \
                            X(GENFRAMEBUFFERS, GenFramebuffers) X(GENVERTEXARRAYS, GenVertexArrays)                    \
                                X(GETSHADERINFOLOG, GetShaderInfoLog) X(GETSHADERIV, GetShaderiv)                      \
                                    X(GETUNIFORMLOCATION, GetUniformLocation) X(LINKPROGRAM, LinkProgram)              \
                                        X(SHADERSOURCE, ShaderSource) X(UNIFORM1F, Uniform1f)                          \
                                            X(UNIFORM1FV, Uniform1fv) X(UNIFORM1I, Uniform1i) X(UNIFORM2F, Uniform2f)  \
                                                X(UNIFORM2I, Uniform2i) X(UNIFORM3FV, Uniform3fv)                      \
                                                    X(UNIFORM4F, Uniform4f) X(UNIFORM4FV, Uniform4fv)                  \
                                                        X(UNIFORM4I, Uniform4i) X(USEPROGRAM, UseProgram)              \
                                                            X(VERTEXATTRIBPOINTER, VertexAttribPointer)
#define X(type, name) extern PFNGL##type##PROC gl_##name;
GL_NEWER(X)
#undef X
#define glActiveTexture gl_ActiveTexture
#define glAttachShader gl_AttachShader
#define glBindBuffer gl_BindBuffer
#define glBindFramebuffer gl_BindFramebuffer
#define glBindVertexArray gl_BindVertexArray
#define glBlendEquation gl_BlendEquation
#define glBlendFuncSeparate gl_BlendFuncSeparate
#define glBlitFramebuffer gl_BlitFramebuffer
#define glBufferData gl_BufferData
#define glCompileShader gl_CompileShader
#define glCreateProgram gl_CreateProgram
#define glCreateShader gl_CreateShader
#define glDeleteFramebuffers gl_DeleteFramebuffers
#define glEnableVertexAttribArray gl_EnableVertexAttribArray
#define glFramebufferTexture2D gl_FramebufferTexture2D
#define glGenBuffers gl_GenBuffers
#define glGenFramebuffers gl_GenFramebuffers
#define glGenVertexArrays gl_GenVertexArrays
#define glGetShaderInfoLog gl_GetShaderInfoLog
#define glGetShaderiv gl_GetShaderiv
#define glGetUniformLocation gl_GetUniformLocation
#define glLinkProgram gl_LinkProgram
#define glShaderSource gl_ShaderSource
#define glUniform1f gl_Uniform1f
#define glUniform1fv gl_Uniform1fv
#define glUniform1i gl_Uniform1i
#define glUniform2f gl_Uniform2f
#define glUniform2i gl_Uniform2i
#define glUniform3fv gl_Uniform3fv
#define glUniform4f gl_Uniform4f
#define glUniform4fv gl_Uniform4fv
#define glUniform4i gl_Uniform4i
#define glUseProgram gl_UseProgram
#define glVertexAttribPointer gl_VertexAttribPointer
#endif
extern unsigned snapshot;                                  // glide.cpp
unsigned screen_fbo();                                     // glide.cpp: what the window shows; not 0 on an iPad
void read_picture(unsigned tex, int w, int h, void *rgba); // glide.cpp
// Films come as BGRA, which only a Mac takes: swap the colours when they are looked up.
static inline void swap_red_blue() {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_BLUE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_RED);
}

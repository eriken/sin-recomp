// OpenGL 3.2 core entry points used by the client.
// macOS: the system framework provides them directly.
// Elsewhere (the Linux offscreen test host): loaded at runtime with glapiLoad().
#pragma once
#ifdef __APPLE__
#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl3.h>
inline bool glapiLoad(void* (*)(const char*)) { return true; }
#else
#include <cstddef>
#include <cstdint>
typedef unsigned int GLenum; typedef unsigned int GLuint; typedef int GLint; typedef int GLsizei;
typedef float GLfloat; typedef unsigned char GLboolean; typedef unsigned int GLbitfield;
typedef char GLchar; typedef ptrdiff_t GLsizeiptr; typedef ptrdiff_t GLintptr; typedef unsigned char GLubyte;
#define GL_FALSE 0
#define GL_TRUE 1
#define GL_TRIANGLES 0x0004
#define GL_DEPTH_BUFFER_BIT 0x00000100
#define GL_COLOR_BUFFER_BIT 0x00004000
#define GL_DEPTH_TEST 0x0B71
#define GL_CULL_FACE 0x0B44
#define GL_BLEND 0x0BE2
#define GL_SRC_ALPHA 0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_ONE 1
#define GL_LEQUAL 0x0203
#define GL_LESS 0x0201
#define GL_UNSIGNED_BYTE 0x1401
#define GL_UNSIGNED_INT 0x1405
#define GL_FLOAT 0x1406
#define GL_RGB 0x1907
#define GL_RGBA 0x1908
#define GL_RGBA8 0x8058
#define GL_RGB8 0x8051
#define GL_TEXTURE_2D 0x0DE1
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_LINEAR 0x2601
#define GL_NEAREST 0x2600
#define GL_LINEAR_MIPMAP_LINEAR 0x2703
#define GL_NEAREST_MIPMAP_NEAREST 0x2700
#define GL_LINEAR_MIPMAP_NEAREST 0x2701
#define GL_NEAREST_MIPMAP_LINEAR 0x2702
#define GL_SCISSOR_TEST 0x0C11
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_MULTISAMPLE 0x809D
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_REPEAT 0x2901
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_TEXTURE0 0x84C0
#define GL_ARRAY_BUFFER 0x8892
#define GL_STATIC_DRAW 0x88E4
#define GL_DYNAMIC_DRAW 0x88E8
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_FRAMEBUFFER 0x8D40
#define GL_RENDERBUFFER 0x8D41
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_DEPTH_ATTACHMENT 0x8D00
#define GL_DEPTH_COMPONENT24 0x81A6
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_PACK_ALIGNMENT 0x0D05
#define GL_VERSION 0x1F02
#define GL_RENDERER 0x1F01
#define GL_LINES 0x0001
#define GLAPI_FUNCTIONS(X) \
	X(void, glClear, GLbitfield) X(void, glClearColor, GLfloat, GLfloat, GLfloat, GLfloat) \
	X(void, glEnable, GLenum) X(void, glDisable, GLenum) X(void, glBlendFunc, GLenum, GLenum) \
	X(void, glDepthFunc, GLenum) X(void, glDepthMask, GLboolean) X(void, glViewport, GLint, GLint, GLsizei, GLsizei) X(void, glScissor, GLint, GLint, GLsizei, GLsizei) X(void, glBlitFramebuffer, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum) \
	X(void, glGenTextures, GLsizei, GLuint*) X(void, glBindTexture, GLenum, GLuint) X(void, glDeleteTextures, GLsizei, const GLuint*) \
	X(void, glTexImage2D, GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*) \
	X(void, glTexSubImage2D, GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void*) \
	X(void, glTexParameteri, GLenum, GLenum, GLint) X(void, glTexParameterf, GLenum, GLenum, GLfloat) X(void, glGetFloatv, GLenum, GLfloat*) X(void, glGetIntegerv, GLenum, GLint*) X(void, glGenerateMipmap, GLenum) X(void, glActiveTexture, GLenum) \
	X(void, glPixelStorei, GLenum, GLint) X(void, glReadPixels, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*) \
	X(void, glGenBuffers, GLsizei, GLuint*) X(void, glBindBuffer, GLenum, GLuint) X(void, glDeleteBuffers, GLsizei, const GLuint*) \
	X(void, glBufferData, GLenum, GLsizeiptr, const void*, GLenum) X(void, glBufferSubData, GLenum, GLintptr, GLsizeiptr, const void*) \
	X(void, glGenVertexArrays, GLsizei, GLuint*) X(void, glBindVertexArray, GLuint) X(void, glDeleteVertexArrays, GLsizei, const GLuint*) \
	X(void, glEnableVertexAttribArray, GLuint) X(void, glVertexAttribPointer, GLuint, GLint, GLenum, GLboolean, GLsizei, const void*) \
	X(void, glDrawArrays, GLenum, GLint, GLsizei) \
	X(GLuint, glCreateShader, GLenum) X(void, glShaderSource, GLuint, GLsizei, const GLchar* const*, const GLint*) \
	X(void, glCompileShader, GLuint) X(void, glGetShaderiv, GLuint, GLenum, GLint*) X(void, glGetShaderInfoLog, GLuint, GLsizei, GLsizei*, GLchar*) \
	X(GLuint, glCreateProgram) X(void, glAttachShader, GLuint, GLuint) X(void, glLinkProgram, GLuint) \
	X(void, glGetProgramiv, GLuint, GLenum, GLint*) X(void, glGetProgramInfoLog, GLuint, GLsizei, GLsizei*, GLchar*) \
	X(void, glUseProgram, GLuint) X(GLint, glGetUniformLocation, GLuint, const GLchar*) \
	X(void, glUniform1i, GLint, GLint) X(void, glUniform1f, GLint, GLfloat) X(void, glUniform4f, GLint, GLfloat, GLfloat, GLfloat, GLfloat) \
	X(void, glUniformMatrix4fv, GLint, GLsizei, GLboolean, const GLfloat*) X(void, glBindAttribLocation, GLuint, GLuint, const GLchar*) \
	X(void, glGenFramebuffers, GLsizei, GLuint*) X(void, glBindFramebuffer, GLenum, GLuint) \
	X(void, glFramebufferTexture2D, GLenum, GLenum, GLenum, GLuint, GLint) X(void, glGenRenderbuffers, GLsizei, GLuint*) \
	X(void, glBindRenderbuffer, GLenum, GLuint) X(void, glRenderbufferStorage, GLenum, GLenum, GLsizei, GLsizei) \
	X(void, glFramebufferRenderbuffer, GLenum, GLenum, GLenum, GLuint) X(const GLubyte*, glGetString, GLenum)
#define GLAPI_DECLARE(ret, name, ...) extern ret (*name)(__VA_ARGS__);
GLAPI_FUNCTIONS(GLAPI_DECLARE)
bool glapiLoad(void* (*getProc)(const char*));
#endif

// Anisotropic filtering (EXT/ARB_texture_filter_anisotropic; core in GL 4.6).
#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#endif

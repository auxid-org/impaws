// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// The functions of OpenGL 3.3 that the examples call and the library of the system may not have. It is a small version
// of the loader that Aravinda Samarathunga (I-A-S) wrote for the skeletal animation sample of Assimp and released into
// the public domain. A larger program is better off with GLAD or GLEW.

#pragma once

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  define NOMINMAX
#  include <windows.h>
#endif
#ifdef __APPLE__
#  define GL_SILENCE_DEPRECATION
#  include <OpenGL/gl3.h>
#else
#  include <GL/gl.h>
#endif

#include <cstddef>

#include <auxid/macros.hpp>
#include <auxid/validator.hpp>

import auxid;

#ifdef _WIN32
#  define EXAMPLE_GL_CALL __stdcall
#else
#  define EXAMPLE_GL_CALL
#endif

// The header of Windows ends at OpenGL 1.1.
#ifndef GL_VERSION_1_5
using GLsizeiptr = std::ptrdiff_t;
using GLintptr = std::ptrdiff_t;
#endif
#ifndef GL_VERSION_2_0
using GLchar = char;
#endif
#ifndef GL_ARRAY_BUFFER
#  define GL_ARRAY_BUFFER 0x8892
#  define GL_ELEMENT_ARRAY_BUFFER 0x8893
#  define GL_STATIC_DRAW 0x88E4
#  define GL_DYNAMIC_DRAW 0x88E8
#endif
#ifndef GL_FRAGMENT_SHADER
#  define GL_FRAGMENT_SHADER 0x8B30
#  define GL_VERTEX_SHADER 0x8B31
#  define GL_COMPILE_STATUS 0x8B81
#  define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_SRGB8_ALPHA8
#  define GL_SRGB8_ALPHA8 0x8C43
#endif
#ifndef GL_UNIFORM_BUFFER
#  define GL_UNIFORM_BUFFER 0x8A11
#endif

#define EXAMPLE_GL_FUNCTIONS(X)                                                                                        \
  X(void, glAttachShader, (GLuint program, GLuint shader))                                                             \
  X(void, glBindBuffer, (GLenum target, GLuint buffer))                                                                \
  X(void, glBindBufferBase, (GLenum target, GLuint index, GLuint buffer))                                              \
  X(void, glBindVertexArray, (GLuint array))                                                                           \
  X(void, glBufferData, (GLenum target, GLsizeiptr size, const void *data, GLenum usage))                              \
  X(void, glBufferSubData, (GLenum target, GLintptr offset, GLsizeiptr size, const void *data))                        \
  X(void, glCompileShader, (GLuint shader))                                                                            \
  X(GLuint, glCreateProgram, ())                                                                                       \
  X(GLuint, glCreateShader, (GLenum type))                                                                             \
  X(void, glDeleteShader, (GLuint shader))                                                                             \
  X(void, glEnableVertexAttribArray, (GLuint index))                                                                   \
  X(void, glGenBuffers, (GLsizei n, GLuint * buffers))                                                                 \
  X(void, glGenVertexArrays, (GLsizei n, GLuint * arrays))                                                             \
  X(void, glGetProgramInfoLog, (GLuint program, GLsizei bufSize, GLsizei * length, GLchar * infoLog))                  \
  X(void, glGetProgramiv, (GLuint program, GLenum pname, GLint * params))                                              \
  X(void, glGetShaderInfoLog, (GLuint shader, GLsizei bufSize, GLsizei * length, GLchar * infoLog))                    \
  X(void, glGetShaderiv, (GLuint shader, GLenum pname, GLint * params))                                                \
  X(GLuint, glGetUniformBlockIndex, (GLuint program, const GLchar *uniformBlockName))                                  \
  X(void, glLinkProgram, (GLuint program))                                                                             \
  X(void, glShaderSource, (GLuint shader, GLsizei count, const GLchar *const *string, const GLint *length))            \
  X(void, glUniformBlockBinding, (GLuint program, GLuint uniformBlockIndex, GLuint uniformBlockBinding))               \
  X(void, glUseProgram, (GLuint program))                                                                              \
  X(void, glVertexAttribIPointer, (GLuint index, GLint size, GLenum type, GLsizei stride, const void *pointer))        \
  X(void, glVertexAttribPointer,                                                                                       \
    (GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void *pointer))

namespace example
{
  AU_PROFILE(trusted, "OpenGL is a C library");

#define EXAMPLE_GL_DECLARE(result, name, parameters)                                                                   \
  inline result(EXAMPLE_GL_CALL *example_##name) parameters = nullptr;
  EXAMPLE_GL_FUNCTIONS(EXAMPLE_GL_DECLARE)
#undef EXAMPLE_GL_DECLARE

  /// The context has to be current.
  inline auto load_gl_functions() -> au::Result<void>
  {
#define EXAMPLE_GL_LOAD(result, name, parameters)                                                                      \
  example_##name = reinterpret_cast<decltype(example_##name)>(glfwGetProcAddress(#name));                              \
  if (example_##name == nullptr)                                                                                       \
    return au::fail("OpenGL has no function {}", au::StringView(#name));
    EXAMPLE_GL_FUNCTIONS(EXAMPLE_GL_LOAD)
#undef EXAMPLE_GL_LOAD
    return {};
  }
} // namespace example

#define glAttachShader example::example_glAttachShader
#define glBindBuffer example::example_glBindBuffer
#define glBindBufferBase example::example_glBindBufferBase
#define glBindVertexArray example::example_glBindVertexArray
#define glBufferData example::example_glBufferData
#define glBufferSubData example::example_glBufferSubData
#define glCompileShader example::example_glCompileShader
#define glCreateProgram example::example_glCreateProgram
#define glCreateShader example::example_glCreateShader
#define glDeleteShader example::example_glDeleteShader
#define glEnableVertexAttribArray example::example_glEnableVertexAttribArray
#define glGenBuffers example::example_glGenBuffers
#define glGenVertexArrays example::example_glGenVertexArrays
#define glGetProgramInfoLog example::example_glGetProgramInfoLog
#define glGetProgramiv example::example_glGetProgramiv
#define glGetShaderInfoLog example::example_glGetShaderInfoLog
#define glGetShaderiv example::example_glGetShaderiv
#define glGetUniformBlockIndex example::example_glGetUniformBlockIndex
#define glLinkProgram example::example_glLinkProgram
#define glShaderSource example::example_glShaderSource
#define glUniformBlockBinding example::example_glUniformBlockBinding
#define glUseProgram example::example_glUseProgram
#define glVertexAttribIPointer example::example_glVertexAttribIPointer
#define glVertexAttribPointer example::example_glVertexAttribPointer

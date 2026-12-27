// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// What both OpenGL examples need before they can draw: the context, shaders, buffers and textures.

#pragma once

#include "gl_loader.hpp"

#include <utility>

#include "../common/image.hpp"
#include "../common/window.hpp"

namespace example
{
  AU_PROFILE(trusted, "OpenGL is a C library");

  /// Everything of OpenGL ends with its context, and that ends with the window. So the examples delete nothing.
  class Device
  {
public:
    [[nodiscard]] auto create(const Window &window) -> au::Result<void>
    {
      glfwMakeContextCurrent(window.handle());
      AU_TRY_DISCARD(load_gl_functions());
      glfwSwapInterval(1);
      return {};
    }

    /// Clears the picture. Draw between this and end_frame().
    auto begin_frame(const Window &window) -> void
    {
      glViewport(0, 0, static_cast<GLsizei>(window.width()), static_cast<GLsizei>(window.height()));
      glClearColor(0.10f, 0.12f, 0.16f, 1.0f);
      glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }

    auto end_frame(const Window &window) -> void
    {
      glfwSwapBuffers(window.handle());
    }
  };

  inline auto create_program(const au::String &vertex_source, const au::String &fragment_source) -> au::Result<GLuint>
  {
    char log[1024] = {};
    GLint is_good = GL_FALSE;
    const GLuint program = glCreateProgram();
    const std::pair<GLenum, const char *> stages[] = {{GL_VERTEX_SHADER, vertex_source.c_str()},
                                                      {GL_FRAGMENT_SHADER, fragment_source.c_str()}};
    for (const auto &[stage, source] : stages)
    {
      const GLuint shader = glCreateShader(stage);
      glShaderSource(shader, 1, &source, nullptr);
      glCompileShader(shader);
      glGetShaderiv(shader, GL_COMPILE_STATUS, &is_good);
      if (is_good == GL_FALSE)
      {
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        return au::fail("cannot compile a shader: {}", au::StringView(log));
      }
      glAttachShader(program, shader);
      // It goes together with the program.
      glDeleteShader(shader);
    }
    glLinkProgram(program);
    glGetProgramiv(program, GL_LINK_STATUS, &is_good);
    if (is_good == GL_FALSE)
    {
      glGetProgramInfoLog(program, sizeof(log), nullptr, log);
      return au::fail("cannot link the shaders: {}", au::StringView(log));
    }
    return program;
  }

  inline auto create_buffer(GLenum target, const void *data, au::usize size) -> GLuint
  {
    GLuint buffer = 0;
    glGenBuffers(1, &buffer);
    glBindBuffer(target, buffer);
    glBufferData(target, static_cast<GLsizeiptr>(size), data, data != nullptr ? GL_STATIC_DRAW : GL_DYNAMIC_DRAW);
    return buffer;
  }

  /// The first texel is that at the top left, so the texture coordinates of Impaws fit as they are.
  inline auto create_texture(const Image &image) -> GLuint
  {
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, static_cast<GLsizei>(image.width),
                 static_cast<GLsizei>(image.height), 0, GL_RGBA, GL_UNSIGNED_BYTE, image.texels.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    return texture;
  }
} // namespace example

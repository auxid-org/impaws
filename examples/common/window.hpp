// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// A window of GLFW, and what the user has asked for. Include it after the headers of the graphics API.

#pragma once

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#ifdef __EMSCRIPTEN__
#  include <emscripten.h>
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <auxid/macros.hpp>
#include <auxid/validator.hpp>

import auxid;

#ifdef __EMSCRIPTEN__
// A page has to give the browser time to show the picture. This returns when it wants the next one.
EM_ASYNC_JS(void, example_wait_for_browser, (), { await new Promise(requestAnimationFrame); });
#endif

namespace example
{
  AU_PROFILE(trusted, "GLFW is a C library");

  /// The build puts the model and the shaders into the folder of the program.
  inline auto program_folder() -> au::filesystem::Path
  {
#ifdef __EMSCRIPTEN__
    return "/";
#else
    auto program = au::env::executable_path();
    return program.is_ok() ? program.unwrap().parent_path() : au::filesystem::Path(".");
#endif
  }

  inline auto read_shader(const char *name) -> au::Result<au::String>
  {
    return au::filesystem::read_file(program_folder() / "shaders" / name);
  }

  /// [model] [--clip name] [--at seconds]
  struct Options
  {
    au::String model{};
    au::String clip{}; ///< Empty for the last one.
    float at{-1.0f};   ///< The picture of this time only, for the tests.

    Options(int count, char **values)
    {
      for (int i = 1; i < count; ++i)
      {
        if (std::strcmp(values[i], "--clip") == 0 && i + 1 < count)
          clip = au::String(values[++i]);
        else if (std::strcmp(values[i], "--at") == 0 && i + 1 < count)
          at = std::strtof(values[++i], nullptr);
        else
          model = au::String(values[i]);
      }
      if (model.empty())
      {
        const std::u8string path = (program_folder() / "character.glb").generic_u8string();
        model = au::String(reinterpret_cast<const char *>(path.c_str()));
      }
    }
  };

  class Window
  {
public:
    /// @p client_api is GLFW_OPENGL_API, or GLFW_NO_API for everything else.
    Window(const char *title, int client_api, float at) : m_at(at)
    {
      glfwSetErrorCallback([](int, const char *message) { std::fprintf(stderr, "GLFW: %s\n", message); });
      if (glfwInit() == GLFW_FALSE)
        return;
      glfwWindowHint(GLFW_CLIENT_API, client_api);
      if (client_api == GLFW_OPENGL_API)
      {
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        // macOS has only these.
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
      }
      m_window = glfwCreateWindow(800, 600, title, nullptr, nullptr);
    }

    Window(const Window &) = delete;
    auto operator=(const Window &) -> Window & = delete;

    ~Window()
    {
      if (m_window != nullptr)
        glfwDestroyWindow(m_window);
      glfwTerminate();
    }

    [[nodiscard]] auto handle() const -> GLFWwindow *
    {
      return m_window;
    }

    /// False once the user has closed it, or has pressed Escape.
    [[nodiscard]] auto is_open() -> bool
    {
#ifdef __EMSCRIPTEN__
      example_wait_for_browser();
#endif
      glfwPollEvents();
      glfwGetFramebufferSize(m_window, &m_width, &m_height);
      return glfwWindowShouldClose(m_window) == GLFW_FALSE && glfwGetKey(m_window, GLFW_KEY_ESCAPE) != GLFW_PRESS;
    }

    /// In pixels. Both are 0 while it is minimized on some systems.
    [[nodiscard]] auto width() const -> au::u32
    {
      return static_cast<au::u32>(m_width);
    }

    [[nodiscard]] auto height() const -> au::u32
    {
      return static_cast<au::u32>(m_height);
    }

    [[nodiscard]] auto aspect() const -> float
    {
      return static_cast<float>(m_width) / static_cast<float>(m_height);
    }

    /// Since the start.
    [[nodiscard]] auto seconds() const -> float
    {
      return m_at >= 0.0f ? m_at : static_cast<float>(glfwGetTime());
    }

private:
    GLFWwindow *m_window{nullptr};
    float m_at;
    int m_width{0};
    int m_height{0};
  };
} // namespace example

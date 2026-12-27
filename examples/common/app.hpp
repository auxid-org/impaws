// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// The part that is the same in all examples: read the model, open a window, and draw until it is closed.
//
// Each example has a class Renderer:
//
//   static constexpr const char *TITLE;
//   static constexpr int CLIENT_API;
//   static constexpr iamath::DepthRange DEPTH_RANGE;
//   auto create(const example::Window &window, const Model &model) -> Result<void>;
//   auto render(const example::Window &window, const iamath::mat4 &camera) -> Result<void>;
//
// render() of a skeletal animation takes the matrices of the joints too.

#pragma once

#include "window.hpp"

import auxid;
import iamath;
import example.model;

namespace example
{
  AU_PROFILE(trusted, "GLFW is a C library");

  template<typename Renderer> auto show_model(const Options &options) -> au::Result<void>
  {
    const Model model = AU_TRY(load_model(options.model));

    Window window(Renderer::TITLE, Renderer::CLIENT_API, options.at);
    if (window.handle() == nullptr)
      return au::fail("there is no window");
    Renderer renderer;
    AU_TRY_DISCARD(renderer.create(window, model));

    while (window.is_open())
    {
      if (window.width() == 0 || window.height() == 0)
        continue;
      AU_TRY_DISCARD(renderer.render(
          window, camera(model.bounds, 0.6f + window.seconds() * 0.6f, window.aspect(), Renderer::DEPTH_RANGE)));
    }
    return {};
  }

  template<typename Renderer> auto show_animation(const Options &options) -> au::Result<void>
  {
    const AnimatedModel model = AU_TRY(AnimatedModel::load(options.model));
    if (model.clip_count() == 0)
      return au::fail("there is no animation in this file");
    if (model.joint_count() > MAX_JOINTS)
      return au::fail("this model has {} joints, and the shaders have room for {}", model.joint_count(), MAX_JOINTS);
    const au::Option<au::u32> clip =
        options.clip.empty() ? au::Option<au::u32>(model.clip_count() - 1) : model.find_clip(options.clip);
    if (!clip.has_value())
      return au::fail("there is no clip \"{}\" in this file", options.clip);

    Window window(Renderer::TITLE, Renderer::CLIENT_API, options.at);
    if (window.handle() == nullptr)
      return au::fail("there is no window");
    Renderer renderer;
    AU_TRY_DISCARD(renderer.create(window, model));

    while (window.is_open())
    {
      if (window.width() == 0 || window.height() == 0)
        continue;
      const au::Vec<iamath::mat4> joints = model.pose(*clip, window.seconds());
      AU_TRY_DISCARD(
          renderer.render(window, camera(model.bounds(), 0.6f, window.aspect(), Renderer::DEPTH_RANGE), joints));
    }
    return {};
  }

  /// Runs one of the two above, and prints why it has failed.
  inline auto run(au::Result<void> (*show)(const Options &), int count, char **values) -> int
  {
    au::auxid::MainThreadGuard main_thread;
    const auto result = show(Options(count, values));
    if (result.is_err())
      std::fprintf(stderr, "%s\n", result.unwrap_err().describe().c_str());
    return result.is_err() ? 1 : 0;
  }
} // namespace example

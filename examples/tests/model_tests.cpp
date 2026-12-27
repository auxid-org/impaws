// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// Checks what the examples draw: the triangles of a model, and where its animation puts them.

#include <auxid/macros.hpp>

#include <cmath>

import auxid;
import auxid.test;
import iamath;
import example.model;

using namespace au;
using namespace iamath;

namespace
{
  /// How far the farthest vertex of the pose is from any vertex of the other model.
  auto farthest(const example::AnimatedModel &model, Span<const mat4> pose, const example::Model &other) -> f32
  {
    f32 result = 0.0f;
    for (const example::SkinnedVertex &vertex : model.vertices())
    {
      const vec3 position = example::moved(vertex, pose).position;
      f32 nearest = 1.0e9f;
      // These files are in centimeters, and do not say so.
      for (const example::Vertex &point : other.vertices)
        nearest = std::fmin(nearest, distance(point.position * 0.01f, position));
      result = std::fmax(result, nearest);
    }
    return result;
  }

  struct ExampleBlock final : test::Block
  {
    [[nodiscard]] auto get_name() const -> const char * override
    {
      return "impaws::examples";
    }

    auto loads_a_model() -> bool
    {
      const auto loaded = example::load_model(EXAMPLE_VENDOR "/cgltf/fuzz/data/Box.glb");
      if (!check(loaded.is_ok(), "the box loads"))
        return false;
      const example::Model &model = loaded.unwrap();
      bool ok = check(model.vertices.size() == 24 && model.indices.size() == 36, "it has six sides");
      ok &= check(model.parts.size() == 1 && model.materials.size() == 1, "and one material");
      ok &= check(distance(model.bounds.min, vec3(-0.5f, -0.5f, -0.5f)) < 1e-5f, "it begins where it should");
      ok &= check(distance(model.bounds.max, vec3(0.5f, 0.5f, 0.5f)) < 1e-5f, "and ends where it should");
      for (const example::Vertex &vertex : model.vertices)
        ok &= check(std::fabs(length(vertex.normal) - 1.0f) < 1e-5f, "normals have length 1");
      return ok & check(example::load_model("no such file.glb").is_err(), "a missing file is an error");
    }

    auto loads_the_character() -> bool
    {
      const auto loaded = example::AnimatedModel::load(EXAMPLE_MODELS "/character.glb");
      if (!check(loaded.is_ok(), "the character loads"))
        return false;
      const example::AnimatedModel &model = loaded.unwrap();
      const Option<u32> run = model.find_clip("Run");
      if (!check(model.clip_count() == 2 && model.find_clip("Idle").has_value() && run.has_value(), "it has two clips"))
        return false;
      bool ok = check(!model.find_clip("Swim").has_value(), "and no other");
      ok &= check(model.joint_count() <= example::MAX_JOINTS, "its joints fit into the shaders");
      ok &= check(!model.materials()[0].image.empty(), "it has a texture");
      for (const example::SkinnedVertex &vertex : model.vertices())
        ok &= check(std::fabs(dot(vertex.weights, vec4(1.0f, 1.0f, 1.0f, 1.0f)) - 1.0f) < 1e-5f, "weights add up to 1");

      const Vec<mat4> first = model.pose(*run, 0.25f);
      const Vec<mat4> again = model.pose(*run, 0.25f + model.clip_duration(*run));
      for (usize i = 0; i < first.size(); ++i)
        ok &= check(distance(transform_point(first[i], {}), transform_point(again[i], {})) < 1e-3f, "a clip repeats");
      return ok;
    }

    /// @p frame is at 24 frames per second, from the start of the clip.
    auto is_like_maya(StringView clip, StringView file, f32 frame) -> bool
    {
      const auto loaded = example::AnimatedModel::load(
          String::format("{}/ufbx/data/maya_game_sausage_7500_binary_{}.fbx", EXAMPLE_VENDOR, clip));
      const auto expected =
          example::load_model(String::format("{}/ufbx/data/maya_game_sausage_{}.obj", EXAMPLE_VENDOR, file));
      if (!check(loaded.is_ok() && expected.is_ok() && loaded.unwrap().clip_count() > 0, "both files load"))
        return false;
      const example::AnimatedModel &model = loaded.unwrap();
      bool ok = check(farthest(model, model.pose(0, frame / 24.0f), expected.unwrap()) < 1e-6f, "the pose is the same");
      // Otherwise the frame would say nothing about the animation.
      return ok & check(farthest(model, model.rest_pose(), expected.unwrap()) > 1e-3f, "and not the one at rest");
    }

    /// ufbx has these frames as Maya itself has exported them.
    auto poses_like_maya() -> bool
    {
      bool ok = is_like_maya("wiggle", "wiggle_10", 9.0f);
      ok &= is_like_maya("wiggle", "wiggle_18", 17.0f);
      ok &= is_like_maya("spin", "spin_7", 7.0f);
      return ok & is_like_maya("spin", "spin_15", 15.0f);
    }

    auto declare_tests() -> void override
    {
      add_test("loads_a_model", [this]() -> bool { return loads_a_model(); });
      add_test("loads_the_character", [this]() -> bool { return loads_the_character(); });
      add_test("poses_like_maya", [this]() -> bool { return poses_like_maya(); });
    }
  };

  // SAFETY: only adds to a list that is made when it is first used, so the order of globals does not matter.
  AU_UNSAFE const test::AutoRegister<ExampleBlock> _registered;
} // namespace

auto main() -> int
{
  // SAFETY: the first thing that the main thread does, and it lives until the end.
  AU_UNSAFE auxid::MainThreadGuard _main_thread_guard;
  return test::TestRegistry::run_all();
}

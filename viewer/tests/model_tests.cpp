// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

#include <auxid/macros.hpp>

#include <cmath>
#include <utility>

import auxid;
import auxid.test;
import iamath;
import impaws;
import impaws.viewer;

using namespace au;
using namespace iamath;
namespace viewer = impaws::viewer;

namespace
{
  // A quad with a small model below it, as a user could have them in a folder.
  constexpr StringView OBJ = "mtllib quad.mtl\n"
                             "v 0 0 0\nv 2 0 0\nv 2 1 0\nv 0 1 0\n"
                             "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\n"
                             "usemtl red\nf 1/1 2/2 3/3 4/4\n";
  constexpr StringView MTL = "newmtl red\nKd 1 0 0\nmap_Kd red.png\n";

  auto bytes_of(StringView text) -> Vec<u8>
  {
    Vec<u8> out;
    for (const char c : text)
      out.push_back(static_cast<u8>(c));
    return out;
  }

  auto is_near(f32 a, f32 b, f32 by = 1e-4f) -> bool
  {
    return std::fabs(a - b) <= by;
  }

  auto is_near(const vec3 &a, const vec3 &b, f32 by = 1e-4f) -> bool
  {
    return is_near(a.x, b.x, by) && is_near(a.y, b.y, by) && is_near(a.z, b.z, by);
  }

  /// Nodes with these parents, and names from "a" on.
  auto make_nodes(Span<const u32> parents) -> Vec<impaws::Node>
  {
    constexpr StringView NAMES = "abcdefgh";
    Vec<impaws::Node> nodes;
    for (usize i = 0; i < parents.size(); ++i)
    {
      impaws::Node node;
      node.name = NAMES.substr(i, 1);
      node.parent = parents[i];
      nodes.push_back(node);
    }
    return nodes;
  }

  auto on_screen(const viewer::OrbitCamera &camera, const vec3 &point) -> vec3
  {
    const vec4 clip = camera.projection(1.5f) * (camera.view() * vec4(point.x, point.y, point.z, 1.0f));
    return {clip.x / clip.w, clip.y / clip.w, clip.z / clip.w};
  }

  /// The corners of all triangles that the viewer draws of a file. Without a time, they are as they rest.
  auto points_of(StringView path, Option<f32> seconds = {}) -> Vec<vec3>
  {
    const auto loaded = impaws::Scene::load(String::format("{}/{}", IMPAWS_FBX_MODELS, path));
    Vec<vec3> points;
    if (loaded.is_err() || (seconds.has_value() && loaded.unwrap().data().clips.empty()))
      return points;
    const impaws::SceneData &scene = loaded.unwrap().data();
    const viewer::Pose rest = viewer::rest_pose(scene);
    const viewer::Pose pose = seconds.has_value() ? viewer::pose_at(scene, 0, *seconds) : viewer::rest_pose(scene);
    for (u32 node = 0; node < scene.nodes.size(); ++node)
    {
      for (const u32 mesh : scene.nodes[node].meshes)
      {
        if (!viewer::is_drawable(scene.meshes[mesh]))
          continue;
        // As the viewer does it: made once, and then moved.
        viewer::Geometry geometry = viewer::make_geometry(scene, rest, node, mesh);
        viewer::move_geometry(scene, pose, node, mesh, geometry);
        const mat4 transform = viewer::placement(scene, pose, node, mesh);
        for (const viewer::Vertex &vertex : geometry.vertices)
          points.push_back(transform_point(transform, vertex.position));
      }
    }
    return points;
  }

  auto bounds_of(Span<const vec3> points) -> Option<impaws::Aabb>
  {
    if (points.empty())
      return nullopt;
    impaws::Aabb bounds{.min = points[0], .max = points[0]};
    for (const vec3 &point : points)
      bounds = viewer::joined(bounds, {.min = point, .max = point});
    return bounds;
  }

  /// How far the farthest point is from any of the others, which are in units of that many `metres`.
  auto farthest(Span<const vec3> points, Span<const vec3> others, f32 metres) -> f32
  {
    f32 result = 0.0f;
    for (const vec3 &point : points)
    {
      f32 nearest = 1.0e9f;
      for (const vec3 &other : others)
        nearest = std::fmin(nearest, distance(point, other * metres));
      result = std::fmax(result, nearest);
    }
    return result;
  }

  struct ViewerBlock final : test::Block
  {
    [[nodiscard]] auto get_name() const -> const char * override
    {
      return "impaws::viewer";
    }

    auto finds_files() -> bool
    {
      viewer::FileSet files;
      bool ok = check(!files.find_model().has_value(), "there is no model at first");
      files.add("folder/scan.ply", bytes_of("ply"));
      files.add("folder/images/Red.png", bytes_of("image"));
      files.add("folder/quad.mtl", bytes_of(MTL));
      ok &= check(files.find_model().value_or(99) == 0, "a PLY file will do");
      files.add("folder/quad.obj", bytes_of(OBJ));
      ok &= check(files.find_model().value_or(99) == 3, "an OBJ file is better");
      files.set_model(3);
      ok &= check(files.find("images/Red.png").value_or(99) == 1, "a path is seen from the model");
      ok &= check(files.find("C:\\work\\red.PNG").value_or(99) == 1, "the name alone will do");
      ok &= check(!files.find("blue.png").has_value(), "others are not there");
      ok &= check(files.read_file("blue.png", 100).is_err(), "and cannot be read");
      ok &= check(files.read_file("quad.mtl", 3).is_err(), "too much is refused");
      const Span<u8> empty = files.add_empty("later.bin", 2);
      empty[1] = 7;
      ok &= check_eq(files.bytes_of(4)[1], u8{7}, "the caller fills it in");
      return ok;
    }

    auto makes_geometry() -> bool
    {
      const Vec<u8> model = bytes_of(OBJ);
      viewer::FileSet files;
      files.add("quad.mtl", bytes_of(MTL));
      impaws::Report report;
      const auto parsed = impaws::Scene::parse(model, "obj", {}, report, files);
      if (!check(parsed.is_ok(), "it is read"))
        return false;
      const impaws::SceneData &scene = parsed.unwrap().data();
      bool ok = check(viewer::is_drawable(scene.meshes[0]), "it can be drawn");
      const viewer::Geometry geometry = viewer::make_geometry(scene, viewer::rest_pose(scene), 0, 0);
      ok &= check_eq(geometry.indices.size(), usize{6}, "two triangles");
      ok &= check(is_near(geometry.bounds.max, vec3(2.0f, 1.0f, 0.0f)), "the bounds");
      for (const viewer::Vertex &vertex : geometry.vertices)
      {
        ok &= check(is_near(vertex.normal, vec3(0.0f, 0.0f, 1.0f)), "the normals look at the viewer");
        ok &= check(is_near(vertex.uv.y, 1.0f - vertex.position.y), "the first row of an image is at the top");
      }
      const u32 image = viewer::base_color_image(scene, scene.meshes[0].material);
      ok &= check(image != impaws::INVALID_INDEX && scene.images[image].uri == StringView("red.png"), "the image");
      ok &= check(viewer::what_is_missing(scene).empty(), "all of it is shown");
      return ok;
    }

    /// The OBJ file is what another program wrote of the posed model. One unit of it is that many `metres`.
    auto is_posed_as(StringView model_path, StringView posed_path, f32 metres) -> bool
    {
      const auto model = bounds_of(points_of(model_path));
      const auto posed = bounds_of(points_of(posed_path));
      if (!check(model.has_value() && posed.has_value(), "both files are read"))
        return false;
      return check(is_near(model->min, posed->min * metres, 1e-5f) && is_near(model->max, posed->max * metres, 1e-5f),
                   "it is posed as the other program did");
    }

    auto poses_skeletons() -> bool
    {
      bool ok = is_posed_as("maya_skinned_pivot_7700_ascii.fbx", "maya_skinned_pivot.obj", 0.01f);
      ok &= is_posed_as("maya_advanced_skinned_pivot_7700_binary.fbx", "maya_advanced_skinned_pivot.obj", 0.01f);
      ok &= is_posed_as("motionbuilder_sausage_rrss_7700_binary.fbx", "motionbuilder_sausage_rrss.obj", 0.01f);
      ok &= is_posed_as("blender_293_half_skinned_7400_binary.fbx", "blender_293_half_skinned.obj", 1.0f);
      return ok;
    }

    /// The OBJ file is what the program that made the model wrote of it at that time.
    auto moves_as(StringView model, StringView moved, f32 seconds, f32 metres, bool is_z_up = false) -> bool
    {
      const Vec<vec3> points = points_of(model, seconds);
      Vec<vec3> expected = points_of(moved);
      for (vec3 &point : expected)
        point = is_z_up ? vec3(point.x, point.z, -point.y) : point;
      if (!check(!points.empty() && !expected.empty(), "both files are read, and one has an animation"))
        return false;
      const f32 by = farthest(points, expected, metres);
      bool ok = check(by < 1e-4f, "it is where the other program had it");
      ok &= check(farthest(points_of(model), expected, metres) > 1e-3f, "and not as it rests");
      if (!ok)
        auxid::get_thread_logger().error("{} is {} away", model, by);
      return ok;
    }

    auto plays_animations() -> bool
    {
      // With joints, with morph targets, and with nodes alone. A clip starts at 0, and the first one here at frame 1.
      bool ok =
          moves_as("maya_game_sausage_7500_binary_wiggle.fbx", "maya_game_sausage_wiggle_18.obj", 17.0f / 24.0f, 0.01f);
      ok &= moves_as("maya_game_sausage_7500_binary_spin.fbx", "maya_game_sausage_spin_15.obj", 15.0f / 24.0f, 0.01f);
      ok &= moves_as("blender440_shape_weight_anim_7400_binary.fbx", "blender440_shape_weight_anim_15.obj",
                     15.0f / 24.0f, 1.0f);
      ok &= moves_as("max2009_cube_anim_6100_binary.fbx", "max2009_cube_anim_15.obj", 15.0f / 30.0f, 0.0254f, true);
      return ok;
    }

    auto keeps_the_time() -> bool
    {
      viewer::Playback playback;
      playback.advance(1.0f);
      bool ok = check(!playback.is_playing() && playback.time() == 0.0f, "there is nothing to play at first");
      playback.start(2.0f);
      playback.advance(0.5f);
      ok &= check(playback.is_playing() && is_near(playback.time(), 0.5f), "it plays");
      playback.advance(2.0f);
      ok &= check(is_near(playback.time(), 0.5f), "it starts again after the end");
      playback.set_speed(0.5f);
      playback.advance(1.0f);
      ok &= check(is_near(playback.time(), 1.0f), "half as fast");
      playback.set_speed(0.0f);
      ok &= check(playback.speed() == 0.5f, "no speed at all is refused");
      playback.pause();
      playback.advance(1.0f);
      ok &= check(is_near(playback.time(), 1.0f), "a pause");
      playback.seek(9.0f);
      ok &= check(playback.time() == 2.0f && !playback.is_playing(), "it does not go beyond the end");
      playback.set_looping(false);
      playback.play();
      ok &= check(playback.time() == 0.0f && playback.is_playing(), "at the end, it plays from the start");
      playback.advance(100.0f);
      ok &= check(playback.time() == 2.0f && !playback.is_playing(), "without looping, it stops at the end");
      playback.start(0.0f);
      return ok & check(!playback.is_playing(), "one picture is no film");
    }

    auto fits_any_size() -> bool
    {
      bool ok = true;
      for (const f32 size : {1.0e-4f, 1.0f, 1.0e5f})
      {
        const impaws::Aabb box{.min = {size, size, size}, .max = {size * 3.0f, size * 2.0f, size * 2.0f}};
        const impaws::Aabb fitted = viewer::moved(box, viewer::fit_to_view(box));
        ok &= check(is_near((fitted.min + fitted.max) * 0.5f, vec3()), "it is in the middle");
        ok &= check(is_near(length(fitted.max - fitted.min) * 0.5f, viewer::VIEW_RADIUS, 1e-3f), "it fills the view");
      }
      const mat4 point = viewer::fit_to_view(impaws::Aabb{.min = {4.0f, 0.0f, 0.0f}, .max = {4.0f, 0.0f, 0.0f}});
      return ok & check(is_near(transform_point(point, vec3(4.0f, 0.0f, 0.0f)), vec3()), "a point only moves");
    }

    auto lists_nodes() -> bool
    {
      // a has b and d, b has c, and e is next to a.
      constexpr u32 NONE = impaws::INVALID_INDEX;
      const u32 parents[] = {NONE, 0, 1, 0, NONE};
      const Vec<impaws::Node> records = make_nodes(parents);
      impaws::SceneData scene;
      scene.nodes = records;
      viewer::NodeTree nodes(scene);
      bool ok = check_eq(nodes.rows().size(), usize{5}, "a small tree is open");
      ok &= check(nodes.depth(2) == 2 && nodes.depth(3) == 1 && nodes.depth(4) == 0, "how deep they are");
      ok &= check(nodes.has_children(0) && nodes.has_children(1) && !nodes.has_children(4), "what has children");
      ok &= check(nodes.is_within(2, 0) && nodes.is_within(2, 1) && nodes.is_within(2, 2), "what is below them");
      ok &= check(!nodes.is_within(3, 1) && !nodes.is_within(4, 0) && !nodes.is_within(0, 1), "and what is not");

      nodes.set_open(1, false);
      ok &= check(nodes.rows().size() == 4 && nodes.rows()[2] == 3, "a closed node");
      nodes.set_open(0, false);
      ok &= check(nodes.rows().size() == 2 && nodes.rows()[1] == 4, "a closed root");
      nodes.set_filter(scene, "C");
      ok &= check(nodes.rows().size() == 1 && nodes.rows()[0] == 2, "a filter finds closed ones too");
      ok &= check(nodes.depth(2) == 0, "it is a plain list then");
      nodes.set_filter(scene, "");
      ok &= check_eq(nodes.rows().size(), usize{2}, "without it, all is as before");

      nodes.set_hidden(1, true);
      ok &= check(!nodes.is_shown(1) && !nodes.is_shown(2) && nodes.is_shown(3), "what is below is hidden too");
      ok &= check(!nodes.is_hidden(2), "but not itself");
      nodes.set_hidden(0, true);
      nodes.set_hidden(1, false);
      ok &= check(!nodes.is_shown(2), "what is above still hides it");
      nodes.set_hidden(0, false);
      ok &= check(nodes.is_shown(0) && nodes.is_shown(2), "all of it is back");
      return ok & check(viewer::NodeTree(impaws::SceneData{}).rows().empty(), "no nodes");
    }

    auto moves_the_camera() -> bool
    {
      viewer::OrbitCamera camera;
      bool ok = check(is_near(on_screen(camera, vec3()).x, 0.0f) && is_near(on_screen(camera, vec3()).y, 0.0f),
                      "it looks at the middle");
      const f32 top = std::fabs(on_screen(camera, vec3(0.0f, viewer::VIEW_RADIUS, 0.0f)).y);
      ok &= check(top > 0.6f && top < 1.0f, "all of the model is seen");
      camera.pan(0.0f, 0.25f);
      ok &= check(is_near(on_screen(camera, vec3()).y, -0.5f, 1e-3f), "what is below the pointer follows it");
      camera.reset();
      const f32 far = length(camera.eye());
      camera.zoom(2.0f);
      ok &= check(is_near(length(camera.eye()), far * 0.5f, 1e-3f), "twice as close");
      camera.zoom(0.0f);
      camera.zoom(-1.0f);
      ok &= check(is_near(length(camera.eye()), far * 0.5f, 1e-3f), "nonsense does nothing");
      camera.orbit(0.0f, 100.0f);
      ok &= check(camera.eye().y > 0.0f && is_near(on_screen(camera, vec3()).x, 0.0f), "it does not go over the top");
      camera.frame({.min = {1.0f, 1.0f, 1.0f}, .max = {2.0f, 2.0f, 2.0f}});
      ok &= check(is_near(on_screen(camera, vec3(1.5f, 1.5f, 1.5f)).x, 0.0f, 1e-3f), "it looks at a box");
      return ok;
    }

    auto declare_tests() -> void override
    {
      add_test("finds_files", [this]() -> bool { return finds_files(); });
      add_test("makes_geometry", [this]() -> bool { return makes_geometry(); });
      add_test("poses_skeletons", [this]() -> bool { return poses_skeletons(); });
      add_test("plays_animations", [this]() -> bool { return plays_animations(); });
      add_test("keeps_the_time", [this]() -> bool { return keeps_the_time(); });
      add_test("fits_any_size", [this]() -> bool { return fits_any_size(); });
      add_test("lists_nodes", [this]() -> bool { return lists_nodes(); });
      add_test("moves_the_camera", [this]() -> bool { return moves_the_camera(); });
    }
  };

  // SAFETY: only adds to a list that is made when it is first used, so the order of globals does not matter.
  AU_UNSAFE const test::AutoRegister<ViewerBlock> _registered;
} // namespace

auto main() -> int
{
  // SAFETY: the first thing that the main thread does, and it lives until the end.
  AU_UNSAFE auxid::MainThreadGuard _main_thread_guard;
  return test::TestRegistry::run_all();
}

// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

#include <auxid/macros.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

import auxid;
import auxid.test;
import iamath;
import impaws;
import impaws.arena;
import impaws.scene;

using namespace au;

namespace
{
  using iamath::vec3;
  using impaws::ProcessOptions;
  using impaws::ProcessSteps;
  using impaws::internal::Arena;

  // Its faces share their corners.
  constexpr const char *CUBE = "ply\nformat ascii 1.0\nelement vertex 8\nproperty float x\nproperty float y\n"
                               "property float z\nelement face 6\nproperty list uchar int vertex_indices\nend_header\n"
                               "0 0 0\n1 0 0\n1 1 0\n0 1 0\n0 0 1\n1 0 1\n1 1 1\n0 1 1\n"
                               "4 0 3 2 1\n4 4 5 6 7\n4 0 1 5 4\n4 1 2 6 5\n4 2 3 7 6\n4 3 0 4 7\n";

  // A square of two triangles that do not share their corners. Two are 0.001 away from each other.
  constexpr const char *LOOSE = "ply\nformat ascii 1.0\nelement vertex 6\nproperty float x\nproperty float y\n"
                                "property float z\nelement face 2\nproperty list uchar int vertex_indices\nend_header\n"
                                "0 0 0\n1 0 0\n1 1 0\n0 0 0\n1 1.001 0\n0 1 0\n3 0 1 2\n3 3 4 5\n";

  // A square with texture coordinates, and the same one as its mirror image.
  constexpr const char *PICTURES = "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\n"
                                   "o plain\nf 1/1 2/2 3/3 4/4\no mirrored\nf 1/2 2/1 3/4 4/3\n";

  auto import_text(StringView text, StringView format) -> impaws::Scene
  {
    const String copy(text);
    auto scene = impaws::Scene::parse(copy.as_bytes(), format);
    if (scene.is_err())
      panic("the model of a test cannot be imported");
    return std::move(scene).unwrap();
  }

  auto processed(const impaws::Scene &scene, const ProcessOptions &options) -> impaws::Scene
  {
    auto out = scene.process(options);
    if (out.is_err())
      panic("a test cannot process its scene");
    return std::move(out).unwrap();
  }

  auto processed(const impaws::Scene &scene, ProcessSteps steps) -> impaws::Scene
  {
    ProcessOptions options;
    options.steps = steps;
    return processed(scene, options);
  }

  auto status_of(const impaws::Scene &scene, const ProcessOptions &options) -> impaws::Status
  {
    const auto out = scene.process(options);
    return out.is_ok() ? impaws::Status::Ok : out.unwrap_err().status();
  }

  auto near(f32 a, f32 b) -> bool
  {
    return std::fabs(a - b) < 1e-5f;
  }

  auto near(const vec3 &v, f32 x, f32 y, f32 z) -> bool
  {
    return near(v.x, x) && near(v.y, y) && near(v.z, z);
  }

  /** @brief Whether every triangle goes around counterclockwise, seen from where its normals point. */
  auto agrees_with_normals(const impaws::Mesh &mesh) -> bool
  {
    for (usize i = 0; i + 3 <= mesh.indices.count(); i += 3)
    {
      const vec3 a = mesh.positions[mesh.indices.at(i)];
      const vec3 b = mesh.positions[mesh.indices.at(i + 1)];
      const vec3 c = mesh.positions[mesh.indices.at(i + 2)];
      if (!(iamath::dot(iamath::cross(b - a, c - a), mesh.normals[mesh.indices.at(i)]) > 0.0f))
        return false;
    }
    return true;
  }

  constexpr u32 SIDE = 24;

  /** @brief A plane of SIDE x SIDE squares. */
  auto plane() -> String
  {
    String out;
    for (u32 y = 0; y <= SIDE; ++y)
      for (u32 x = 0; x <= SIDE; ++x)
        out.append(String::format("v {} {} 0\n", x, y));
    for (u32 y = 0; y < SIDE; ++y)
      for (u32 x = 0; x < SIDE; ++x)
      {
        const u32 a = y * (SIDE + 1) + x + 1;
        out.append(String::format("f {} {} {} {}\n", a, a + 1, a + SIDE + 2, a + SIDE + 1));
      }
    return out;
  }

  /** @brief The triangles of the plane as numbers, whatever their order and their first corner. */
  auto triangles_of(const impaws::Mesh &mesh) -> Vec<u64>
  {
    Vec<u64> out;
    for (usize i = 0; i + 3 <= mesh.indices.count(); i += 3)
    {
      Vec<u64> corners;
      for (usize k = 0; k < 3; ++k)
      {
        const vec3 p = mesh.positions[mesh.indices.at(i + k)];
        corners.push_back(static_cast<u64>(p.y) * (SIDE + 1) + static_cast<u64>(p.x));
      }
      const usize first = corners[0] < corners[1] && corners[0] < corners[2] ? 0 : (corners[1] < corners[2] ? 1 : 2);
      out.push_back(corners[first] << 40 | corners[(first + 1) % 3] << 20 | corners[(first + 2) % 3]);
    }
    std::sort(out.begin(), out.end());
    return out;
  }

  auto are_same(const Vec<u64> &a, const Vec<u64> &b) -> bool
  {
    return std::equal(a.begin(), a.end(), b.begin(), b.end());
  }

  /** @brief A triangle whose corners belong to six joints, those of the first one with weights 6, 5, 4, 3, 2 and 1. */
  auto skinned_triangle(const Arena &AU_IN(arena) arena) -> Result<impaws::Mesh AU_IN(arena)>
  {
    impaws::SkinInfluences first;
    first.joints = AU_TRY(arena.keep(Vec<iamath::u16vec4>(3, iamath::u16vec4{0, 1, 0, 1})));
    first.weights = AU_TRY(arena.keep(Vec<iamath::vec4>(3, iamath::vec4{0.05f, 0.4f, 0.0f, 0.0f})));
    impaws::SkinInfluences second;
    second.joints = AU_TRY(arena.keep(Vec<iamath::u16vec4>(3, iamath::u16vec4{1, 0, 0, 0})));
    second.weights = AU_TRY(arena.keep(Vec<iamath::vec4>(3, iamath::vec4{0.35f, 0.2f, 0.0f, 0.0f})));
    Vec<impaws::SkinInfluences> sets;
    sets.push_back(first);
    sets.push_back(second);

    impaws::Mesh mesh;
    mesh.name = "skinned";
    mesh.primitive = impaws::Primitive::Triangles;
    mesh.vertex_count = 3;
    mesh.material = 0;
    mesh.skeleton = 0;
    mesh.bounds.max = vec3{1.0f, 1.0f, 0.0f};
    mesh.indices.narrow = AU_TRY(arena.keep(Vec<u16>{0, 1, 2}));
    mesh.positions = AU_TRY(arena.keep(Vec<vec3>{vec3{0, 0, 0}, vec3{1, 0, 0}, vec3{0, 1, 0}}));
    mesh.skin = AU_TRY(arena.keep(sets));
    return mesh;
  }

  /** @brief A root with an arm. The arm moves by 2 along x in one second, and turns the triangle. */
  auto fill_arm(const Arena &AU_IN(arena) arena) -> Result<impaws::SceneData AU_IN(arena)>
  {
    impaws::Node root;
    root.name = "root";
    root.translation = vec3{0.0f, 5.0f, 0.0f};
    root.local_matrix = iamath::translation(root.translation);
    root.world_matrix = root.local_matrix;
    root.children = AU_TRY(arena.keep(Vec<u32>{1}));
    impaws::Node arm;
    arm.name = "arm";
    arm.parent = 0;
    arm.world_matrix = root.world_matrix;
    impaws::Node body;
    body.name = "body";
    body.meshes = AU_TRY(arena.keep(Vec<u32>{0}));

    impaws::Skeleton skeleton;
    skeleton.name = "bones";
    skeleton.root_node = 0;
    skeleton.joint_nodes = AU_TRY(arena.keep(Vec<u32>{0, 1}));
    skeleton.joint_parents = AU_TRY(arena.keep(Vec<u32>{impaws::INVALID_INDEX, 0}));
    skeleton.inverse_bind = AU_TRY(arena.keep(Vec<iamath::mat4>(2, iamath::mat4{})));

    impaws::Channel channel;
    channel.node = 1;
    channel.times = AU_TRY(arena.keep(Vec<f32>{0.0f, 1.0f}));
    channel.values = AU_TRY(arena.keep(Vec<f32>{0.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.0f}));
    impaws::AnimationClip clip;
    clip.name = "move";
    clip.duration = 1.0f;
    clip.channels = AU_TRY(arena.keep(Vec<impaws::Channel>(1, channel)));

    Vec<impaws::Node> nodes;
    nodes.push_back(root);
    nodes.push_back(arm);
    nodes.push_back(body);
    impaws::SceneData data;
    data.nodes = AU_TRY(arena.keep(nodes));
    data.root_nodes = AU_TRY(arena.keep(Vec<u32>{0, 2}));
    data.meshes = AU_TRY(arena.keep(Vec<impaws::Mesh>(1, AU_TRY(skinned_triangle(arena)))));
    data.materials = AU_TRY(arena.keep(Vec<impaws::Material>(1, impaws::Material{})));
    data.skeletons = AU_TRY(arena.keep(Vec<impaws::Skeleton>(1, skeleton)));
    data.clips = AU_TRY(arena.keep(Vec<impaws::AnimationClip>(1, clip)));
    return data;
  }

  auto arm_scene() -> impaws::Scene
  {
    const auto arena = make_arc<Arena>(u64{1} << 20);
    const auto data = fill_arm(*arena);
    if (data.is_err())
      panic("the scene of a test does not fit");
    return impaws::internal::make_scene(arena, *data);
  }

  // Two triangles in a tree. The second one is scaled by -2 along x, which makes it its mirror image.
  constexpr const char *TREE =
      R"({"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [)"
      R"({"name": "top", "translation": [0, 0, 7], "children": [1, 2]}, {"name": "left", "mesh": 0},)"
      R"({"name": "right", "mesh": 1, "scale": [-2, 1, 1]}], "materials": [{"name": "one"}, {"name": "two"}],)"
      R"("meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "material": 0}]},)"
      R"({"primitives": [{"attributes": {"POSITION": 0}, "material": 1}]}], "accessors": [{"bufferView": 0,)"
      R"("componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]}], "bufferViews": [)"
      R"({"buffer": 0, "byteLength": 36}], "buffers": [{"byteLength": 36, "uri": "data:application/octet-stream;base64,)"
      R"(AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}]})";

  class Impatient final : public impaws::Host
  {
public:
    [[nodiscard]] auto progress(f32 fraction) -> bool override
    {
      return fraction < 0.5f;
    }
  };

  class ProcessBlock final : public test::Block
  {
public:
    [[nodiscard]] auto get_name() const -> const char * override
    {
      return "Processing";
    }

    auto declare_tests() -> void override
    {
      add_test("scenes", [this]() -> bool { return scenes(); });
      add_test("normals", [this]() -> bool { return normals(); });
      add_test("tangents", [this]() -> bool { return tangents(); });
      add_test("welding", [this]() -> bool { return welding(); });
      add_test("order", [this]() -> bool { return order(); });
      add_test("weights", [this]() -> bool { return weights(); });
      add_test("flattening", [this]() -> bool { return flattening(); });
      add_test("merging", [this]() -> bool { return merging(); });
      add_test("conventions", [this]() -> bool { return conventions(); });
      add_test("baking", [this]() -> bool { return baking(); });
      add_test("refused", [this]() -> bool { return refused(); });
    }

private:
    auto scenes() -> bool
    {
      bool ok = true;
      Option<impaws::Scene> kept;
      {
        const impaws::Scene scene = import_text(CUBE, "ply");
        ok &= check(processed(scene, ProcessSteps::None).data().meshes.data() == scene.data().meshes.data(),
                    "nothing to do");
        kept = processed(processed(scene, ProcessSteps::GenerateNormals), ProcessSteps::OptimizeVertexCache);
        ok &= check(scene.data().meshes[0].normals.empty(), "a scene stays as it is");
      }
      if (!check(kept.has_value(), "a new scene"))
        return false;
      ok &= check_eq(kept->data().meshes[0].normals.size(), usize{24}, "which outlives the ones it was made of");
      return ok;
    }

    auto normals() -> bool
    {
      bool ok = true;
      const impaws::Scene cube = import_text(CUBE, "ply");
      const impaws::Scene sharp = processed(cube, ProcessSteps::GenerateNormals);
      const impaws::Mesh &mesh = sharp.data().meshes[0];
      ok &= check_eq(mesh.vertex_count, 24u, "the sides of a cube do not share their corners");
      ok &= check(agrees_with_normals(mesh), "normals point out");
      for (const vec3 &n : mesh.normals)
        ok &= check(near(std::fabs(n.x) + std::fabs(n.y) + std::fabs(n.z), 1.0f), "along an axis");

      ProcessOptions options;
      options.steps = ProcessSteps::GenerateNormals;
      options.normal_smoothing_angle = 2.0f;
      const impaws::Scene smooth = processed(cube, options);
      ok &= check_eq(smooth.data().meshes[0].vertex_count, 8u, "a smooth cube keeps its corners");
      const f32 third = 1.0f / std::sqrt(3.0f);
      ok &= check(near(smooth.data().meshes[0].normals[smooth.data().meshes[0].indices.at(0)], -third, -third, -third),
                  "each side counts the same, however many triangles it has");
      ok &= check(processed(smooth, ProcessSteps::GenerateNormals).data().meshes[0].normals.size() == 8,
                  "only if it has none");
      return ok;
    }

    auto tangents() -> bool
    {
      bool ok = true;
      const impaws::Scene scene =
          processed(import_text(PICTURES, "obj"), ProcessSteps::GenerateNormals | ProcessSteps::GenerateTangents);
      if (!check_eq(scene.data().meshes.size(), usize{2}, "two meshes"))
        return false;
      for (const iamath::vec4 &t : scene.data().meshes[0].tangents)
        ok &= check(near(vec3{t.x, t.y, t.z}, 1.0f, 0.0f, 0.0f) && t.w == 1.0f, "along u");
      for (const iamath::vec4 &t : scene.data().meshes[1].tangents)
        ok &= check(near(vec3{t.x, t.y, t.z}, -1.0f, 0.0f, 0.0f) && t.w == -1.0f, "of a mirrored picture");
      ok &= check(!scene.data().meshes[0].tangents.empty() && !scene.data().meshes[1].tangents.empty(),
                  "both have tangents");
      ok &= check(processed(import_text(CUBE, "ply"), ProcessSteps::GenerateTangents).data().meshes[0].tangents.empty(),
                  "none without texture coordinates");
      return ok;
    }

    auto welding() -> bool
    {
      bool ok = true;
      const impaws::Scene scene = import_text(LOOSE, "ply");
      ok &= check_eq(scene.data().meshes[0].vertex_count, 6u, "before");
      ProcessOptions options;
      options.steps = ProcessSteps::WeldVertices;
      ok &= check_eq(processed(scene, options).data().meshes[0].vertex_count, 5u, "equal ones");
      options.weld_epsilon = 0.01f;
      const impaws::Scene welded = processed(scene, options);
      ok &= check_eq(welded.data().meshes[0].vertex_count, 4u, "and near ones");
      ok &= check_eq(welded.data().meshes[0].indices.count(), usize{6}, "both triangles are still there");
      options.weld_epsilon = 10.0f;
      ok &= check_eq(processed(scene, options).data().meshes[0].indices.count(), usize{6}, "a mesh never vanishes");
      return ok;
    }

    auto order() -> bool
    {
      bool ok = true;
      const impaws::Scene scene = import_text(plane(), "obj");
      const Vec<u64> before = triangles_of(scene.data().meshes[0]);
      ok &= check_eq(before.size(), usize{SIDE} * SIDE * 2, "before");
      for (const ProcessSteps steps :
           {ProcessSteps::OptimizeVertexCache, ProcessSteps::OptimizeOverdraw, ProcessSteps::OptimizeVertexFetch,
            ProcessSteps::OptimizeVertexCache | ProcessSteps::OptimizeOverdraw | ProcessSteps::OptimizeVertexFetch})
      {
        const impaws::Scene ordered = processed(scene, steps);
        ok &= check(are_same(before, triangles_of(ordered.data().meshes[0])), "the same triangles in another order");
        ok &= check_eq(ordered.data().meshes[0].vertex_count, (SIDE + 1) * (SIDE + 1), "and the same vertices");
      }
      const impaws::Scene fetched = processed(scene, ProcessSteps::OptimizeVertexFetch);
      u32 next = 0;
      for (usize i = 0; i < fetched.data().meshes[0].indices.count(); ++i)
      {
        const u32 index = fetched.data().meshes[0].indices.at(i);
        ok &= index <= next;
        next = std::max(next, index + 1);
      }
      ok &= check(ok, "vertices come in the order in which they are used");
      return ok;
    }

    auto weights() -> bool
    {
      bool ok = true;
      ProcessOptions options;
      options.steps = ProcessSteps::LimitWeights;
      options.max_weights = 2;
      const impaws::Scene scene = processed(arm_scene(), options);
      const impaws::Mesh &mesh = scene.data().meshes[0];
      if (!check_eq(mesh.skin.size(), usize{1}, "two weights fit in one set"))
        return false;
      const iamath::vec4 w = mesh.skin[0].weights[0];
      ok &= check(near(w.x + w.y + w.z + w.w, 1.0f), "they are 1 together");
      ok &= check(near(w.x, 0.4f / 0.75f) && near(w.y, 0.35f / 0.75f) && w.z == 0.0f, "the largest ones stay");
      return ok;
    }

    auto flattening() -> bool
    {
      bool ok = true;
      const impaws::Scene scene =
          processed(import_text(TREE, "gltf"), ProcessSteps::GenerateNormals | ProcessSteps::FlattenHierarchy);
      ok &= check_eq(scene.data().nodes.size(), usize{1}, "one node");
      if (!check_eq(scene.data().meshes.size(), usize{2}, "with both meshes"))
        return false;
      for (const impaws::Mesh &mesh : scene.data().meshes)
      {
        ok &= check(near(mesh.bounds.min.z, 7.0f) && near(mesh.bounds.max.z, 7.0f), "in the world");
        ok &= check(agrees_with_normals(mesh), "with the same side in front");
      }
      ok &= check(near(scene.data().meshes[0].bounds.max.x, 1.0f) && near(scene.data().meshes[1].bounds.min.x, -2.0f),
                  "scaled");

      const impaws::Scene arm = processed(arm_scene(), ProcessSteps::FlattenHierarchy);
      ok &= check_eq(arm.data().nodes.size(), usize{3}, "joints and what is bound to them stay");
      ok &=
          check(arm.data().clips.size() == 1 && arm.data().clips[0].channels[0].node < 3, "and so does the animation");
      return ok;
    }

    auto merging() -> bool
    {
      bool ok = true;
      const impaws::Scene scene = processed(import_text(TREE, "gltf"), ProcessSteps::OptimizeScene);
      ok &= check_eq(scene.data().materials.size(), usize{1}, "equal materials with other names");
      ok &= check_eq(scene.data().meshes.size(), usize{1}, "and then the meshes are equal too");
      ok &= check_eq(scene.data().nodes.size(), usize{3}, "all nodes stay");
      for (usize i = 1; i < scene.data().nodes.size(); ++i)
        ok &= check(scene.data().nodes[i].meshes.size() == 1 && scene.data().nodes[i].meshes[0] == 0,
                    "and draw that mesh");
      return ok;
    }

    auto conventions() -> bool
    {
      bool ok = true;
      const impaws::Scene scene = processed(import_text(CUBE, "ply"), ProcessSteps::GenerateNormals);
      const impaws::Scene left = processed(scene, ProcessSteps::ConvertToLeftHanded);
      ok &= check(near(left.data().meshes[0].bounds.min, 0, 0, -1) && near(left.data().meshes[0].bounds.max, 1, 1, 0),
                  "z is -z");
      const impaws::Scene back = processed(left, ProcessSteps::ConvertToLeftHanded);
      for (usize i = 0; i < scene.data().meshes[0].positions.size(); ++i)
      {
        const vec3 p = scene.data().meshes[0].positions[i];
        ok &= check(near(back.data().meshes[0].positions[i], p.x, p.y, p.z), "twice is as before");
      }
      ok &= check(agrees_with_normals(scene.data().meshes[0]), "counterclockwise");
      const impaws::Scene turned = processed(scene, ProcessSteps::FlipWindingOrder);
      ok &= check(turned.data().meshes[0].indices.at(1) == scene.data().meshes[0].indices.at(2) ||
                      !agrees_with_normals(turned.data().meshes[0]),
                  "clockwise");
      ok &= check(!agrees_with_normals(turned.data().meshes[0]), "all of them");

      const impaws::Scene pictures = import_text(PICTURES, "obj");
      const impaws::Scene flipped = processed(pictures, ProcessSteps::FlipUvOrigin);
      const auto before = pictures.data().meshes[0].uv_sets[0].uv;
      const auto after = flipped.data().meshes[0].uv_sets[0].uv;
      for (usize i = 0; i < before.size(); ++i)
        ok &= check(near(after[i].x, before[i].x) && near(after[i].y, 1.0f - before[i].y), "v from the bottom");
      return ok;
    }

    auto baking() -> bool
    {
      bool ok = true;
      const impaws::Scene arm = arm_scene();
      ProcessOptions options;
      options.steps = ProcessSteps::BakeAnimation;
      const impaws::Scene local = processed(arm, options);
      if (!check_eq(local.data().baked_clips.size(), usize{1}, "one clip for one skeleton"))
        return false;
      const impaws::BakedClip &clip = local.data().baked_clips[0];
      ok &= check(clip.frame_count == 31 && clip.joint_count == 2, "both ends have a frame");
      ok &= check_eq(clip.data.size(), usize{31 * 2 * 12}, "12 numbers for each joint");
      // The arm in the middle.
      const usize at = usize{15 * 2 + 1} * 12;
      ok &= check(near(clip.data[at], 1.0f) && near(clip.data[at + 1], 0.0f), "translation");
      ok &= check(near(clip.data[at + 6], 1.0f) && near(clip.data[at + 7], 1.0f), "rotation and scale");

      options.bake_layout = impaws::BakeLayout::SkinMatrices;
      const impaws::Scene world = processed(arm, options);
      const auto numbers = world.data().baked_clips[0].data;
      ok &= check(near(numbers[at], 1.0f) && near(numbers[at + 9], 1.0f) && near(numbers[at + 10], 5.0f), "matrices");
      return ok;
    }

    auto refused() -> bool
    {
      bool ok = true;
      const impaws::Scene arm = arm_scene();
      Vec<ProcessOptions> wrong(7, ProcessOptions{});
      wrong[0].steps = static_cast<ProcessSteps>(0x2000u);
      wrong[1].normal_smoothing_angle = -1.0f;
      wrong[2].weld_epsilon = std::numeric_limits<f32>::quiet_NaN();
      wrong[3].max_weights = 0;
      wrong[4].bake_frame_rate = 0.0f;
      wrong[5].bake_frame_rate = -30.0f;
      wrong[6].bake_layout = static_cast<impaws::BakeLayout>(7);
      for (const ProcessOptions &options : wrong)
        ok &= check(status_of(arm, options) == impaws::Status::InvalidArgument, "not a value for an option");

      ProcessOptions options;
      options.steps = ProcessSteps::BakeAnimation;
      options.bake_frame_rate = 1e30f;
      ok &= check(status_of(arm, options) == impaws::Status::LimitExceeded, "too many frames");
      options.bake_frame_rate = 30.0f;
      options.limits.max_arena_bytes = 64;
      ok &= check(status_of(arm, options) == impaws::Status::LimitExceeded, "too little memory");
      // 3001 frames with 48 bytes for each of 2 joints, which may take an eighth.
      constexpr u64 BYTES = u64{3001} * 48 * 2;
      options.bake_frame_rate = 3000.0f;
      options.limits.max_arena_bytes = BYTES * 8 - 1;
      ok &= check(status_of(arm, options) == impaws::Status::LimitExceeded, "a clip that is too long");
      options.limits.max_arena_bytes = BYTES * 8;
      ok &= check(status_of(arm, options) == impaws::Status::Ok, "a clip that is just short enough");

      impaws::Report report;
      Impatient host;
      const auto cancelled = arm.process({}, report, host);
      ok &= check(cancelled.is_err() && cancelled.unwrap_err().status() == impaws::Status::Cancelled, "cancelled");
      return ok;
    }
  };

  // SAFETY: only adds to a list that is made when it is first used, so the order of globals does not matter.
  AU_UNSAFE const test::AutoRegister<ProcessBlock> _registered;
} // namespace

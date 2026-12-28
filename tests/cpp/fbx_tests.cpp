// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// ufbx comes with models that Maya, 3ds Max, Blender and others have saved both as FBX and, at some frame of their
// animation, as OBJ. The OBJ file says where every vertex has to be, so these tests put the imported scene into that
// pose, as a program that uses Impaws would, and compare.

#include <auxid/macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

import auxid;
import auxid.test;
import impaws;

using namespace au;

namespace
{
  /** @brief The value of a channel at a time, and in between two keys what a program would show. */
  auto sample(const impaws::Channel &channel, f32 time) -> Vec<f32>
  {
    AU_ENSURES(result, result.size() == channel.width);
    Vec<f32> out;
    out.resize(channel.width, 0.0f);
    if (channel.times.empty())
      return out;
    usize next = 0;
    while (next < channel.times.size() && channel.times[next] <= time)
      ++next;
    const usize last = channel.times.size() - 1;
    const usize a = next == 0 ? 0 : next - 1;
    const usize b = std::min(next, last);
    const f64 length = f64{channel.times[b]} - channel.times[a];
    const f64 share = length > 0.0 ? (f64{time} - channel.times[a]) / length : 0.0;
    f64 from = 1.0 - share;
    f64 to = share;
    if (channel.path == impaws::ChannelPath::Rotation)
    {
      f64 cosine = 0.0;
      for (usize c = 0; c < 4; ++c)
        cosine += f64{channel.values[a * 4 + c]} * channel.values[b * 4 + c];
      if (const f64 angle = std::acos(std::clamp(cosine, -1.0, 1.0)); angle > 1.0e-4)
      {
        from = std::sin((1.0 - share) * angle) / std::sin(angle);
        to = std::sin(share * angle) / std::sin(angle);
      }
    }
    for (usize c = 0; c < out.size(); ++c)
      out[c] =
          static_cast<f32>(from * channel.values[a * channel.width + c] + to * channel.values[b * channel.width + c]);
    return out;
  }

  auto transform(const iamath::mat4 &matrix, const iamath::vec3 &p) -> iamath::vec3
  {
    const std::array<float, 16> m = iamath::to_numbers(matrix);
    return iamath::vec3{m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
                        m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]};
  }

  /** @brief A scene at one moment. */
  struct Pose
  {
    Vec<iamath::mat4> world{};
    Vec<Vec<f32>> weights{}; ///< Of the morph targets, for each node. Empty for the default ones.
  };

  auto pose_of(const impaws::SceneData &scene, StringView clip_name, f32 time) -> Pose
  {
    Vec<iamath::vec3> translation;
    Vec<iamath::quat> rotation;
    Vec<iamath::vec3> scale;
    Pose pose;
    for (const impaws::Node &node : scene.nodes)
    {
      translation.push_back(node.translation);
      rotation.push_back(node.rotation);
      scale.push_back(node.scale);
      pose.weights.push_back(Vec<f32>());
    }
    bool is_found = false;
    for (const impaws::AnimationClip &clip : scene.clips)
    {
      if (time < 0.0f || is_found || (!clip_name.empty() && clip.name != clip_name))
        continue;
      is_found = true;
      for (const impaws::Channel &channel : clip.channels)
      {
        const Vec<f32> v = sample(channel, time);
        if (channel.path == impaws::ChannelPath::Translation)
          translation[channel.node] = iamath::vec3{v[0], v[1], v[2]};
        else if (channel.path == impaws::ChannelPath::Rotation)
          rotation[channel.node] = iamath::quat{v[0], v[1], v[2], v[3]};
        else if (channel.path == impaws::ChannelPath::Scale)
          scale[channel.node] = iamath::vec3{v[0], v[1], v[2]};
        else
          pose.weights[channel.node] = v;
      }
    }
    for (usize i = 0; i < scene.nodes.size(); ++i)
    {
      const iamath::mat4 local = iamath::compose(translation[i], rotation[i], scale[i]);
      const u32 parent = scene.nodes[i].parent;
      pose.world.push_back(parent == impaws::INVALID_INDEX ? local : pose.world[parent] * local);
    }
    return pose;
  }

  /** @brief Where all vertices of the triangles are. */
  auto vertices_of(const impaws::SceneData &scene, const Pose &pose) -> Vec<iamath::vec3>
  {
    Vec<iamath::vec3> out;
    for (usize n = 0; n < scene.nodes.size(); ++n)
      for (const u32 index : scene.nodes[n].meshes)
      {
        const impaws::Mesh &mesh = scene.meshes[index];
        if (mesh.primitive != impaws::Primitive::Triangles)
          continue;
        Vec<iamath::mat4> joints;
        if (!mesh.skin.empty())
        {
          const impaws::Skeleton &skeleton = scene.skeletons[mesh.skeleton];
          for (usize j = 0; j < skeleton.joint_nodes.size(); ++j)
            joints.push_back(pose.world[skeleton.joint_nodes[j]] * skeleton.inverse_bind[j]);
        }
        for (usize v = 0; v < mesh.vertex_count; ++v)
        {
          iamath::vec3 p = mesh.positions[v];
          for (usize t = 0; t < mesh.morph_targets.size(); ++t)
          {
            const f32 weight = pose.weights[n].empty() ? mesh.morph_default_weights[t] : pose.weights[n][t];
            const iamath::vec3 d = mesh.morph_targets[t].position_deltas[v];
            p = iamath::vec3{p.x + d.x * weight, p.y + d.y * weight, p.z + d.z * weight};
          }
          if (joints.empty())
          {
            out.push_back(transform(pose.world[n], p));
            continue;
          }
          iamath::vec3 sum{};
          for (const impaws::SkinInfluences &set : mesh.skin)
          {
            const iamath::u16vec4 j = set.joints[v];
            const iamath::vec4 w = set.weights[v];
            for (const auto &[joint, weight] : {std::pair<u32, f32>{j.x, w.x}, std::pair<u32, f32>{j.y, w.y},
                                                std::pair<u32, f32>{j.z, w.z}, std::pair<u32, f32>{j.w, w.w}})
            {
              const iamath::vec3 at = transform(joints[joint], p);
              sum = iamath::vec3{sum.x + at.x * weight, sum.y + at.y * weight, sum.z + at.z * weight};
            }
          }
          out.push_back(sum);
        }
      }
    return out;
  }

  /** @brief How far the point of @p from that is worst off is from the nearest one of @p to, up to @p most. */
  auto distance(const Vec<iamath::vec3> &from, const Vec<iamath::vec3> &to, f32 most) -> f32
  {
    // Sorted by x, as whole steps in the upper half of the number, and the index of the point in the lower half.
    Vec<u64> by_x;
    const auto step = [most](f32 x) -> u64 { return static_cast<u64>(std::clamp(x / most, -1.0e9f, 1.0e9f) + 2.0e9f); };
    for (usize i = 0; i < to.size(); ++i)
      by_x.push_back((step(to[i].x) << 32) | i);
    std::ranges::sort(by_x);
    f32 worst = 0.0f;
    for (const iamath::vec3 &p : from)
    {
      const u64 here = step(p.x);
      usize low = 0;
      usize high = by_x.size();
      while (low < high)
      {
        const usize middle = low + (high - low) / 2;
        if ((by_x[middle] >> 32) < here - 1)
          low = middle + 1;
        else
          high = middle;
      }
      f32 best = most;
      for (usize i = low; i < by_x.size() && (by_x[i] >> 32) <= here + 1; ++i)
      {
        const iamath::vec3 &q = to[by_x[i] & 0xFFFFFFFFu];
        const f64 x = f64{p.x} - q.x, y = f64{p.y} - q.y, z = f64{p.z} - q.z;
        best = std::min(best, static_cast<f32>(std::sqrt(x * x + y * y + z * z)));
      }
      worst = std::max(worst, best);
    }
    return worst;
  }

  /** @brief A line of tests/fbx_models.txt: fbx|obj|seconds|clip|scale. */
  struct Model
  {
    String fbx{};
    String obj{};
    f32 time{-1.0f}; ///< Below 0 for the pose without an animation.
    String clip{};
    f32 scale{1.0f};
  };

  /** @brief A number such as "-1" or "0.25". */
  auto number_of(StringView text) -> f32
  {
    AU_EXAMPLE(number_of("-12") == -12.0f);
    AU_EXAMPLE(number_of("0.25") == 0.25f);
    f64 value = 0.0;
    f64 unit = 1.0;
    bool is_fraction = false;
    for (const char c : text)
    {
      if (c == '.')
        is_fraction = true;
      if (c < '0' || c > '9')
        continue;
      if (is_fraction)
        unit /= 10.0;
      value = is_fraction ? value + (c - '0') * unit : value * 10.0 + (c - '0');
    }
    return static_cast<f32>(text.starts_with("-") ? -value : value);
  }

  auto model_of(StringView line) -> Option<Model>
  {
    Vec<StringView> parts;
    usize start = 0;
    for (usize i = 0; i <= line.size(); ++i)
      if (i == line.size() || line[i] == '|')
      {
        parts.push_back(line.substr(start, i - start));
        start = i + 1;
      }
    if (parts.size() != 5)
      return nullopt;
    Model out;
    out.fbx = String(parts[0]);
    out.obj = String(parts[1]);
    out.time = number_of(parts[2]);
    out.clip = String(parts[3]);
    out.scale = number_of(parts[4]);
    return out;
  }

  auto number_in(const impaws::SceneData &scene, const impaws::MetaRange &range, StringView key) -> f64
  {
    for (u32 i = 0; i < range.count; ++i)
      if (scene.metadata[range.begin + i].key == key)
        return scene.metadata[range.begin + i].f;
    return 0.0;
  }

  /** @brief The largest distance between the two files, in parts of the size of the model. */
  auto difference(const Model &model) -> Option<f32>
  {
    impaws::ImportOptions options;
    options.curve_tolerance = 1.0e-6f;
    const auto fbx = impaws::Scene::load(String::format("{}/{}", IMPAWS_FBX_MODELS, model.fbx), options);
    const auto obj = impaws::Scene::load(String::format("{}/{}", IMPAWS_FBX_MODELS, model.obj), options);
    if (fbx.is_err() || obj.is_err())
      return nullopt;
    const impaws::SceneData &scene = fbx->data();
    // The times in the list count from 0, and a clip from where the animation starts.
    f64 start = 0.0;
    for (const impaws::AnimationClip &clip : scene.clips)
      if (model.clip.empty() ? &clip == &scene.clips[0] : clip.name == StringView(model.clip))
        start = number_in(scene, clip.metadata, "start_time");
    const f32 time = model.time < 0.0f ? -1.0f : static_cast<f32>(std::max(f64{model.time} - start, 0.0));
    const Vec<iamath::vec3> found = vertices_of(scene, pose_of(scene, model.clip, time));
    Vec<iamath::vec3> expected = vertices_of(obj->data(), pose_of(obj->data(), "", -1.0f));
    const f32 unit = static_cast<f32>(scene.info.source_unit_to_metres) / model.scale;
    f32 size = 1.0e-6f;
    for (iamath::vec3 &p : expected)
    {
      p = iamath::vec3{p.x * unit, p.y * unit, p.z * unit};
      if (scene.info.source_up_axis == impaws::UpAxis::PositiveZ)
        p = iamath::vec3{p.x, p.z, -p.y};
      if (scene.info.source_handedness == impaws::Handedness::Left)
        p.x = -p.x;
      size = std::max(size, std::max(std::max(std::fabs(p.x), std::fabs(p.y)), std::fabs(p.z)));
    }
    if (found.empty() || expected.empty())
      return nullopt;
    const f32 most = size * 0.1f;
    return std::max(distance(found, expected, most), distance(expected, found, most)) / size;
  }

  struct FbxBlock final : test::Block
  {
    [[nodiscard]] auto get_name() const -> const char * override
    {
      return "impaws::fbx";
    }

    auto same_as_obj() -> bool
    {
      const auto list = filesystem::read_file(IMPAWS_FBX_LIST);
      bool ok = check(list.is_ok(), "the list of models");
      if (list.is_err())
        return false;
      const StringView text = *list;
      usize start = 0;
      for (usize i = 0; i < text.size(); ++i)
      {
        if (text[i] != '\n')
          continue;
        const auto model = model_of(text.substr(start, i - start));
        start = i + 1;
        if (!model)
          continue;
        const auto far = difference(*model);
        const f32 worst = far.value_or(9.0f);
        ok &= check(worst < 0.002f, String::format("{} at {}: {}", model->obj, model->time, worst).c_str());
      }
      return ok;
    }

    struct Loaded
    {
      usize meshes{0};
      usize triangles{0};
      usize targets{0};
      usize animations{0};
      usize warnings{0};
      bool has_normals{true};
    };

    auto loaded(StringView name, impaws::ImportFlags flags) -> Option<Loaded>
    {
      impaws::Report report;
      impaws::ImportOptions options;
      options.flags = flags;
      impaws::Host host;
      const auto file = impaws::Scene::load(String::format("{}/{}", IMPAWS_FBX_MODELS, name), options, report, host);
      if (!check(file.is_ok(), String(name).c_str()))
        return nullopt;
      Loaded out;
      out.meshes = file->data().meshes.size();
      out.animations = file->data().clips.size();
      out.warnings = report.entries().size();
      for (const impaws::Mesh &mesh : file->data().meshes)
      {
        out.targets += mesh.morph_targets.size();
        out.triangles += mesh.primitive == impaws::Primitive::Triangles ? mesh.indices.count() / 3 : 0;
        out.has_normals = out.has_normals && !mesh.normals.empty();
      }
      return out;
    }

    /** @brief Smooth surfaces, and those that move as another file says. same_as_obj() has their shapes. */
    auto surfaces_and_caches() -> bool
    {
      using impaws::ImportFlags;
      bool ok = true;
      // The first has a tip with many edges, and the second has weights on two levels.
      const auto cone = loaded("maya_cone_7500_binary.fbx", ImportFlags::None);
      ok &= check(cone && cone->triangles == 512 && cone->warnings == 0, "a cone is subdivided");
      const auto skinned = loaded("maya_game_sausage_7500_binary.fbx", ImportFlags::None);
      ok &= check(skinned && skinned->triangles == 704, "a mesh with a skin is subdivided");
      const auto coarse = loaded("maya_cone_7500_binary.fbx", ImportFlags::NoSubdivision);
      ok &= check(coarse && coarse->triangles == 30, "a cone as it is in the file");
      const auto die = loaded("zbrush_d20_7500_binary.fbx", ImportFlags::None);
      ok &= check(die && die->triangles == 44, "a die keeps its edges");

      const auto curves = loaded("maya_nurbs_curve_form_7700_binary.fbx", ImportFlags::None);
      ok &= check(curves && curves->meshes == 3 && curves->warnings == 0, "curves are lines");
      const auto invalid = loaded("synthetic_nurbs_invalid_7700_ascii.fbx", ImportFlags::None);
      ok &= check(invalid && invalid->warnings != 0, "NURBS that are not valid are left out");

      const auto moving = loaded("maya_cache_sine_7500_binary.fbx", ImportFlags::None);
      ok &= check(moving && moving->targets > 10 && moving->animations == 1 && moving->has_normals, "a cache");
      const auto still = loaded("maya_cache_sine_7500_binary.fbx", ImportFlags::NoExternalFiles);
      ok &= check(still && still->targets == 0 && still->warnings == 0, "no other files are read");
      const auto missing = loaded("synthetic_missing_cache_fail_7500_ascii.fbx", ImportFlags::None);
      ok &= check(missing && missing->targets == 0 && missing->warnings == 2, "a cache that is not there");
      return ok;
    }

    auto close(f32 found, f32 expected, AU_NULL_TERMINATED const char *what) -> bool
    {
      return check(std::fabs(found - expected) < 0.001f, what);
    }

    /** @brief The materials that ufbx's own tests know the values of. */
    auto materials() -> bool
    {
      const auto file =
          impaws::Scene::load(String::format("{}/{}", IMPAWS_FBX_MODELS, "blender_402_material_chart_7400_binary.fbx"));
      bool ok = check(file.is_ok(), "the chart");
      if (file.is_err())
        return false;
      const impaws::SceneData &scene = file->data();
      u32 seen = 0;
      for (const impaws::Material &material : scene.materials)
      {
        const bool is_color = material.name == StringView("BaseColor");
        const bool is_light = material.name == StringView("EmissiveFactor");
        if (is_color || is_light)
        {
          ++seen;
          ok &= close(is_color ? material.base_color_factor.x : material.emissive_factor.x, 0.25f, "red");
          ok &= close(is_color ? material.base_color_factor.y : material.emissive_factor.y, 0.125f, "green");
          ok &= close(is_color ? material.base_color_factor.z : material.emissive_factor.z, 0.5f, "blue");
        }
        if (material.name == StringView("BaseTexture"))
        {
          ++seen;
          ok &= check(material.base_color_texture.texture < scene.textures.size(), "a texture");
          ok &= close(material.base_color_factor.x, 1.0f, "a texture replaces the colour");
        }
      }
      ok &= check(seen == 3, "the materials");
      ok &= check(scene.cameras.size() == 1, "a camera");
      ok &= check(scene.lights.size() == 1, "a light");
      if (!scene.lights.empty())
        ok &= check(scene.lights[0].type == impaws::LightType::Directional, "a sun");
      if (!scene.cameras.empty())
      {
        ok &= check(scene.cameras[0].type == impaws::CameraType::Orthographic, "without perspective");
        ok &= close(scene.cameras[0].znear, 0.1f, "near");
        ok &= close(scene.cameras[0].zfar, 1000.0f, "far");
      }
      bool has_bytes = !scene.images.empty();
      for (const impaws::ImageData &image : scene.images)
        has_bytes = has_bytes && !image.bytes.empty();
      return ok & check(has_bytes, "the images are in the file");
    }

    auto is_refused(StringView name, impaws::Status status) -> bool
    {
      const auto file = impaws::Scene::load(String::format("{}/{}", IMPAWS_FBX_MODELS, name));
      return file.is_err() && file.unwrap_err().status() == status;
    }

    auto refused() -> bool
    {
      using enum impaws::Status;
      bool ok = check(is_refused("synthetic_node_cycle_fail_7700_ascii.fbx", ParseError), "a node inside itself");
      ok &= check(is_refused("synthetic_truncated_compressed_fail_7400_binary.fbx", ParseError), "cut off");
      ok &= check(is_refused("synthetic_unsupported_cube_fail_2000_binary.fbx", Unsupported), "an old version");
      ok &= check(is_refused("synthetic_id_collision_7500_ascii.fbx", LimitExceeded), "10,000 nodes in each other");
      ok &= check(is_refused("synthetic_cube_nan_7400_ascii.fbx", ValidationFailed), "a vertex that is not a number");
      return ok;
    }

    /** @brief A file that stops early, or has a wrong byte, gives a scene or an error, and never more than that. */
    auto damaged() -> bool
    {
      const auto file =
          filesystem::read_file(String::format("{}/{}", IMPAWS_FBX_MODELS, "maya_blend_inbetween_7500_binary.fbx"));
      if (!check(file.is_ok(), "the file"))
        return false;
      Vec<u8> changed;
      for (const char c : StringView(*file))
        changed.push_back(static_cast<u8>(c));
      const Span<const u8> all(changed);
      bool ok = true;
      for (usize size = 0; size < all.size() / 2; size += all.size() / 97 + 1)
        ok &= impaws::Scene::parse(all.first(size), "fbx").is_err();
      for (usize at = 27; at < changed.size(); at += changed.size() / 211 + 1)
      {
        const u8 before = changed[at];
        changed[at] = static_cast<u8>(before ^ 0xFFu);
        AU_UNUSED(impaws::Scene::parse(Span<const u8>(changed), "fbx"));
        changed[at] = before;
      }
      return check(ok, "half a file is an error");
    }

    /** @brief A tiny file that says that it has 1.6 GB of vertices is refused before there is memory for them. */
    auto huge_array() -> bool
    {
      const auto raw = [](const auto &bytes) -> String {
        String out;
        for (const u8 byte : bytes)
          out.push_back(static_cast<char>(byte));
        return out;
      };
      const auto number = [](u32 value) -> String {
        String out;
        for (u32 i = 0; i < 4; ++i)
          out.push_back(static_cast<char>((value >> (8 * i)) & 0xFFu));
        return out;
      };
      const auto text = [&](StringView value) -> String {
        String out("S");
        out.append(number(static_cast<u32>(value.size())));
        out.append(value);
        return out;
      };
      // Each node says where it ends.
      const auto node = [&](usize begin, StringView name, u32 count, StringView properties,
                            StringView inner) -> String {
        const usize end = begin + 13 + name.size() + properties.size() + inner.size();
        String out = number(static_cast<u32>(end));
        out.append(number(count));
        out.append(number(static_cast<u32>(properties.size())));
        out.push_back(static_cast<char>(name.size()));
        out.append(name);
        out.append(properties);
        out.append(inner);
        return out;
      };
      // The end of a list of nodes.
      const String nothing = raw(std::array<u8, 13>{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
      // A number of 64 bits, and then "a\0\1Geometry".
      String id = raw(std::array<u8, 9>{76, 1, 0, 0, 0, 0, 0, 0, 0});
      id.append(text(raw(std::array<u8, 11>{97, 0, 1, 71, 101, 111, 109, 101, 116, 114, 121})));
      id.append(text("Mesh"));
      String array("d");
      array.append(number(0x0C000000u)); // How many. With 32 bits, ufbx has another error from 2 GB on.
      array.append(number(1));           // Compressed,
      array.append(number(8));           // to so many bytes.
      array.append(raw(std::array<u8, 8>{120, 1, 3, 0, 0, 0, 0, 1}));

      const usize objects = 27;
      const usize geometry = objects + 13 + 7;
      const usize vertices = geometry + 13 + 8 + id.size();
      String inner = node(vertices, "Vertices", 1, array, "");
      inner.append(nothing);
      String outer = node(geometry, "Geometry", 3, id, inner);
      outer.append(nothing);
      // "Kaydara FBX Binary  \0\x1A\0"
      String file = raw(std::array<u8, 23>{75, 97,  121, 100, 97,  114, 97, 32, 70, 66, 88, 32,
                                           66, 105, 110, 97,  114, 121, 32, 32, 0,  26, 0});
      file.append(number(7400));
      file.append(node(objects, "Objects", 0, "", outer));
      file.append(nothing);
      Vec<u8> bytes;
      for (const char c : StringView(file))
        bytes.push_back(static_cast<u8>(c));
      const auto result = impaws::Scene::parse(Span<const u8>(bytes), "fbx");
      return check(result.is_err() && result.unwrap_err().status() == impaws::Status::LimitExceeded, "it is refused");
    }

    /** @brief A hundred keys that are a day apart do not become millions. */
    auto endless_animation() -> bool
    {
      String times;
      String values;
      for (i64 i = 0; i < 100; ++i)
      {
        times.append(String::format("{}{}", i == 0 ? "" : ",", i * 86400 * 46186158000));
        values.append(String::format("{}{}", i == 0 ? "" : ",", i * 7919 % 13));
      }
      const String file = String::format(
          "; FBX 7.4.0 project file\nFBXHeaderExtension: {{\nFBXVersion: 7400\n}}\nObjects: {{\n"
          "Model: 1, \"Model::a\", \"Null\" {{\n}}\nAnimationStack: 2, \"AnimStack::a\", \"\" {{\n}}\n"
          "AnimationLayer: 3, \"AnimLayer::a\", \"\" {{\n}}\nAnimationCurveNode: 4, \"AnimCurveNode::T\", \"\" {{\n"
          "Properties70: {{\nP: \"d|X\", \"Number\", \"\", \"A\",0\n}}\n}}\nAnimationCurve: 5, \"AnimCurve::\", \"\" "
          "{{\n"
          "KeyTime: *100 {{\na: {}\n}}\nKeyValueFloat: *100 {{\na: {}\n}}\nKeyAttrFlags: *1 {{\na: 8456\n}}\n"
          "KeyAttrDataFloat: *4 {{\na: 1,1,218434821,0\n}}\nKeyAttrRefCount: *1 {{\na: 100\n}}\n}}\n}}\nConnections: "
          "{{\n"
          "C: \"OO\",1,0\nC: \"OO\",3,2\nC: \"OO\",4,3\nC: \"OP\",4,1, \"Lcl Translation\"\n"
          "C: \"OP\",5,4, \"d|X\"\n}}\n",
          times, values);
      Vec<u8> bytes;
      for (const char c : StringView(file))
        bytes.push_back(static_cast<u8>(c));
      const auto scene = impaws::Scene::parse(Span<const u8>(bytes), "fbx");
      if (!check(scene.is_ok() && scene->data().clips.size() == 1 && scene->data().clips[0].channels.size() == 1,
                 "its animation"))
        return false;
      const usize keys = scene->data().clips[0].channels[0].times.size();
      return check(keys >= 100 && keys < 300000, "not too many keys");
    }

    /** @brief Files before version 7 can have any number as the time of a key. */
    auto key_times() -> bool
    {
      const auto import_with = [](StringView time) -> impaws::Status {
        const String file = String::format("FBXHeaderExtension:  {{\n"
                                           "FBXHeaderVersion: 1003\n"
                                           "FBXVersion: 6100\n"
                                           "}}\n"
                                           "Objects:  {{\n"
                                           "Model: \"Model::a\", \"Null\" {{\n"
                                           "Version: 232\n"
                                           "}}\n"
                                           "}}\n"
                                           "Connections:  {{\n"
                                           "Connect: \"OO\", \"Model::a\", \"Model::Scene\"\n"
                                           "}}\n"
                                           "Takes:  {{\n"
                                           "Current: \"T\"\n"
                                           "Take: \"T\" {{\n"
                                           "LocalTime: 0,46186158000\n"
                                           "ReferenceTime: 0,46186158000\n"
                                           "Model: \"Model::a\" {{\n"
                                           "Version: 1.1\n"
                                           "Channel: \"Transform\" {{\n"
                                           "Channel: \"T\" {{\n"
                                           "Channel: \"X\" {{\n"
                                           "Default: 0\n"
                                           "KeyVer: 4005\n"
                                           "KeyCount: 2\n"
                                           "Key: 0,0,L,{},1,L\n"
                                           "}}\n"
                                           "}}\n"
                                           "}}\n"
                                           "}}\n"
                                           "}}\n"
                                           "}}\n",
                                           time);
        Vec<u8> bytes;
        for (const char c : StringView(file))
          bytes.push_back(static_cast<u8>(c));
        const auto scene = impaws::Scene::parse(Span<const u8>(bytes), "fbx");
        return scene.is_ok() ? impaws::Status::Ok : scene.unwrap_err().status();
      };
      bool ok = check(import_with("46186158000") == impaws::Status::Ok, "a second");
      for (const StringView time : {"1e999", "-1e999", "nan"})
        ok &= check(import_with(time) == impaws::Status::ParseError, "a time that is not a number");
      // It only has to come to an end.
      for (const StringView time : {"1e300", "-1e300", "1e25", "9e18", "1e-300"})
        AU_UNUSED(import_with(time));
      return ok;
    }

    // Numbers that no whole number can hold: in a picture's bytes, and as the frame rate. Undefined behavior before.
    auto huge_numbers() -> bool
    {
      bool ok = true;
      for (const StringView number : {"1", "3e180", "-3e180", "1e999", "nan", "9223372036854775808.0"})
      {
        const String file = String::format("; FBX 6.1.0 project file\n"
                                           "FBXHeaderExtension:  {{\n"
                                           "FBXHeaderVersion: 1003\n"
                                           "FBXVersion: 6100\n"
                                           "SceneInfo: \"SceneInfo::GlobalInfo\", \"UserData\" {{\n"
                                           "Type: \"UserData\"\n"
                                           "Thumbnail:  {{\n"
                                           "Version: 100\n"
                                           "Format: 1\n"
                                           "Size: 1\n"
                                           "ImageData: {},2.5,{}\n"
                                           "}}\n"
                                           "}}\n"
                                           "}}\n"
                                           "Settings:  {{\n"
                                           "FrameRate: {}\n"
                                           "}}\n",
                                           number, number, number);
        Vec<u8> bytes;
        for (const char c : StringView(file))
          bytes.push_back(static_cast<u8>(c));
        ok &= check(impaws::Scene::parse(Span<const u8>(bytes), "fbx").is_ok(), "a file with a huge number");
      }
      return ok;
    }

    // A subdivided mesh with more bones than vertices. Each bone has to keep its weight.
    auto many_bones() -> bool
    {
      constexpr u32 BONES = 40;
      String file("; FBX 7.4.0 project file\n"
                  "FBXHeaderExtension:  {\n"
                  "FBXVersion: 7400\n"
                  "SceneInfo: \"SceneInfo::GlobalInfo\", \"UserData\" {\n"
                  "Properties70:  {\n"
                  "P: \"Original|ApplicationName\", \"KString\", \"\", \"\", \"Maya\"\n"
                  "}\n"
                  "}\n"
                  "}\n"
                  "Objects:  {\n"
                  "Geometry: 1, \"Geometry::a\", \"Mesh\" {\n"
                  "Vertices: *9 {\na: 0,0,0,1,0,0,0,1,0\n}\n"
                  "PolygonVertexIndex: *3 {\na: 0,1,-3\n}\n"
                  "Smoothness: 2\n"
                  "PreviewDivisionLevels: 2\n"
                  "}\n"
                  "Model: 2, \"Model::a\", \"Mesh\" {\nVersion: 232\n}\n"
                  "Deformer: 3, \"Deformer::a\", \"Skin\" {\nVersion: 101\n}\n");
      String connections("Connections:  {\n"
                         "C: \"OO\",2,0\n"
                         "C: \"OO\",1,2\n"
                         "C: \"OO\",3,1\n");
      for (u32 i = 0; i < BONES; ++i)
      {
        file.append(String::format("Model: {}, \"Model::{}\", \"LimbNode\" {{\nVersion: 232\n}}\n"
                                   "Deformer: {}, \"SubDeformer::{}\", \"Cluster\" {{\n"
                                   "Indexes: *3 {{\na: 0,1,2\n}}\n"
                                   "Weights: *3 {{\na: 1,1,1\n}}\n"
                                   "}}\n",
                                   100 + i, i, 1000 + i, i));
        connections.append(
            String::format("C: \"OO\",{},0\nC: \"OO\",{},3\nC: \"OO\",{},{}\n", 100 + i, 1000 + i, 100 + i, 1000 + i));
      }
      file.append("}\n");
      file.append(connections);
      file.append("}\n");
      Vec<u8> bytes;
      for (const char c : StringView(file))
        bytes.push_back(static_cast<u8>(c));
      const auto scene = impaws::Scene::parse(Span<const u8>(bytes), "fbx");
      if (!check(scene.is_ok(), "a mesh with many bones"))
        return false;
      const auto &data = scene.unwrap().data();
      return check(data.meshes.size() == 1 && data.meshes[0].positions.size() > 3, "it is subdivided");
    }

    auto declare_tests() -> void override
    {
      add_test("huge_array", [this]() -> bool { return huge_array(); });
      add_test("endless_animation", [this]() -> bool { return endless_animation(); });
      add_test("key_times", [this]() -> bool { return key_times(); });
      add_test("huge_numbers", [this]() -> bool { return huge_numbers(); });
      add_test("many_bones", [this]() -> bool { return many_bones(); });
      add_test("materials", [this]() -> bool { return materials(); });
      add_test("refused", [this]() -> bool { return refused(); });
      add_test("damaged", [this]() -> bool { return damaged(); });
      add_test("surfaces_and_caches", [this]() -> bool { return surfaces_and_caches(); });
      add_test("same_as_obj", [this]() -> bool { return same_as_obj(); });
    }
  };

  // SAFETY: only adds to a list that is made when it is first used, so the order of globals does not matter.
  AU_UNSAFE const test::AutoRegister<FbxBlock> _registered;
} // namespace

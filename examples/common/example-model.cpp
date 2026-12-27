// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

module;

#include <algorithm>
#include <cmath>
#include <utility>

#include <auxid/macros.hpp>
#include <auxid/validator.hpp>

module example.model;

import auxid;
import iamath;
import impaws;

namespace example
{
  using namespace iamath;

  namespace
  {
    auto copy_of(Span<const u8> bytes) -> Vec<u8>
    {
      Vec<u8> copy(bytes.size());
      for (usize i = 0; i < bytes.size(); ++i)
        copy[i] = bytes[i];
      return copy;
    }

    /** @brief Four weights are enough for the examples, so what is left of them has to be 1 again. */
    auto with_sum_of_one(const vec4 &weights) -> vec4
    {
      const f32 sum = weights.x + weights.y + weights.z + weights.w;
      return sum > 0.0f ? weights * (1.0f / sum) : vec4(1.0f, 0.0f, 0.0f, 0.0f);
    }

    /** @brief The image of the base color as it is in its file. Empty if there is none. */
    auto read_image(const impaws::SceneData &scene, u32 material, StringView directory) -> Result<Vec<u8>>
    {
      const u32 texture = scene.materials[material].base_color_texture.texture;
      if (texture == impaws::INVALID_INDEX || scene.textures[texture].image == impaws::INVALID_INDEX)
        return Vec<u8>();
      const impaws::ImageData &image = scene.images[scene.textures[texture].image];
      if (image.source == impaws::ImageSource::Embedded)
        return copy_of(image.bytes);
      // Impaws only names files with images. Opening them is up to the program.
      const String file = AU_TRY(filesystem::read_file(String::format("{}{}", directory, image.uri)));
      return copy_of(file.as_bytes());
    }

    /** @brief One value of a channel, which are 3 or 4 numbers. */
    auto value_at(Span<const f32> values, usize key, u32 width) -> vec4
    {
      const usize first = key * width;
      return {values[first], values[first + 1], values[first + 2], width == 4 ? values[first + 3] : 0.0f};
    }

    auto to_quat(const vec4 &v) -> quat
    {
      return {v.x, v.y, v.z, v.w};
    }

    /** @brief The value of a channel at a time in seconds. */
    auto sample(const impaws::Channel &channel, f32 seconds) -> vec4
    {
      const Span<const f32> times = channel.times;
      if (seconds <= times[0])
        return value_at(channel.values, 0, channel.width);
      usize next = 1;
      while (next < times.size() && times[next] <= seconds)
        ++next;
      const usize last = next - 1;
      const vec4 from = value_at(channel.values, last, channel.width);
      if (next == times.size() || channel.interpolation == impaws::Interpolation::Step)
        return from;

      const vec4 to = value_at(channel.values, next, channel.width);
      const f32 length = times[next] - times[last];
      const f32 at = (seconds - times[last]) / length;
      if (channel.interpolation == impaws::Interpolation::CubicSpline)
      {
        // A curve that leaves `from` and reaches `to` in the directions of the tangents, as in glTF.
        const vec4 leaving = value_at(channel.out_tangents, last, channel.width) * length;
        const vec4 reaching = value_at(channel.in_tangents, next, channel.width) * length;
        const f32 at2 = at * at;
        const f32 at3 = at2 * at;
        const vec4 value = from * (2.0f * at3 - 3.0f * at2 + 1.0f) + leaving * (at3 - 2.0f * at2 + at) +
                           to * (3.0f * at2 - 2.0f * at3) + reaching * (at3 - at2);
        if (channel.path != impaws::ChannelPath::Rotation)
          return value;
        const quat turned = normalize(to_quat(value)).value_or(quat{});
        return {turned.x, turned.y, turned.z, turned.w};
      }
      if (channel.path == impaws::ChannelPath::Rotation)
      {
        const quat turned = slerp(to_quat(from), to_quat(to), at);
        return {turned.x, turned.y, turned.z, turned.w};
      }
      return from * (1.0f - at) + to * at;
    }
  } // namespace

  AnimatedModel::AnimatedModel(impaws::Scene scene) : m_scene(std::move(scene))
  {
  }

  auto AnimatedModel::load(StringView path) -> Result<AnimatedModel>
  {
    AnimatedModel model(AU_TRY(impaws::Scene::load(path)));
    const impaws::SceneData &scene = model.m_scene.data();

    const usize slash = path.find_last_of("/\\");
    const StringView directory = slash == StringView::npos ? StringView() : path.substr(0, slash + 1);
    for (u32 i = 0; i < scene.materials.size(); ++i)
    {
      model.m_materials.push_back({.image = AU_TRY(read_image(scene, i, directory))});
    }

    model.add_joints();
    model.add_meshes();
    if (model.m_indices.empty())
      return fail(Status::NotFound, "there are no triangles in this file");

    const Vec<mat4> pose = model.rest_pose();
    bool is_first = true;
    for (const SkinnedVertex &vertex : model.m_vertices)
    {
      const vec3 p = moved(vertex, pose).position;
      Bounds &b = model.m_bounds;
      b.min = is_first ? p : vec3(std::min(b.min.x, p.x), std::min(b.min.y, p.y), std::min(b.min.z, p.z));
      b.max = is_first ? p : vec3(std::max(b.max.x, p.x), std::max(b.max.y, p.y), std::max(b.max.z, p.z));
      is_first = false;
    }
    return model;
  }

  auto AnimatedModel::add_joints() -> void
  {
    const impaws::SceneData &scene = m_scene.data();
    for (const impaws::Skeleton &skeleton : scene.skeletons)
    {
      m_first_joint_of_skeleton.push_back(static_cast<u32>(m_joints.size()));
      for (usize i = 0; i < skeleton.joint_nodes.size(); ++i)
        m_joints.push_back({.node = skeleton.joint_nodes[i], .inverse_bind = skeleton.inverse_bind[i]});
    }
    // A mesh without a skeleton moves with its node. With a joint for that, the shader has to know only one way.
    m_first_node_joint = static_cast<u32>(m_joints.size());
    for (u32 node = 0; node < scene.nodes.size(); ++node)
    {
      if (!scene.nodes[node].meshes.empty())
        m_joints.push_back({.node = node});
    }
  }

  auto AnimatedModel::add_meshes() -> void
  {
    // A mesh can be in more than one node.
    for (u32 node = 0; node < m_scene.data().nodes.size(); ++node)
    {
      for (usize i = 0; i < m_scene.data().nodes[node].meshes.size(); ++i)
        add_mesh(node, m_scene.data().nodes[node].meshes[i]);
    }
  }

  auto AnimatedModel::add_mesh(u32 node, u32 mesh_index) -> void
  {
    const impaws::Mesh &mesh = m_scene.data().meshes[mesh_index];
    if (mesh.primitive != impaws::Primitive::Triangles)
      return;

    const bool has_skeleton = mesh.skeleton != impaws::INVALID_INDEX && !mesh.skin.empty();
    u32 first_joint = has_skeleton ? m_first_joint_of_skeleton[mesh.skeleton] : m_first_node_joint;
    while (!has_skeleton && m_joints[first_joint].node != node)
      ++first_joint;

    const vec4 color = m_scene.data().materials[mesh.material].base_color_factor;
    const u32 uv_set = m_scene.data().materials[mesh.material].base_color_texture.uv_set;
    const u32 first_vertex = static_cast<u32>(m_vertices.size());
    for (u32 i = 0; i < mesh.vertex_count; ++i)
    {
      SkinnedVertex vertex{.position = mesh.positions[i],
                           .normal = {0.0f, 1.0f, 0.0f},
                           .color = {color.x, color.y, color.z},
                           .weights = {1.0f, 0.0f, 0.0f, 0.0f}};
      // A mesh can be without these.
      if (!mesh.normals.empty())
        vertex.normal = mesh.normals[i];
      if (uv_set < mesh.uv_sets.size())
        vertex.uv = mesh.uv_sets[uv_set].uv[i];
      u16vec4 joints{};
      if (has_skeleton)
      {
        joints = mesh.skin[0].joints[i];
        vertex.weights = with_sum_of_one(mesh.skin[0].weights[i]);
      }
      vertex.joints = {static_cast<u16>(first_joint + joints.x), static_cast<u16>(first_joint + joints.y),
                       static_cast<u16>(first_joint + joints.z), static_cast<u16>(first_joint + joints.w)};
      m_vertices.push_back(vertex);
    }

    const u32 first_index = static_cast<u32>(m_indices.size());
    const u32 index_count = static_cast<u32>(mesh.indices.count());
    for (u32 i = 0; i < index_count; ++i)
      m_indices.push_back(first_vertex + mesh.indices.at(i));
    m_parts.push_back({.first_index = first_index, .index_count = index_count, .material = mesh.material});
  }

  auto AnimatedModel::vertices() const -> Span<const SkinnedVertex>
  {
    return m_vertices;
  }

  auto AnimatedModel::indices() const -> Span<const u32>
  {
    return m_indices;
  }

  auto AnimatedModel::parts() const -> Span<const Part>
  {
    return m_parts;
  }

  auto AnimatedModel::materials() const -> Span<const Material>
  {
    return m_materials;
  }

  auto AnimatedModel::bounds() const -> Bounds
  {
    return m_bounds;
  }

  auto AnimatedModel::find_clip(StringView name) const -> Option<u32>
  {
    const auto clips = m_scene.data().clips;
    for (u32 i = 0; i < clips.size(); ++i)
    {
      if (clips[i].name == name)
        return i;
    }
    return nullopt;
  }

  auto AnimatedModel::clip_count() const -> u32
  {
    return static_cast<u32>(m_scene.data().clips.size());
  }

  auto AnimatedModel::clip_duration(u32 clip) const -> f32
  {
    return m_scene.data().clips[clip].duration;
  }

  auto AnimatedModel::joint_count() const -> u32
  {
    return static_cast<u32>(m_joints.size());
  }

  auto AnimatedModel::rest_pose() const -> Vec<mat4>
  {
    Vec<mat4> matrices;
    for (const Joint &joint : m_joints)
      matrices.push_back(m_scene.data().nodes[joint.node].world_matrix * joint.inverse_bind);
    return matrices;
  }

  auto AnimatedModel::pose(u32 clip_index, f32 seconds) const -> Vec<mat4>
  {
    const impaws::SceneData &scene = m_scene.data();
    const impaws::AnimationClip &clip = scene.clips[clip_index];
    const f32 time = clip.duration > 0.0f ? std::fmod(seconds, clip.duration) : 0.0f;

    // Where each node is, seen from its parent. The channels replace what they animate.
    struct Local
    {
      vec3 translation{};
      quat rotation{};
      vec3 scale{};
      bool is_animated{false};
    };

    Vec<Local> locals;
    for (const impaws::Node &node : scene.nodes)
      locals.push_back({.translation = node.translation, .rotation = node.rotation, .scale = node.scale});
    for (const impaws::Channel &channel : clip.channels)
    {
      if (channel.path == impaws::ChannelPath::MorphWeights || channel.times.empty())
        continue;
      const vec4 value = sample(channel, time);
      Local &local = locals[channel.node];
      local.is_animated = true;
      if (channel.path == impaws::ChannelPath::Translation)
        local.translation = {value.x, value.y, value.z};
      else if (channel.path == impaws::ChannelPath::Rotation)
        local.rotation = to_quat(value);
      else
        local.scale = {value.x, value.y, value.z};
    }

    // And in the world. A parent always comes before its children, so one round is enough.
    Vec<mat4> worlds;
    for (usize i = 0; i < scene.nodes.size(); ++i)
    {
      const impaws::Node &node = scene.nodes[i];
      const mat4 local = locals[i].is_animated ? compose(locals[i].translation, locals[i].rotation, locals[i].scale)
                                               : node.local_matrix;
      worlds.push_back(node.parent == impaws::INVALID_INDEX ? local : worlds[node.parent] * local);
    }

    Vec<mat4> matrices;
    for (const Joint &joint : m_joints)
      matrices.push_back(worlds[joint.node] * joint.inverse_bind);
    return matrices;
  }

  auto load_model(StringView path) -> Result<Model>
  {
    const AnimatedModel animated = AU_TRY(AnimatedModel::load(path));
    const Vec<mat4> pose = animated.rest_pose();

    Model model{.bounds = animated.bounds()};
    for (const SkinnedVertex &vertex : animated.vertices())
      model.vertices.push_back(moved(vertex, pose));
    for (const u32 index : animated.indices())
      model.indices.push_back(index);
    for (const Part &part : animated.parts())
      model.parts.push_back(part);
    for (const Material &material : animated.materials())
      model.materials.push_back({.image = copy_of(material.image)});
    return model;
  }

  auto moved(const SkinnedVertex &v, Span<const mat4> pose) -> Vertex
  {
    const mat4 &a = pose[v.joints.x];
    const mat4 &b = pose[v.joints.y];
    const mat4 &c = pose[v.joints.z];
    const mat4 &d = pose[v.joints.w];
    const vec3 normal = transform_direction(a, v.normal) * v.weights.x +
                        transform_direction(b, v.normal) * v.weights.y +
                        transform_direction(c, v.normal) * v.weights.z + transform_direction(d, v.normal) * v.weights.w;
    return {
        .position = transform_point(a, v.position) * v.weights.x + transform_point(b, v.position) * v.weights.y +
                    transform_point(c, v.position) * v.weights.z + transform_point(d, v.position) * v.weights.w,
        .normal = normalize(normal).value_or(vec3{}),
        .uv = v.uv,
        .color = v.color,
    };
  }

  auto camera(const Bounds &bounds, f32 angle, f32 aspect, DepthRange depth) -> mat4
  {
    const vec3 middle = (bounds.min + bounds.max) * 0.5f;
    const f32 radius = std::max(length(bounds.max - bounds.min) * 0.5f, 1.0e-6f);
    const vec3 direction(std::sin(angle), 0.25f, std::cos(angle));
    const mat4 view = look_at(middle + direction * (radius * 2.7f), middle, vec3(0.0f, 1.0f, 0.0f)).value_or(mat4{});
    const mat4 projection =
        perspective(Angle::from_degrees(45.0f), aspect, radius * 0.1f, radius * 10.0f, depth).value_or(mat4{});
    return projection * view;
  }
} // namespace example

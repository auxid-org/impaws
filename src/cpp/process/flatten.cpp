// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.
module;

#include <auxid/macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

module impaws.process;

namespace impaws::internal::process
{
  namespace
  {
    using iamath::vec3;

    /** @brief A transform for the points and directions of a mesh. */
    struct Place
    {
      std::array<vec3, 3> axes{};
      std::array<vec3, 3> normal_axes{}; ///< For normals, which stay upright even if the scale is not uniform.
      vec3 move{};
      bool is_mirrored{false};
    };

    auto place_of(const iamath::mat4 &matrix) -> Place
    {
      const std::array<f32, 16> n = iamath::to_numbers(matrix);
      Place out;
      f32 largest = 0.0f;
      for (usize i = 0; i < 3; ++i)
      {
        out.axes[i] = vec3{n[i * 4], n[i * 4 + 1], n[i * 4 + 2]};
        for (usize k = 0; k < 3; ++k)
          largest = std::max(largest, std::fabs(n[i * 4 + k]));
      }
      out.move = vec3{n[12], n[13], n[14]};
      // Very small scales would vanish in the products.
      const f32 scale = largest > 0.0f ? 1.0f / largest : 0.0f;
      const vec3 x = out.axes[0] * scale;
      const vec3 y = out.axes[1] * scale;
      const vec3 z = out.axes[2] * scale;
      out.is_mirrored = iamath::dot(iamath::cross(x, y), z) < 0.0f;
      const f32 sign = out.is_mirrored ? -1.0f : 1.0f;
      out.normal_axes = {iamath::cross(y, z) * sign, iamath::cross(z, x) * sign, iamath::cross(x, y) * sign};
      return out;
    }

    auto along(const std::array<vec3, 3> &axes, const vec3 &v) -> vec3
    {
      return axes[0] * v.x + axes[1] * v.y + axes[2] * v.z;
    }

    /** @brief Moves directions, which keep the length 1, and gives the factor that their deltas need. */
    auto turn(vec3 &direction, const std::array<vec3, 3> &axes) -> f32
    {
      const vec3 turned = along(axes, direction);
      const auto unit = iamath::normalize(turned);
      if (!unit)
        return 0.0f;
      direction = *unit;
      return 1.0f / iamath::length(turned);
    }

    auto turn_deltas(Vec<vec3> &deltas, const std::array<vec3, 3> &axes, const Vec<f32> &factors) -> void
    {
      for (usize i = 0; i < deltas.size(); ++i)
        deltas[i] = along(axes, deltas[i]) * (i < factors.size() ? factors[i] : 1.0f);
    }

    auto move_mesh(MeshEdit &mesh, const iamath::mat4 &matrix) -> void
    {
      const Place place = place_of(matrix);
      for (vec3 &p : mesh.positions)
        p = along(place.axes, p) + place.move;
      Vec<f32> normal_factors;
      for (vec3 &n : mesh.normals)
        normal_factors.push_back(turn(n, place.normal_axes));
      Vec<f32> tangent_factors;
      for (iamath::vec4 &t : mesh.tangents)
      {
        vec3 direction{t.x, t.y, t.z};
        tangent_factors.push_back(turn(direction, place.axes));
        t = iamath::vec4{direction.x, direction.y, direction.z, place.is_mirrored ? -t.w : t.w};
      }
      for (TargetEdit &target : mesh.targets)
      {
        turn_deltas(target.positions, place.axes, Vec<f32>());
        turn_deltas(target.normals, place.normal_axes, normal_factors);
        turn_deltas(target.tangents, place.axes, tangent_factors);
      }
      // A mirror turns the front of a triangle to the back.
      if (place.is_mirrored && mesh.from.primitive == Primitive::Triangles)
        for (usize i = 0; i + 3 <= mesh.indices.size(); i += 3)
          std::swap(mesh.indices[i + 1], mesh.indices[i + 2]);
    }

    struct Roles
    {
      Vec<u8> moves{}; ///< It can move, because it or a node above it is animated or a joint.
      Vec<u8> stays{}; ///< It is needed: it moves, holds a camera or a light, or a node below it does.
    };

    auto roles_of(const SceneData &scene) -> Roles
    {
      Roles out;
      out.moves.resize(scene.nodes.size(), 0);
      out.stays.resize(scene.nodes.size(), 0);
      for (const AnimationClip &clip : scene.clips)
        for (const Channel &channel : clip.channels)
          out.moves[channel.node] = 1;
      for (const Skeleton &skeleton : scene.skeletons)
      {
        for (const u32 node : skeleton.joint_nodes)
          out.moves[node] = 1;
        if (skeleton.root_node != INVALID_INDEX)
          out.stays[skeleton.root_node] = 1;
      }
      // Parents come before their children.
      for (usize i = 0; i < scene.nodes.size(); ++i)
      {
        const Node &node = scene.nodes[i];
        if (node.parent != INVALID_INDEX && out.moves[node.parent] != 0)
          out.moves[i] = 1;
        if (out.moves[i] != 0 || node.camera != INVALID_INDEX || node.light != INVALID_INDEX)
          out.stays[i] = 1;
      }
      for (usize i = scene.nodes.size(); i-- > 0;)
        if (out.stays[i] != 0 && scene.nodes[i].parent != INVALID_INDEX)
          out.stays[scene.nodes[i].parent] = 1;
      return out;
    }
  } // namespace

  auto flatten(const Arena &AU_IN(arena) arena, const SceneData AU_IN(arena) & scene) -> Result<SceneData AU_IN(arena)>
  {
    const Roles roles = roles_of(scene);
    const iamath::mat4 no_change{};

    // Meshes that a node draws where it stands get a copy for each such node. All others stay as they are.
    Vec<u8> is_copied;
    is_copied.resize(scene.meshes.size(), 0);
    Vec<u8> is_drawn;
    is_drawn.resize(scene.meshes.size(), 0);
    for (usize i = 0; i < scene.nodes.size(); ++i)
      for (const u32 mesh : scene.nodes[i].meshes)
        (roles.moves[i] != 0 ? is_drawn : is_copied)[mesh] = 1;
    Vec<Mesh> meshes;
    Vec<u32> new_mesh;
    for (usize i = 0; i < scene.meshes.size(); ++i)
    {
      const bool stays = is_drawn[i] != 0 || is_copied[i] == 0;
      new_mesh.push_back(stays ? static_cast<u32>(meshes.size()) : INVALID_INDEX);
      if (stays)
        meshes.push_back(scene.meshes[i]);
    }

    Vec<u32> new_node;
    u32 count = 0;
    for (usize i = 0; i < scene.nodes.size(); ++i)
      new_node.push_back(roles.stays[i] != 0 ? count++ : INVALID_INDEX);

    Vec<Node> nodes;
    Vec<u32> roots;
    Vec<u32> standing;
    for (usize i = 0; i < scene.nodes.size(); ++i)
    {
      const Node &from = scene.nodes[i];
      Vec<u32> drawn;
      for (const u32 mesh : from.meshes)
      {
        if (roles.moves[i] != 0)
        {
          drawn.push_back(new_mesh[mesh]);
          continue;
        }
        standing.push_back(static_cast<u32>(meshes.size()));
        Mesh copy = scene.meshes[mesh];
        // The place of a mesh with a skeleton comes from its joints alone.
        if (copy.skin.empty() && iamath::to_numbers(from.world_matrix) != iamath::to_numbers(no_change))
        {
          MeshEdit edit = edit_of(copy);
          move_mesh(edit, from.world_matrix);
          copy = AU_TRY(keep_mesh(arena, edit));
        }
        if (copy.name.empty())
          copy.name = from.name;
        meshes.push_back(copy);
      }
      if (roles.stays[i] == 0)
        continue;
      Vec<u32> children;
      for (const u32 child : from.children)
        if (roles.stays[child] != 0)
          children.push_back(new_node[child]);
      Node node = from;
      node.children = AU_TRY(arena.keep(children));
      node.meshes = AU_TRY(arena.keep(drawn));
      if (from.parent == INVALID_INDEX)
        roots.push_back(new_node[i]);
      else
        node.parent = new_node[from.parent];
      nodes.push_back(node);
    }
    if (!standing.empty())
    {
      roots.push_back(static_cast<u32>(nodes.size()));
      Node node;
      node.name = AU_TRY(arena.keep_text("static"));
      node.meshes = AU_TRY(arena.keep(standing));
      nodes.push_back(node);
    }

    SceneData out = scene;
    out.meshes = AU_TRY(arena.keep(meshes));
    out.nodes = AU_TRY(arena.keep(nodes));
    out.root_nodes = AU_TRY(arena.keep(roots));

    Vec<Skeleton> skeletons;
    for (const Skeleton &from : scene.skeletons)
    {
      Vec<u32> joints;
      for (const u32 node : from.joint_nodes)
        joints.push_back(new_node[node]);
      Skeleton skeleton = from;
      skeleton.joint_nodes = AU_TRY(arena.keep(joints));
      if (from.root_node != INVALID_INDEX)
        skeleton.root_node = new_node[from.root_node];
      skeletons.push_back(skeleton);
    }
    out.skeletons = AU_TRY(arena.keep(skeletons));

    Vec<AnimationClip> clips;
    for (const AnimationClip &from : scene.clips)
    {
      Vec<Channel> channels;
      for (const Channel &old : from.channels)
      {
        Channel channel = old;
        channel.node = new_node[old.node];
        channels.push_back(channel);
      }
      AnimationClip clip = from;
      clip.channels = AU_TRY(arena.keep(channels));
      clips.push_back(clip);
    }
    out.clips = AU_TRY(arena.keep(clips));
    return out;
  }
} // namespace impaws::internal::process

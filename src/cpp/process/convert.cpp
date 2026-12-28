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

#include <array>
#include <cmath>
#include <utility>

module impaws.process;

namespace impaws::internal::process
{
  namespace
  {
    using iamath::vec3;

    auto mirrored(const vec3 &v) -> vec3
    {
      return vec3{v.x, v.y, -v.z};
    }

    auto mirrored(const iamath::quat &q) -> iamath::quat
    {
      return iamath::quat{-q.x, -q.y, q.z, q.w};
    }

    auto mirrored(const iamath::mat4 &m) -> iamath::mat4
    {
      std::array<f32, 16> n = iamath::to_numbers(m);
      // The third row and the third column, but not the number that is in both.
      for (const usize i : {2u, 6u, 14u, 8u, 9u, 11u})
        n[i] = -n[i];
      return iamath::from_numbers(n);
    }

    auto mirror(Vec<vec3> &all) -> void
    {
      for (vec3 &v : all)
        v = mirrored(v);
    }

    auto mirror(MeshEdit &mesh) -> void
    {
      mirror(mesh.positions);
      mirror(mesh.normals);
      // The bitangent is a cross product, which a mirror turns around.
      for (iamath::vec4 &t : mesh.tangents)
        t = iamath::vec4{t.x, t.y, -t.z, -t.w};
      for (TargetEdit &target : mesh.targets)
      {
        mirror(target.positions);
        mirror(target.normals);
        mirror(target.tangents);
      }
    }

    /** @brief The signs that turn values of a channel into those of the mirrored scene. */
    auto mirrored(const Arena &AU_IN(arena) arena, Span<const f32> from, ChannelPath path)
        -> Result<Span<const f32> AU_IN(arena)>
    {
      Vec<f32> out;
      out.reserve(from.size());
      for (usize i = 0; i < from.size(); ++i)
      {
        const bool turns = path == ChannelPath::Rotation ? i % 4 < 2 : path == ChannelPath::Translation && i % 3 == 2;
        out.push_back(turns ? -from[i] : from[i]);
      }
      return arena.keep(out);
    }

    /** @brief Changes the transform of a texture so that it does the same for coordinates with v upside down. */
    auto turn_over(TextureRef &ref) -> void
    {
      TextureTransform &t = ref.transform;
      const f32 sine = std::sin(t.rotation);
      const f32 cosine = std::cos(t.rotation);
      t.offset = iamath::vec2{t.offset.x + sine * t.scale.y, 1.0f - t.offset.y - cosine * t.scale.y};
      t.rotation = -t.rotation;
    }

    auto turn_over(Material &m) -> void
    {
      turn_over(m.base_color_texture);
      turn_over(m.metallic_roughness_texture);
      turn_over(m.normal_texture);
      turn_over(m.occlusion_texture);
      turn_over(m.emissive_texture);
      turn_over(m.specular.texture);
      turn_over(m.specular.color_texture);
      turn_over(m.clearcoat.texture);
      turn_over(m.clearcoat.roughness_texture);
      turn_over(m.clearcoat.normal_texture);
      turn_over(m.sheen.color_texture);
      turn_over(m.sheen.roughness_texture);
      turn_over(m.transmission.texture);
      turn_over(m.volume.thickness_texture);
      turn_over(m.anisotropy.texture);
      turn_over(m.iridescence.texture);
      turn_over(m.iridescence.thickness_texture);
      turn_over(m.legacy.diffuse_texture);
      turn_over(m.legacy.specular_texture);
      turn_over(m.legacy.ambient_texture);
      turn_over(m.legacy.emissive_texture);
      turn_over(m.legacy.shininess_texture);
      turn_over(m.legacy.opacity_texture);
      turn_over(m.legacy.bump_texture);
    }

    auto mirror_scene(const Arena &AU_IN(arena) arena, SceneData AU_IN(arena) & scene) -> Result<void>
    {
      scene.origin.z = 0.0 - scene.origin.z;
      Vec<Node> nodes;
      for (const Node &from : scene.nodes)
      {
        Node node = from;
        node.translation = mirrored(from.translation);
        node.rotation = mirrored(from.rotation);
        node.local_matrix = mirrored(from.local_matrix);
        node.world_matrix = mirrored(from.world_matrix);
        nodes.push_back(node);
      }
      scene.nodes = AU_TRY(arena.keep(nodes));

      Vec<Skeleton> skeletons;
      for (const Skeleton &from : scene.skeletons)
      {
        Vec<iamath::mat4> matrices;
        for (const iamath::mat4 &m : from.inverse_bind)
          matrices.push_back(mirrored(m));
        Skeleton skeleton = from;
        skeleton.inverse_bind = AU_TRY(arena.keep(matrices));
        skeletons.push_back(skeleton);
      }
      scene.skeletons = AU_TRY(arena.keep(skeletons));

      Vec<AnimationClip> clips;
      for (const AnimationClip &from : scene.clips)
      {
        Vec<Channel> channels;
        for (const Channel &old : from.channels)
        {
          Channel channel = old;
          if (old.path == ChannelPath::Translation || old.path == ChannelPath::Rotation)
          {
            channel.values = AU_TRY(mirrored(arena, old.values, old.path));
            channel.in_tangents = AU_TRY(mirrored(arena, old.in_tangents, old.path));
            channel.out_tangents = AU_TRY(mirrored(arena, old.out_tangents, old.path));
          }
          channels.push_back(channel);
        }
        AnimationClip clip = from;
        clip.channels = AU_TRY(arena.keep(channels));
        clips.push_back(clip);
      }
      scene.clips = AU_TRY(arena.keep(clips));
      return {};
    }
  } // namespace

  auto convert(const Arena &AU_IN(arena) arena, const SceneData AU_IN(arena) & scene, ProcessSteps steps)
      -> Result<SceneData AU_IN(arena)>
  {
    SceneData out = scene;
    const bool is_mirrored = has_flag(steps, ProcessSteps::ConvertToLeftHanded);
    const bool turns_uv = has_flag(steps, ProcessSteps::FlipUvOrigin);
    const bool turns_faces = has_flag(steps, ProcessSteps::FlipWindingOrder);

    Vec<Mesh> meshes;
    for (const Mesh &from : scene.meshes)
    {
      MeshEdit mesh = edit_of(from);
      if (is_mirrored)
        mirror(mesh);
      if (turns_uv)
        for (Vec<iamath::vec2> &set : mesh.uv_sets)
          for (iamath::vec2 &uv : set)
            uv = iamath::vec2{uv.x, 1.0f - uv.y};
      if (turns_faces && from.primitive == Primitive::Triangles)
        for (usize i = 0; i + 3 <= mesh.indices.size(); i += 3)
          std::swap(mesh.indices[i + 1], mesh.indices[i + 2]);
      meshes.push_back(AU_TRY(keep_mesh(arena, mesh)));
    }
    out.meshes = AU_TRY(arena.keep(meshes));

    if (is_mirrored)
      AU_TRY(mirror_scene(arena, out));
    if (turns_uv)
    {
      Vec<Material> materials;
      for (const Material &from : scene.materials)
      {
        Material material = from;
        turn_over(material);
        materials.push_back(material);
      }
      out.materials = AU_TRY(arena.keep(materials));
    }
    return out;
  }
} // namespace impaws::internal::process

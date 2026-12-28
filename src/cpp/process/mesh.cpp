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
    template<typename T> auto copy_of(Span<const T> from) -> Vec<T>
    {
      Vec<T> out;
      out.reserve(from.size());
      for (const T &x : from)
        out.push_back(x);
      return out;
    }

    template<typename T> auto taken(const Vec<T> &from, const Vec<u32> &sources) -> Vec<T>
    {
      Vec<T> out;
      if (from.empty())
        return out;
      out.reserve(sources.size());
      for (const u32 source : sources)
        out.push_back(from[source]);
      return out;
    }

    auto taken_bytes(const Vec<u8> &from, usize width, const Vec<u32> &sources) -> Vec<u8>
    {
      Vec<u8> out;
      out.reserve(sources.size() * width);
      for (const u32 source : sources)
        for (usize i = 0; i < width; ++i)
          out.push_back(from[source * width + i]);
      return out;
    }
  } // namespace

  auto edit_of(const Mesh AU_IN(arena) & mesh) -> MeshEdit AU_IN(arena)
  {
    MeshEdit out;
    out.from = mesh;
    out.indices.reserve(mesh.indices.count());
    for (usize i = 0; i < mesh.indices.count(); ++i)
      out.indices.push_back(mesh.indices.at(i));
    out.positions = copy_of(mesh.positions);
    out.normals = copy_of(mesh.normals);
    out.tangents = copy_of(mesh.tangents);
    for (const UvSet &set : mesh.uv_sets)
      out.uv_sets.push_back(copy_of(set.uv));
    for (const ColorSet &set : mesh.color_sets)
      out.color_sets.push_back(copy_of(set.rgba));
    for (const SkinInfluences &set : mesh.skin)
    {
      out.joints.push_back(copy_of(set.joints));
      out.weights.push_back(copy_of(set.weights));
    }
    for (const MorphTarget &target : mesh.morph_targets)
    {
      TargetEdit edit;
      edit.positions = copy_of(target.position_deltas);
      edit.normals = copy_of(target.normal_deltas);
      edit.tangents = copy_of(target.tangent_deltas);
      out.targets.push_back(std::move(edit));
    }
    for (const CustomAttribute &custom : mesh.custom)
      out.custom.push_back(copy_of(custom.bytes));
    return out;
  }

  auto keep_mesh(const Arena &AU_IN(arena) arena, const MeshEdit AU_IN(arena) & mesh) -> Result<Mesh AU_IN(arena)>
  {
    Mesh out = mesh.from;
    out.vertex_count = static_cast<u32>(mesh.positions.size());
    if (!mesh.indices.empty())
      out.indices = AU_TRY(keep_indices(arena, mesh.indices, mesh.positions.size()));
    out.positions = AU_TRY(arena.keep(mesh.positions));
    out.normals = AU_TRY(arena.keep(mesh.normals));
    out.tangents = AU_TRY(arena.keep(mesh.tangents));
    out.bounds = bounds_of(out.positions);

    Vec<UvSet> uv_sets;
    for (usize i = 0; i < mesh.uv_sets.size(); ++i)
    {
      UvSet set = mesh.from.uv_sets[i];
      set.uv = AU_TRY(arena.keep(mesh.uv_sets[i]));
      uv_sets.push_back(set);
    }
    out.uv_sets = AU_TRY(arena.keep(uv_sets));

    Vec<ColorSet> color_sets;
    for (usize i = 0; i < mesh.color_sets.size(); ++i)
    {
      ColorSet set = mesh.from.color_sets[i];
      set.rgba = AU_TRY(arena.keep(mesh.color_sets[i]));
      color_sets.push_back(set);
    }
    out.color_sets = AU_TRY(arena.keep(color_sets));

    Vec<SkinInfluences> skin;
    for (usize i = 0; i < mesh.joints.size(); ++i)
    {
      SkinInfluences set;
      set.joints = AU_TRY(arena.keep(mesh.joints[i]));
      set.weights = AU_TRY(arena.keep(mesh.weights[i]));
      skin.push_back(set);
    }
    out.skin = AU_TRY(arena.keep(skin));

    Vec<MorphTarget> targets;
    for (usize i = 0; i < mesh.targets.size(); ++i)
    {
      MorphTarget target = mesh.from.morph_targets[i];
      target.position_deltas = AU_TRY(arena.keep(mesh.targets[i].positions));
      target.normal_deltas = AU_TRY(arena.keep(mesh.targets[i].normals));
      target.tangent_deltas = AU_TRY(arena.keep(mesh.targets[i].tangents));
      targets.push_back(target);
    }
    out.morph_targets = AU_TRY(arena.keep(targets));

    Vec<CustomAttribute> custom;
    for (usize i = 0; i < mesh.custom.size(); ++i)
    {
      CustomAttribute attribute = mesh.from.custom[i];
      attribute.bytes = AU_TRY(arena.keep_bytes(mesh.custom[i]));
      custom.push_back(attribute);
    }
    out.custom = AU_TRY(arena.keep(custom));
    return out;
  }

  auto take_vertices(MeshEdit &mesh, const Vec<u32> &sources) -> void
  {
    const usize count = mesh.positions.size();
    for (Vec<u8> &bytes : mesh.custom)
      if (count != 0)
        bytes = taken_bytes(bytes, bytes.size() / count, sources);
    mesh.positions = taken(mesh.positions, sources);
    mesh.normals = taken(mesh.normals, sources);
    mesh.tangents = taken(mesh.tangents, sources);
    for (Vec<iamath::vec2> &set : mesh.uv_sets)
      set = taken(set, sources);
    for (Vec<iamath::vec4> &set : mesh.color_sets)
      set = taken(set, sources);
    for (Vec<iamath::u16vec4> &set : mesh.joints)
      set = taken(set, sources);
    for (Vec<iamath::vec4> &set : mesh.weights)
      set = taken(set, sources);
    for (TargetEdit &target : mesh.targets)
    {
      target.positions = taken(target.positions, sources);
      target.normals = taken(target.normals, sources);
      target.tangents = taken(target.tangents, sources);
    }
  }

  auto limit_weights(MeshEdit &mesh, u32 most) -> void
  {
    const usize sets = mesh.joints.size();
    if (most == 0 || usize{most} >= sets * 4)
      return;

    struct Influence
    {
      u16 joint{0};
      f32 weight{0.0f};
    };

    const usize sets_left = (usize{most} + 3) / 4;
    for (usize v = 0; v < mesh.positions.size(); ++v)
    {
      Vec<Influence> all;
      for (usize s = 0; s < sets; ++s)
      {
        const iamath::u16vec4 &j = mesh.joints[s][v];
        const iamath::vec4 &w = mesh.weights[s][v];
        all.push_back({j.x, w.x});
        all.push_back({j.y, w.y});
        all.push_back({j.z, w.z});
        all.push_back({j.w, w.w});
      }
      // The largest first. Of equal ones, the first stays first.
      for (usize i = 1; i < all.size(); ++i)
        for (usize k = i; k > 0 && all[k - 1].weight < all[k].weight; --k)
        {
          const Influence other = all[k];
          all[k] = all[k - 1];
          all[k - 1] = other;
        }
      f32 sum = 0.0f;
      for (usize i = 0; i < most; ++i)
        sum += all[i].weight;
      for (usize i = 0; i < all.size(); ++i)
      {
        const bool stays = i < most && all[i].weight > 0.0f && sum > 0.0f;
        all[i] = stays ? Influence{all[i].joint, all[i].weight / sum} : Influence{};
      }
      for (usize s = 0; s < sets_left; ++s)
      {
        mesh.joints[s][v] = {all[s * 4].joint, all[s * 4 + 1].joint, all[s * 4 + 2].joint, all[s * 4 + 3].joint};
        mesh.weights[s][v] = {all[s * 4].weight, all[s * 4 + 1].weight, all[s * 4 + 2].weight, all[s * 4 + 3].weight};
      }
    }
    while (mesh.joints.size() > sets_left)
    {
      mesh.joints.pop_back();
      mesh.weights.pop_back();
    }
  }
} // namespace impaws::internal::process

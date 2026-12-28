// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// Geometry caches: files that say where the vertices of a mesh are in each frame. A scene has nothing like that, but
// morph targets can do the same.

module;

#include <auxid/macros.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

module impaws.fbx;

import impaws.importers;

namespace impaws::internal::fbx
{
  namespace
  {
    auto unit(const iamath::vec3 &v) -> iamath::vec3
    {
      const f32 length = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
      return length > 0.0f && std::isfinite(length) ? v * (1.0f / length) : iamath::vec3{};
    }

    /** @brief The positions of a frame, for the mesh as it is drawn. */
    auto subdivided(const Sources &sources, const Vec<iamath::vec3> &frame) -> Vec<iamath::vec3>
    {
      Vec<iamath::vec3> out;
      for (usize i = 0; i + 1 < sources.begin.size(); ++i)
      {
        iamath::vec3 sum{};
        for (u32 k = sources.begin[i]; k < sources.begin[i + 1]; ++k)
          sum = sum + frame[sources.parts[k].place] * sources.parts[k].weight;
        out.push_back(sum);
      }
      return out;
    }

    /** @brief The direction that the faces around each position look in. */
    auto normals_of(const MeshRecord &mesh, const Vec<iamath::vec3> &positions) -> Vec<iamath::vec3>
    {
      AU_ENSURES(result, result.size() == positions.size());
      Vec<iamath::vec3> out;
      out.resize(positions.size());
      for (const Face &face : mesh.faces)
      {
        // From the first corner, so that the numbers stay small wherever the mesh is.
        const iamath::vec3 middle = positions[mesh.corners[face.begin]];
        iamath::vec3 sum{};
        for (u32 i = 1; i + 1 < face.count; ++i)
          sum = sum + iamath::cross(positions[mesh.corners[face.begin + i]] - middle,
                                    positions[mesh.corners[face.begin + i + 1]] - middle);
        for (u32 i = 0; i < face.count; ++i)
        {
          const u32 place = mesh.corners[face.begin + i];
          out[place] = out[place] + sum;
        }
      }
      for (iamath::vec3 &normal : out)
        normal = unit(normal);
      return out;
    }

    /** @brief The normal of each corner, or nothing if the mesh has none. */
    auto corner_normals(const MeshRecord &mesh) -> Vec<iamath::vec3>
    {
      Vec<iamath::vec3> out;
      for (const Layer &layer : mesh.layers)
        if (layer.kind == LayerKind::Normal && out.empty())
          for (const u32 index : layer.indices)
          {
            const iamath::vec4 n = layer.values[index];
            out.push_back(iamath::vec3{n.x, n.y, n.z});
          }
      return out;
    }

    /**
     * @brief Gives a corner with another normal a position of its own, so that each position has one normal.
     * @return Which position each was before.
     */
    auto split_at_edges(MeshRecord &mesh, const Vec<iamath::vec3> &normals) -> Vec<u32>
    {
      Vec<u32> before;
      Welder<4> known;
      Vec<iamath::vec3> positions;
      for (usize i = 0; i < mesh.corners.size(); ++i)
      {
        const u32 old = mesh.corners[i];
        const iamath::vec3 n = normals.empty() ? iamath::vec3{} : normals[i];
        const auto [place, is_new] = known.add({old, weld_bits(n.x), weld_bits(n.y), weld_bits(n.z)});
        if (is_new)
        {
          before.push_back(old);
          positions.push_back(mesh.positions[old]);
        }
        mesh.corners[i] = place;
      }
      mesh.positions = std::move(positions);
      return before;
    }

    /** @brief True if the faces look the other way than the normals of the mesh. */
    auto is_inside_out(const MeshRecord &mesh, const Vec<iamath::vec3> &by_faces, const Vec<iamath::vec3> &normals)
        -> bool
    {
      f64 same = 0.0;
      for (usize i = 0; i < normals.size() && i < mesh.corners.size(); ++i)
      {
        const iamath::vec3 a = by_faces[mesh.corners[i]];
        const iamath::vec3 b = normals[i];
        const f32 product = a.x * b.x + a.y * b.y + a.z * b.z;
        same += std::isfinite(product) ? f64{product} : 0.0;
      }
      return same < 0.0;
    }

    /** @brief A slider that is 1 at the time of a frame, and 0 at those of the ones next to it. */
    auto slider_at(const Vec<f64> &times, usize frame, u32 channel) -> ChannelKeys
    {
      ChannelKeys out;
      out.channel = channel;
      const auto add = [&out, &times](usize i, f32 weight) -> void {
        out.weight.times.push_back(times[i]);
        out.weight.values.push_back(iamath::vec4{weight, 0.0f, 0.0f, 0.0f});
      };
      if (frame != 0)
        add(frame - 1, 0.0f);
      add(frame, 1.0f);
      if (frame + 1 < times.size())
        add(frame + 1, 0.0f);
      return out;
    }

    /** @brief Changes the mesh of a cache, and returns the shapes for its frames. */
    auto shapes_of(MeshRecord &mesh, const Vec<Vec<iamath::vec3>> &frames) -> Vec<ShapeRecord>
    {
      const Sources sources = std::exchange(mesh.sources, Sources{});
      const Vec<iamath::vec3> normals = corner_normals(mesh);
      const Vec<u32> before = split_at_edges(mesh, normals);
      // A cache has where the vertices end up, so nothing else moves them.
      mesh.skin = INVALID_INDEX;
      mesh.channels.clear();
      const Vec<iamath::vec3> rest = normals_of(mesh, mesh.positions);
      const f32 sign = is_inside_out(mesh, rest, normals) ? -1.0f : 1.0f;

      Vec<ShapeRecord> out;
      for (const Vec<iamath::vec3> &frame : frames)
      {
        const Vec<iamath::vec3> fine = sources.count != 0 ? subdivided(sources, frame) : Vec<iamath::vec3>(frame);
        Vec<iamath::vec3> positions;
        for (const u32 place : before)
          positions.push_back(place < fine.size() ? fine[place] : iamath::vec3{});
        ShapeRecord shape;
        shape.name = String::format("frame {}", u64{out.size()} + 1);
        const Vec<iamath::vec3> turned = normals_of(mesh, positions);
        for (u32 i = 0; i < positions.size(); ++i)
        {
          shape.places.push_back(i);
          shape.positions.push_back(positions[i] - mesh.positions[i]);
          if (!normals.empty())
            shape.normals.push_back((turned[i] - rest[i]) * sign);
        }
        out.push_back(std::move(shape));
      }
      return out;
    }
  } // namespace

  auto add_cache_shapes(Document &document) -> void
  {
    const Vec<CacheRecord> caches = std::exchange(document.caches, Vec<CacheRecord>());
    if (caches.empty())
      return;
    if (document.animations.empty())
    {
      AnimationRecord animation;
      animation.begin = caches[0].times[0];
      for (const CacheRecord &cache : caches)
      {
        animation.begin = std::min(animation.begin, cache.times[0]);
        animation.end = std::max(animation.end, cache.times[cache.times.size() - 1]);
      }
      document.animations.push_back(std::move(animation));
    }
    for (const CacheRecord &cache : caches)
    {
      Vec<ShapeRecord> shapes = shapes_of(document.meshes[cache.mesh], cache.frames);
      usize frame = 0;
      for (ShapeRecord &shape : shapes)
      {
        const u32 number = static_cast<u32>(document.channels.size());
        ShapeChannel channel;
        channel.name = shape.name.clone();
        channel.keys.push_back(ShapeKey{static_cast<u32>(document.shapes.size()), 1.0});
        document.channels.push_back(std::move(channel));
        document.shapes.push_back(std::move(shape));
        document.meshes[cache.mesh].channels.push_back(number);
        for (AnimationRecord &animation : document.animations)
          animation.channels.push_back(slider_at(cache.times, frame, number));
        ++frame;
      }
    }
  }
} // namespace impaws::internal::fbx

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
#include <bit>
#include <cmath>
#include <utility>

module impaws.process;

namespace impaws::internal::process
{
  namespace
  {
    /** @brief Which corners of triangles share a normal. */
    class Groups
    {
  public:
      explicit Groups(usize count)
      {
        for (usize i = 0; i < count; ++i)
          m_parent.push_back(static_cast<u32>(i));
      }

      auto find(u32 corner) -> u32
      {
        AU_REQUIRES(corner < m_parent.size());
        while (m_parent[corner] != corner)
        {
          m_parent[corner] = m_parent[m_parent[corner]];
          corner = m_parent[corner];
        }
        return corner;
      }

      auto join(u32 a, u32 b) -> void
      {
        AU_REQUIRES(a < m_parent.size() && b < m_parent.size());
        const u32 root_a = find(a);
        const u32 root_b = find(b);
        // The first one stays, so that the result does not depend on the order.
        if (root_a < root_b)
          m_parent[root_b] = root_a;
        else
          m_parent[root_a] = root_b;
      }

  private:
      Vec<u32> m_parent{};
    };

    /** @brief The corners that an edge starts at, in the triangles that have it. */
    struct Edge
    {
      u32 first{INVALID_INDEX};
      u32 second{INVALID_INDEX};
      bool has_more{false};
    };

    auto next_corner(u32 corner) -> u32
    {
      AU_EXAMPLE(next_corner(0) == 1);
      AU_EXAMPLE(next_corner(5) == 3);
      return corner % 3 == 2 ? corner - 2 : corner + 1;
    }

    auto angle_at(const iamath::vec3 &at, const iamath::vec3 &b, const iamath::vec3 &c) -> f32
    {
      const auto to_b = iamath::normalize(b - at);
      const auto to_c = iamath::normalize(c - at);
      if (!to_b || !to_c)
        return 0.0f;
      return std::acos(std::clamp(iamath::dot(*to_b, *to_c), -1.0f, 1.0f));
    }
  } // namespace

  auto generate_normals(MeshEdit &mesh, f32 smoothing_angle) -> void
  {
    if (mesh.from.primitive != Primitive::Triangles || !mesh.normals.empty() || mesh.indices.size() < 3)
      return;
    const u32 corners = static_cast<u32>(mesh.indices.size());

    // Vertices in the same place count as one, because files split them for other reasons too.
    Welder<3> places;
    Vec<u32> place;
    for (const iamath::vec3 &p : mesh.positions)
      place.push_back(places.add({weld_bits(p.x), weld_bits(p.y), weld_bits(p.z)}).first);

    Vec<Option<iamath::vec3>> faces;
    Welder<2> edge_numbers;
    Vec<Edge> edges;
    for (u32 corner = 0; corner < corners; ++corner)
    {
      if (corner % 3 == 0)
        faces.push_back(face_normal(mesh.positions[mesh.indices[corner]], mesh.positions[mesh.indices[corner + 1]],
                                    mesh.positions[mesh.indices[corner + 2]]));
      const u32 a = place[mesh.indices[corner]];
      const u32 b = place[mesh.indices[next_corner(corner)]];
      if (a == b)
        continue;
      const auto [number, is_new] = edge_numbers.add({std::min(a, b), std::max(a, b)});
      if (is_new)
        edges.push_back(Edge{});
      Edge &edge = edges[number];
      if (edge.first == INVALID_INDEX)
        edge.first = corner;
      else if (edge.second == INVALID_INDEX)
        edge.second = corner;
      else
        edge.has_more = true;
    }

    // An edge is smooth if two triangles meet there that face nearly the same way.
    Groups groups(corners);
    const f32 least = std::cos(smoothing_angle) - 1.0e-5f;
    for (const Edge &edge : edges)
    {
      if (edge.second == INVALID_INDEX || edge.has_more)
        continue;
      const Option<iamath::vec3> &face = faces[edge.first / 3];
      const Option<iamath::vec3> &other = faces[edge.second / 3];
      if (!face || !other || iamath::dot(*face, *other) < least)
        continue;
      const bool is_same_way = place[mesh.indices[edge.first]] == place[mesh.indices[edge.second]];
      const u32 end = next_corner(edge.first);
      const u32 other_end = next_corner(edge.second);
      groups.join(edge.first, is_same_way ? edge.second : other_end);
      groups.join(end, is_same_way ? other_end : edge.second);
    }

    // Each triangle counts by its angle, so it doesn't matter how a flat part is cut into triangles.
    Vec<iamath::vec3> sums;
    sums.resize(corners);
    Vec<iamath::vec3> place_sums;
    place_sums.resize(mesh.positions.size());
    for (u32 corner = 0; corner < corners; ++corner)
    {
      const Option<iamath::vec3> &face = faces[corner / 3];
      if (!face)
        continue;
      const u32 next = next_corner(corner);
      const f32 angle = angle_at(mesh.positions[mesh.indices[corner]], mesh.positions[mesh.indices[next]],
                                 mesh.positions[mesh.indices[next_corner(next)]]);
      const iamath::vec3 part = *face * angle;
      const u32 group = groups.find(corner);
      sums[group] = sums[group] + part;
      const u32 at = place[mesh.indices[corner]];
      place_sums[at] = place_sums[at] + part;
    }

    Welder<4> vertices;
    Vec<u32> sources;
    Vec<iamath::vec3> normals;
    Vec<u32> indices;
    for (u32 corner = 0; corner < corners; ++corner)
    {
      const u32 vertex = mesh.indices[corner];
      // A triangle without an area takes what is around it.
      auto normal = iamath::normalize(sums[groups.find(corner)]);
      if (!normal)
        normal = iamath::normalize(place_sums[place[vertex]]);
      const iamath::vec3 n = normal.value_or(iamath::vec3{0.0f, 0.0f, 1.0f});
      const auto [index, is_new] = vertices.add({vertex, weld_bits(n.x), weld_bits(n.y), weld_bits(n.z)});
      indices.push_back(index);
      if (!is_new)
        continue;
      sources.push_back(vertex);
      normals.push_back(n);
    }
    mesh.indices = std::move(indices);
    take_vertices(mesh, sources);
    mesh.normals = std::move(normals);
  }
} // namespace impaws::internal::process

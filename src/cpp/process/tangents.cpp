// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.
// The method, its rules and its numbers are those of MikkTSpace by Morten S. Mikkelsen, which other programs use too:
// normal maps only look right with the tangents that they were made for. This is not the original software. It is
// written anew for triangles, without recursion, and without the loops that take very long for some meshes.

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
    using iamath::vec2;
    using iamath::vec3;
    using iamath::vec4;

    constexpr f32 SMALLEST = 1.17549435e-38f; ///< The smallest normal number.

    auto is_not_zero(f32 x) -> bool
    {
      return std::fabs(x) > SMALLEST;
    }

    /** @brief The length as MikkTSpace calculates it, so that the results are the same to the last bit. */
    auto length_of(const vec3 &v) -> f32
    {
      return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    }

    /** @brief @p v with length 1, or as it is if it is 0. */
    auto unit(const vec3 &v) -> vec3
    {
      if (!is_not_zero(v.x) && !is_not_zero(v.y) && !is_not_zero(v.z))
        return v;
      const f32 length = length_of(v);
      if (!(length > 0.0f) || !std::isfinite(length))
        return iamath::normalize(v).value_or(vec3{});
      return v * (1.0f / length);
    }

    /** @brief The part of @p v that is in the plane of @p normal, with length 1. */
    auto in_plane(const vec3 &v, const vec3 &normal) -> vec3
    {
      return unit(v - normal * iamath::dot(normal, v));
    }

    /** @brief Any direction in the plane of @p normal. */
    auto any_tangent(const vec3 &normal) -> vec3
    {
      const vec3 axis = std::fabs(normal.x) < 0.9f ? vec3{1.0f, 0.0f, 0.0f} : vec3{0.0f, 1.0f, 0.0f};
      return iamath::normalize(axis - normal * iamath::dot(normal, axis)).value_or(vec3{1.0f, 0.0f, 0.0f});
    }

    struct Triangle
    {
      std::array<u32, 3> vertices{};                                             ///< Equal ones have the same number.
      std::array<u32, 3> neighbors{INVALID_INDEX, INVALID_INDEX, INVALID_INDEX}; ///< Behind the edge from i to i + 1.
      std::array<u32, 3> groups{INVALID_INDEX, INVALID_INDEX, INVALID_INDEX};
      vec3 along_u{};
      vec3 along_v{};
      bool is_degenerate{false};
      bool fits_any{true}; ///< It has no direction of its own, because its texture coordinates have no area.
      bool is_preserving{false};
    };

    auto corner_of(const Triangle &triangle, u32 vertex) -> u32
    {
      return triangle.vertices[0] == vertex ? 0 : triangle.vertices[1] == vertex ? 1 : 2;
    }

    /** @brief Triangles around one vertex that share a tangent. */
    struct Group
    {
      u32 vertex{0};
      bool is_preserving{false};
      Vec<u32> members{};
    };

    class Tangents
    {
  public:
      Tangents(const Vec<vec3> &positions, const Vec<vec3> &normals, const Vec<vec2> &uv, const Vec<u32> &indices)
      {
        AU_REQUIRES(normals.size() == positions.size() && uv.size() == positions.size());
        Welder<8> welder;
        for (usize i = 0; i + 3 <= indices.size(); i += 3)
        {
          Triangle triangle;
          for (usize k = 0; k < 3; ++k)
          {
            const u32 source = indices[i + k];
            const vec3 &p = positions[source];
            const vec3 &n = normals[source];
            // MikkTSpace has v = 0 at the bottom.
            const vec2 t{uv[source].x, -uv[source].y};
            const auto [vertex, is_new] = welder.add({weld_bits(p.x), weld_bits(p.y), weld_bits(p.z), weld_bits(n.x),
                                                      weld_bits(n.y), weld_bits(n.z), weld_bits(t.x), weld_bits(t.y)});
            triangle.vertices[k] = vertex;
            if (!is_new)
              continue;
            m_positions.push_back(p);
            m_normals.push_back(n);
            m_uv.push_back(t);
          }
          measure(triangle);
          m_triangles.push_back(triangle);
        }
      }

      auto run() -> Vec<vec4>
      {
        find_neighbors();
        const Vec<Group> groups = find_groups();

        Vec<vec4> out;
        for (const Triangle &triangle : m_triangles)
          for (const u32 vertex : triangle.vertices)
          {
            const vec3 t = any_tangent(m_normals[vertex]);
            out.push_back(vec4{t.x, t.y, t.z, -1.0f});
          }
        for (const Group &group : groups)
          evaluate(group, out);

        // Triangles without a size take the tangent of the first good one at the same vertex.
        Vec<u32> first;
        first.resize(m_positions.size(), INVALID_INDEX);
        for (u32 t = 0; t < m_triangles.size(); ++t)
          for (u32 i = 0; i < 3; ++i)
            if (!m_triangles[t].is_degenerate && first[m_triangles[t].vertices[i]] == INVALID_INDEX)
              first[m_triangles[t].vertices[i]] = t * 3 + i;
        for (u32 t = 0; t < m_triangles.size(); ++t)
          for (u32 i = 0; i < 3; ++i)
          {
            const u32 from = first[m_triangles[t].vertices[i]];
            if (m_triangles[t].is_degenerate && from != INVALID_INDEX)
              out[t * 3 + i] = vec4{out[from].x, out[from].y, out[from].z, out[from].w};
          }
        return out;
      }

  private:
      auto measure(Triangle &triangle) const -> void
      {
        AU_REQUIRES(m_normals.size() == m_positions.size() && m_uv.size() == m_positions.size());
        const vec3 &p1 = m_positions[triangle.vertices[0]];
        const vec3 &p2 = m_positions[triangle.vertices[1]];
        const vec3 &p3 = m_positions[triangle.vertices[2]];
        triangle.is_degenerate = p1 == p2 || p1 == p3 || p2 == p3;
        if (triangle.is_degenerate)
          return;
        const vec2 &t1 = m_uv[triangle.vertices[0]];
        const vec2 &t2 = m_uv[triangle.vertices[1]];
        const vec2 &t3 = m_uv[triangle.vertices[2]];
        const f32 t21x = t2.x - t1.x;
        const f32 t21y = t2.y - t1.y;
        const f32 t31x = t3.x - t1.x;
        const f32 t31y = t3.y - t1.y;
        const vec3 d1 = p2 - p1;
        const vec3 d2 = p3 - p1;
        const f32 area = t21x * t31y - t21y * t31x;
        triangle.is_preserving = area > 0.0f;
        if (!is_not_zero(area))
          return;
        const vec3 along_u = d1 * t31y - d2 * t21y;
        const vec3 along_v = d2 * t21x - d1 * t31x;
        const f32 length_u = length_of(along_u);
        const f32 length_v = length_of(along_v);
        const f32 sign = triangle.is_preserving ? 1.0f : -1.0f;
        if (is_not_zero(length_u))
          triangle.along_u = along_u * (sign / length_u);
        if (is_not_zero(length_v))
          triangle.along_v = along_v * (sign / length_v);
        triangle.fits_any = !is_not_zero(length_u / std::fabs(area)) || !is_not_zero(length_v / std::fabs(area));
      }

      /** @brief Pairs up the edges that two triangles have in opposite directions. */
      auto find_neighbors() -> void
      {
        // For each edge, the triangles that wait for a partner. They all have it in the same direction.
        struct Waiting
        {
          u32 first{INVALID_INDEX};
          u32 last{INVALID_INDEX};
          bool goes_up{false};
        };

        Welder<2> numbers;
        Vec<Waiting> edges;
        Vec<u32> next;
        next.resize(m_triangles.size() * 3, INVALID_INDEX);
        for (u32 t = 0; t < m_triangles.size(); ++t)
          for (u32 i = 0; i < 3; ++i)
          {
            if (m_triangles[t].is_degenerate)
              continue;
            const u32 a = m_triangles[t].vertices[i];
            const u32 b = m_triangles[t].vertices[i == 2 ? 0 : i + 1];
            const auto [number, is_new] = numbers.add({std::min(a, b), std::max(a, b)});
            if (is_new)
              edges.push_back(Waiting{});
            Waiting &edge = edges[number];
            const u32 corner = t * 3 + i;
            if (edge.first != INVALID_INDEX && edge.goes_up != (a < b))
            {
              const u32 other = edge.first;
              edge.first = next[other];
              m_triangles[t].neighbors[i] = other / 3;
              m_triangles[other / 3].neighbors[other % 3] = t;
              continue;
            }
            if (edge.first == INVALID_INDEX)
              edge.first = corner;
            else
              next[edge.last] = corner;
            edge.last = corner;
            edge.goes_up = a < b;
          }
      }

      auto find_groups() -> Vec<Group>
      {
        Vec<Group> out;
        Vec<u32> open;
        for (u32 t = 0; t < m_triangles.size(); ++t)
          for (u32 i = 0; i < 3; ++i)
          {
            if (m_triangles[t].is_degenerate || m_triangles[t].fits_any || m_triangles[t].groups[i] != INVALID_INDEX)
              continue;
            const u32 number = static_cast<u32>(out.size());
            Group group;
            group.vertex = m_triangles[t].vertices[i];
            group.is_preserving = m_triangles[t].is_preserving;
            open.push_back(t);
            while (!open.empty())
            {
              const u32 at = open.back();
              open.pop_back();
              Triangle &triangle = m_triangles[at];
              const u32 corner = corner_of(triangle, group.vertex);
              if (triangle.groups[corner] != INVALID_INDEX)
                continue;
              // The first group that comes to a triangle without a direction gives it one.
              if (triangle.fits_any && triangle.groups[0] == INVALID_INDEX && triangle.groups[1] == INVALID_INDEX &&
                  triangle.groups[2] == INVALID_INDEX)
                triangle.is_preserving = group.is_preserving;
              if (triangle.is_preserving != group.is_preserving)
                continue;
              triangle.groups[corner] = number;
              group.members.push_back(at);
              const u32 left = triangle.neighbors[corner];
              const u32 right = triangle.neighbors[corner == 0 ? 2 : corner - 1];
              if (left != INVALID_INDEX)
                open.push_back(left);
              if (right != INVALID_INDEX)
                open.push_back(right);
            }
            std::sort(group.members.begin(), group.members.end());
            out.push_back(std::move(group));
          }
        return out;
      }

      /** @brief Writes the tangents of all corners of a group. */
      auto evaluate(const Group &group, Vec<vec4> &out) const -> void
      {
        AU_REQUIRES(group.vertex < m_normals.size() && out.size() == m_triangles.size() * 3);
        const vec3 normal = m_normals[group.vertex];
        const f32 sign = group.is_preserving ? 1.0f : -1.0f;
        // Triangles that point exactly the other way do not count for each other. In a very large group, all count.
        const bool is_small = group.members.size() <= 64;
        u64 last_mask = 0;
        vec3 tangent{};
        for (usize i = 0; i < group.members.size(); ++i)
        {
          u64 mask = ~u64{0};
          if (is_small)
            mask = partners_of(group, i, normal);
          if (i == 0 || mask != last_mask)
            tangent = average(group, mask, is_small, normal);
          last_mask = mask;
          const u32 t = group.members[i];
          const u32 corner = t * 3 + corner_of(m_triangles[t], group.vertex);
          out[corner] = vec4{tangent.x, tangent.y, tangent.z, sign};
        }
      }

      [[nodiscard]] auto partners_of(const Group &group, usize i, const vec3 &normal) const -> u64
      {
        AU_REQUIRES(i < group.members.size() && group.members.size() <= 64);
        const Triangle &one = m_triangles[group.members[i]];
        const vec3 u = in_plane(one.along_u, normal);
        const vec3 v = in_plane(one.along_v, normal);
        u64 mask = 0;
        for (usize k = 0; k < group.members.size(); ++k)
        {
          const Triangle &other = m_triangles[group.members[k]];
          if (k == i || one.fits_any || other.fits_any ||
              (iamath::dot(u, in_plane(other.along_u, normal)) > -1.0f &&
               iamath::dot(v, in_plane(other.along_v, normal)) > -1.0f))
            mask |= u64{1} << k;
        }
        return mask;
      }

      /** @brief The directions of the triangles together, each by its angle at the vertex. */
      [[nodiscard]] auto average(const Group &group, u64 mask, bool has_mask, const vec3 &normal) const -> vec3
      {
        AU_REQUIRES(!has_mask || group.members.size() <= 64);
        vec3 sum{};
        for (usize k = 0; k < group.members.size(); ++k)
        {
          if (has_mask && (mask >> (k % 64) & 1) == 0)
            continue;
          const Triangle &triangle = m_triangles[group.members[k]];
          if (triangle.fits_any)
            continue;
          const u32 corner = corner_of(triangle, group.vertex);
          const u32 before = triangle.vertices[corner == 0 ? 2 : corner - 1];
          const u32 after = triangle.vertices[corner == 2 ? 0 : corner + 1];
          const vec3 to_before = in_plane(m_positions[before] - m_positions[group.vertex], normal);
          const vec3 to_after = in_plane(m_positions[after] - m_positions[group.vertex], normal);
          const f32 cosine = std::clamp(iamath::dot(to_before, to_after), -1.0f, 1.0f);
          const f32 angle = static_cast<f32>(std::acos(f64{cosine}));
          sum = sum + in_plane(triangle.along_u, normal) * angle;
        }
        // Other than there, a tangent always has a direction here.
        const vec3 out = unit(sum);
        return iamath::dot(out, out) > 0.5f ? out : any_tangent(normal);
      }

      Vec<vec3> m_positions{};
      Vec<vec3> m_normals{};
      Vec<vec2> m_uv{};
      Vec<Triangle> m_triangles{};
    };
  } // namespace

  auto tangents_of(const Vec<vec3> &positions, const Vec<vec3> &normals, const Vec<vec2> &uv, const Vec<u32> &indices)
      -> Vec<vec4>
  {
    Tangents tangents(positions, normals, uv, indices);
    return tangents.run();
  }

  auto generate_tangents(MeshEdit &mesh) -> void
  {
    if (mesh.from.primitive != Primitive::Triangles || mesh.normals.empty() || mesh.uv_sets.empty() ||
        !mesh.tangents.empty() || mesh.indices.empty())
      return;
    const Vec<vec4> corners = tangents_of(mesh.positions, mesh.normals, mesh.uv_sets[0], mesh.indices);
    Welder<5> vertices;
    Vec<u32> sources;
    Vec<vec4> tangents;
    Vec<u32> indices;
    for (usize i = 0; i < corners.size(); ++i)
    {
      const vec4 &t = corners[i];
      const auto [index, is_new] =
          vertices.add({mesh.indices[i], weld_bits(t.x), weld_bits(t.y), weld_bits(t.z), weld_bits(t.w)});
      indices.push_back(index);
      if (!is_new)
        continue;
      sources.push_back(mesh.indices[i]);
      tangents.push_back(t);
    }
    mesh.indices = std::move(indices);
    take_vertices(mesh, sources);
    mesh.tangents = std::move(tangents);
  }
} // namespace impaws::internal::process

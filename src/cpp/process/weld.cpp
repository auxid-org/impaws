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
    auto hash_of(const Vec<u32> &row) -> u64
    {
      u64 hash = 0x9E37'79B9'7F4A'7C15u;
      for (const u32 word : row)
      {
        hash = (hash ^ word) * 0xFF51'AFD7'ED55'8CCDu;
        hash ^= hash >> 32;
      }
      return hash;
    }

    /** @brief All numbers of all vertices, one row for each: first those that may differ a little, then the others. */
    struct Rows
    {
      usize numbers{0};
      usize words{0};
      Vec<f32> number{};
      Vec<u32> word{};
    };

    auto add_numbers(Vec<f32> &out, const iamath::vec3 &v) -> void
    {
      out.push_back(v.x);
      out.push_back(v.y);
      out.push_back(v.z);
    }

    auto add_numbers(Vec<f32> &out, const iamath::vec4 &v) -> void
    {
      out.push_back(v.x);
      out.push_back(v.y);
      out.push_back(v.z);
      out.push_back(v.w);
    }

    auto rows_of(const MeshEdit &mesh) -> Rows
    {
      Rows out;
      const usize count = mesh.positions.size();
      for (usize v = 0; v < count; ++v)
      {
        // The position comes first: the search relies on it.
        add_numbers(out.number, mesh.positions[v]);
        if (!mesh.normals.empty())
          add_numbers(out.number, mesh.normals[v]);
        if (!mesh.tangents.empty())
          add_numbers(out.number, mesh.tangents[v]);
        for (const Vec<iamath::vec2> &set : mesh.uv_sets)
        {
          out.number.push_back(set[v].x);
          out.number.push_back(set[v].y);
        }
        for (const Vec<iamath::vec4> &set : mesh.color_sets)
          add_numbers(out.number, set[v]);
        for (const Vec<iamath::vec4> &set : mesh.weights)
          add_numbers(out.number, set[v]);
        for (const TargetEdit &target : mesh.targets)
        {
          if (!target.positions.empty())
            add_numbers(out.number, target.positions[v]);
          if (!target.normals.empty())
            add_numbers(out.number, target.normals[v]);
          if (!target.tangents.empty())
            add_numbers(out.number, target.tangents[v]);
        }
        for (const Vec<iamath::u16vec4> &set : mesh.joints)
        {
          out.word.push_back(u32{set[v].x} | u32{set[v].y} << 16);
          out.word.push_back(u32{set[v].z} | u32{set[v].w} << 16);
        }
        for (usize c = 0; c < mesh.custom.size(); ++c)
        {
          const usize width = mesh.custom[c].size() / count;
          const bool is_number = mesh.from.custom[c].type == ScalarType::F32;
          for (usize at = 0; at < width; at += 4)
          {
            u32 word = 0;
            for (usize i = 0; i < 4 && at + i < width; ++i)
              word |= u32{mesh.custom[c][v * width + at + i]} << (8 * i);
            if (is_number)
              out.number.push_back(std::bit_cast<f32>(word));
            else
              out.word.push_back(word);
          }
        }
        if (v == 0)
        {
          out.numbers = out.number.size();
          out.words = out.word.size();
        }
      }
      return out;
    }

    /** @brief Finds rows that are nearly equal. Looks only at those whose positions are in the same places. */
    class NearWelder
    {
  public:
      NearWelder(const Rows &rows, f64 epsilon) : m_epsilon(epsilon)
      {
        AU_REQUIRES(epsilon > 0.0);
        m_next.resize(rows.number.size() / (rows.numbers == 0 ? 1 : rows.numbers), INVALID_INDEX);
      }

      /** @brief The first row that is like row @p v, or @p v. */
      auto find(const Rows &rows, u32 v) -> u32
      {
        AU_REQUIRES(rows.numbers >= 3 && v < m_next.size() && rows.number.size() == m_next.size() * rows.numbers &&
                    rows.word.size() == m_next.size() * rows.words);
        // Files can have very many different vertices in one place, so the search ends at some point.
        u32 steps = 256;
        for (u32 corner = 0; corner < 8; ++corner)
        {
          const std::array<f64, 3> cell = cell_at(rows, v, corner);
          // Mostly all corners are in the same cell.
          if (corner != 0 && cell == cell_at(rows, v, corner & (corner - 1)))
            continue;
          const auto [place, is_new] = m_cells.add(key_of(cell));
          if (is_new)
            m_first.push_back(INVALID_INDEX);
          for (u32 other = m_first[place]; other != INVALID_INDEX && steps != 0; other = m_next[other], --steps)
            if (is_near(rows, v, other))
              return other;
        }
        const auto [place, is_new] = m_cells.add(key_of(cell_at(rows, v, 8)));
        if (is_new)
          m_first.push_back(INVALID_INDEX);
        m_next[v] = m_first[place];
        m_first[place] = v;
        return v;
      }

  private:
      /** @brief The cell that a corner of the box around a position is in, or for 8 the position itself. */
      [[nodiscard]] auto cell_at(const Rows &rows, u32 v, u32 corner) const -> std::array<f64, 3>
      {
        std::array<f64, 3> out{};
        for (u32 axis = 0; axis < 3; ++axis)
        {
          const f64 shift = corner == 8 ? 0.0 : (corner >> axis & 1) != 0 ? m_epsilon : -m_epsilon;
          out[axis] = std::floor((f64{rows.number[v * rows.numbers + axis]} + shift) / (2.0 * m_epsilon)) + 0.0;
        }
        return out;
      }

      static auto key_of(const std::array<f64, 3> &cell) -> Welder<6>::Key
      {
        Welder<6>::Key key{};
        for (usize axis = 0; axis < 3; ++axis)
        {
          const u64 bits = std::bit_cast<u64>(cell[axis]);
          key[axis * 2] = static_cast<u32>(bits);
          key[axis * 2 + 1] = static_cast<u32>(bits >> 32);
        }
        return key;
      }

      [[nodiscard]] auto is_near(const Rows &rows, u32 a, u32 b) const -> bool
      {
        for (usize i = 0; i < rows.numbers; ++i)
          if (!(std::fabs(f64{rows.number[a * rows.numbers + i]} - rows.number[b * rows.numbers + i]) <= m_epsilon))
            return false;
        for (usize i = 0; i < rows.words; ++i)
          if (rows.word[a * rows.words + i] != rows.word[b * rows.words + i])
            return false;
        return true;
      }

      f64 m_epsilon;
      Welder<6> m_cells{};
      Vec<u32> m_first{}; ///< For each cell, the last row that came to it.
      Vec<u32> m_next{};  ///< For each row, the one before it in its cell.
    };
  } // namespace

  auto RowWelder::add(const Vec<u32> &row) -> std::pair<u32, bool>
  {
    AU_REQUIRES(row.size() == m_width);
    if (usize{m_count} * 2 >= m_slots.size())
      grow();
    const usize slot = slot_of(row);
    if (m_slots[slot] != INVALID_INDEX)
      return {m_slots[slot], false};
    const u32 index = m_count;
    m_slots[slot] = index;
    m_hashes.push_back(hash_of(row));
    for (const u32 word : row)
      m_rows.push_back(word);
    ++m_count;
    return {index, true};
  }

  auto RowWelder::slot_of(const Vec<u32> &row) const -> usize
  {
    const u64 hash = hash_of(row);
    // There is always a free slot, because at most half of them are in use.
    const usize mask = m_slots.size() - 1;
    usize slot = static_cast<usize>(hash) & mask;
    while (m_slots[slot] != INVALID_INDEX)
    {
      const usize other = m_slots[slot];
      bool is_same = m_hashes[other] == hash;
      for (usize i = 0; i < m_width && is_same; ++i)
        is_same = m_rows[other * m_width + i] == row[i];
      if (is_same)
        return slot;
      slot = (slot + 1) & mask;
    }
    return slot;
  }

  auto RowWelder::grow() -> void
  {
    m_slots.assign(m_slots.empty() ? usize{64} : m_slots.size() * 2, INVALID_INDEX);
    const usize mask = m_slots.size() - 1;
    for (u32 i = 0; i < m_count; ++i)
    {
      usize slot = static_cast<usize>(m_hashes[i]) & mask;
      while (m_slots[slot] != INVALID_INDEX)
        slot = (slot + 1) & mask;
      m_slots[slot] = i;
    }
  }

  auto weld_vertices(MeshEdit &mesh, f32 epsilon) -> void
  {
    // Points have no indices that could say that two of them are the same.
    if (mesh.from.primitive == Primitive::Points || mesh.positions.empty())
      return;
    const Rows rows = rows_of(mesh);
    const u32 count = static_cast<u32>(mesh.positions.size());
    Vec<u32> sources;
    Vec<u32> new_index;
    if (epsilon > 0.0f)
    {
      NearWelder welder(rows, epsilon);
      for (u32 v = 0; v < count; ++v)
      {
        const u32 like = welder.find(rows, v);
        new_index.push_back(like == v ? static_cast<u32>(sources.size()) : new_index[like]);
        if (like == v)
          sources.push_back(v);
      }
    }
    else
    {
      RowWelder welder(rows.numbers + rows.words);
      Vec<u32> row;
      for (u32 v = 0; v < count; ++v)
      {
        row.clear();
        for (usize i = 0; i < rows.numbers; ++i)
          row.push_back(weld_bits(rows.number[v * rows.numbers + i]));
        for (usize i = 0; i < rows.words; ++i)
          row.push_back(rows.word[v * rows.words + i]);
        const auto [index, is_new] = welder.add(row);
        new_index.push_back(index);
        if (is_new)
          sources.push_back(v);
      }
    }
    if (sources.size() == count)
      return;

    // Triangles and lines that have no size anymore go, unless nothing would be left.
    const usize corners = mesh.from.primitive == Primitive::Triangles ? 3 : 2;
    Vec<u32> indices;
    for (usize i = 0; i + corners <= mesh.indices.size(); i += corners)
    {
      const u32 a = new_index[mesh.indices[i]];
      const u32 b = new_index[mesh.indices[i + 1]];
      const u32 c = corners == 3 ? new_index[mesh.indices[i + 2]] : INVALID_INDEX;
      if (epsilon > 0.0f && (a == b || b == c || a == c))
        continue;
      indices.push_back(a);
      indices.push_back(b);
      if (corners == 3)
        indices.push_back(c);
    }
    if (indices.empty())
      return;
    mesh.indices = std::move(indices);
    take_vertices(mesh, sources);
  }
} // namespace impaws::internal::process

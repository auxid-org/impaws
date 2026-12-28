// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// Draco, the compression of meshes in glTF files. The format is described at
// https://google.github.io/draco/spec, and this decoder gives the same numbers as Google's.
//
// The triangles are stored as the way in which they were taken off the mesh one after the other, so reading them puts
// the mesh together again. Each attribute is stored as the difference between its values and what can be guessed from
// the values before them.
//
// Every number in the data may be wrong. Places in a list are only used through at() and put(), which have no effect
// outside of it, and every loop that follows the triangles around a corner has a limit.

module;

#include <auxid/macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <utility>

module impaws.draco;

namespace impaws::internal::draco
{
  namespace
  {
    constexpr u32 NONE = 0xFFFFFFFF;
    constexpr u32 MAX_ATTRIBUTES = 256;   ///< Of one mesh. glTF files have fewer than 20.
    constexpr u32 MAX_SYMBOLS = 1u << 20; ///< Different symbols of one list. Encoders use at most 2^18.
    constexpr u64 STEPS_PER_CORNER = 64;  ///< For walks around the corners. A mesh that is valid needs fewer than 10.
    constexpr u32 MESH = 1;
    constexpr u32 POSITION = 0;

    auto broken(StringView what) -> Error
    {
      return Error::with_status(Status::ParseError, String::format("the Draco data is not valid: {}", what));
    }

    auto at(const Vec<u32> &list, u32 place) -> u32
    {
      return place < list.size() ? list[place] : NONE;
    }

    auto put(Vec<u32> &list, u32 place, u32 value) -> void
    {
      if (place < list.size())
        list[place] = value;
    }

    auto is_set(const Vec<u8> &list, u32 place) -> bool
    {
      return place < list.size() && list[place] != 0;
    }

    auto mark(Vec<u8> &list, u32 place, bool value) -> void
    {
      if (place < list.size())
        list[place] = value ? 1 : 0;
    }

    /** @brief The lower 32 bits. Damaged data can have sums that don't fit. */
    auto wrap(i64 value) -> i32
    {
      AU_EXAMPLE(wrap(-3) == -3);
      AU_EXAMPLE(wrap(i64{1} << 32) == 0);
      return static_cast<i32>(value);
    }

    auto signed_of(u32 symbol) -> i32
    {
      AU_EXAMPLE(signed_of(0) == 0);
      AU_EXAMPLE(signed_of(1) == -1);
      AU_EXAMPLE(signed_of(4) == 2);
      const i32 half = static_cast<i32>(symbol >> 1);
      return (symbol & 1) != 0 ? -half - 1 : half;
    }

    // ---- Bytes and bits ----

    /** @brief Reads the data from the start to the end. */
    class AU_LIFETIME(data) Reader
    {
  public:
      explicit Reader(Span<const u8> AU_IN(data) bytes) : m_bytes(bytes)
      {
      }

      [[nodiscard]] auto rest() const -> usize
      {
        return m_bytes.size() - m_at;
      }

      [[nodiscard]] auto take(u64 count) -> Result<Span<const u8> AU_IN(data)>
      {
        if (count > rest())
          return fail(broken("it ends too early"));
        const auto out = m_bytes.subspan(m_at, static_cast<usize>(count));
        m_at += static_cast<usize>(count);
        return out;
      }

      [[nodiscard]] auto signed_byte() -> Result<i32>
      {
        const i32 number = AU_TRY(byte());
        return number > 127 ? number - 256 : number;
      }

      [[nodiscard]] auto byte() -> Result<u8>
      {
        if (rest() == 0)
          return fail(broken("it ends too early"));
        return m_bytes[m_at++];
      }

      /** @brief A number of up to 4 bytes, the lowest first. */
      [[nodiscard]] auto number(u32 size) -> Result<u32>
      {
        u32 out = 0;
        for (u32 i = 0; i < size && i < 4; ++i)
          out |= u32{AU_TRY(byte())} << (8 * i);
        return out;
      }

      /** @brief A number with 7 bits in each byte, the lowest first. */
      [[nodiscard]] auto varint() -> Result<u64>
      {
        u64 out = 0;
        for (u32 i = 0; i < 10; ++i)
        {
          const u8 next = AU_TRY(byte());
          out |= u64{next & 0x7Fu} << (7 * i);
          if ((next & 0x80u) == 0)
            return out;
        }
        return fail(broken("a number is too long"));
      }

      [[nodiscard]] auto varint32() -> Result<u32>
      {
        const u64 out = AU_TRY(varint());
        if (out > 0xFFFFFFFF)
          return fail(broken("a number is too large"));
        return static_cast<u32>(out);
      }

  private:
      Span<const u8> AU_IN(data) m_bytes;
      usize m_at{0};
    };

    /** @brief Single bits, the lowest of each byte first. After the end there are only zeros. */
    class AU_LIFETIME(data) Bits
    {
  public:
      Bits() = default;

      explicit Bits(Span<const u8> AU_IN(data) bytes) : m_bytes(bytes)
      {
      }

      [[nodiscard]] auto next(u32 count) -> u32
      {
        u32 out = 0;
        for (u32 i = 0; i < count && i < 32; ++i)
        {
          const usize byte = static_cast<usize>(m_at >> 3);
          if (byte >= m_bytes.size())
            break;
          out |= ((u32{m_bytes[byte]} >> (m_at & 7)) & 1u) << i;
          ++m_at;
        }
        return out;
      }

      [[nodiscard]] auto bytes_used() const -> usize
      {
        return static_cast<usize>((m_at + 7) >> 3);
      }

  private:
      Span<const u8> AU_IN(data) m_bytes{};
      u64 m_at{0};
    };

    // ---- Entropy coding: rANS, which is read from its last byte to its first ----

    /** @brief The number that a decoder starts with, and how many bytes come before it. */
    struct Start
    {
      u32 state{0};
      usize rest{0};
    };

    auto start_of(Span<const u8> bytes, u32 max_size) -> Result<Start>
    {
      if (bytes.empty())
        return fail(broken("a list is empty"));
      const u32 size = (u32{bytes[bytes.size() - 1]} >> 6) + 1;
      if (size > bytes.size() || size > max_size)
        return fail(broken("a list has no valid start"));
      const usize rest = bytes.size() - size;
      u32 state = 0;
      for (u32 i = 0; i < size; ++i)
        state |= u32{bytes[rest + i]} << (8 * i);
      return Start{state & (0xFFFFFFFFu >> (34 - 8 * size)), rest};
    }

    /** @brief Yes or no, where one of the two is more likely. */
    class AU_LIFETIME(data) Flags
    {
  public:
      Flags() = default;

      [[nodiscard]] static auto open(Reader AU_IN(data) & reader) -> Result<Flags AU_IN(data)>
      {
        Flags out;
        out.m_one = (256u - AU_TRY(reader.byte())) & 0xFFu;
        const u32 size = AU_TRY(reader.varint32());
        out.m_bytes = AU_TRY(reader.take(size));
        const Start start = AU_TRY(start_of(out.m_bytes, 3));
        out.m_state = start.state + LOWEST;
        out.m_rest = start.rest;
        if (out.m_state >= LOWEST * 256)
          return fail(broken("a list has no valid start"));
        return out;
      }

      [[nodiscard]] auto next() -> bool
      {
        if (m_state < LOWEST && m_rest > 0)
          m_state = m_state * 256 + m_bytes[--m_rest];
        const u32 whole = m_state / 256;
        const u32 part = m_state % 256;
        if (part < m_one)
        {
          m_state = whole * m_one + part;
          return true;
        }
        m_state = m_state - whole * m_one - m_one;
        return false;
      }

  private:
      static constexpr u32 LOWEST = 4096;

      Span<const u8> AU_IN(data) m_bytes{};
      u32 m_one{0}; ///< How likely "yes" is, of 256.
      u32 m_state{0};
      usize m_rest{0};
    };

    /** @brief Numbers, of which some are more likely than others. */
    class AU_LIFETIME(data) Symbols
    {
  public:
      /** @param bits How many bits the number of different symbols has. */
      [[nodiscard]] static auto open(Reader AU_IN(data) & reader, u32 bits) -> Result<Symbols AU_IN(data)>
      {
        Symbols out;
        out.m_bits = std::clamp(3 * bits / 2, 12u, 20u);
        const u32 total = 1u << out.m_bits;
        const u32 count = AU_TRY(reader.varint32());
        if (count == 0 || count > MAX_SYMBOLS || count / 64 > reader.rest())
          return fail(broken("a list has a wrong number of symbols"));
        out.m_chance.reserve(count);
        while (out.m_chance.size() < count)
        {
          const u32 first = AU_TRY(reader.byte());
          const u32 extra = first & 3;
          if (extra == 3)
          {
            // Many symbols in a row that aren't used.
            const u32 unused = (first >> 2) + 1;
            if (unused > count - out.m_chance.size())
              return fail(broken("a list has a wrong number of symbols"));
            for (u32 i = 0; i < unused; ++i)
              out.m_chance.push_back(0);
            continue;
          }
          u32 chance = first >> 2;
          for (u32 i = 0; i < extra; ++i)
            chance |= u32{AU_TRY(reader.byte())} << (8 * i + 6);
          out.m_chance.push_back(chance);
        }

        out.m_symbol_of.reserve(total);
        for (u32 symbol = 0; symbol < count; ++symbol)
        {
          const u32 before = static_cast<u32>(out.m_symbol_of.size());
          if (out.m_chance[symbol] > total - before)
            return fail(broken("the chances of the symbols are too large"));
          out.m_before.push_back(before);
          for (u32 i = 0; i < out.m_chance[symbol]; ++i)
            out.m_symbol_of.push_back(symbol);
        }
        if (out.m_symbol_of.size() != total)
          return fail(broken("the chances of the symbols are too small"));

        out.m_bytes = AU_TRY(reader.take(AU_TRY(reader.varint())));
        const Start start = AU_TRY(start_of(out.m_bytes, 4));
        out.m_state = start.state + total * 4;
        out.m_rest = start.rest;
        if (out.m_state >= total * 1024)
          return fail(broken("a list has no valid start"));
        return out;
      }

      [[nodiscard]] auto next() -> u32
      {
        const u32 total = 1u << m_bits;
        while (m_state < total * 4 && m_rest > 0)
          m_state = m_state * 256 + m_bytes[--m_rest];
        const u32 part = m_state & (total - 1);
        const u32 symbol = m_symbol_of[part];
        m_state = (m_state >> m_bits) * m_chance[symbol] + part - m_before[symbol];
        return symbol;
      }

  private:
      Symbols() = default;

      Span<const u8> AU_IN(data) m_bytes{};
      Vec<u32> m_chance{};
      Vec<u32> m_before{};    ///< The sum of the chances of all symbols before each one.
      Vec<u32> m_symbol_of{}; ///< For each part of the total.
      u32 m_bits{12};
      u32 m_state{0};
      usize m_rest{0};
    };

    /** @brief A list of @p count numbers, of which @p group always have about the same size. */
    auto read_symbols(Reader &reader, usize count, u32 group) -> Result<Vec<u32>>
    {
      Vec<u32> out;
      if (count == 0)
        return out;
      out.reserve(count);
      const u8 method = AU_TRY(reader.byte());
      if (method == 0)
      {
        // The symbols are only how many bits each number has.
        Symbols sizes = AU_TRY(Symbols::open(reader, 5));
        Reader ahead = reader;
        Bits bits(AU_TRY(ahead.take(ahead.rest())));
        while (out.size() < count)
        {
          const u32 size = sizes.next();
          if (size > 32)
            return fail(broken("a number has more than 32 bits"));
          for (u32 i = 0; i < group && out.size() < count; ++i)
            out.push_back(bits.next(size));
        }
        AU_TRY_DISCARD(reader.take(bits.bytes_used()));
        return out;
      }
      if (method != 1)
        return fail(broken("a list has an unknown method"));
      const u8 bits = AU_TRY(reader.byte());
      if (bits < 1 || bits > 18)
        return fail(broken("a list has a wrong number of symbols"));
      Symbols symbols = AU_TRY(Symbols::open(reader, bits));
      for (usize i = 0; i < count; ++i)
        out.push_back(symbols.next());
      return out;
    }

    // ---- The triangles ----

    // Corner 3 * f + k is corner k of triangle f.

    auto next_of(u32 corner) -> u32
    {
      AU_EXAMPLE(next_of(4) == 5);
      AU_EXAMPLE(next_of(5) == 3);
      AU_EXAMPLE(next_of(NONE) == NONE);
      return corner == NONE ? NONE : corner % 3 == 2 ? corner - 2 : corner + 1;
    }

    auto previous_of(u32 corner) -> u32
    {
      AU_EXAMPLE(previous_of(3) == 5);
      AU_EXAMPLE(previous_of(5) == 4);
      return corner == NONE ? NONE : corner % 3 == 0 ? corner + 2 : corner - 1;
    }

    /** @brief Which triangles are next to each other. */
    struct Topology
    {
      Vec<u32> vertex{};   ///< Of each corner.
      Vec<u32> opposite{}; ///< The corner on the other side of the edge that a corner doesn't touch.
      Vec<u32> leftmost{}; ///< A corner of each vertex: at an open edge, the first one. NONE for a vertex without any.

      [[nodiscard]] auto corners() const -> u32
      {
        return static_cast<u32>(vertex.size());
      }

      [[nodiscard]] auto vertices() const -> u32
      {
        return static_cast<u32>(leftmost.size());
      }

      /** @brief The next corner of the same vertex, to the left. */
      [[nodiscard]] auto left(u32 corner) const -> u32
      {
        return next_of(at(opposite, next_of(corner)));
      }

      [[nodiscard]] auto right(u32 corner) const -> u32
      {
        return previous_of(at(opposite, previous_of(corner)));
      }

      auto join(u32 a, u32 b) -> void
      {
        put(opposite, a, b);
        put(opposite, b, a);
      }

      auto add_vertex() -> u32
      {
        leftmost.push_back(NONE);
        return vertices() - 1;
      }

      [[nodiscard]] auto is_at_open_edge(u32 v) const -> bool
      {
        return left(at(leftmost, v)) == NONE;
      }
    };

    /** @brief Walks around a vertex, first to the left and then to the right of where it started. */
    class Around
    {
  public:
      explicit Around(u32 start) : m_start(start), m_corner(start)
      {
      }

      [[nodiscard]] auto corner() const -> u32
      {
        return m_corner;
      }

      auto advance(const Topology &topology) -> void
      {
        if (m_to_the_left)
        {
          m_corner = topology.left(m_corner);
          if (m_corner == m_start)
            m_corner = NONE;
          else if (m_corner == NONE)
          {
            m_to_the_left = false;
            m_corner = topology.right(m_start);
          }
          return;
        }
        m_corner = topology.right(m_corner);
        if (m_corner == m_start)
          m_corner = NONE;
      }

  private:
      u32 m_start;
      u32 m_corner;
      bool m_to_the_left{true};
    };

    enum class Shape : u8
    {
      C, ///< The triangle closes a vertex.
      S, ///< It joins two parts.
      L,
      R,
      E, ///< It starts a new part.
    };

    /** @brief The shapes of the triangles, in the order in which the mesh is put together. */
    class AU_LIFETIME(data) Shapes
    {
  public:
      explicit Shapes(Bits AU_IN(data) bits) : m_bits(bits)
      {
      }

      /** @brief With a list for each number of triangles that a vertex can have so far. */
      Shapes(std::array<Vec<u32>, 6> lists, u32 vertices) : m_lists(std::move(lists)), m_has_lists(true)
      {
        m_valence.resize(vertices, 0);
      }

      [[nodiscard]] auto next() -> Result<Shape>
      {
        if (!m_has_lists)
        {
          if (m_bits.next(1) == 0)
            return Shape::C;
          constexpr std::array<Shape, 4> SHAPES{Shape::S, Shape::L, Shape::R, Shape::E};
          return SHAPES[m_bits.next(2)];
        }
        if (!m_has_started)
        {
          m_last = Shape::E;
          return m_last;
        }
        Vec<u32> &list = m_lists[m_list];
        if (list.empty())
          return fail(broken("there are too few triangles"));
        const u32 symbol = list.back();
        list.pop_back();
        if (symbol > 4)
          return fail(broken("a triangle has an unknown shape"));
        m_last = static_cast<Shape>(symbol);
        return m_last;
      }

      /** @brief Counts the triangle that was just added, to know the list of the next one. */
      auto added(const Topology &topology, u32 corner) -> void
      {
        if (!m_has_lists)
          return;
        const u32 here = at(topology.vertex, corner);
        const u32 next = at(topology.vertex, next_of(corner));
        const u32 previous = at(topology.vertex, previous_of(corner));
        switch (m_last)
        {
        case Shape::C:
        case Shape::S:
          count(next, 1);
          count(previous, 1);
          break;
        case Shape::R:
          count(here, 1);
          count(next, 1);
          count(previous, 2);
          break;
        case Shape::L:
          count(here, 1);
          count(next, 2);
          count(previous, 1);
          break;
        case Shape::E:
          count(here, 2);
          count(next, 2);
          count(previous, 2);
          break;
        }
        const u32 valence = next < m_valence.size() ? m_valence[next] : 0;
        m_list = std::clamp(valence, 2u, 7u) - 2;
        m_has_started = true;
      }

      auto merged(u32 into, u32 from) -> void
      {
        if (from < m_valence.size())
          count(into, m_valence[from]);
      }

  private:
      auto count(u32 vertex, u32 more) -> void
      {
        if (vertex < m_valence.size())
          m_valence[vertex] += more;
      }

      Bits AU_IN(data) m_bits{};
      std::array<Vec<u32>, 6> m_lists{};
      Vec<u32> m_valence{};
      Shape m_last{Shape::E};
      u32 m_list{0};
      bool m_has_lists{false};
      bool m_has_started{false};
    };

    /** @brief Where a part of the mesh continues after another part is done. */
    struct Split
    {
      u32 source{0};
      u32 symbol{0};
      bool is_right{false};
    };

    /** @brief The triangles, and what the attributes need to know about them. */
    struct Connectivity
    {
      Topology mesh{};
      Vec<Topology> seams{}; ///< For each group of attributes: the same mesh, cut where their values are different.
      Vec<u32> point{};      ///< Of each corner.
      u32 points{0};
    };

    /** @brief Puts the triangles together. */
    class AU_LIFETIME(data) Builder
    {
  public:
      Builder(Shapes AU_IN(data) shapes, Flags AU_IN(data) starts, Vec<Split> splits, u32 faces, u32 max_vertices,
              bool keeps_vertices)
          : m_shapes(std::move(shapes)), m_starts(starts), m_splits(std::move(splits)), m_faces(faces),
            m_max_vertices(max_vertices), m_keeps_vertices(keeps_vertices)
      {
        m_mesh.vertex.resize(usize{faces} * 3, NONE);
        m_mesh.opposite.resize(usize{faces} * 3, NONE);
        m_mesh.leftmost.reserve(max_vertices);
        m_is_open.resize(max_vertices, 1);
        m_budget = STEPS_PER_CORNER * (u64{faces} * 3 + 1);
      }

      /** @brief All triangles, from @p symbols shapes. */
      [[nodiscard]] auto build(u32 symbols) -> Result<void>
      {
        for (u32 i = 0; i < symbols; ++i)
        {
          const Shape shape = AU_TRY(m_shapes.next());
          const u32 corner = 3 * i;
          switch (shape)
          {
          case Shape::C:
            AU_TRY_DISCARD(close(corner));
            break;
          case Shape::S:
            AU_TRY_DISCARD(join(corner, i));
            break;
          case Shape::L:
          case Shape::R:
            AU_TRY_DISCARD(extend(corner, shape == Shape::R));
            break;
          case Shape::E:
            AU_TRY_DISCARD(start(corner));
            break;
          }
          m_shapes.added(m_mesh, m_active.back());
          if (shape != Shape::C && shape != Shape::S)
            AU_TRY_DISCARD(split(symbols - i - 1, symbols));
        }
        AU_TRY_DISCARD(fill_starts(symbols));
        if (!m_keeps_vertices)
          AU_TRY_DISCARD(remove_unused());
        return {};
      }

      [[nodiscard]] auto mesh() -> Topology &
      {
        return m_mesh;
      }

      [[nodiscard]] auto is_open(u32 vertex) const -> bool
      {
        return is_set(m_is_open, vertex);
      }

  private:
      [[nodiscard]] auto active() const -> Result<u32>
      {
        if (m_active.empty())
          return fail(broken("a triangle has nothing to be next to"));
        return m_active.back();
      }

      /** @brief Fails if there is already a triangle on the other side of the edge. */
      [[nodiscard]] auto check_free(u32 corner) const -> Result<void>
      {
        if (corner >= m_mesh.corners() || m_mesh.opposite[corner] != NONE)
          return fail(broken("more than two triangles share an edge"));
        return {};
      }

      [[nodiscard]] auto new_vertex() -> Result<u32>
      {
        if (m_mesh.vertices() >= m_max_vertices)
          return fail(broken("there are too many vertices"));
        return m_mesh.add_vertex();
      }

      [[nodiscard]] auto close(u32 corner) -> Result<void>
      {
        const u32 a = AU_TRY(active());
        const u32 x = at(m_mesh.vertex, next_of(a));
        const u32 b = next_of(at(m_mesh.leftmost, x));
        AU_TRY_DISCARD(check_free(a));
        AU_TRY_DISCARD(check_free(b));
        const u32 before_a = at(m_mesh.vertex, previous_of(a));
        const u32 after_b = at(m_mesh.vertex, next_of(b));
        if (a == b || x == before_a || x == after_b)
          return fail(broken("a triangle is next to itself"));
        m_mesh.join(a, corner + 1);
        m_mesh.join(b, corner + 2);
        put(m_mesh.vertex, corner, x);
        put(m_mesh.vertex, corner + 1, after_b);
        put(m_mesh.vertex, corner + 2, before_a);
        put(m_mesh.leftmost, before_a, corner + 2);
        mark(m_is_open, x, false);
        m_active.back() = corner;
        return {};
      }

      [[nodiscard]] auto extend(u32 corner, bool to_the_right) -> Result<void>
      {
        const u32 a = AU_TRY(active());
        AU_TRY_DISCARD(check_free(a));
        const u32 across = to_the_right ? corner + 2 : corner + 1;
        const u32 on_the_left = to_the_right ? corner + 1 : corner;
        const u32 on_the_right = to_the_right ? corner : corner + 2;
        m_mesh.join(across, a);
        const u32 added = AU_TRY(new_vertex());
        put(m_mesh.vertex, across, added);
        put(m_mesh.leftmost, added, across);
        const u32 right = at(m_mesh.vertex, previous_of(a));
        put(m_mesh.vertex, on_the_right, right);
        put(m_mesh.leftmost, right, on_the_right);
        put(m_mesh.vertex, on_the_left, at(m_mesh.vertex, next_of(a)));
        m_active.back() = corner;
        return {};
      }

      [[nodiscard]] auto join(u32 corner, u32 symbol) -> Result<void>
      {
        const u32 b = AU_TRY(active());
        m_active.pop_back();
        if (const auto other = m_continues.get(symbol))
          m_active.push_back(other->get());
        const u32 a = AU_TRY(active());
        AU_TRY_DISCARD(check_free(a));
        AU_TRY_DISCARD(check_free(b));
        if (a == b)
          return fail(broken("a triangle is next to itself"));
        m_mesh.join(a, corner + 2);
        m_mesh.join(b, corner + 1);
        const u32 kept = at(m_mesh.vertex, previous_of(a));
        const u32 before_b = at(m_mesh.vertex, previous_of(b));
        put(m_mesh.vertex, corner, kept);
        put(m_mesh.vertex, corner + 1, at(m_mesh.vertex, next_of(a)));
        put(m_mesh.vertex, corner + 2, before_b);
        put(m_mesh.leftmost, before_b, corner + 2);

        // Two vertices turn out to be the same one.
        const u32 first = next_of(b);
        const u32 gone = at(m_mesh.vertex, first);
        m_shapes.merged(kept, gone);
        put(m_mesh.leftmost, kept, at(m_mesh.leftmost, gone));
        for (u32 c = first; c != NONE;)
        {
          AU_TRY_DISCARD(step());
          put(m_mesh.vertex, c, kept);
          c = m_mesh.left(c);
          if (c == first)
            return fail(broken("a vertex is closed too early"));
        }
        put(m_mesh.leftmost, gone, NONE);
        if (!m_keeps_vertices)
          m_unused.push_back(gone);
        m_active.back() = corner;
        return {};
      }

      [[nodiscard]] auto start(u32 corner) -> Result<void>
      {
        for (u32 k = 0; k < 3; ++k)
        {
          const u32 added = AU_TRY(new_vertex());
          put(m_mesh.vertex, corner + k, added);
          put(m_mesh.leftmost, added, corner + k);
        }
        m_active.push_back(corner);
        return {};
      }

      /** @brief Remembers where the mesh continues, if that is at the triangle that was just added. */
      [[nodiscard]] auto split(u32 source, u32 symbols) -> Result<void>
      {
        while (!m_splits.empty() && m_splits.back().source >= source)
        {
          const Split from = m_splits.back();
          m_splits.pop_back();
          if (from.source != source || from.symbol >= symbols)
            return fail(broken("a part of the mesh continues where nothing is"));
          const u32 top = m_active.back();
          m_continues.insert_or_assign(symbols - from.symbol - 1, from.is_right ? next_of(top) : previous_of(top));
        }
        return {};
      }

      /** @brief The triangles that the encoder started from. The parts of the mesh are around them. */
      [[nodiscard]] auto fill_starts(u32 faces) -> Result<void>
      {
        while (!m_active.empty())
        {
          const u32 a = m_active.back();
          m_active.pop_back();
          if (!m_starts.next())
            continue;
          if (faces >= m_faces)
            return fail(broken("there are too many triangles"));
          const u32 n = at(m_mesh.vertex, next_of(a));
          const u32 b = next_of(at(m_mesh.leftmost, n));
          const u32 x = at(m_mesh.vertex, next_of(b));
          const u32 c = next_of(at(m_mesh.leftmost, x));
          if (a == b || a == c || b == c)
            return fail(broken("a triangle is next to itself"));
          AU_TRY_DISCARD(check_free(a));
          AU_TRY_DISCARD(check_free(b));
          AU_TRY_DISCARD(check_free(c));
          const u32 p = at(m_mesh.vertex, next_of(c));
          const u32 corner = 3 * faces;
          ++faces;
          m_mesh.join(corner, a);
          m_mesh.join(corner + 1, b);
          m_mesh.join(corner + 2, c);
          put(m_mesh.vertex, corner, x);
          put(m_mesh.vertex, corner + 1, p);
          put(m_mesh.vertex, corner + 2, n);
          mark(m_is_open, x, false);
          mark(m_is_open, p, false);
          mark(m_is_open, n, false);
        }
        if (faces != m_faces)
          return fail(broken("there are too few triangles"));
        return {};
      }

      /** @brief Moves the last vertices to where vertices were merged into others. */
      [[nodiscard]] auto remove_unused() -> Result<void>
      {
        for (usize i = 0; i < m_unused.size(); ++i)
        {
          const u32 place = m_unused[i];
          while (!m_mesh.leftmost.empty() && m_mesh.leftmost.back() == NONE)
            m_mesh.leftmost.pop_back();
          if (m_mesh.leftmost.empty() || m_mesh.vertices() - 1 < place)
            continue;
          const u32 moved = m_mesh.vertices() - 1;
          for (Around around(m_mesh.leftmost[moved]); around.corner() != NONE; around.advance(m_mesh))
          {
            AU_TRY_DISCARD(step());
            if (at(m_mesh.vertex, around.corner()) != moved)
              return fail(broken("the corners of a vertex don't belong together"));
            put(m_mesh.vertex, around.corner(), place);
          }
          put(m_mesh.leftmost, place, m_mesh.leftmost[moved]);
          mark(m_is_open, place, is_set(m_is_open, moved));
          mark(m_is_open, moved, false);
          m_mesh.leftmost.pop_back();
        }
        return {};
      }

      [[nodiscard]] auto step() -> Result<void>
      {
        if (m_budget == 0)
          return fail(broken("too many triangles share a vertex"));
        --m_budget;
        return {};
      }

      Shapes AU_IN(data) m_shapes;
      Flags AU_IN(data) m_starts;
      Vec<Split> m_splits;
      u32 m_faces;
      u32 m_max_vertices;
      bool m_keeps_vertices;
      u64 m_budget{0};
      Topology m_mesh{};
      Vec<u8> m_is_open{};             ///< Whether each vertex is at an open edge.
      Vec<u32> m_active{};             ///< The corners where the next triangles are added.
      HashMap<u32, u32> m_continues{}; ///< Corners that become active at a later triangle.
      Vec<u32> m_unused{};
    };

    auto read_splits(Reader &reader, u32 faces) -> Result<Vec<Split>>
    {
      Vec<Split> out;
      const u32 count = AU_TRY(reader.varint32());
      if (count == 0)
        return out;
      if (count > faces)
        return fail(broken("the mesh has too many parts"));
      u64 last = 0;
      for (u32 i = 0; i < count; ++i)
      {
        last += AU_TRY(reader.varint32());
        const u32 back = AU_TRY(reader.varint32());
        if (last > 0x7FFFFFFF || back > last)
          return fail(broken("a part of the mesh continues where nothing is"));
        out.push_back(Split{static_cast<u32>(last), static_cast<u32>(last) - back, false});
      }
      Bits bits(AU_TRY(reader.take((u64{count} + 7) / 8)));
      for (Split &split : out)
        split.is_right = bits.next(1) != 0;
      return out;
    }

    /** @brief The mesh, cut at the edges where @p is_seam says so. */
    auto cut(const Topology &mesh, const Vec<u8> &is_seam, Vec<u8> &is_vertex_cut) -> Result<Topology>
    {
      Topology out;
      out.vertex.resize(mesh.corners(), NONE);
      out.opposite = Vec<u32>(mesh.opposite);
      is_vertex_cut.clear();
      is_vertex_cut.resize(mesh.vertices(), 0);
      for (u32 c = 0; c < mesh.corners(); ++c)
      {
        if (!is_set(is_seam, c))
          continue;
        out.opposite[c] = NONE;
        mark(is_vertex_cut, at(mesh.vertex, next_of(c)), true);
        mark(is_vertex_cut, at(mesh.vertex, previous_of(c)), true);
      }
      u64 budget = STEPS_PER_CORNER * (u64{mesh.corners()} + 1);
      for (u32 v = 0; v < mesh.vertices(); ++v)
      {
        const u32 start = mesh.leftmost[v];
        if (start == NONE)
          continue;
        u32 first = start;
        if (is_set(is_vertex_cut, v))
          for (u32 c = out.left(start); c != NONE; c = out.left(c))
          {
            if (c == start || budget-- == 0)
              return fail(broken("the seams don't cut the mesh"));
            first = c;
          }
        u32 current = out.add_vertex();
        out.leftmost[current] = first;
        put(out.vertex, first, current);
        for (u32 c = mesh.right(first); c != NONE && c != first; c = mesh.right(c))
        {
          if (budget-- == 0)
            return fail(broken("too many triangles share a vertex"));
          if (is_set(is_seam, next_of(c)))
          {
            current = out.add_vertex();
            out.leftmost[current] = c;
          }
          put(out.vertex, c, current);
        }
      }
      return out;
    }

    /** @brief Numbers the points: a vertex is one point for each different set of values around it. */
    auto number_points(const Topology &mesh, const Vec<Topology> &seams, const Vec<Vec<u8>> &is_vertex_cut,
                       const Vec<u8> &is_open, u32 &points) -> Result<Vec<u32>>
    {
      Vec<u32> out;
      out.resize(mesh.corners(), 0);
      u64 budget = STEPS_PER_CORNER * (u64{mesh.corners()} + 1);
      for (u32 v = 0; v < mesh.vertices(); ++v)
      {
        u32 first = mesh.leftmost[v];
        if (first == NONE)
          continue;
        if (!is_set(is_open, v))
        {
          // Start at a seam, if there is one.
          for (usize i = 0; i < seams.size(); ++i)
          {
            if (!is_set(is_vertex_cut[i], at(mesh.vertex, first)))
              continue;
            const u32 value = at(seams[i].vertex, first);
            u32 found = NONE;
            for (u32 c = mesh.right(first); c != first; c = mesh.right(c))
            {
              if (c == NONE || budget-- == 0)
                return fail(broken("a closed vertex is open"));
              if (at(seams[i].vertex, c) != value)
              {
                found = c;
                break;
              }
            }
            if (found != NONE)
            {
              first = found;
              break;
            }
          }
        }
        put(out, first, points++);
        u32 previous = first;
        for (u32 c = mesh.right(first); c != NONE && c != first; c = mesh.right(c))
        {
          if (budget-- == 0)
            return fail(broken("too many triangles share a vertex"));
          bool is_new = false;
          for (const Topology &seam : seams)
            is_new = is_new || at(seam.vertex, c) != at(seam.vertex, previous);
          put(out, c, is_new ? points++ : at(out, previous));
          previous = c;
        }
      }
      return out;
    }

    /** @brief The triangles of a mesh that is stored as they were taken off. This is called Edgebreaker. */
    auto read_edgebreaker(Reader &reader, u64 max_memory) -> Result<Connectivity>
    {
      const u8 method = AU_TRY(reader.byte());
      if (method != 0 && method != 2)
        return fail(broken("the triangles have an unknown method"));
      const u32 vertices = AU_TRY(reader.varint32());
      const u32 faces = AU_TRY(reader.varint32());
      const u32 groups = AU_TRY(reader.byte());
      const u32 symbols = AU_TRY(reader.varint32());
      const u32 split_symbols = AU_TRY(reader.varint32());
      if (faces > 0x7FFFFFFF / 3 || vertices > faces * 3 || symbols > faces || faces > u64{symbols} + symbols / 3 ||
          split_symbols > symbols)
        return fail(broken("the numbers of triangles and vertices don't fit together"));
      // About what the lists below take.
      if (u64{faces} * 3 * (24 + u64{groups} * 16) > max_memory)
        return fail(Error::with_status(Status::LimitExceeded, String("the Draco mesh is larger than the limit")));

      Vec<Split> splits = AU_TRY(read_splits(reader, faces));
      Bits bits;
      if (method == 0)
        bits = Bits(AU_TRY(reader.take(AU_TRY(reader.varint()))));
      const Flags starts = AU_TRY(Flags::open(reader));
      Vec<Flags> seam_flags;
      for (u32 i = 0; i < groups; ++i)
        seam_flags.push_back(AU_TRY(Flags::open(reader)));

      const u32 max_vertices = vertices + split_symbols;
      Shapes shapes(bits);
      if (method == 2)
      {
        std::array<Vec<u32>, 6> lists{};
        for (Vec<u32> &list : lists)
        {
          const u32 count = AU_TRY(reader.varint32());
          if (count > faces)
            return fail(broken("there are too many triangles"));
          list = AU_TRY(read_symbols(reader, count, 1));
        }
        shapes = Shapes(std::move(lists), max_vertices);
      }

      Builder builder(std::move(shapes), starts, std::move(splits), faces, max_vertices, groups != 0);
      AU_TRY_DISCARD(builder.build(symbols));

      Vec<u8> is_open;
      for (u32 v = 0; v < builder.mesh().vertices(); ++v)
        is_open.push_back(builder.is_open(v) ? 1 : 0);
      Connectivity out;
      out.mesh = std::move(builder.mesh());
      if (groups == 0)
      {
        out.point = Vec<u32>(out.mesh.vertex);
        out.points = out.mesh.vertices();
        return out;
      }

      Vec<Vec<u8>> is_seam;
      for (u32 i = 0; i < groups; ++i)
      {
        Vec<u8> none;
        none.resize(out.mesh.corners(), 0);
        is_seam.push_back(std::move(none));
      }
      for (u32 face = 0; face < faces; ++face)
        for (u32 k = 0; k < 3; ++k)
        {
          const u32 c = 3 * face + k;
          const u32 other = out.mesh.opposite[c];
          if (other != NONE && other / 3 < face)
            continue; // Both sides of an edge are the same seam.
          for (u32 i = 0; i < groups; ++i)
            if (other == NONE || seam_flags[i].next())
            {
              is_seam[i][c] = 1;
              mark(is_seam[i], other, true);
            }
        }
      Vec<Vec<u8>> is_vertex_cut;
      for (u32 i = 0; i < groups; ++i)
      {
        Vec<u8> cuts;
        out.seams.push_back(AU_TRY(cut(out.mesh, is_seam[i], cuts)));
        is_vertex_cut.push_back(std::move(cuts));
      }
      u32 points = 0;
      out.point = AU_TRY(number_points(out.mesh, out.seams, is_vertex_cut, is_open, points));
      out.points = points;
      return out;
    }

    /** @brief Triangles that are stored as a list of indices. */
    auto read_sequential(Reader &reader, u64 max_memory) -> Result<Connectivity>
    {
      const u32 faces = AU_TRY(reader.varint32());
      const u32 points = AU_TRY(reader.varint32());
      if (faces > 0x7FFFFFFF / 3 || faces > reader.rest() / 3)
        return fail(broken("there are too many triangles"));
      // A few points can be without a triangle, but not more than there is data for.
      if (points > faces * 3 && points / 64 > reader.rest())
        return fail(broken("there are too many points"));
      if (u64{faces} * 3 * 8 > max_memory || u64{points} * 8 > max_memory)
        return fail(Error::with_status(Status::LimitExceeded, String("the Draco mesh is larger than the limit")));
      const u8 method = AU_TRY(reader.byte());
      Connectivity out;
      out.points = points;
      const usize count = usize{faces} * 3;
      if (method == 0)
      {
        const Vec<u32> symbols = AU_TRY(read_symbols(reader, count, 1));
        i64 last = 0;
        for (const u32 symbol : symbols)
        {
          const i64 step = symbol >> 1;
          last += (symbol & 1) != 0 ? -step : step;
          if (last < 0 || last >= points)
            return fail(broken("a triangle has a point that isn't there"));
          out.point.push_back(static_cast<u32>(last));
        }
        return out;
      }
      for (usize i = 0; i < count; ++i)
      {
        const u32 point = points < (1u << 8)    ? AU_TRY(reader.number(1))
                          : points < (1u << 16) ? AU_TRY(reader.number(2))
                          : points < (1u << 21) ? AU_TRY(reader.varint32())
                                                : AU_TRY(reader.number(4));
        if (point >= points)
          return fail(broken("a triangle has a point that isn't there"));
        out.point.push_back(point);
      }
      return out;
    }

    // ---- The order of the values ----

    /** @brief Which values an attribute has. The values are numbered in the order in which they are stored. */
    struct Order
    {
      Vec<u32> point_of{};  ///< For each value.
      Vec<u32> corner_of{}; ///< For each value. Empty for a mesh without neighbours.
      Vec<u32> value_of{};  ///< For each vertex.
      Vec<u32> value_at{};  ///< For each point.
    };

    /** @brief Visits every vertex of a mesh. */
    class AU_LIFETIME(mesh) Traversal
    {
  public:
      Traversal(const Topology &AU_IN(mesh) topology, const Vec<u32> &AU_IN(mesh) point)
          : m_mesh(topology), m_point(point)
      {
        m_seen_face.resize(topology.corners() / 3, 0);
        m_seen_vertex.resize(topology.vertices(), 0);
        m_order.value_of.resize(topology.vertices(), 0);
      }

      /** @brief Always goes on to the triangle on the right, and comes back for those on the left. */
      [[nodiscard]] auto depth_first() -> Result<Order>
      {
        Vec<u32> stack;
        for (u32 start = 0; start < m_mesh.corners(); start += 3)
        {
          if (was_seen(start))
            continue;
          stack.clear();
          stack.push_back(start);
          AU_TRY_DISCARD(visit(next_of(start)));
          AU_TRY_DISCARD(visit(previous_of(start)));
          while (!stack.empty())
          {
            u32 corner = stack.back();
            if (was_seen(corner))
            {
              stack.pop_back();
              continue;
            }
            while (true)
            {
              mark(m_seen_face, corner / 3, true);
              const u32 vertex = at(m_mesh.vertex, corner);
              const bool is_new = !is_set(m_seen_vertex, vertex);
              AU_TRY_DISCARD(visit(corner));
              const u32 right = at(m_mesh.opposite, next_of(corner));
              if (is_new && !m_mesh.is_at_open_edge(vertex) && !was_seen(right))
              {
                corner = right;
                continue;
              }
              const u32 left = at(m_mesh.opposite, previous_of(corner));
              const bool saw_right = was_seen(right);
              const bool saw_left = was_seen(left);
              if (saw_right && saw_left)
              {
                stack.pop_back();
                break;
              }
              if (saw_right)
                corner = left;
              else if (saw_left)
                corner = right;
              else
              {
                stack.back() = left;
                stack.push_back(right);
                break;
              }
            }
          }
        }
        return std::exchange(m_order, Order{});
      }

      /** @brief Goes on to the triangles first of which most is known already. */
      [[nodiscard]] auto best_first() -> Result<Order>
      {
        m_known.resize(m_mesh.vertices(), 0);
        for (u32 start = 0; start < m_mesh.corners(); start += 3)
        {
          m_best = 0;
          m_stacks[0].push_back(start);
          AU_TRY_DISCARD(visit(next_of(start)));
          AU_TRY_DISCARD(visit(previous_of(start)));
          AU_TRY_DISCARD(visit(start));
          for (u32 corner = pop(); corner != NONE; corner = pop())
          {
            if (was_seen(corner))
              continue;
            while (true)
            {
              mark(m_seen_face, corner / 3, true);
              AU_TRY_DISCARD(visit(corner));
              const u32 right = at(m_mesh.opposite, next_of(corner));
              const u32 left = at(m_mesh.opposite, previous_of(corner));
              const bool saw_right = was_seen(right);
              if (!was_seen(left))
              {
                const u32 rank = rank_of(left);
                if (saw_right && rank <= m_best)
                {
                  corner = left;
                  continue;
                }
                push(left, rank);
              }
              if (!saw_right)
              {
                const u32 rank = rank_of(right);
                if (rank <= m_best)
                {
                  corner = right;
                  continue;
                }
                push(right, rank);
              }
              break;
            }
          }
        }
        return std::exchange(m_order, Order{});
      }

  private:
      [[nodiscard]] auto was_seen(u32 corner) const -> bool
      {
        return corner == NONE || is_set(m_seen_face, corner / 3);
      }

      /** @brief Gives the vertex of a corner the next value, if it is new. */
      [[nodiscard]] auto visit(u32 corner) -> Result<void>
      {
        const u32 vertex = at(m_mesh.vertex, corner);
        if (vertex >= m_seen_vertex.size())
          return fail(broken("a corner has no vertex"));
        if (is_set(m_seen_vertex, vertex))
          return {};
        m_seen_vertex[vertex] = 1;
        m_order.value_of[vertex] = static_cast<u32>(m_order.point_of.size());
        m_order.point_of.push_back(at(m_point, corner));
        m_order.corner_of.push_back(corner);
        return {};
      }

      [[nodiscard]] auto rank_of(u32 corner) -> u32
      {
        const u32 vertex = at(m_mesh.vertex, corner);
        if (vertex >= m_known.size() || is_set(m_seen_vertex, vertex))
          return 0;
        return ++m_known[vertex] > 1 ? 1 : 2;
      }

      auto push(u32 corner, u32 rank) -> void
      {
        m_stacks[rank].push_back(corner);
        m_best = std::min(m_best, rank);
      }

      [[nodiscard]] auto pop() -> u32
      {
        for (u32 rank = m_best; rank < m_stacks.size(); ++rank)
          if (!m_stacks[rank].empty())
          {
            const u32 corner = m_stacks[rank].back();
            m_stacks[rank].pop_back();
            m_best = rank;
            return corner;
          }
        return NONE;
      }

      const Topology &AU_IN(mesh) m_mesh;
      const Vec<u32> &AU_IN(mesh) m_point;
      Order m_order{};
      Vec<u8> m_seen_face{};
      Vec<u8> m_seen_vertex{};
      std::array<Vec<u32>, 3> m_stacks{};
      Vec<u32> m_known{}; ///< How often each vertex could have been guessed so far.
      u32 m_best{0};
    };

    // ---- Undoing the prediction ----

    /** @brief Whole numbers, some for each value. */
    struct Numbers
    {
      u32 components{0};
      Vec<i32> data{};

      [[nodiscard]] auto get(u32 value, u32 component) const -> i64
      {
        const usize place = usize{value} * components + component;
        return place < data.size() ? data[place] : 0;
      }
    };

    using Triple = std::array<i64, 3>;

    /** @brief What predictions of an attribute can use. */
    struct AU_LIFETIME(mesh) Around3D
    {
      const Topology &AU_IN(mesh) topology; ///< Empty if the neighbours aren't known.
      const Order &AU_IN(mesh) order;
      const Numbers &AU_IN(mesh) positions;    ///< Without components until they are read.
      const Vec<u32> &AU_IN(mesh) position_at; ///< The value of the position of each point.
      bool has_neighbours{false};
    };

    /** @brief Adds what was stored to a prediction. The sum stays between the smallest and the largest value. */
    struct Range
    {
      i64 min{0};
      i64 max{0};

      [[nodiscard]] auto restore(i64 predicted, i32 stored) const -> i32
      {
        const i32 sum = wrap(std::min(std::max(predicted, min), max) + stored);
        const i64 size = max - min + 1;
        return sum > max ? wrap(sum - size) : sum < min ? wrap(sum + size) : sum;
      }

      [[nodiscard]] static auto read(Reader &reader) -> Result<Range>
      {
        Range out;
        out.min = static_cast<i32>(AU_TRY(reader.number(4)));
        out.max = static_cast<i32>(AU_TRY(reader.number(4)));
        if (out.min > out.max || out.max - out.min >= 0x7FFFFFFF)
          return fail(broken("an attribute has no valid range"));
        return out;
      }
    };

    auto restore_from(const Range &range, Numbers &numbers, u32 value, const Vec<i64> &predicted) -> void
    {
      for (u32 c = 0; c < numbers.components; ++c)
      {
        i32 &number = numbers.data[usize{value} * numbers.components + c];
        number = range.restore(predicted[c], number);
      }
    }

    auto restore_from_previous(const Range &range, Numbers &numbers, u32 value) -> void
    {
      for (u32 c = 0; c < numbers.components; ++c)
      {
        const i64 previous = value == 0 ? 0 : numbers.get(value - 1, c);
        i32 &number = numbers.data[usize{value} * numbers.components + c];
        number = range.restore(previous, number);
      }
    }

    auto restore_differences(const Range &range, Numbers &numbers) -> void
    {
      const u32 count = static_cast<u32>(numbers.data.size() / numbers.components);
      for (u32 value = 0; value < count; ++value)
        restore_from_previous(range, numbers, value);
    }

    /** @brief The fourth corner of a parallelogram, if the triangle next to @p corner is known already. */
    auto parallelogram(const Topology &topology, const Order &order, const Numbers &numbers, u32 value, u32 corner,
                       Vec<i64> &out) -> bool
    {
      const u32 other = at(topology.opposite, corner);
      if (other == NONE)
        return false;
      const u32 across = at(order.value_of, at(topology.vertex, other));
      const u32 next = at(order.value_of, at(topology.vertex, next_of(other)));
      const u32 previous = at(order.value_of, at(topology.vertex, previous_of(other)));
      if (across >= value || next >= value || previous >= value)
        return false;
      for (u32 c = 0; c < numbers.components; ++c)
        out[c] = wrap(numbers.get(next, c) + numbers.get(previous, c) - numbers.get(across, c));
      return true;
    }

    auto restore_parallelograms(const Range &range, const Topology &topology, const Order &order, Numbers &numbers)
        -> void
    {
      Vec<i64> predicted;
      predicted.resize(numbers.components, 0);
      for (u32 value = 0; value < order.corner_of.size(); ++value)
      {
        if (value != 0 && parallelogram(topology, order, numbers, value, order.corner_of[value], predicted))
          restore_from(range, numbers, value, predicted);
        else
          restore_from_previous(range, numbers, value);
      }
    }

    /** @brief The average of up to four parallelograms, without those that a flag leaves out. */
    auto restore_many_parallelograms(Reader &reader, const Topology &topology, const Order &order, Numbers &numbers)
        -> Result<void>
    {
      constexpr u32 MOST = 4;
      std::array<Vec<u8>, MOST> is_left_out{};
      for (Vec<u8> &flags : is_left_out)
      {
        const u32 count = AU_TRY(reader.varint32());
        if (count > topology.corners())
          return fail(broken("an attribute has too many flags"));
        if (count == 0)
          continue;
        Flags from = AU_TRY(Flags::open(reader));
        for (u32 i = 0; i < count; ++i)
          flags.push_back(from.next() ? 1 : 0);
      }
      const Range range = AU_TRY(Range::read(reader));

      std::array<usize, MOST> used{};
      std::array<Vec<i64>, MOST> found{};
      for (Vec<i64> &numbers_of : found)
        numbers_of.resize(numbers.components, 0);
      Vec<i64> predicted;
      predicted.resize(numbers.components, 0);
      u64 budget = STEPS_PER_CORNER * (u64{topology.corners()} + 1);
      for (u32 value = 0; value < order.corner_of.size(); ++value)
      {
        u32 count = 0;
        if (value != 0)
          for (Around around(order.corner_of[value]); around.corner() != NONE && count < MOST; around.advance(topology))
          {
            if (budget-- == 0)
              return fail(broken("too many triangles share a vertex"));
            if (parallelogram(topology, order, numbers, value, around.corner(), found[count]))
              ++count;
          }
        for (i64 &number : predicted)
          number = 0;
        i64 kept = 0;
        for (u32 i = 0; i < count; ++i)
        {
          const Vec<u8> &flags = is_left_out[count - 1];
          usize &next = used[count - 1];
          if (next >= flags.size())
            return fail(broken("an attribute has too few flags"));
          if (flags[next++] != 0)
            continue;
          ++kept;
          for (u32 c = 0; c < numbers.components; ++c)
            predicted[c] = wrap(predicted[c] + found[i][c]);
        }
        if (kept == 0)
        {
          restore_from_previous(range, numbers, value);
          continue;
        }
        for (i64 &number : predicted)
          number /= kept;
        restore_from(range, numbers, value, predicted);
      }
      return {};
    }

    /** @brief The position of a value of another attribute. */
    auto position_of(const Around3D &in, u32 value) -> Triple
    {
      const u32 place = at(in.position_at, at(in.order.point_of, value));
      return Triple{in.positions.get(place, 0), in.positions.get(place, 1), in.positions.get(place, 2)};
    }

    /** @brief The largest whole number whose square isn't larger. */
    auto whole_root(u64 number) -> u64
    {
      AU_EXAMPLE(whole_root(0) == 0);
      AU_EXAMPLE(whole_root(24) == 4);
      AU_EXAMPLE(whole_root(25) == 5);
      if (number == 0)
        return 0;
      u64 root = 1;
      for (u64 rest = number; rest >= 2; rest /= 4)
        root *= 2;
      do
        root = (root + number / root) / 2;
      while (root * root > number);
      return root;
    }

    auto size_of_number(i64 number) -> u64
    {
      AU_EXAMPLE(size_of_number(-4) == 4);
      return number < 0 ? ~static_cast<u64>(number) + 1 : static_cast<u64>(number);
    }

    // Sums and products that may not fit. They are only wrong for damaged files, and then it doesn't matter how.
    auto times(i64 a, i64 b) -> i64
    {
      return static_cast<i64>(static_cast<u64>(a) * static_cast<u64>(b));
    }

    auto plus(i64 a, i64 b) -> i64
    {
      return static_cast<i64>(static_cast<u64>(a) + static_cast<u64>(b));
    }

    auto minus(i64 a, i64 b) -> i64
    {
      return static_cast<i64>(static_cast<u64>(a) - static_cast<u64>(b));
    }

    auto difference(const Triple &a, const Triple &b) -> Triple
    {
      return Triple{minus(a[0], b[0]), minus(a[1], b[1]), minus(a[2], b[2])};
    }

    auto product(const Triple &a, const Triple &b) -> i64
    {
      return plus(plus(times(a[0], b[0]), times(a[1], b[1])), times(a[2], b[2]));
    }

    /** @brief Texture coordinates that keep the shape of the triangle. False if the numbers don't fit. */
    auto predict_uv(const Around3D &in, const Numbers &uv, u32 value, u32 next, u32 previous, Vec<u8> &is_left,
                    Vec<i64> &out) -> bool
    {
      constexpr u64 LARGEST = 0x7FFFFFFFFFFFFFFF;
      const std::array<i64, 2> n{uv.get(next, 0), uv.get(next, 1)};
      const std::array<i64, 2> p{uv.get(previous, 0), uv.get(previous, 1)};
      out[0] = p[0];
      out[1] = p[1];
      if (n == p)
        return true;
      const Triple at_next = position_of(in, next);
      const Triple tip = position_of(in, value);
      const Triple edge = difference(position_of(in, previous), at_next);
      const u64 edge_squared = static_cast<u64>(product(edge, edge));
      if (edge_squared == 0)
      {
        out[0] = n[0];
        out[1] = n[1];
        return true;
      }
      const i64 along = product(edge, difference(tip, at_next));
      const std::array<i64, 2> edge_uv{p[0] - n[0], p[1] - n[1]};
      const u64 largest_uv = std::max(size_of_number(n[0]), size_of_number(n[1]));
      const u64 largest_edge_uv = std::max(size_of_number(edge_uv[0]), size_of_number(edge_uv[1]));
      const u64 largest_edge =
          std::max(std::max(size_of_number(edge[0]), size_of_number(edge[1])), size_of_number(edge[2]));
      if (edge_squared > LARGEST || largest_uv > LARGEST / edge_squared ||
          size_of_number(along) > LARGEST / largest_edge_uv || size_of_number(along) > LARGEST / largest_edge)
        return false;
      if (is_left.empty())
        return false;
      const bool to_the_left = is_left.back() != 0;
      is_left.pop_back();

      const i64 whole = static_cast<i64>(edge_squared);
      const Triple foot{plus(at_next[0], times(along, edge[0]) / whole),
                        plus(at_next[1], times(along, edge[1]) / whole),
                        plus(at_next[2], times(along, edge[2]) / whole)};
      const Triple height = difference(tip, foot);
      const i64 scale = static_cast<i64>(whole_root(static_cast<u64>(product(height, height)) * edge_squared));
      const std::array<i64, 2> side{times(edge_uv[1], scale), times(-edge_uv[0], scale)};
      for (u32 c = 0; c < 2; ++c)
      {
        const i64 middle = plus(times(n[c], whole), times(along, edge_uv[c]));
        out[c] = wrap((to_the_left ? plus(middle, side[c]) : minus(middle, side[c])) / whole);
      }
      return true;
    }

    auto restore_uvs(Reader &reader, const Around3D &in, Numbers &numbers) -> Result<void>
    {
      if (!in.has_neighbours || numbers.components != 2 || in.positions.components != 3)
        return fail(broken("an attribute needs positions that aren't there"));
      const u32 count = AU_TRY(reader.number(4));
      if (count > in.order.corner_of.size())
        return fail(broken("an attribute has too many flags"));
      Flags flags = AU_TRY(Flags::open(reader));
      Vec<u8> is_left;
      bool last = true;
      for (u32 i = 0; i < count; ++i)
      {
        last = flags.next() ? last : !last;
        is_left.push_back(last ? 1 : 0);
      }
      const Range range = AU_TRY(Range::read(reader));

      Vec<i64> predicted;
      predicted.resize(2, 0);
      for (u32 value = 0; value < in.order.corner_of.size(); ++value)
      {
        const u32 corner = in.order.corner_of[value];
        const u32 next = at(in.order.value_of, at(in.topology.vertex, next_of(corner)));
        const u32 previous = at(in.order.value_of, at(in.topology.vertex, previous_of(corner)));
        if (next < value && previous < value)
        {
          if (!predict_uv(in, numbers, value, next, previous, is_left, predicted))
            return fail(broken("texture coordinates can't be predicted"));
          restore_from(range, numbers, value, predicted);
        }
        else if (next < value)
        {
          predicted[0] = numbers.get(next, 0);
          predicted[1] = numbers.get(next, 1);
          restore_from(range, numbers, value, predicted);
        }
        else
          restore_from_previous(range, numbers, value);
      }
      return {};
    }

    // ---- Normals ----

    // A direction is a place on an octahedron, which is unfolded into a square. (s, t) are from 0 to 2 * center.

    using Place = std::array<i64, 2>;

    struct Octahedron
    {
      i64 center{0};

      /** @param largest One less than a power of two, from 3 to 2^30 - 1. */
      [[nodiscard]] static auto of(u32 largest) -> Result<Octahedron>
      {
        const i32 bits = std::bit_width(largest);
        if (bits < 2 || bits > 30 || !std::has_single_bit(largest + 1))
          return fail(broken("normals have no valid size"));
        return Octahedron{(i64{largest} - 1) / 2};
      }

      [[nodiscard]] auto wrapped(i64 x) const -> i64
      {
        const i64 size = 2 * center + 1;
        return x > center ? x - size : x < -center ? x + size : x;
      }

      /** @brief Swaps the inside and the outside of the diamond in the middle of the square. */
      [[nodiscard]] auto inverted(Place p) const -> Place
      {
        const bool is_plus = p[0] >= 0 && p[1] >= 0;
        const bool is_minus = !is_plus && p[0] <= 0 && p[1] <= 0;
        const i64 sign_s = is_plus ? 1 : is_minus ? -1 : p[0] > 0 ? 1 : -1;
        const i64 sign_t = is_plus ? 1 : is_minus ? -1 : p[1] > 0 ? 1 : -1;
        const i64 s = 2 * p[0] - sign_s * center;
        const i64 t = 2 * p[1] - sign_t * center;
        const bool is_same = sign_s == sign_t;
        return Place{wrap((is_same ? -t : t) + sign_s * center) / 2, wrap((is_same ? -s : s) + sign_t * center) / 2};
      }

      /** @brief The place of a direction, whose numbers together are as large as the center. */
      [[nodiscard]] auto place_of(const Triple &v) const -> Place
      {
        const i64 max = 2 * center;
        i64 s = v[1] + center;
        i64 t = v[2] + center;
        if (v[0] < 0)
        {
          s = v[1] < 0 ? std::abs(v[2]) : max - std::abs(v[2]);
          t = v[2] < 0 ? std::abs(v[1]) : max - std::abs(v[1]);
        }
        // The edges of the square are in it twice.
        if ((s == 0 && t == 0) || (s == 0 && t == max) || (s == max && t == 0))
          return Place{max, max};
        if (s == 0 && t > center)
          t = 2 * center - t;
        else if (s == max && t < center)
          t = 2 * center - t;
        else if (t == max && s < center)
          s = 2 * center - s;
        else if (t == 0 && s > center)
          s = 2 * center - s;
        return Place{s, t};
      }

      [[nodiscard]] auto restore(const Place &predicted, const Place &stored) const -> Place
      {
        Place p{predicted[0] - center, predicted[1] - center};
        const bool is_inside = std::abs(p[0]) + std::abs(p[1]) <= center;
        if (!is_inside)
          p = inverted(p);
        // Turned so that the prediction is always in the same quarter.
        const u32 turns = p[0] == 0  ? (p[1] == 0  ? 0
                                        : p[1] > 0 ? 3
                                                   : 1)
                          : p[0] > 0 ? (p[1] >= 0 ? 2 : 1)
                                     : (p[1] <= 0 ? 0 : 3);
        p = turned(p, turns);
        p = Place{wrapped(wrap(p[0] + stored[0])), wrapped(wrap(p[1] + stored[1]))};
        p = turned(p, (4 - turns) % 4);
        if (!is_inside)
          p = inverted(p);
        return Place{p[0] + center, p[1] + center};
      }

  private:
      [[nodiscard]] static auto turned(const Place &p, u32 turns) -> Place
      {
        return turns == 1 ? Place{p[1], -p[0]} : turns == 2 ? Place{-p[0], -p[1]} : turns == 3 ? Place{-p[1], p[0]} : p;
      }
    };

    /** @brief The direction that the triangles around a value face, as numbers that together are as large as @p center.
     */
    auto predict_normal(const Around3D &in, u32 corner, i64 center, u64 &budget) -> Result<Triple>
    {
      const Topology &topology = in.topology;
      const auto position_at = [&in, &topology](u32 c) -> Triple {
        return position_of(in, at(in.order.value_of, at(topology.vertex, c)));
      };
      const Triple middle = position_at(corner);
      Triple sum{};
      for (Around around(corner); around.corner() != NONE; around.advance(topology))
      {
        if (budget-- == 0)
          return fail(broken("too many triangles share a vertex"));
        const Triple a = difference(position_at(next_of(around.corner())), middle);
        const Triple b = difference(position_at(previous_of(around.corner())), middle);
        for (usize i = 0; i < 3; ++i)
        {
          const usize j = (i + 1) % 3;
          const usize k = (i + 2) % 3;
          sum[i] = plus(sum[i], minus(times(a[j], b[k]), times(a[k], b[j])));
        }
      }
      constexpr u64 LARGEST = 0x7FFFFFFFFFFFFFFF;
      constexpr u64 MOST = u64{1} << 29;
      u64 size = 0;
      for (const i64 number : sum)
        size = size_of_number(number) > LARGEST - size ? LARGEST : size + size_of_number(number);
      if (size > MOST)
        for (i64 &number : sum)
          number /= static_cast<i64>(size / MOST);
      const i64 whole = std::abs(sum[0]) + std::abs(sum[1]) + std::abs(sum[2]);
      if (whole == 0)
        return Triple{center, 0, 0};
      const i64 x = sum[0] * center / whole;
      const i64 y = sum[1] * center / whole;
      const i64 z = center - std::abs(x) - std::abs(y);
      return Triple{x, y, sum[2] >= 0 ? z : -z};
    }

    auto restore_normal(const Octahedron &octahedron, Numbers &numbers, u32 value, const Place &predicted) -> void
    {
      const Place out = octahedron.restore(predicted, Place{numbers.get(value, 0), numbers.get(value, 1)});
      numbers.data[usize{value} * 2] = wrap(out[0]);
      numbers.data[usize{value} * 2 + 1] = wrap(out[1]);
    }

    auto restore_normals(Reader &reader, const Around3D &in, bool uses_positions, Numbers &numbers) -> Result<void>
    {
      const Octahedron octahedron = AU_TRY(Octahedron::of(AU_TRY(reader.number(4))));
      AU_TRY_DISCARD(reader.number(4)); // The center, which is known already.
      const u32 count = static_cast<u32>(numbers.data.size() / 2);
      if (!uses_positions)
      {
        for (u32 value = 0; value < count; ++value)
        {
          const Place previous = value == 0 ? Place{0, 0} : Place{numbers.get(value - 1, 0), numbers.get(value - 1, 1)};
          restore_normal(octahedron, numbers, value, previous);
        }
        return {};
      }
      if (!in.has_neighbours || in.positions.components != 3)
        return fail(broken("an attribute needs positions that aren't there"));
      Flags is_flipped = AU_TRY(Flags::open(reader));
      u64 budget = STEPS_PER_CORNER * (u64{in.topology.corners()} + 1);
      for (u32 value = 0; value < in.order.corner_of.size() && value < count; ++value)
      {
        Triple normal = AU_TRY(predict_normal(in, in.order.corner_of[value], octahedron.center, budget));
        if (is_flipped.next())
          normal = Triple{-normal[0], -normal[1], -normal[2]};
        restore_normal(octahedron, numbers, value, octahedron.place_of(normal));
      }
      return {};
    }

    // ---- Attributes ----

    enum class Coding : u8
    {
      Bytes = 0,
      Integers,
      Quantized, ///< Floats that were made whole numbers.
      Normals,
    };

    struct AttributeInfo
    {
      u32 kind{0};
      DataType type{DataType::F32};
      u32 components{0};
      u32 id{0};
      Coding coding{Coding::Bytes};
    };

    /** @brief Attributes whose values are in the same order. */
    struct Group
    {
      i32 seams{-1}; ///< Which of the cut meshes it uses, or the whole one.
      bool is_best_first{false};
      Vec<AttributeInfo> attributes{};
    };

    auto type_of(u8 number) -> Option<DataType>
    {
      AU_EXAMPLE(type_of(9).value_or(DataType::I8) == DataType::F32);
      AU_EXAMPLE(!type_of(7).has_value());
      return (number >= 1 && number <= 6) || number == 9 || number == 11
                 ? Option<DataType>(static_cast<DataType>(number))
                 : nullopt;
    }

    auto read_groups(Reader &reader, bool is_edgebreaker, u32 cut_meshes) -> Result<Vec<Group>>
    {
      const u32 count = AU_TRY(reader.byte());
      Vec<Group> out;
      Vec<u8> is_used;
      is_used.resize(usize{cut_meshes} + 1, 0);
      for (u32 i = 0; i < count; ++i)
      {
        Group group;
        if (is_edgebreaker)
        {
          const i32 seams = AU_TRY(reader.signed_byte());
          const bool uses_seams = AU_TRY(reader.byte()) != 0;
          const u8 order = AU_TRY(reader.byte());
          const usize place = seams < 0 ? 0 : static_cast<usize>(seams) + 1;
          if (order > 1 || place >= is_used.size() || is_used[place] != 0 || (uses_seams && (seams < 0 || order != 0)))
            return fail(broken("the values of an attribute have no valid order"));
          is_used[place] = 1;
          group.seams = uses_seams ? seams : -1;
          group.is_best_first = order == 1;
        }
        out.push_back(std::move(group));
      }
      u32 total = 0;
      for (Group &group : out)
      {
        const u32 attributes = AU_TRY(reader.varint32());
        total += std::min(attributes, MAX_ATTRIBUTES + 1);
        if (attributes == 0 || total > MAX_ATTRIBUTES)
          return fail(broken("there is a wrong number of attributes"));
        for (u32 i = 0; i < attributes; ++i)
        {
          AttributeInfo info;
          info.kind = AU_TRY(reader.byte());
          const auto type = type_of(AU_TRY(reader.byte()));
          info.components = AU_TRY(reader.byte());
          AU_TRY_DISCARD(reader.byte()); // Whether it is normalized, which the glTF file says too.
          info.id = AU_TRY(reader.varint32());
          if (!type || info.components == 0)
            return fail(broken("an attribute has no valid type"));
          info.type = *type;
          group.attributes.push_back(info);
        }
        for (AttributeInfo &info : group.attributes)
        {
          const u8 coding = AU_TRY(reader.byte());
          if (coding > 3 || (coding == 1 && info.type == DataType::F32) ||
              (coding >= 2 && info.type != DataType::F32) || (coding == 3 && info.components != 3))
            return fail(broken("an attribute has no valid type"));
          info.coding = static_cast<Coding>(coding);
        }
      }
      return out;
    }

    /** @brief The whole numbers of an attribute, with their prediction undone. */
    auto read_numbers(Reader &reader, const AttributeInfo &info, const Around3D &in) -> Result<Numbers>
    {
      constexpr i32 NO_PREDICTION = -2;
      const i32 method = AU_TRY(reader.signed_byte());
      if (method < NO_PREDICTION || method > 6)
        return fail(broken("an attribute has an unknown prediction"));
      const i32 transform = method == NO_PREDICTION ? -1 : AU_TRY(reader.signed_byte());
      const bool is_normal = info.coding == Coding::Normals;
      const bool is_predicted = method != NO_PREDICTION && transform == (is_normal ? 3 : 1);
      if (method == 2 || method == 3 || transform == 2)
        return fail(Error::with_status(Status::Unsupported,
                                       String("the Draco data has an attribute in an old form that is not supported")));

      Numbers out;
      out.components = is_normal ? 2 : info.components;
      const usize count = in.order.point_of.size() * out.components;
      Vec<u32> symbols;
      if (AU_TRY(reader.byte()) != 0)
        symbols = AU_TRY(read_symbols(reader, count, out.components));
      else
      {
        const u8 size = AU_TRY(reader.byte());
        if (size < 1 || size > 4 || u64{count} * size > reader.rest())
          return fail(broken("an attribute has no valid size"));
        symbols.reserve(count);
        for (usize i = 0; i < count; ++i)
          symbols.push_back(AU_TRY(reader.number(size)));
      }
      // The corrections of normals are never negative.
      const bool has_sign = !(is_predicted && is_normal);
      out.data.reserve(count);
      for (const u32 symbol : symbols)
        out.data.push_back(has_sign ? signed_of(symbol) : static_cast<i32>(symbol));
      if (!is_predicted)
        return out;

      if (is_normal)
      {
        AU_TRY_DISCARD(restore_normals(reader, in, method == 6 && in.has_neighbours, out));
        return out;
      }
      if (method == 6)
        return fail(broken("only normals can be predicted from triangles"));
      if (method == 5 && in.has_neighbours)
      {
        AU_TRY_DISCARD(restore_uvs(reader, in, out));
        return out;
      }
      if (method == 4 && in.has_neighbours)
      {
        AU_TRY_DISCARD(restore_many_parallelograms(reader, in.topology, in.order, out));
        return out;
      }
      const Range range = AU_TRY(Range::read(reader));
      if (method == 1 && in.has_neighbours)
        restore_parallelograms(range, in.topology, in.order, out);
      else
        restore_differences(range, out);
      return out;
    }

    auto put_number(Vec<u8> &out, u32 number, usize size) -> void
    {
      for (usize i = 0; i < size; ++i)
        out.push_back(static_cast<u8>(number >> (8 * i)));
    }

    /** @brief Turns whole numbers into what they were before they were compressed. */
    auto finish_numbers(Reader &reader, const AttributeInfo &info, const Numbers &numbers) -> Result<Vec<u8>>
    {
      Vec<u8> out;
      if (info.coding == Coding::Integers)
      {
        out.reserve(numbers.data.size() * size_of(info.type));
        for (const i32 number : numbers.data)
          put_number(out, static_cast<u32>(number), size_of(info.type));
        return out;
      }
      if (info.coding == Coding::Normals)
      {
        const u32 bits = AU_TRY(reader.byte());
        if (bits < 2 || bits > 30)
          return fail(broken("normals have no valid size"));
        const f32 scale = 2.0f / static_cast<f32>((1u << bits) - 2);
        out.reserve(numbers.data.size() * 6);
        for (usize i = 0; i + 1 < numbers.data.size(); i += 2)
        {
          // One step in each line, so that the result is the same on every computer: within an expression, a compiler
          // may round only once.
          f32 y = static_cast<f32>(numbers.data[i]) * scale;
          f32 z = static_cast<f32>(numbers.data[i + 1]) * scale;
          y -= 1.0f;
          z -= 1.0f;
          const f32 x = 1.0f - std::fabs(y) - std::fabs(z);
          const f32 back = x < 0.0f ? -x : 0.0f;
          y += y < 0.0f ? back : -back;
          z += z < 0.0f ? back : -back;
          const f32 xx = x * x;
          const f32 yy = y * y;
          const f32 zz = z * z;
          const f32 squared = xx + yy + zz;
          const f32 factor = squared < 1.0e-6f ? 0.0f : 1.0f / std::sqrt(squared);
          for (const f32 number : {x * factor, y * factor, z * factor})
            put_number(out, std::bit_cast<u32>(number), 4);
        }
        return out;
      }
      Vec<f32> smallest;
      for (u32 i = 0; i < numbers.components; ++i)
        smallest.push_back(std::bit_cast<f32>(AU_TRY(reader.number(4))));
      const f32 range = std::bit_cast<f32>(AU_TRY(reader.number(4)));
      const u32 bits = AU_TRY(reader.byte());
      if (bits < 1 || bits > 30)
        return fail(broken("an attribute has no valid size"));
      const f32 step = range / static_cast<f32>((1u << bits) - 1);
      out.reserve(numbers.data.size() * 4);
      for (usize i = 0; i < numbers.data.size(); ++i)
      {
        const f32 distance = static_cast<f32>(numbers.data[i]) * step;
        put_number(out, std::bit_cast<u32>(distance + smallest[i % numbers.components]), 4);
      }
      return out;
    }

    /** @brief Copies the value of each point. */
    auto spread(const Vec<u8> &values, usize size, const Vec<u32> &value_at) -> Result<Vec<u8>>
    {
      Vec<u8> out;
      out.reserve(value_at.size() * size);
      for (const u32 value : value_at)
      {
        const usize begin = usize{value} * size;
        if (value == NONE || begin + size > values.size())
          return fail(broken("a point has no value"));
        for (usize i = 0; i < size; ++i)
          out.push_back(values[begin + i]);
      }
      return out;
    }

    auto order_of(const Connectivity &mesh, const Group &group, bool is_edgebreaker) -> Result<Order>
    {
      Order out;
      if (!is_edgebreaker)
      {
        for (u32 i = 0; i < mesh.points; ++i)
        {
          out.point_of.push_back(i);
          out.value_at.push_back(i);
        }
        return out;
      }
      const Topology &topology = group.seams < 0 ? mesh.mesh : mesh.seams[static_cast<usize>(group.seams)];
      Traversal traversal(topology, mesh.point);
      if (group.is_best_first)
        out = AU_TRY(traversal.best_first());
      else
        out = AU_TRY(traversal.depth_first());
      out.value_at.resize(mesh.points, NONE);
      for (u32 c = 0; c < topology.corners(); ++c)
        put(out.value_at, mesh.point[c], at(out.value_of, topology.vertex[c]));
      return out;
    }

    auto skip_metadata(Reader &reader) -> Result<void>
    {
      const u32 of_attributes = AU_TRY(reader.varint32());
      for (u64 i = 0; i <= of_attributes; ++i)
      {
        if (i < of_attributes)
          AU_TRY_DISCARD(reader.varint());
        u64 left = 1;
        for (bool is_first = true; left > 0; is_first = false)
        {
          --left;
          if (!is_first)
            AU_TRY_DISCARD(reader.take(AU_TRY(reader.byte())));
          const u32 entries = AU_TRY(reader.varint32());
          for (u32 k = 0; k < entries; ++k)
          {
            AU_TRY_DISCARD(reader.take(AU_TRY(reader.byte())));
            AU_TRY_DISCARD(reader.take(AU_TRY(reader.varint32())));
          }
          left += AU_TRY(reader.varint32());
          if (left > reader.rest())
            return fail(broken("the metadata is not valid"));
        }
      }
      return {};
    }
  } // namespace

  auto decode(Span<const u8> bytes, u64 max_memory) -> Result<Mesh>
  {
    Reader reader(bytes);
    constexpr std::array<u8, 5> NAME{'D', 'R', 'A', 'C', 'O'};
    for (const u8 letter : NAME)
      if (AU_TRY(reader.byte()) != letter)
        return fail(broken("it doesn't start with DRACO"));
    const u32 major = AU_TRY(reader.byte());
    const u32 minor = AU_TRY(reader.byte());
    if (major != 2 || minor != 2)
      return fail(Error::with_status(
          Status::Unsupported, String::format("version {}.{} of Draco is not supported, only 2.2", major, minor)));
    if (AU_TRY(reader.byte()) != MESH)
      return fail(Error::with_status(Status::Unsupported, String("Draco point clouds are not supported")));
    const u8 method = AU_TRY(reader.byte());
    if (method > 1)
      return fail(broken("the mesh has an unknown method"));
    const u32 flags = AU_TRY(reader.number(2));
    if ((flags & 0x8000u) != 0)
      AU_TRY_DISCARD(skip_metadata(reader));

    const bool is_edgebreaker = method == 1;
    Connectivity mesh;
    if (is_edgebreaker)
      mesh = AU_TRY(read_edgebreaker(reader, max_memory));
    else
      mesh = AU_TRY(read_sequential(reader, max_memory));
    const Vec<Group> groups = AU_TRY(read_groups(reader, is_edgebreaker, static_cast<u32>(mesh.seams.size())));
    u64 memory = 0;
    for (const Group &group : groups)
      for (const AttributeInfo &info : group.attributes)
        memory += u64{mesh.points} * info.components * 12;
    if (memory > max_memory)
      return fail(Error::with_status(Status::LimitExceeded, String("the Draco mesh is larger than the limit")));

    Mesh out;
    out.points = mesh.points;
    Numbers positions;
    Vec<u32> position_at;
    for (const Group &group : groups)
    {
      const Order order = AU_TRY(order_of(mesh, group, is_edgebreaker));
      const Topology &topology = group.seams < 0 ? mesh.mesh : mesh.seams[static_cast<usize>(group.seams)];
      // First the numbers of all attributes of the group, and then what is needed to finish them.
      Vec<Numbers> numbers;
      Vec<Vec<u8>> values;
      for (const AttributeInfo &info : group.attributes)
      {
        const Around3D around{topology, order, positions, position_at, is_edgebreaker};
        Vec<u8> raw;
        Numbers read;
        if (info.coding == Coding::Bytes)
        {
          const u64 size = u64{order.point_of.size()} * info.components * size_of(info.type);
          for (const u8 byte : AU_TRY(reader.take(size)))
            raw.push_back(byte);
        }
        else
          read = AU_TRY(read_numbers(reader, info, around));
        if (info.kind == POSITION && positions.components == 0 && info.coding != Coding::Bytes)
        {
          positions = Numbers{read.components, Vec<i32>(read.data)};
          position_at = Vec<u32>(order.value_at);
        }
        numbers.push_back(std::move(read));
        values.push_back(std::move(raw));
      }
      for (usize i = 0; i < group.attributes.size(); ++i)
      {
        const AttributeInfo &info = group.attributes[i];
        if (info.coding != Coding::Bytes)
          values[i] = AU_TRY(finish_numbers(reader, info, numbers[i]));
        Attribute attribute;
        attribute.id = info.id;
        attribute.type = info.type;
        attribute.components = info.components;
        attribute.bytes = AU_TRY(spread(values[i], info.components * size_of(info.type), order.value_at));
        out.attributes.push_back(std::move(attribute));
      }
    }
    for (const u32 point : mesh.point)
      if (point >= mesh.points)
        return fail(broken("a triangle has a point that isn't there"));
    out.indices = std::move(mesh.point);
    return out;
  }
} // namespace impaws::internal::draco

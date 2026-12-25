// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// STL, text and binary. The format says nothing about units or axes, so the coordinates stay as they are.

module;

#include <impaws/math.hpp>

#include <array>
#include <utility>

module impaws.importers;

namespace impw::internal
{
  namespace
  {
    constexpr usize HEADER_SIZE = 84; ///< 80 bytes of anything, and the number of triangles.
    constexpr usize RECORD_SIZE = 50; ///< A normal, three corners, and two bytes that mean different things to all.

    /** @brief Collects the triangles of one solid. */
    class SolidBuilder
    {
  public:
      /** @brief Adds a triangle. A normal that has no direction is worked out from the corners. */
      auto add(const glm::vec3 &given, const std::array<glm::vec3, 3> &corners) -> void
      {
        glm::vec3 normal = math::vec3(0.0f, 0.0f, 1.0f);
        if (const auto n = unit(given))
          normal = *n;
        else if (const auto worked_out = face_normal(corners[0], corners[1], corners[2]))
          normal = *worked_out;
        for (const glm::vec3 &p : corners)
        {
          const auto [index, is_new] = m_welder.add({weld_bits(p.x), weld_bits(p.y), weld_bits(p.z),
                                                     weld_bits(normal.x), weld_bits(normal.y), weld_bits(normal.z)});
          if (is_new)
          {
            m_positions.push_back(p);
            m_normals.push_back(normal);
          }
          m_indices.push_back(index);
        }
      }

      [[nodiscard]] auto index_count() const -> usize
      {
        return m_indices.size();
      }

      [[nodiscard]] auto finish(const Arena &AU_IN(arena) arena, StringView name) const -> Result<Mesh AU_IN(arena)>
      {
        Mesh mesh{};
        mesh.name = AU_TRY(arena.keep_text(name));
        mesh.primitive = EPrimitive::Triangles;
        mesh.vertex_count = static_cast<u32>(m_positions.size());
        mesh.bounds = bounds_of(m_positions);
        mesh.indices = AU_TRY(keep_indices(arena, m_indices, m_positions.size()));
        mesh.positions = AU_TRY(arena.keep(m_positions));
        mesh.normals = AU_TRY(arena.keep(m_normals));
        return mesh;
      }

  private:
      Welder<6> m_welder{};
      Vec<glm::vec3> m_positions{};
      Vec<glm::vec3> m_normals{};
      Vec<u32> m_indices{};
    };

    auto read_vec3(Span<const u8> bytes, usize at) -> glm::vec3
    {
      return math::vec3(read_f32(bytes, at), read_f32(bytes, at + 4), read_f32(bytes, at + 8));
    }

    auto too_many(const ImportOptions &options, Context &context) -> Error
    {
      return context.raise(EStatus::LimitExceeded, String::format("STL: a solid has more than the {} indices allowed",
                                                                  options.limits.max_indices));
    }

    auto import_binary(const Arena &AU_IN(arena) arena, Span<const u8> bytes, const ImportOptions &options,
                       Context &context) -> Result<SceneData AU_IN(arena)>
    {
      const u32 count = read_u32(bytes, HEADER_SIZE - 4);
      if (count > (bytes.size() - HEADER_SIZE) / RECORD_SIZE)
        return fail(context.raise(EStatus::ParseError,
                                  String::format("STL: the file says it has {} triangles, but there is room for {}",
                                                 count, u64{(bytes.size() - HEADER_SIZE) / RECORD_SIZE}),
                                  HEADER_SIZE - 4));
      if (count > options.limits.max_indices / 3)
        return fail(too_many(options, context));

      SolidBuilder solid;
      bool has_attributes = false;
      for (u32 i = 0; i < count; ++i)
      {
        const usize at = HEADER_SIZE + usize{i} * RECORD_SIZE;
        const std::array<glm::vec3, 3> corners{read_vec3(bytes, at + 12), read_vec3(bytes, at + 24),
                                               read_vec3(bytes, at + 36)};
        solid.add(read_vec3(bytes, at), corners);
        has_attributes = has_attributes || bytes[at + 48] != 0 || bytes[at + 49] != 0;
      }
      if (has_attributes)
        context.warn(String("STL: colours in the attribute bytes are not imported"));

      Vec<Mesh> meshes;
      if (count != 0)
        meshes.push_back(AU_TRY(solid.finish(arena, "")));
      return flat_scene(arena, meshes, EFormat::Stl);
    }

    /** @brief The words of a text file, one after the other. */
    class AU_LIFETIME(text) Words
    {
  public:
      explicit Words(StringView AU_IN(text) text) : m_text(text)
      {
      }

      /** @brief The next word, or an empty text at the end. */
      auto next() -> StringView AU_IN(text)
      {
        AU_EXAMPLE(Words(" \n a b").next() == "a");
        AU_EXAMPLE(Words(" \t").next().empty());
        skip_space();
        const usize start = m_at;
        while (m_at < m_text.size() && !is_space(m_text[m_at]))
          ++m_at;
        return m_text.substr(start, m_at - start);
      }

      /** @brief What is left of this line, without the space around it. */
      auto rest_of_line() -> StringView AU_IN(text)
      {
        AU_EXAMPLE(Words(" part one \r\nfacet").rest_of_line() == "part one");
        const usize start = m_at;
        while (m_at < m_text.size() && m_text[m_at] != '\n')
          ++m_at;
        return m_text.substr(start, m_at - start).trim();
      }

      [[nodiscard]] auto line() const -> u32
      {
        return m_line;
      }

  private:
      static auto is_space(char c) -> bool
      {
        return c == ' ' || (c >= '\t' && c <= '\r');
      }

      auto skip_space() -> void
      {
        while (m_at < m_text.size() && is_space(m_text[m_at]))
        {
          if (m_text[m_at] == '\n' && m_line < INVALID_INDEX)
            ++m_line;
          ++m_at;
        }
      }

      StringView AU_IN(text) m_text;
      usize m_at{0};
      u32 m_line{1};
    };

    auto same_word(StringView word, StringView lower) -> bool
    {
      AU_EXAMPLE(same_word("SoLid", "solid"));
      AU_EXAMPLE(!same_word("solids", "solid"));
      AU_EXAMPLE(!same_word("facet", "solid"));
      if (word.size() != lower.size())
        return false;
      for (usize i = 0; i < word.size(); ++i)
      {
        const char c = word[i];
        if ((c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c) != lower[i])
          return false;
      }
      return true;
    }

    auto expect(Words &words, StringView wanted, Context &context) -> Result<void>
    {
      const StringView word = words.next();
      if (same_word(word, wanted))
        return {};
      return fail(context.raise(EStatus::ParseError,
                                word.empty() ? String::format("STL: the file ends where '{}' belongs", wanted)
                                             : String::format("STL: '{}' is not '{}'", word.substr(0, 40), wanted),
                                0, words.line()));
    }

    auto read_numbers(Words &words, Context &context) -> Result<glm::vec3>
    {
      std::array<f32, 3> v{};
      for (f32 &x : v)
      {
        const StringView word = words.next();
        const auto number = parse_f32(word);
        if (!number)
          return fail(context.raise(EStatus::ParseError,
                                    String::format("STL: '{}' is not a number", word.substr(0, 40)), 0, words.line()));
        x = *number;
      }
      return math::vec3(v[0], v[1], v[2]);
    }

    auto import_text(const Arena &AU_IN(arena) arena, StringView text, const ImportOptions &options, Context &context)
        -> Result<SceneData AU_IN(arena)>
    {
      Words words(text);
      Vec<Mesh> meshes;
      for (StringView word = words.next(); !word.empty(); word = words.next())
      {
        if (!same_word(word, "solid"))
          return fail(context.raise(EStatus::ParseError, String::format("STL: '{}' is not 'solid'", word.substr(0, 40)),
                                    0, words.line()));
        const StringView name = words.rest_of_line();
        SolidBuilder solid;
        for (word = words.next(); !same_word(word, "endsolid"); word = words.next())
        {
          if (!same_word(word, "facet"))
            return fail(context.raise(
                EStatus::ParseError,
                word.empty() ? String("STL: the file ends inside a solid")
                             : String::format("STL: '{}' is not 'facet' or 'endsolid'", word.substr(0, 40)),
                0, words.line()));
          AU_TRY(expect(words, "normal", context));
          const glm::vec3 normal = AU_TRY(read_numbers(words, context));
          AU_TRY(expect(words, "outer", context));
          AU_TRY(expect(words, "loop", context));
          std::array<glm::vec3, 3> corners{};
          for (glm::vec3 &corner : corners)
          {
            AU_TRY(expect(words, "vertex", context));
            corner = AU_TRY(read_numbers(words, context));
          }
          AU_TRY(expect(words, "endloop", context));
          AU_TRY(expect(words, "endfacet", context));
          if (solid.index_count() >= options.limits.max_indices / 3 * 3)
            return fail(too_many(options, context));
          solid.add(normal, corners);
        }
        // The name comes again here, or something else, or nothing.
        AU_UNUSED(words.rest_of_line());
        if (solid.index_count() != 0)
          meshes.push_back(AU_TRY(solid.finish(arena, name)));
      }
      return flat_scene(arena, meshes, EFormat::Stl);
    }

    /**
     * @brief True if the size is exactly what the number of triangles says.
     *
     * Many programs write binary files whose first word is "solid", so that word alone says nothing.
     */
    auto is_binary(Span<const u8> bytes) -> bool
    {
      if (bytes.size() < HEADER_SIZE)
        return false;
      return u64{read_u32(bytes, HEADER_SIZE - 4)} * RECORD_SIZE + HEADER_SIZE == bytes.size();
    }

    auto starts_with_solid(Span<const u8> bytes) -> bool
    {
      const StringView word = "solid";
      usize at = 0;
      while (at < bytes.size() && (bytes[at] == ' ' || (bytes[at] >= '\t' && bytes[at] <= '\r')))
        ++at;
      if (bytes.size() - at < word.size())
        return false;
      for (usize i = 0; i < word.size(); ++i)
        if ((bytes[at + i] | 0x20) != static_cast<u8>(word[i]))
          return false;
      return true;
    }
  } // namespace

  auto import_stl(const Arena &AU_IN(arena) arena, Span<const u8> bytes, const ImportOptions &options, Context &context)
      -> Result<SceneData AU_IN(arena)>
  {
    if (is_binary(bytes) || (!starts_with_solid(bytes) && bytes.size() >= HEADER_SIZE))
      return import_binary(arena, bytes, options, context);
    return import_text(arena, text_of(bytes), options, context);
  }
} // namespace impw::internal

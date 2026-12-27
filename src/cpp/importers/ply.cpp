// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// PLY, text and binary, both byte orders. A file has elements such as "vertex" and "face", and its header says what
// each of them is made of. Without faces it is a cloud of points. What a vertex has beyond the usual becomes custom
// attributes, which is also how 3D Gaussian splats come in.

module;

#include <auxid/macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <utility>

module impaws.importers;

namespace impaws::internal
{
  namespace
  {
    enum class Encoding : u32
    {
      Text,
      LittleEndian,
      BigEndian,
    };

    enum class Type : u32
    {
      I8,
      U8,
      I16,
      U16,
      I32,
      U32,
      F32,
      F64,
    };

    struct Property
    {
      String name{};
      Type type{Type::F32};
      Type count_type{Type::U8}; ///< Only for a list.
      bool is_list{false};
    };

    struct Element
    {
      String name{};
      u64 count{0};
      Vec<Property> properties{};
    };

    struct Header
    {
      Encoding encoding{Encoding::Text};
      Vec<Element> elements{};
      usize size{0}; ///< The values start here.
      u32 lines{0};
    };

    auto type_named(StringView name) -> Option<Type>
    {
      if (name == "char" || name == "int8")
        return Type::I8;
      if (name == "uchar" || name == "uint8")
        return Type::U8;
      if (name == "short" || name == "int16")
        return Type::I16;
      if (name == "ushort" || name == "uint16")
        return Type::U16;
      if (name == "int" || name == "int32")
        return Type::I32;
      if (name == "uint" || name == "uint32")
        return Type::U32;
      if (name == "float" || name == "float32")
        return Type::F32;
      if (name == "double" || name == "float64")
        return Type::F64;
      return nullopt;
    }

    auto size_of(Type type) -> usize
    {
      switch (type)
      {
      case Type::I8:
      case Type::U8:
        return 1;
      case Type::I16:
      case Type::U16:
        return 2;
      case Type::I32:
      case Type::U32:
      case Type::F32:
        return 4;
      case Type::F64:
        return 8;
      }
      return 1;
    }

    auto read_property(const Vec<StringView> &words) -> Option<Property>
    {
      Property out;
      const bool is_list = words.size() == 5 && words[1] == "list";
      if (!is_list && words.size() != 3)
        return nullopt;
      const auto type = type_named(words[words.size() - 2]);
      if (!type)
        return nullopt;
      out.type = *type;
      out.name = String(words[words.size() - 1]);
      if (is_list)
      {
        const auto count_type = type_named(words[2]);
        if (!count_type || *count_type == Type::F32 || *count_type == Type::F64)
          return nullopt;
        out.is_list = true;
        out.count_type = *count_type;
      }
      return out;
    }

    auto read_header(StringView text, Context &context) -> Result<Header>
    {
      Header out;
      bool has_format = false;
      while (true)
      {
        const usize end = text.find('\n', out.size);
        ++out.lines;
        if (end == StringView::npos)
          return fail(context.raise(Status::ParseError, String("PLY: the header has no 'end_header'"), 0, out.lines));
        const StringView line = text.substr(out.size, end - out.size).trim();
        out.size = end + 1;

        Vec<StringView> words;
        for (const StringView word : line.split_whitespace())
        {
          words.push_back(word);
          if (words.size() > 5)
            break;
        }
        if (out.lines == 1)
        {
          if (line != "ply")
            return fail(context.raise(Status::ParseError, String("PLY: the first line is not 'ply'"), 0, 1));
          continue;
        }
        if (words.empty() || words[0] == "comment" || words[0] == "obj_info")
          continue;
        if (words[0] == "end_header")
          break;

        bool good = false;
        if (words[0] == "format" && words.size() == 3 && !has_format)
        {
          good = has_format = true;
          if (words[1] == "ascii")
            out.encoding = Encoding::Text;
          else if (words[1] == "binary_little_endian")
            out.encoding = Encoding::LittleEndian;
          else if (words[1] == "binary_big_endian")
            out.encoding = Encoding::BigEndian;
          else
            good = false;
        }
        else if (words[0] == "element" && words.size() == 3)
        {
          if (const auto count = parse_digits<u64>(words[2]); count.is_ok())
          {
            good = true;
            Element element;
            element.name = String(words[1]);
            element.count = *count;
            out.elements.push_back(std::move(element));
          }
        }
        else if (words[0] == "property" && !out.elements.empty())
        {
          if (auto property = read_property(words))
          {
            good = true;
            out.elements[out.elements.size() - 1].properties.push_back(std::move(*property));
          }
        }
        if (!good)
          return fail(context.raise(
              Status::ParseError,
              String::format("PLY: the header has a line that means nothing: '{}'", line.substr(0, 80)), 0, out.lines));
      }
      if (!has_format)
        return fail(context.raise(Status::ParseError, String("PLY: the header has no 'format'")));
      return out;
    }

    /** @brief The values after the header, one after the other. */
    class AU_LIFETIME(text) Values
    {
  public:
      Values(Span<const u8> AU_IN(text) bytes, StringView AU_IN(text) text, Encoding encoding)
          : m_bytes(bytes), m_words(text), m_encoding(encoding)
      {
      }

      /** @brief The next value, or an empty Option if there is none, or it isn't a number. */
      auto next(Type type) -> Option<f64>
      {
        if (m_encoding == Encoding::Text)
          return parse_f64(m_words.next());

        const usize size = size_of(type);
        if (m_bytes.size() - m_at < size)
          return nullopt;
        u64 bits = 0;
        for (usize i = 0; i < size; ++i)
          bits = bits << 8 | m_bytes[m_encoding == Encoding::BigEndian ? m_at + i : m_at + size - 1 - i];
        m_at += size;
        switch (type)
        {
        case Type::I8:
          return static_cast<f64>(std::bit_cast<i8>(static_cast<u8>(bits)));
        case Type::I16:
          return static_cast<f64>(std::bit_cast<i16>(static_cast<u16>(bits)));
        case Type::I32:
          return static_cast<f64>(std::bit_cast<i32>(static_cast<u32>(bits)));
        case Type::U8:
        case Type::U16:
        case Type::U32:
          return static_cast<f64>(bits);
        case Type::F32:
          return f64{std::bit_cast<f32>(static_cast<u32>(bits))};
        case Type::F64:
          return std::bit_cast<f64>(bits);
        }
        return nullopt;
      }

      /** @brief How many values can still come at most. */
      [[nodiscard]] auto room() const -> usize
      {
        return m_bytes.size() - m_at;
      }

      /** @brief The error for a value that next() didn't give. */
      auto missing(StringView element, u64 index, Context &context) const -> Error
      {
        const bool is_text = m_encoding == Encoding::Text;
        return context.raise(Status::ParseError,
                             String::format("PLY: {} {} has a value that is missing or not a number", element, index),
                             is_text ? 0 : m_at, is_text ? m_words.line() : 0);
      }

  private:
      Span<const u8> AU_IN(text) m_bytes;
      Words AU_IN(text) m_words;
      Encoding m_encoding;
      usize m_at{0};
    };

    auto skip_list(Values &values, const Property &property) -> bool
    {
      const auto count = values.next(property.count_type);
      // No file has more values than bytes. Larger numbers would not even fit into the next line.
      if (!count || !(*count >= 0.0) || *count > static_cast<f64>(values.room()))
        return false;
      const u64 all = static_cast<u64>(*count);
      for (u64 i = 0; i < all; ++i)
        if (!values.next(property.type))
          return false;
      return true;
    }

    // Where a value of a vertex goes. The first ones are also its place in the array of a vertex.
    enum ESlot : u32
    {
      SLOT_X,
      SLOT_Y,
      SLOT_Z,
      SLOT_NX,
      SLOT_NY,
      SLOT_NZ,
      SLOT_U,
      SLOT_V,
      SLOT_RED,
      SLOT_GREEN,
      SLOT_BLUE,
      SLOT_ALPHA,
      SLOT_COUNT,
      SLOT_CUSTOM,
      SLOT_LIST,
    };

    auto slot_named(StringView name) -> ESlot
    {
      struct Known
      {
        StringView AU_IN(static) name;
        ESlot slot;
      };

      static constexpr std::array<Known, 24> KNOWN{{
          {"x", SLOT_X},
          {"y", SLOT_Y},
          {"z", SLOT_Z},
          {"nx", SLOT_NX},
          {"ny", SLOT_NY},
          {"nz", SLOT_NZ},
          {"u", SLOT_U},
          {"v", SLOT_V},
          {"s", SLOT_U},
          {"t", SLOT_V},
          {"texture_u", SLOT_U},
          {"texture_v", SLOT_V},
          {"texcoord_u", SLOT_U},
          {"texcoord_v", SLOT_V},
          {"red", SLOT_RED},
          {"green", SLOT_GREEN},
          {"blue", SLOT_BLUE},
          {"alpha", SLOT_ALPHA},
          {"r", SLOT_RED},
          {"g", SLOT_GREEN},
          {"b", SLOT_BLUE},
          {"a", SLOT_ALPHA},
          {"diffuse_red", SLOT_RED},
          {"diffuse_green", SLOT_GREEN},
      }};
      if (name == "diffuse_blue")
        return SLOT_BLUE;
      for (const Known &known : KNOWN)
        if (known.name == name)
          return known.slot;
      return SLOT_CUSTOM;
    }

    struct Custom
    {
      String name{};
      ScalarType type{ScalarType::F32};
      Vec<u8> bytes{};
    };

    auto scalar_type(Type type) -> ScalarType
    {
      switch (type)
      {
      case Type::I8:
        return ScalarType::I8;
      case Type::U8:
        return ScalarType::U8;
      case Type::I16:
        return ScalarType::I16;
      case Type::U16:
        return ScalarType::U16;
      case Type::I32:
        return ScalarType::I32;
      case Type::U32:
        return ScalarType::U32;
      case Type::F32:
      case Type::F64:
        break;
      }
      return ScalarType::F32;
    }

    // Adds a value as its type, in the byte order that all supported computers have. A text file can have a value that
    // does not fit into the type of its property, which becomes the nearest one that does.
    auto add_value(Custom &custom, f64 value) -> void
    {
      const auto whole = [value](f64 least, f64 most) -> i64 {
        return std::isnan(value) ? 0 : static_cast<i64>(std::min(std::max(value, least), most));
      };
      u32 bits = 0;
      usize size = 4;
      switch (custom.type)
      {
      case ScalarType::I8:
        bits = static_cast<u32>(whole(-128.0, 127.0) & 0xFF);
        size = 1;
        break;
      case ScalarType::U8:
        bits = static_cast<u32>(whole(0.0, 255.0));
        size = 1;
        break;
      case ScalarType::I16:
        bits = static_cast<u32>(whole(-32768.0, 32767.0) & 0xFFFF);
        size = 2;
        break;
      case ScalarType::U16:
        bits = static_cast<u32>(whole(0.0, 65535.0));
        size = 2;
        break;
      case ScalarType::I32:
        bits = static_cast<u32>(whole(-2147483648.0, 2147483647.0) & 0xFFFF'FFFF);
        break;
      case ScalarType::U32:
        bits = static_cast<u32>(whole(0.0, 4294967295.0));
        break;
      case ScalarType::F32:
      case ScalarType::Unorm8:
      case ScalarType::Snorm8:
      case ScalarType::Unorm16:
      case ScalarType::Snorm16:
        bits = std::bit_cast<u32>(static_cast<f32>(value));
        break;
      }
      for (usize i = 0; i < size; ++i)
        custom.bytes.push_back(static_cast<u8>((bits >> (8 * i)) & 0xFF));
    }

    /** @brief The vertices of a file. */
    struct Vertices
    {
      Vec<iamath::vec3> positions{};
      Vec<iamath::vec3> normals{};
      Vec<iamath::vec2> uvs{};
      Vec<iamath::vec4> colors{};
      Vec<Custom> custom{};
    };

    // How much a channel of a colour is at full strength.
    auto full_strength(Type type) -> f64
    {
      return type == Type::U8 ? 255.0 : type == Type::U16 ? 65535.0 : 1.0;
    }

    auto read_vertices(Values &values, const Element &element, Context &context) -> Result<Vertices>
    {
      Vertices out;
      Vec<ESlot> slots;
      std::array<bool, SLOT_COUNT> has{};
      std::array<f64, SLOT_COUNT> scale{};
      bool has_list = false;
      for (const Property &property : element.properties)
      {
        ESlot slot = property.is_list ? SLOT_LIST : slot_named(property.name);
        if (slot < SLOT_COUNT && has[slot])
          slot = SLOT_CUSTOM; // Such as "u" and "s" in one file.
        has_list = has_list || slot == SLOT_LIST;
        if (slot < SLOT_COUNT)
        {
          has[slot] = true;
          scale[slot] = full_strength(property.type);
        }
        slots.push_back(slot);
      }
      if (!has[SLOT_X] || !has[SLOT_Y] || !has[SLOT_Z])
        return fail(context.raise(Status::ParseError, String("PLY: the vertices have no x, y and z")));
      if (has_list)
        context.warn(String("PLY: lists in vertices are not imported"));
      const bool has_normals = has[SLOT_NX] && has[SLOT_NY] && has[SLOT_NZ];
      const bool has_uvs = has[SLOT_U] && has[SLOT_V];
      const bool has_colors = has[SLOT_RED] && has[SLOT_GREEN] && has[SLOT_BLUE];
      // Part of a normal, or alpha alone, is not lost either.
      for (usize i = 0; i < slots.size(); ++i)
      {
        const ESlot slot = slots[i];
        if ((slot >= SLOT_NX && slot <= SLOT_NZ && !has_normals) || (slot >= SLOT_U && slot <= SLOT_V && !has_uvs) ||
            (slot >= SLOT_RED && slot <= SLOT_ALPHA && !has_colors))
          slots[i] = SLOT_CUSTOM;
        if (slots[i] == SLOT_CUSTOM)
        {
          Custom custom;
          custom.name = element.properties[i].name.clone();
          custom.type = scalar_type(element.properties[i].type);
          out.custom.push_back(std::move(custom));
        }
      }

      const auto channel = [&scale](f64 value, ESlot slot) -> f32 {
        const f32 strength = static_cast<f32>(value / scale[slot]);
        // Whole numbers are what a screen shows. Fractions are taken as linear already.
        return scale[slot] > 1.0 && slot != SLOT_ALPHA ? linear_from_srgb(strength) : strength;
      };
      for (u64 i = 0; i < element.count; ++i)
      {
        std::array<f64, SLOT_COUNT> value{};
        usize custom = 0;
        for (usize p = 0; p < slots.size(); ++p)
        {
          const Property &property = element.properties[p];
          if (slots[p] == SLOT_LIST)
          {
            if (!skip_list(values, property))
              return fail(values.missing("vertex", i, context));
            continue;
          }
          const auto number = values.next(property.type);
          if (!number)
            return fail(values.missing("vertex", i, context));
          if (slots[p] == SLOT_CUSTOM)
            add_value(out.custom[custom++], *number);
          else
            value[slots[p]] = *number;
        }
        const auto real = [&value](ESlot slot) -> f32 { return static_cast<f32>(value[slot]); };
        out.positions.push_back(iamath::vec3{real(SLOT_X), real(SLOT_Y), real(SLOT_Z)});
        if (has_normals)
        {
          const iamath::vec3 given = iamath::vec3{real(SLOT_NX), real(SLOT_NY), real(SLOT_NZ)};
          out.normals.push_back(iamath::normalize(given).value_or(given));
        }
        if (has_uvs)
          out.uvs.push_back(iamath::vec2{real(SLOT_U), 1.0f - real(SLOT_V)}); // PLY starts at the bottom.
        if (has_colors)
          out.colors.push_back(iamath::vec4{channel(value[SLOT_RED], SLOT_RED), channel(value[SLOT_GREEN], SLOT_GREEN),
                                            channel(value[SLOT_BLUE], SLOT_BLUE),
                                            has[SLOT_ALPHA] ? channel(value[SLOT_ALPHA], SLOT_ALPHA) : 1.0f});
      }
      return out;
    }

    /** @brief A face as it is in the file. Its corners can only be checked when all vertices are known. */
    struct Faces
    {
      Vec<u32> corners{};
      Vec<u32> counts{};
    };

    auto read_faces(Values &values, const Element &element, const ImportOptions &options, Context &context)
        -> Result<Faces>
    {
      Faces out;
      bool has_corners = false;
      for (const Property &property : element.properties)
        has_corners =
            has_corners || (property.is_list && (property.name == "vertex_indices" || property.name == "vertex_index"));
      if (!has_corners && element.count != 0)
        return fail(context.raise(Status::ParseError, String("PLY: the faces have no list 'vertex_indices'")));

      for (u64 i = 0; i < element.count; ++i)
        for (const Property &property : element.properties)
        {
          if (!property.is_list)
          {
            if (!values.next(property.type))
              return fail(values.missing("face", i, context));
            continue;
          }
          if (property.name != "vertex_indices" && property.name != "vertex_index")
          {
            if (!skip_list(values, property))
              return fail(values.missing("face", i, context));
            continue;
          }
          const auto count = values.next(property.count_type);
          // No file has more corners than bytes, so a wrong count ends here and not with gigabytes of nothing.
          if (!count || !(*count >= 0.0) || *count > static_cast<f64>(values.room()))
            return fail(values.missing("face", i, context));
          const u32 corners = static_cast<u32>(std::min(*count, f64{INVALID_INDEX}));
          if (u64{out.corners.size()} + corners > options.limits.max_indices)
            return fail(context.raise(Status::LimitExceeded, String::format("PLY: more than the {} indices allowed",
                                                                            options.limits.max_indices)));
          for (u32 c = 0; c < corners; ++c)
          {
            const auto index = values.next(property.type);
            if (!index)
              return fail(values.missing("face", i, context));
            // Anything that can't be an index becomes one that no vertex has.
            const bool possible = *index >= 0.0 && *index < f64{INVALID_INDEX};
            out.corners.push_back(possible ? static_cast<u32>(*index) : INVALID_INDEX);
          }
          out.counts.push_back(corners);
        }
      return out;
    }

    auto triangles_of(const Faces &faces, const Vec<iamath::vec3> &positions, const ImportOptions &options,
                      Context &context) -> Result<Vec<u32>>
    {
      Vec<u32> out;
      Vec<u32> corners;
      Vec<u32> triangles;
      Triangulator triangulator;
      u64 skipped = 0;
      usize at = 0;
      for (usize f = 0; f < faces.counts.size(); ++f)
      {
        corners.clear();
        for (u32 c = 0; c < faces.counts[f]; ++c)
        {
          const u32 corner = faces.corners[at++];
          if (corner >= positions.size())
            return fail(context.raise(Status::ParseError,
                                      String::format("PLY: face {} has a corner that is not a vertex", u64{f})));
          corners.push_back(corner);
        }
        if (corners.size() < 3)
        {
          ++skipped;
          continue;
        }
        if (u64{out.size()} + (u64{corners.size()} - 2) * 3 > options.limits.max_indices)
          return fail(context.raise(Status::LimitExceeded, String::format("PLY: more than the {} indices allowed",
                                                                          options.limits.max_indices)));
        triangles.clear();
        triangulator.cut(positions, corners, triangles);
        for (const u32 corner : triangles)
          out.push_back(corners[corner]);
      }
      if (skipped != 0)
        context.warn(String::format("PLY: {} faces with fewer than 3 corners are left out", skipped));
      if (triangulator.gave_up())
        context.warn(String("PLY: there are too many large polygons, so some may have wrong triangles"));
      return out;
    }

    auto finish(const Arena &AU_IN(arena) arena, const Vertices &vertices, const Vec<u32> &indices)
        -> Result<Mesh AU_IN(arena)>
    {
      Mesh mesh{};
      mesh.primitive = indices.empty() ? Primitive::Points : Primitive::Triangles;
      mesh.vertex_count = static_cast<u32>(vertices.positions.size());
      mesh.bounds = bounds_of(vertices.positions);
      mesh.indices = AU_TRY(keep_indices(arena, indices, vertices.positions.size()));
      mesh.positions = AU_TRY(arena.keep(vertices.positions));
      mesh.normals = AU_TRY(arena.keep(vertices.normals));
      if (!vertices.uvs.empty())
      {
        Vec<UvSet> sets;
        UvSet set{};
        set.uv = AU_TRY(arena.keep(vertices.uvs));
        sets.push_back(set);
        mesh.uv_sets = AU_TRY(arena.keep(sets));
      }
      if (!vertices.colors.empty())
      {
        Vec<ColorSet> sets;
        ColorSet set{};
        set.rgba = AU_TRY(arena.keep(vertices.colors));
        sets.push_back(set);
        mesh.color_sets = AU_TRY(arena.keep(sets));
      }
      Vec<CustomAttribute> all;
      for (const Custom &custom : vertices.custom)
      {
        CustomAttribute attribute{};
        attribute.name = AU_TRY(arena.keep_text(custom.name));
        attribute.type = custom.type;
        attribute.bytes = AU_TRY(arena.keep_bytes(custom.bytes));
        all.push_back(attribute);
      }
      mesh.custom = AU_TRY(arena.keep(all));
      return mesh;
    }
  } // namespace

  auto import_ply(const Arena &AU_IN(arena) arena, Span<const u8> bytes, const ImportOptions &options, Context &context)
      -> Result<SceneData AU_IN(arena)>
  {
    const Header header = AU_TRY(read_header(text_of(bytes), context));
    const Span<const u8> rest = bytes.subspan(header.size);
    Values values(rest, text_of(rest), header.encoding);
    Vertices vertices;
    Faces faces;
    for (const Element &element : header.elements)
    {
      if (element.properties.empty())
        continue; // However many there are, they take no space.
      if (element.name == "vertex")
      {
        if (element.count > options.limits.max_vertices)
          return fail(context.raise(Status::LimitExceeded, String::format("PLY: {} vertices, the limit is {}",
                                                                          element.count, options.limits.max_vertices)));
        vertices = AU_TRY(read_vertices(values, element, context));
        continue;
      }
      if (element.name == "face")
      {
        faces = AU_TRY(read_faces(values, element, options, context));
        continue;
      }
      if (element.count != 0)
        context.warn(String::format("PLY: '{}' is not imported", element.name));
      for (u64 i = 0; i < element.count; ++i)
        for (const Property &property : element.properties)
          if (property.is_list ? !skip_list(values, property) : !values.next(property.type).has_value())
            return fail(values.missing(element.name, i, context));
    }

    const Vec<u32> indices = AU_TRY(triangles_of(faces, vertices.positions, options, context));
    Vec<Mesh> meshes;
    if (!vertices.positions.empty())
      meshes.push_back(AU_TRY(finish(arena, vertices, indices)));
    return flat_scene(arena, meshes, Format::Ply);
  }
} // namespace impaws::internal

// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// Wavefront OBJ, and the MTL files with its materials. Curves and surfaces are not imported. Each object or group
// becomes a node, with one mesh for each of its materials.

module;

#include <impaws/math.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

module impaws.importers;

namespace impw::internal
{
  namespace
  {
    /** @brief The lines of a text, without comments. A "\" at the end joins a line with the next one. */
    class AU_LIFETIME(text) Lines
    {
  public:
      explicit Lines(StringView AU_IN(text) text) : m_text(text)
      {
      }

      /** @brief Goes to the next line that isn't empty. Returns false at the end. */
      auto next() -> bool
      {
        while (m_at < m_text.size())
        {
          m_line = String();
          m_number = m_next_number;
          bool goes_on = true;
          while (goes_on && m_at < m_text.size())
          {
            const usize end = std::min(m_text.find('\n', m_at), m_text.size());
            StringView part = m_text.substr(m_at, end - m_at);
            m_at = end + 1;
            ++m_next_number;
            if (part.ends_with("\r"))
              part = part.substr(0, part.size() - 1);
            goes_on = part.ends_with("\\");
            if (goes_on)
              part = part.substr(0, part.size() - 1);
            m_line.append(part);
            if (goes_on)
              m_line.push_back(' ');
          }
          if (const usize comment = StringView(m_line).find('#'); comment != StringView::npos)
            m_line = String(StringView(m_line).substr(0, comment));
          if (!StringView(m_line).trim().empty())
            return true;
        }
        return false;
      }

      /** @brief The first word of the line. */
      [[nodiscard]] auto keyword() const -> StringView
      {
        const StringView line = StringView(m_line).trim();
        return line.substr(0, std::min(line.find_first_of(" \t"), line.size()));
      }

      /** @brief What comes after the first word. */
      [[nodiscard]] auto rest() const -> StringView
      {
        return StringView(m_line).trim().substr(keyword().size()).trim();
      }

      /** @brief The number of the line, from 1. */
      [[nodiscard]] auto number() const -> u32
      {
        return m_number;
      }

  private:
      StringView AU_IN(text) m_text;
      usize m_at{0};
      String m_line{};
      u32 m_number{0};
      u32 m_next_number{1};
    };

    /** @brief Up to N numbers. */
    template<usize N> struct Numbers
    {
      std::array<f32, N> value{};
      usize count{0};
      bool good{true}; ///< False if something isn't a number.
    };

    // What comes after the N-th number does not count.
    template<usize N> auto read_numbers(StringView text) -> Numbers<N>
    {
      Numbers<N> out;
      for (const StringView word : text.split_whitespace())
      {
        if (out.count == N)
          break;
        const auto number = parse_f32(word);
        out.good = out.good && number.has_value();
        out.value[out.count++] = number.value_or(0.0f);
      }
      return out;
    }

    // ---- Materials ----

    /** @brief A map_ line of an MTL file. */
    struct Map
    {
      Option<String> path{}; ///< Relative to the OBJ file.
      TextureTransform transform{};
      f32 strength{1.0f};
      bool clamped{false};
    };

    struct MtlMaterial
    {
      String name{};
      bool is_known{false}; ///< False if no MTL file has it.
      glm::vec3 diffuse{math::vec3(0.8f, 0.8f, 0.8f)};
      glm::vec3 specular{};
      glm::vec3 ambient{};
      glm::vec3 emissive{};
      Option<f32> shininess{};
      f32 opacity{1.0f};
      Option<f32> ior{};
      Option<f32> roughness{};
      Option<f32> metallic{};
      bool has_specular{false};
      Map diffuse_map{};
      Map specular_map{};
      Map ambient_map{};
      Map emissive_map{};
      Map shininess_map{};
      Map opacity_map{};
      Map bump_map{};
      Map normal_map{};
    };

    class Materials
    {
  public:
      auto find_or_add(StringView name) -> u32
      {
        if (const auto index = m_by_name.get(name))
          return index->get();
        const u32 index = static_cast<u32>(m_all.size());
        MtlMaterial material;
        material.name = String(name);
        m_all.push_back(std::move(material));
        m_by_name.insert_or_assign(String(name), index);
        return index;
      }

      [[nodiscard]] auto all() const -> const Vec<MtlMaterial> &
      {
        return m_all;
      }

      auto read(StringView path, StringView text, Context &context) -> void;

  private:
      Vec<MtlMaterial> m_all{};
      HashMap<String, u32> m_by_name{};
    };

    // How many words an option of a map takes at most, and for -o, -s and -t only as many as are numbers.
    auto option_size(StringView option) -> usize
    {
      AU_EXAMPLE(option_size("-mm") == 2);
      AU_EXAMPLE(option_size("-clamp") == 1);
      AU_EXAMPLE(option_size("a.png") == 0);
      if (option == "-o" || option == "-s" || option == "-t")
        return 3;
      if (option == "-mm")
        return 2;
      if (option == "-blendu" || option == "-blendv" || option == "-boost" || option == "-texres" ||
          option == "-clamp" || option == "-bm" || option == "-imfchan" || option == "-type" || option == "-cc")
        return 1;
      return 0;
    }

    /** @brief The first word of a text that starts with one, and what comes after it. */
    struct AU_LIFETIME(text) Split
    {
      StringView AU_IN(text) word;
      StringView AU_IN(text) rest;
    };

    auto split_word(StringView text) -> Split
    {
      AU_EXAMPLE(split_word("a  b c").rest == "b c");
      AU_EXAMPLE(split_word("a").rest.empty());
      const StringView word = text.substr(0, std::min(text.find_first_of(" \t"), text.size()));
      return Split{word, text.substr(word.size()).trim()};
    }

    auto read_map(StringView mtl_path, StringView rest, Context &context, u32 line) -> Map
    {
      Map out;
      while (true)
      {
        const Split option = split_word(rest);
        const usize size = option_size(option.word);
        if (size == 0)
          break;
        rest = option.rest;
        if (size == 3)
        {
          const bool is_scale = option.word == "-s";
          std::array<f32, 3> uvw{is_scale ? 1.0f : 0.0f, is_scale ? 1.0f : 0.0f};
          for (f32 &x : uvw)
          {
            const Split next = split_word(rest);
            const auto number = parse_f32(next.word);
            if (!number)
              break;
            x = *number;
            rest = next.rest;
          }
          if (is_scale)
            out.transform.scale = math::vec2(uvw[0], uvw[1]);
          if (option.word == "-o")
            out.transform.offset = math::vec2(uvw[0], uvw[1]);
          continue;
        }
        const Split value = split_word(rest);
        rest = value.rest;
        if (size == 2)
          rest = split_word(rest).rest;
        if (option.word == "-clamp")
          out.clamped = value.word == "on";
        if (option.word == "-bm")
          out.strength = parse_f32(value.word).value_or(1.0f);
      }
      // OBJ has v = 0 at the bottom. With v turned over, v * s + o becomes v * s + (1 - s - o).
      out.transform.offset.y = 1.0f - out.transform.scale.y - out.transform.offset.y;
      if (rest.empty())
        return out;
      out.path = resolve_reference(mtl_path, rest);
      if (!out.path)
        context.warn(String::format("MTL: the texture '{}' is outside the directory of the model, so it is left out",
                                    rest.substr(0, 200)),
                     0, line);
      return out;
    }

    auto Materials::read(StringView path, StringView text, Context &context) -> void
    {
      Lines lines(text);
      Option<u32> current;
      u64 bad = 0;
      while (lines.next())
      {
        const StringView key = lines.keyword();
        const StringView rest = lines.rest();
        if (key == "newmtl")
        {
          current = find_or_add(rest);
          m_all[*current].is_known = true;
          continue;
        }
        if (!current)
        {
          ++bad;
          continue;
        }
        MtlMaterial &m = m_all[*current];

        const auto numbers = read_numbers<3>(rest);
        const bool is_number = numbers.good && numbers.count != 0;
        const f32 first = numbers.value[0];
        // One number is a grey.
        const glm::vec3 color = numbers.count == 3 ? math::vec3(first, numbers.value[1], numbers.value[2])
                                                   : math::vec3(first, first, first);
        const auto set = [&](bool &good) -> void { good = is_number; };
        bool good = true;
        if (key == "Kd")
        {
          set(good);
          if (good)
            m.diffuse = color;
        }
        else if (key == "Ks")
        {
          set(good);
          if (good)
          {
            m.specular = color;
            m.has_specular = true;
          }
        }
        else if (key == "Ka")
        {
          set(good);
          if (good)
            m.ambient = color;
        }
        else if (key == "Ke")
        {
          set(good);
          if (good)
            m.emissive = color;
        }
        else if (key == "Ns")
        {
          set(good);
          if (good)
            m.shininess = std::max(first, 0.0f);
        }
        else if (key == "Ni")
        {
          set(good);
          if (good)
            m.ior = first;
        }
        else if (key == "Pr")
        {
          set(good);
          if (good)
            m.roughness = std::clamp(first, 0.0f, 1.0f);
        }
        else if (key == "Pm")
        {
          set(good);
          if (good)
            m.metallic = std::clamp(first, 0.0f, 1.0f);
        }
        else if (key == "d" || key == "Tr")
        {
          set(good);
          if (good)
            m.opacity = std::clamp(key == "d" ? first : 1.0f - first, 0.0f, 1.0f);
        }
        else if (key == "map_Kd")
          m.diffuse_map = read_map(path, rest, context, lines.number());
        else if (key == "map_Ks")
          m.specular_map = read_map(path, rest, context, lines.number());
        else if (key == "map_Ka")
          m.ambient_map = read_map(path, rest, context, lines.number());
        else if (key == "map_Ke")
          m.emissive_map = read_map(path, rest, context, lines.number());
        else if (key == "map_Ns")
          m.shininess_map = read_map(path, rest, context, lines.number());
        else if (key == "map_d")
          m.opacity_map = read_map(path, rest, context, lines.number());
        else if (key == "map_bump" || key == "map_Bump" || key == "bump")
          m.bump_map = read_map(path, rest, context, lines.number());
        else if (key == "norm" || key == "map_Kn")
          m.normal_map = read_map(path, rest, context, lines.number());
        if (!good)
          ++bad;
      }
      if (bad != 0)
        context.warn(String::format("MTL: {} lines of '{}' make no sense and are left out", bad, path));
    }

    auto encoding_of(StringView path) -> EImageEncoding
    {
      AU_EXAMPLE(encoding_of("a.b/c.JPG") == EImageEncoding::Jpeg);
      AU_EXAMPLE(encoding_of("png") == EImageEncoding::Unknown);
      const auto ends = [path](StringView lower) -> bool {
        if (path.size() < lower.size())
          return false;
        const StringView end = path.substr(path.size() - lower.size());
        for (usize i = 0; i < lower.size(); ++i)
          if ((end[i] >= 'A' && end[i] <= 'Z' ? static_cast<char>(end[i] - 'A' + 'a') : end[i]) != lower[i])
            return false;
        return true;
      };
      if (ends(".png"))
        return EImageEncoding::Png;
      if (ends(".jpg") || ends(".jpeg"))
        return EImageEncoding::Jpeg;
      if (ends(".ktx2"))
        return EImageEncoding::Ktx2;
      if (ends(".dds"))
        return EImageEncoding::Dds;
      if (ends(".webp"))
        return EImageEncoding::Webp;
      return EImageEncoding::Unknown;
    }

    /** @brief Turns the materials of MTL files into those of a scene. */
    class AU_LIFETIME(arena) MaterialBuilder
    {
  public:
      explicit MaterialBuilder(const Arena &AU_IN(arena) arena) : m_arena(arena)
      {
      }

      auto add(const MtlMaterial &from) -> Result<void>
      {
        Material m{};
        m.name = AU_TRY(m_arena.keep_text(from.name.empty() ? StringView("default") : StringView(from.name)));
        m.base_color_factor = math::vec4(from.diffuse.x, from.diffuse.y, from.diffuse.z, from.opacity);
        m.metallic_factor = from.metallic.value_or(0.0f);
        // How wide a Phong highlight is, as roughness.
        m.roughness_factor =
            from.roughness.has_value() ? *from.roughness : std::sqrt(2.0f / (from.shininess.value_or(0.0f) + 2.0f));
        m.emissive_factor = from.emissive;
        m.extensions = EMaterialExtensions::Legacy;
        if (from.ior.has_value() && *from.ior >= 1.0f)
        {
          m.ior = *from.ior;
          m.extensions = m.extensions | EMaterialExtensions::Ior;
        }

        LegacyParams &old = m.legacy;
        old.shading = from.has_specular ? ELegacyShading::Phong : ELegacyShading::Lambert;
        old.diffuse = from.diffuse;
        old.specular = from.specular;
        old.ambient = from.ambient;
        old.emissive = from.emissive;
        old.shininess = from.shininess.value_or(0.0f);
        old.opacity = from.opacity;
        old.diffuse_texture = AU_TRY(texture(from.diffuse_map));
        old.specular_texture = AU_TRY(texture(from.specular_map));
        old.ambient_texture = AU_TRY(texture(from.ambient_map));
        old.emissive_texture = AU_TRY(texture(from.emissive_map));
        old.shininess_texture = AU_TRY(texture(from.shininess_map));
        old.opacity_texture = AU_TRY(texture(from.opacity_map));
        old.bump_texture = AU_TRY(texture(from.bump_map));

        m.normal_texture = AU_TRY(texture(from.normal_map));
        m.base_color_texture = old.diffuse_texture;
        m.emissive_texture = old.emissive_texture;
        // Many programs only write the texture, which would be multiplied with black.
        const bool is_black = from.emissive.x == 0.0f && from.emissive.y == 0.0f && from.emissive.z == 0.0f;
        if (m.emissive_texture.texture != INVALID_INDEX && is_black)
          m.emissive_factor = math::vec3(1.0f, 1.0f, 1.0f);
        if (from.opacity < 1.0f || old.opacity_texture.texture != INVALID_INDEX)
          m.alpha_mode = EAlphaMode::Blend;
        m_materials.push_back(m);
        return {};
      }

      auto finish(SceneData AU_IN(arena) & scene) const -> Result<void>
      {
        scene.materials = AU_TRY(m_arena.keep(m_materials));
        scene.textures = AU_TRY(m_arena.keep(m_textures));
        scene.images = AU_TRY(m_arena.keep(m_images));
        return {};
      }

  private:
      auto texture(const Map &map) -> Result<TextureRef>
      {
        TextureRef out{};
        if (!map.path)
          return out;
        out.scale = map.strength;
        out.transform = map.transform;

        u32 image = static_cast<u32>(m_images.size());
        if (const auto known = m_image_of.get(*map.path))
          image = known->get();
        else
        {
          ImageData data{};
          data.source = EImageSource::External;
          data.uri = AU_TRY(m_arena.keep_text(*map.path));
          data.encoding = encoding_of(*map.path);
          m_images.push_back(data);
          m_image_of.insert_or_assign(map.path->clone(), image);
        }
        const auto [index, is_new] = m_texture_of.add({image, map.clamped ? 1u : 0u});
        if (is_new)
        {
          Texture texture{};
          texture.image = image;
          if (map.clamped)
            texture.sampler.wrap_u = texture.sampler.wrap_v = EWrap::ClampToEdge;
          m_textures.push_back(texture);
        }
        out.texture = index;
        return out;
      }

      const Arena &AU_IN(arena) m_arena;
      Vec<Material AU_IN(arena)> m_materials{};
      Vec<Texture AU_IN(arena)> m_textures{};
      Vec<ImageData AU_IN(arena)> m_images{};
      HashMap<String, u32> m_image_of{};
      Welder<2> m_texture_of{};
    };

    // ---- Geometry ----

    /** @brief What a corner of a face refers to. INVALID_INDEX if it has none. */
    struct Corner
    {
      u32 position{INVALID_INDEX};
      u32 uv{INVALID_INDEX};
      u32 normal{INVALID_INDEX};
    };

    /** @brief One mesh to be. All of its vertices have the same streams. */
    struct Piece
    {
      u32 object{0};
      u32 material{0};
      EPrimitive primitive{EPrimitive::Triangles};
      bool has_uvs{false};
      bool has_normals{false};
      Welder<3> welder{};
      Vec<Corner> vertices{};
      Vec<u32> indices{};

      auto add(const Corner &corner) -> void
      {
        const auto [index, is_new] = welder.add({corner.position, corner.uv, corner.normal});
        if (is_new)
          vertices.push_back(corner);
        if (primitive != EPrimitive::Points)
          indices.push_back(index);
      }
    };

    // Turns an index of the file, from 1, or from -1 backwards, into one from 0. `count` is how many there are so far.
    auto index_from(StringView text, usize count) -> Option<u32>
    {
      AU_EXAMPLE(index_from("1", 3).value_or(9) == 0);
      AU_EXAMPLE(index_from("-1", 3).value_or(9) == 2);
      AU_EXAMPLE(index_from("-3", 3).value_or(9) == 0);
      AU_EXAMPLE(!index_from("0", 3).has_value());
      AU_EXAMPLE(!index_from("4", 3).has_value());
      AU_EXAMPLE(!index_from("-4", 3).has_value());
      const auto number = parse_int<i64>(text);
      if (number.is_err())
        return nullopt;
      const i64 all = static_cast<i64>(count);
      if (*number > 0 && *number <= all)
        return static_cast<u32>(*number - 1);
      if (*number < 0 && *number >= -all)
        return static_cast<u32>(all + *number);
      return nullopt;
    }

    class ObjReader
    {
  public:
      auto read(StringView text, const ImportOptions &options, Context &context) -> Result<void>;

      [[nodiscard]] auto finish(const Arena &AU_IN(arena) arena, Context &context) const
          -> Result<SceneData AU_IN(arena)>;

  private:
      auto read_vertex(const Lines &lines, Context &context) -> Result<void>;
      auto read_corners(const Lines &lines, Context &context) -> Result<void>;
      auto add_element(StringView key, const ImportOptions &options, Context &context) -> Result<void>;
      auto piece_for(EPrimitive primitive, bool has_uvs, bool has_normals) -> u32;
      auto object() -> u32;
      auto finish_piece(const Arena &AU_IN(arena) arena, const Piece &piece) const -> Result<Mesh AU_IN(arena)>;

      Vec<glm::vec3> m_positions{};
      Vec<glm::vec4> m_colors{}; ///< Empty, or one for each position.
      Vec<glm::vec2> m_uvs{};
      Vec<glm::vec3> m_normals{};

      String m_object_name{};
      String m_group_name{};
      Option<u32> m_object{}; ///< The object that these names mean, once something is in it.
      Vec<String> m_objects{};
      HashMap<String, u32> m_object_of{};

      Materials m_materials{};
      u32 m_material{INVALID_INDEX};

      Vec<Piece> m_pieces{};
      Welder<4> m_piece_of{};
      Triangulator m_triangulator{};
      u64 m_index_count{0};

      Vec<Corner> m_corners{}; ///< Of the current line, as the two below.
      Vec<u32> m_corner_positions{};
      Vec<u32> m_triangles{};
    };

    auto ObjReader::object() -> u32
    {
      if (m_object)
        return *m_object;
      String name = m_object_name.clone();
      if (!name.empty() && !m_group_name.empty())
        name.push_back('/');
      name.append(m_group_name);
      u32 index = static_cast<u32>(m_objects.size());
      if (const auto known = m_object_of.get(name))
        index = known->get();
      else
      {
        m_objects.push_back(name.clone());
        m_object_of.insert_or_assign(std::move(name), index);
      }
      m_object = index;
      return index;
    }

    auto ObjReader::piece_for(EPrimitive primitive, bool has_uvs, bool has_normals) -> u32
    {
      if (m_material == INVALID_INDEX)
        m_material = m_materials.find_or_add("");
      const u32 of = object();
      const u32 kind = static_cast<u32>(primitive) * 4 + (has_uvs ? 2 : 0) + (has_normals ? 1 : 0);
      const auto [index, is_new] = m_piece_of.add({of, m_material, kind, 0});
      if (is_new)
      {
        Piece piece;
        piece.object = of;
        piece.material = m_material;
        piece.primitive = primitive;
        piece.has_uvs = has_uvs;
        piece.has_normals = has_normals;
        m_pieces.push_back(std::move(piece));
      }
      return index;
    }

    auto ObjReader::read_vertex(const Lines &lines, Context &context) -> Result<void>
    {
      const auto numbers = read_numbers<7>(lines.rest());
      if (!numbers.good || numbers.count < 3)
        return fail(context.raise(EStatus::ParseError, String("OBJ: a vertex needs three numbers"), 0, lines.number()));
      const std::array<f32, 7> &n = numbers.value;
      m_positions.push_back(math::vec3(n[0], n[1], n[2]));
      // "x y z r g b" is common although no specification has it, and "x y z w" is for curves.
      const bool has_color = numbers.count >= 6;
      if (has_color || !m_colors.empty())
      {
        m_colors.resize(m_positions.size(), math::vec4(1.0f, 1.0f, 1.0f, 1.0f));
        if (has_color)
          m_colors[m_colors.size() - 1] = math::vec4(n[3], n[4], n[5], 1.0f);
      }
      return {};
    }

    auto ObjReader::read_corners(const Lines &lines, Context &context) -> Result<void>
    {
      m_corners.clear();
      for (const StringView word : lines.rest().split_whitespace())
      {
        const usize first = std::min(word.find('/'), word.size());
        const StringView after = word.substr(std::min(first + 1, word.size()));
        const usize second = std::min(after.find('/'), after.size());
        const StringView uv = after.substr(0, second);
        const StringView normal = after.substr(std::min(second + 1, after.size()));

        const auto position = index_from(word.substr(0, first), m_positions.size());
        const auto uv_index = index_from(uv, m_uvs.size());
        const auto normal_index = index_from(normal, m_normals.size());
        if (!position || (!uv.empty() && !uv_index) || (!normal.empty() && !normal_index))
          return fail(
              context.raise(EStatus::ParseError,
                            String::format("OBJ: '{}' refers to something that is not there", word.substr(0, 60)), 0,
                            lines.number()));
        m_corners.push_back(Corner{*position, uv_index.value_or(INVALID_INDEX), normal_index.value_or(INVALID_INDEX)});
      }
      return {};
    }

    auto ObjReader::add_element(StringView key, const ImportOptions &options, Context &context) -> Result<void>
    {
      const usize count = m_corners.size();
      const EPrimitive primitive = key == "f"   ? EPrimitive::Triangles
                                   : key == "l" ? EPrimitive::Lines
                                                : EPrimitive::Points;
      bool has_uvs = true;
      bool has_normals = true;
      for (const Corner &corner : m_corners)
      {
        has_uvs = has_uvs && corner.uv != INVALID_INDEX;
        has_normals = has_normals && corner.normal != INVALID_INDEX;
      }
      // If only some corners have one, there is nothing right to give to the others.
      for (Corner &corner : m_corners)
      {
        if (!has_uvs)
          corner.uv = INVALID_INDEX;
        if (!has_normals)
          corner.normal = INVALID_INDEX;
      }

      m_index_count += primitive == EPrimitive::Triangles ? (u64{count} - 2) * 3 : u64{count} * 2;
      if (m_index_count > options.limits.max_indices)
        return fail(context.raise(EStatus::LimitExceeded,
                                  String::format("OBJ: more than the {} indices allowed", options.limits.max_indices)));
      const u32 piece = piece_for(primitive, has_uvs, has_normals);
      if (primitive == EPrimitive::Points)
      {
        for (const Corner &corner : m_corners)
          m_pieces[piece].add(corner);
        return {};
      }
      if (primitive == EPrimitive::Lines)
      {
        for (usize i = 0; i + 1 < count; ++i)
        {
          m_pieces[piece].add(m_corners[i]);
          m_pieces[piece].add(m_corners[i + 1]);
        }
        return {};
      }
      m_corner_positions.clear();
      for (const Corner &corner : m_corners)
        m_corner_positions.push_back(corner.position);
      m_triangles.clear();
      m_triangulator.cut(m_positions, m_corner_positions, m_triangles);
      for (const u32 corner : m_triangles)
        m_pieces[piece].add(m_corners[corner]);
      return {};
    }

    auto ObjReader::read(StringView text, const ImportOptions &options, Context &context) -> Result<void>
    {
      Lines lines(text);
      u64 too_short = 0;
      u64 unknown = 0;
      String unknown_word;
      while (lines.next())
      {
        const StringView key = lines.keyword();
        if (key == "v")
        {
          if (m_positions.size() >= options.limits.max_vertices)
            return fail(context.raise(EStatus::LimitExceeded, String::format("OBJ: more than the {} vertices allowed",
                                                                             options.limits.max_vertices)));
          AU_TRY_DISCARD(read_vertex(lines, context));
        }
        else if (key == "vt")
        {
          const auto n = read_numbers<2>(lines.rest());
          if (!n.good || n.count == 0)
            return fail(context.raise(EStatus::ParseError, String("OBJ: a texture coordinate is not a number"), 0,
                                      lines.number()));
          m_uvs.push_back(math::vec2(n.value[0], 1.0f - n.value[1])); // OBJ starts at the bottom.
        }
        else if (key == "vn")
        {
          const auto n = read_numbers<3>(lines.rest());
          if (!n.good || n.count != 3)
            return fail(
                context.raise(EStatus::ParseError, String("OBJ: a normal needs three numbers"), 0, lines.number()));
          const glm::vec3 given = math::vec3(n.value[0], n.value[1], n.value[2]);
          m_normals.push_back(unit(given).value_or(given));
        }
        else if (key == "f" || key == "l" || key == "p")
        {
          AU_TRY_DISCARD(read_corners(lines, context));
          if (m_corners.size() < (key == "f" ? 3u : key == "l" ? 2u : 1u))
            ++too_short;
          else
            AU_TRY_DISCARD(add_element(key, options, context));
        }
        else if (key == "o" || key == "g")
        {
          (key == "o" ? m_object_name : m_group_name) = String(lines.rest());
          if (key == "o")
            m_group_name = String();
          m_object = nullopt;
        }
        else if (key == "usemtl")
          m_material = m_materials.find_or_add(lines.rest());
        else if (key == "mtllib")
        {
          const auto path = resolve_reference("", lines.rest());
          if (!path)
            context.warn(String::format("OBJ: '{}' is outside the directory of the model, so it is not read",
                                        lines.rest().substr(0, 200)),
                         0, lines.number());
          else if (const auto file = context.read_file(*path, options))
            m_materials.read(*path, text_of(*file), context);
        }
        else if (key != "s")
        {
          if (unknown == 0)
            unknown_word = String(key.substr(0, 40));
          ++unknown;
        }
      }
      if (too_short != 0)
        context.warn(String::format("OBJ: {} faces or lines with too few corners are left out", too_short));
      if (unknown != 0)
        context.warn(
            String::format("OBJ: {} lines of kinds that are not imported, such as '{}'", unknown, unknown_word));
      if (m_triangulator.gave_up())
        context.warn(String("OBJ: there are too many large polygons, so some may have wrong triangles"));
      if (m_pieces.empty() && !m_positions.empty())
      {
        // Nothing but vertices is a cloud of points.
        m_corners.clear();
        for (usize i = 0; i < m_positions.size(); ++i)
          m_corners.push_back(Corner{static_cast<u32>(i)});
        const u32 piece = piece_for(EPrimitive::Points, false, false);
        for (const Corner &corner : m_corners)
          m_pieces[piece].add(corner);
      }
      return {};
    }

    auto ObjReader::finish_piece(const Arena &AU_IN(arena) arena, const Piece &piece) const -> Result<Mesh AU_IN(arena)>
    {
      Vec<glm::vec3> positions;
      Vec<glm::vec3> normals;
      Vec<glm::vec2> uvs;
      Vec<glm::vec4> colors;
      for (const Corner &vertex : piece.vertices)
      {
        positions.push_back(m_positions[vertex.position]);
        if (piece.has_normals)
          normals.push_back(m_normals[vertex.normal]);
        if (piece.has_uvs)
          uvs.push_back(m_uvs[vertex.uv]);
        // The first colour can come after some vertices without one, and the last before some.
        if (!m_colors.empty())
          colors.push_back(vertex.position < m_colors.size() ? m_colors[vertex.position]
                                                             : math::vec4(1.0f, 1.0f, 1.0f, 1.0f));
      }
      Mesh mesh{};
      mesh.name = AU_TRY(arena.keep_text(m_objects[piece.object]));
      mesh.primitive = piece.primitive;
      mesh.vertex_count = static_cast<u32>(positions.size());
      mesh.material = piece.material;
      mesh.bounds = bounds_of(positions);
      mesh.indices = AU_TRY(keep_indices(arena, piece.indices, positions.size()));
      mesh.positions = AU_TRY(arena.keep(positions));
      mesh.normals = AU_TRY(arena.keep(normals));
      if (!uvs.empty())
      {
        Vec<UvSet> sets;
        UvSet set{};
        set.uv = AU_TRY(arena.keep(uvs));
        sets.push_back(set);
        mesh.uv_sets = AU_TRY(arena.keep(sets));
      }
      if (!colors.empty())
      {
        Vec<ColorSet> sets;
        ColorSet set{};
        set.rgba = AU_TRY(arena.keep(colors));
        sets.push_back(set);
        mesh.color_sets = AU_TRY(arena.keep(sets));
      }
      return mesh;
    }

    auto ObjReader::finish(const Arena &AU_IN(arena) arena, Context &context) const -> Result<SceneData AU_IN(arena)>
    {
      SceneData scene{};
      scene.info.source_format = EFormat::Obj;

      MaterialBuilder materials(arena);
      for (const MtlMaterial &material : m_materials.all())
      {
        if (!material.is_known && !material.name.empty())
          context.warn(String::format("OBJ: no file has the material '{}'", StringView(material.name).substr(0, 200)));
        AU_TRY_DISCARD(materials.add(material));
      }
      if (m_materials.all().empty())
        AU_TRY_DISCARD(materials.add(MtlMaterial{}));
      AU_TRY_DISCARD(materials.finish(scene));

      Vec<Mesh> meshes;
      Vec<Vec<u32>> meshes_of;
      meshes_of.resize(m_objects.size());
      for (const Piece &piece : m_pieces)
      {
        meshes_of[piece.object].push_back(static_cast<u32>(meshes.size()));
        const Mesh mesh = AU_TRY(finish_piece(arena, piece));
        meshes.push_back(mesh);
      }
      Vec<Node> nodes;
      Vec<u32> roots;
      for (usize i = 0; i < m_objects.size(); ++i)
      {
        Node node{};
        node.name = AU_TRY(arena.keep_text(m_objects[i]));
        node.meshes = AU_TRY(arena.keep(meshes_of[i]));
        nodes.push_back(node);
        roots.push_back(static_cast<u32>(i));
      }
      scene.meshes = AU_TRY(arena.keep(meshes));
      scene.nodes = AU_TRY(arena.keep(nodes));
      scene.root_nodes = AU_TRY(arena.keep(roots));
      return scene;
    }
  } // namespace

  auto import_obj(const Arena &AU_IN(arena) arena, Span<const u8> bytes, const ImportOptions &options, Context &context)
      -> Result<SceneData AU_IN(arena)>
  {
    ObjReader reader;
    AU_TRY_DISCARD(reader.read(text_of(bytes), options, context));
    return reader.finish(arena, context);
  }
} // namespace impw::internal

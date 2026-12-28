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
#include <cstdint>
#include <utility>

module impaws.exporters;

import impaws.images;

namespace impaws::internal::exporters
{
  namespace
  {
    /** @brief The numbers that glTF has for the types of an accessor. */
    enum class Kind : u32
    {
      I8 = 5120,
      U8 = 5121,
      I16 = 5122,
      U16 = 5123,
      U32 = 5125,
      F32 = 5126,
    };

    /** @brief What a buffer view is for. */
    enum class Use : u32
    {
      Other = 0,
      Vertices = 34962,
      Indices = 34963,
    };

    /** @brief Where the list of a scene is, to find lists that many meshes share. */
    template<typename T>
    AU_TRUSTED("only turns the address into a number, and nothing is read through it")

    auto address_of(Span<const T> list) -> u64
    {
      return static_cast<u64>(reinterpret_cast<std::uintptr_t>(list.data()));
    }

    auto same(const iamath::vec3 &a, const iamath::vec3 &b) -> bool
    {
      return a.x == b.x && a.y == b.y && a.z == b.z;
    }

    auto inside(f32 x, f32 least, f32 most) -> f32
    {
      return x > least ? std::min(x, most) : least;
    }

    /** @brief Meshes that one node of glTF can draw: they have the same skeleton and morph targets. */
    struct Group
    {
      Vec<u32> meshes{};
      u32 skeleton{INVALID_INDEX};
    };

    /** @brief The data of the file, and the views and accessors that say what is where in it. */
    class Buffers
    {
  public:
      auto add_view(const Vec<u8> &bytes, Use use, u32 stride) -> u32;
      auto floats(const Vec<f32> &values, u32 components, Use use, bool has_bounds) -> u32;
      auto positions(Span<const iamath::vec3> list) -> u32;
      auto directions(Span<const iamath::vec3> list) -> u32;
      auto vectors2(Span<const iamath::vec2> list) -> u32;
      auto vectors4(Span<const iamath::vec4> list) -> u32;
      auto indices(const IndexStream &stream) -> u32;
      auto joints(Span<const iamath::u16vec4> list) -> u32;
      auto custom(const CustomAttribute &from, u32 vertices, Context &context) -> u32;

      [[nodiscard]] auto views() const -> const Json &
      {
        return m_views;
      }

      [[nodiscard]] auto accessors() const -> const Json &
      {
        return m_accessors;
      }

      /** @brief All data, whose size is a multiple of 4. Call it once, at the end. */
      [[nodiscard]] auto take_bytes() -> Vec<u8>
      {
        while (m_bytes.size() % 4 != 0)
          m_bytes.push_back(0);
        return std::exchange(m_bytes, Vec<u8>());
      }

  private:
      auto add_accessor(u32 view, Kind kind, bool is_normalized, u64 count, StringView type) -> u32;
      template<typename T> auto known(Span<const T> list, u32 kind) -> std::pair<u32, bool>;

      Vec<u8> m_bytes{};
      Json m_views{};
      Json m_accessors{};
      u32 m_view_count{0};
      u32 m_accessor_count{0};
      Welder<4> m_lists{};
      Vec<u32> m_accessor_of{}; ///< For each of these lists.
    };

    /** @brief The extensions that a file uses. */
    class Extensions
    {
  public:
      auto use(StringView name, bool is_required) -> void
      {
        if (add_once(m_used, name))
          put(m_used_json, name);
        if (is_required && add_once(m_required, name))
          put(m_required_json, name);
      }

      [[nodiscard]] auto used() const -> const Json &
      {
        return m_used_json;
      }

      [[nodiscard]] auto required() const -> const Json &
      {
        return m_required_json;
      }

  private:
      static auto put(Json &out, StringView name) -> void
      {
        out.text(name);
      }

      static auto add_once(Vec<String> &list, StringView name) -> bool
      {
        for (const String &known : list)
          if (known == name)
            return false;
        list.push_back(String(name));
        return true;
      }

      Vec<String> m_used{};
      Vec<String> m_required{};
      Json m_used_json{};
      Json m_required_json{};
    };

    // -----------------------------------------------------------------------------
    // Bytes
    // -----------------------------------------------------------------------------

    auto Buffers::add_view(const Vec<u8> &bytes, Use use, u32 stride) -> u32
    {
      while (m_bytes.size() % 4 != 0)
        m_bytes.push_back(0);
      m_views.begin('{');
      m_views.key("buffer");
      m_views.integer(0);
      m_views.key("byteOffset");
      m_views.integer(static_cast<i64>(m_bytes.size()));
      m_views.key("byteLength");
      m_views.integer(static_cast<i64>(bytes.size()));
      if (stride != 0)
      {
        m_views.key("byteStride");
        m_views.integer(stride);
      }
      if (use != Use::Other)
      {
        m_views.key("target");
        m_views.integer(static_cast<i64>(use));
      }
      m_views.end('}');
      put_text(m_bytes, text_of(bytes));
      return m_view_count++;
    }

    // Leaves the object open, so that the bounds can follow.
    auto Buffers::add_accessor(u32 view, Kind kind, bool is_normalized, u64 count, StringView type) -> u32
    {
      m_accessors.begin('{');
      m_accessors.key("bufferView");
      m_accessors.integer(view);
      m_accessors.key("componentType");
      m_accessors.integer(static_cast<i64>(kind));
      if (is_normalized)
      {
        m_accessors.key("normalized");
        m_accessors.truth(true);
      }
      m_accessors.key("count");
      m_accessors.integer(static_cast<i64>(count));
      m_accessors.key("type");
      m_accessors.text(type);
      return m_accessor_count++;
    }

    auto type_name(u32 components) -> StringView
    {
      return components == 1    ? "SCALAR"
             : components == 2  ? "VEC2"
             : components == 3  ? "VEC3"
             : components == 16 ? "MAT4"
                                : "VEC4";
    }

    auto Buffers::floats(const Vec<f32> &values, u32 components, Use use, bool has_bounds) -> u32
    {
      Vec<u8> bytes;
      bytes.reserve(values.size() * 4);
      for (const f32 x : values)
        put_f32(bytes, x);
      const u32 view = add_view(bytes, use, 0);
      const u32 out = add_accessor(view, Kind::F32, false, values.size() / components, type_name(components));
      if (has_bounds)
      {
        Vec<f32> least;
        Vec<f32> most;
        for (usize i = 0; i < values.size(); ++i)
        {
          const usize c = i % components;
          if (i < components)
          {
            least.push_back(values[i]);
            most.push_back(values[i]);
          }
          least[c] = std::min(least[c], values[i]);
          most[c] = std::max(most[c], values[i]);
        }
        m_accessors.key("min");
        m_accessors.begin('[');
        for (const f32 x : least)
          m_accessors.number(x);
        m_accessors.end(']');
        m_accessors.key("max");
        m_accessors.begin('[');
        for (const f32 x : most)
          m_accessors.number(x);
        m_accessors.end(']');
      }
      m_accessors.end('}');
      return out;
    }

    // The place of a list in m_accessor_of, and whether it is new, so that its accessor has to be added there.
    template<typename T> auto Buffers::known(Span<const T> list, u32 kind) -> std::pair<u32, bool>
    {
      const u64 address = address_of(list);
      return m_lists.add({static_cast<u32>(address & 0xFFFFFFFF), static_cast<u32>(address >> 32),
                          static_cast<u32>(list.size()), kind});
    }

    auto numbers_of(Span<const iamath::vec3> list) -> Vec<f32>
    {
      Vec<f32> out;
      out.reserve(list.size() * 3);
      for (const iamath::vec3 &v : list)
      {
        out.push_back(v.x);
        out.push_back(v.y);
        out.push_back(v.z);
      }
      return out;
    }

    auto Buffers::positions(Span<const iamath::vec3> list) -> u32
    {
      const auto [place, is_new] = known(list, 0);
      if (is_new)
        m_accessor_of.push_back(floats(numbers_of(list), 3, Use::Vertices, true));
      return m_accessor_of[place];
    }

    auto Buffers::directions(Span<const iamath::vec3> list) -> u32
    {
      const auto [place, is_new] = known(list, 1);
      if (is_new)
        m_accessor_of.push_back(floats(numbers_of(list), 3, Use::Vertices, false));
      return m_accessor_of[place];
    }

    auto Buffers::vectors2(Span<const iamath::vec2> list) -> u32
    {
      const auto [place, is_new] = known(list, 2);
      if (is_new)
      {
        Vec<f32> values;
        values.reserve(list.size() * 2);
        for (const iamath::vec2 &v : list)
        {
          values.push_back(v.x);
          values.push_back(v.y);
        }
        m_accessor_of.push_back(floats(values, 2, Use::Vertices, false));
      }
      return m_accessor_of[place];
    }

    auto Buffers::vectors4(Span<const iamath::vec4> list) -> u32
    {
      const auto [place, is_new] = known(list, 3);
      if (is_new)
      {
        Vec<f32> values;
        values.reserve(list.size() * 4);
        for (const iamath::vec4 &v : list)
          for (const f32 x : {v.x, v.y, v.z, v.w})
            values.push_back(x);
        m_accessor_of.push_back(floats(values, 4, Use::Vertices, false));
      }
      return m_accessor_of[place];
    }

    auto Buffers::indices(const IndexStream &stream) -> u32
    {
      const bool is_wide = stream.narrow.empty();
      const auto [place, is_new] = is_wide ? known(stream.wide, 4) : known(stream.narrow, 5);
      if (is_new)
      {
        Vec<u8> bytes;
        bytes.reserve(stream.count() * (is_wide ? 4 : 2));
        for (const u16 i : stream.narrow)
          put_u16(bytes, i);
        for (const u32 i : stream.wide)
          put_u32(bytes, i);
        const u32 view = add_view(bytes, Use::Indices, 0);
        m_accessor_of.push_back(
            add_accessor(view, is_wide ? Kind::U32 : Kind::U16, false, stream.count(), type_name(1)));
        m_accessors.end('}');
      }
      return m_accessor_of[place];
    }

    auto Buffers::joints(Span<const iamath::u16vec4> list) -> u32
    {
      const auto [place, is_new] = known(list, 6);
      if (is_new)
      {
        bool is_small = true;
        for (const iamath::u16vec4 &j : list)
          is_small = is_small && j.x < 256 && j.y < 256 && j.z < 256 && j.w < 256;
        Vec<u8> bytes;
        for (const iamath::u16vec4 &j : list)
          for (const u32 x : {u32{j.x}, u32{j.y}, u32{j.z}, u32{j.w}})
          {
            if (is_small)
              bytes.push_back(static_cast<u8>(x));
            else
              put_u16(bytes, x);
          }
        const u32 view = add_view(bytes, Use::Vertices, 0);
        m_accessor_of.push_back(add_accessor(view, is_small ? Kind::U8 : Kind::U16, false, list.size(), type_name(4)));
        m_accessors.end('}');
      }
      return m_accessor_of[place];
    }

    /** @brief The value of a custom attribute, as a whole number or the bits of a real one. */
    auto value_at(const CustomAttribute &from, usize size, bool is_signed, usize index) -> i64
    {
      u32 bits = 0;
      for (usize i = 0; i < size; ++i)
        bits |= u32{from.bytes[index * size + i]} << (8 * i);
      i64 value = bits;
      if (is_signed && (bits >> (8 * size - 1) & 1) != 0)
        value -= i64{1} << (8 * size);
      return value;
    }

    auto Buffers::custom(const CustomAttribute &from, u32 vertices, Context &context) -> u32
    {
      const bool is_byte = from.type == ScalarType::U8 || from.type == ScalarType::I8 ||
                           from.type == ScalarType::Unorm8 || from.type == ScalarType::Snorm8;
      const bool is_long = from.type == ScalarType::F32 || from.type == ScalarType::U32 || from.type == ScalarType::I32;
      const bool is_signed = from.type == ScalarType::I8 || from.type == ScalarType::I16 ||
                             from.type == ScalarType::I32 || from.type == ScalarType::Snorm8 ||
                             from.type == ScalarType::Snorm16;
      const bool is_normalized = from.type == ScalarType::Unorm8 || from.type == ScalarType::Unorm16 ||
                                 from.type == ScalarType::Snorm8 || from.type == ScalarType::Snorm16;
      const usize size = is_byte ? 1 : is_long ? 4 : 2;
      const usize count = usize{vertices} * from.components;

      Kind kind = Kind::F32;
      if (!is_long)
        kind = is_byte ? (is_signed ? Kind::I8 : Kind::U8) : (is_signed ? Kind::I16 : Kind::U16);
      else if (from.type != ScalarType::F32)
      {
        // Vertices cannot have whole numbers of 32 bits in glTF, so the smallest type that has them all is taken.
        i64 least = 0;
        i64 most = 0;
        for (usize i = 0; i < count; ++i)
        {
          const i64 x = value_at(from, size, is_signed, i);
          least = std::min(least, x);
          most = std::max(most, x);
        }
        kind = least >= 0 && most < 256          ? Kind::U8
               : least >= 0 && most < 65536      ? Kind::U16
               : least >= -32768 && most < 32768 ? Kind::I16
                                                 : Kind::F32;
        if (most > 16777216 || least < -16777216)
          context.warn(String::format("export: glTF cannot keep all digits of '{}'", from.name));
      }

      const usize width = kind == Kind::F32 ? 4 : kind == Kind::U8 || kind == Kind::I8 ? 1 : 2;
      const usize stride =
          (width * from.components + 3) / 4 * 4; // glTF wants every vertex to start at a multiple of 4.
      Vec<u8> bytes;
      bytes.reserve(stride * vertices);
      for (usize v = 0; v < vertices; ++v)
      {
        for (usize c = 0; c < from.components; ++c)
        {
          const i64 x = value_at(from, size, is_signed, v * from.components + c);
          if (kind == Kind::F32)
            put_f32(bytes,
                    from.type == ScalarType::F32 ? std::bit_cast<f32>(static_cast<u32>(x)) : static_cast<f32>(x));
          else if (width == 1)
            bytes.push_back(static_cast<u8>(x & 0xFF));
          else
            put_u16(bytes, static_cast<u32>(x & 0xFFFF));
        }
        bytes.resize((v + 1) * stride, 0);
      }
      const bool is_packed = stride == width * from.components;
      const u32 view = add_view(bytes, Use::Vertices, is_packed ? 0 : static_cast<u32>(stride));
      const u32 out = add_accessor(view, kind, is_normalized, vertices, type_name(from.components));
      m_accessors.end('}');
      return out;
    }

    // -----------------------------------------------------------------------------
    // Materials
    // -----------------------------------------------------------------------------

    auto put_name(Json &out, StringView text) -> void
    {
      if (text.empty())
        return;
      out.key("name");
      out.text(text);
    }

    auto put_vec(Json &out, StringView key, const iamath::vec3 &v) -> void
    {
      out.key(key);
      out.begin('[');
      for (const f32 x : {v.x, v.y, v.z})
        out.number(x);
      out.end(']');
    }

    auto put_value(Json &out, const MetadataEntry &entry) -> void
    {
      switch (entry.type)
      {
      case MetaType::Bool:
        out.truth(entry.b);
        break;
      case MetaType::I64:
        out.integer(entry.i);
        break;
      case MetaType::F64:
        out.number(entry.f);
        break;
      case MetaType::String:
        out.text(entry.string);
        break;
      case MetaType::Vec3:
        out.begin('[');
        for (const f32 x : {entry.v.x, entry.v.y, entry.v.z})
          out.number(x);
        out.end(']');
        break;
      case MetaType::Bytes:
        out.text(encode_base64(entry.bytes));
        break;
      }
    }

    auto put_extras(Json &out, const SceneData &scene, const MetaRange &range, const Vec<String> &target_names) -> void
    {
      if (range.count == 0 && target_names.empty())
        return;
      out.key("extras");
      if (range.count == 1)
      {
        // What the importer of glTF keeps is the text of the whole value.
        const MetadataEntry &entry = scene.metadata[range.begin];
        const bool is_whole = entry.key == "extras" && entry.type == MetaType::String && is_json(entry.string);
        if (is_whole && (target_names.empty() || entry.string.contains("\"targetNames\"")))
        {
          out.raw(entry.string);
          return;
        }
      }
      out.begin('{');
      HashMap<String, u32> keys;
      for (u32 i = 0; i < range.count; ++i)
      {
        const MetadataEntry &entry = scene.metadata[range.begin + i];
        const String key(entry.key);
        if (keys.get(key) || (key == "targetNames" && !target_names.empty()))
          continue;
        keys.insert_or_assign(key.clone(), i);
        out.key(entry.key);
        if (entry.key == "extras" && entry.type == MetaType::String && is_json(entry.string))
          out.raw(entry.string);
        else
          put_value(out, entry);
      }
      if (!target_names.empty())
      {
        out.key("targetNames");
        out.begin('[');
        for (const String &target : target_names)
          out.text(target);
        out.end(']');
      }
      out.end('}');
    }

    auto put_texture(Json &out, Extensions &used, StringView key, const TextureRef &ref, StringView scale_key) -> void
    {
      if (ref.texture == INVALID_INDEX)
        return;
      out.key(key);
      out.begin('{');
      out.key("index");
      out.integer(ref.texture);
      if (ref.uv_set != 0)
      {
        out.key("texCoord");
        out.integer(ref.uv_set);
      }
      if (!scale_key.empty() && ref.scale != 1.0f)
      {
        out.key(scale_key);
        out.number(scale_key == "strength" ? inside(ref.scale, 0.0f, 1.0f) : ref.scale);
      }
      const TextureTransform &t = ref.transform;
      if (t.offset.x != 0.0f || t.offset.y != 0.0f || t.rotation != 0.0f || t.scale.x != 1.0f || t.scale.y != 1.0f)
      {
        used.use("KHR_texture_transform", false);
        out.key("extensions");
        out.begin('{');
        out.key("KHR_texture_transform");
        out.begin('{');
        out.key("offset");
        out.begin('[');
        out.number(t.offset.x);
        out.number(t.offset.y);
        out.end(']');
        out.key("rotation");
        out.number(t.rotation);
        out.key("scale");
        out.begin('[');
        out.number(t.scale.x);
        out.number(t.scale.y);
        out.end(']');
        out.end('}');
        out.end('}');
      }
      out.end('}');
    }

    auto put_number(Json &out, StringView key, f32 value) -> void
    {
      out.key(key);
      out.number(value);
    }

    auto begin_extension(Json &out, Extensions &used, StringView name) -> void
    {
      used.use(name, false);
      out.key(name);
      out.begin('{');
    }

    auto put_extensions(Json &out, Extensions &used, const Material &from, f32 emissive) -> void
    {
      const bool is_bright = has_flag(from.extensions, MaterialExtensions::EmissiveStrength) || emissive > 1.0f;
      const bool is_unlit = has_flag(from.flags, MaterialFlags::Unlit);
      constexpr std::array<MaterialExtensions, 8> OTHERS{{
          MaterialExtensions::Ior,
          MaterialExtensions::Specular,
          MaterialExtensions::Clearcoat,
          MaterialExtensions::Sheen,
          MaterialExtensions::Transmission,
          MaterialExtensions::Volume,
          MaterialExtensions::Anisotropy,
          MaterialExtensions::Iridescence,
      }};
      bool has_any = is_bright || is_unlit;
      for (const MaterialExtensions one : OTHERS)
        has_any = has_any || has_flag(from.extensions, one);
      if (!has_any)
        return;
      out.key("extensions");
      out.begin('{');
      if (is_unlit)
      {
        begin_extension(out, used, "KHR_materials_unlit");
        out.end('}');
      }
      if (is_bright)
      {
        begin_extension(out, used, "KHR_materials_emissive_strength");
        put_number(out, "emissiveStrength", std::max(from.emissive_strength, 0.0f) * emissive);
        out.end('}');
      }
      if (has_flag(from.extensions, MaterialExtensions::Ior))
      {
        begin_extension(out, used, "KHR_materials_ior");
        put_number(out, "ior", from.ior == 0.0f ? 0.0f : std::max(from.ior, 1.0f));
        out.end('}');
      }
      if (has_flag(from.extensions, MaterialExtensions::Specular))
      {
        begin_extension(out, used, "KHR_materials_specular");
        put_number(out, "specularFactor", inside(from.specular.factor, 0.0f, 1.0f));
        put_texture(out, used, "specularTexture", from.specular.texture, "");
        put_vec(out, "specularColorFactor", from.specular.color_factor);
        put_texture(out, used, "specularColorTexture", from.specular.color_texture, "");
        out.end('}');
      }
      if (has_flag(from.extensions, MaterialExtensions::Clearcoat))
      {
        begin_extension(out, used, "KHR_materials_clearcoat");
        put_number(out, "clearcoatFactor", inside(from.clearcoat.factor, 0.0f, 1.0f));
        put_texture(out, used, "clearcoatTexture", from.clearcoat.texture, "");
        put_number(out, "clearcoatRoughnessFactor", inside(from.clearcoat.roughness_factor, 0.0f, 1.0f));
        put_texture(out, used, "clearcoatRoughnessTexture", from.clearcoat.roughness_texture, "");
        put_texture(out, used, "clearcoatNormalTexture", from.clearcoat.normal_texture, "scale");
        out.end('}');
      }
      if (has_flag(from.extensions, MaterialExtensions::Sheen))
      {
        begin_extension(out, used, "KHR_materials_sheen");
        put_vec(out, "sheenColorFactor", from.sheen.color_factor);
        put_texture(out, used, "sheenColorTexture", from.sheen.color_texture, "");
        put_number(out, "sheenRoughnessFactor", inside(from.sheen.roughness_factor, 0.0f, 1.0f));
        put_texture(out, used, "sheenRoughnessTexture", from.sheen.roughness_texture, "");
        out.end('}');
      }
      if (has_flag(from.extensions, MaterialExtensions::Transmission))
      {
        begin_extension(out, used, "KHR_materials_transmission");
        put_number(out, "transmissionFactor", inside(from.transmission.factor, 0.0f, 1.0f));
        put_texture(out, used, "transmissionTexture", from.transmission.texture, "");
        out.end('}');
      }
      if (has_flag(from.extensions, MaterialExtensions::Volume))
      {
        begin_extension(out, used, "KHR_materials_volume");
        put_number(out, "thicknessFactor", std::max(from.volume.thickness_factor, 0.0f));
        put_texture(out, used, "thicknessTexture", from.volume.thickness_texture, "");
        if (from.volume.attenuation_distance > 0.0f)
          put_number(out, "attenuationDistance", from.volume.attenuation_distance);
        put_vec(out, "attenuationColor", from.volume.attenuation_color);
        out.end('}');
      }
      if (has_flag(from.extensions, MaterialExtensions::Anisotropy))
      {
        begin_extension(out, used, "KHR_materials_anisotropy");
        put_number(out, "anisotropyStrength", inside(from.anisotropy.strength, 0.0f, 1.0f));
        put_number(out, "anisotropyRotation", from.anisotropy.rotation);
        put_texture(out, used, "anisotropyTexture", from.anisotropy.texture, "");
        out.end('}');
      }
      if (has_flag(from.extensions, MaterialExtensions::Iridescence))
      {
        begin_extension(out, used, "KHR_materials_iridescence");
        put_number(out, "iridescenceFactor", inside(from.iridescence.factor, 0.0f, 1.0f));
        put_texture(out, used, "iridescenceTexture", from.iridescence.texture, "");
        put_number(out, "iridescenceIor", std::max(from.iridescence.ior, 1.0f));
        put_number(out, "iridescenceThicknessMinimum", from.iridescence.thickness_min);
        put_number(out, "iridescenceThicknessMaximum", from.iridescence.thickness_max);
        put_texture(out, used, "iridescenceThicknessTexture", from.iridescence.thickness_texture, "");
        out.end('}');
      }
      out.end('}');
    }

    auto put_material(Json &out, Extensions &used, const SceneData &scene, const Material &from) -> void
    {
      out.begin('{');
      put_name(out, from.name);
      put_extras(out, scene, from.metadata, {});
      out.key("pbrMetallicRoughness");
      out.begin('{');
      const iamath::vec4 &c = from.base_color_factor;
      out.key("baseColorFactor");
      out.begin('[');
      for (const f32 x : {c.x, c.y, c.z, c.w})
        out.number(inside(x, 0.0f, 1.0f));
      out.end(']');
      put_texture(out, used, "baseColorTexture", from.base_color_texture, "");
      out.key("metallicFactor");
      out.number(inside(from.metallic_factor, 0.0f, 1.0f));
      out.key("roughnessFactor");
      out.number(inside(from.roughness_factor, 0.0f, 1.0f));
      put_texture(out, used, "metallicRoughnessTexture", from.metallic_roughness_texture, "");
      out.end('}');
      put_texture(out, used, "normalTexture", from.normal_texture, "scale");
      put_texture(out, used, "occlusionTexture", from.occlusion_texture, "strength");
      put_texture(out, used, "emissiveTexture", from.emissive_texture, "");
      // Light that is brighter than 1 needs an extension.
      const iamath::vec3 &e = from.emissive_factor;
      const f32 brightest = std::max(std::max(e.x, e.y), std::max(e.z, 1.0f));
      if (!same(e, iamath::vec3{}))
        put_vec(out, "emissiveFactor",
                iamath::vec3{std::max(e.x, 0.0f) / brightest, std::max(e.y, 0.0f) / brightest,
                             std::max(e.z, 0.0f) / brightest});
      if (from.alpha_mode != AlphaMode::Opaque)
      {
        out.key("alphaMode");
        out.text(from.alpha_mode == AlphaMode::Mask ? "MASK" : "BLEND");
      }
      if (from.alpha_mode == AlphaMode::Mask)
      {
        out.key("alphaCutoff");
        out.number(std::max(from.alpha_cutoff, 0.0f));
      }
      if (has_flag(from.flags, MaterialFlags::DoubleSided))
      {
        out.key("doubleSided");
        out.truth(true);
      }
      put_extensions(out, used, from, brightest);
      out.end('}');
    }

    auto mime_of(ImageEncoding encoding) -> StringView
    {
      switch (encoding)
      {
      case ImageEncoding::Png:
      case ImageEncoding::Rgba8Raw:
        return "image/png";
      case ImageEncoding::Jpeg:
        return "image/jpeg";
      case ImageEncoding::Ktx2:
        return "image/ktx2";
      case ImageEncoding::Webp:
        return "image/webp";
      case ImageEncoding::Dds:
      case ImageEncoding::Unknown:
        break;
      }
      return "";
    }

    /** @brief Makes a PNG from an image that glTF does not know. */
    auto convert(ImageFile &file) -> bool
    {
      const Limits limits;
      const auto pixels =
          images::decode(file.bytes, false, images::Room{limits.max_texture_dimension, limits.max_arena_bytes});
      if (pixels.is_err())
        return false;
      file.bytes = png_of(images::packed(*pixels, PixelFormat::Rgba8), pixels->width, pixels->height);
      file.encoding = ImageEncoding::Png;
      return true;
    }

    /** @brief The images of the file. What a scene has can be missing in it. */
    struct Images
    {
      Json json{};
      Vec<u32> index_of{}; ///< The index in the file, or INVALID_INDEX.
      Vec<ImageEncoding> encoding_of{};
      u32 count{0};
    };

    auto images_of(const SceneData &scene, const ExportOptions &options, Buffers &buffers, Context &context)
        -> Result<Images>
    {
      Images out;
      for (const ImageData &from : scene.images)
      {
        ImageFile file;
        bool is_inside = from.source == ImageSource::Embedded;
        if (is_inside)
          file = file_of(from);
        else if (has_flag(options.flags, ExportFlags::EmbedImages))
        {
          if (auto read = context.read_file(from.uri, ImportOptions{}))
          {
            file.bytes = std::move(*read);
            is_inside = true;
          }
        }
        if (is_inside)
        {
          // What the bytes are counts, because names are often wrong.
          const ImageEncoding found = encoding_of(Span<const u8>(file.bytes));
          file.encoding = found == ImageEncoding::Unknown && !mime_of(file.encoding).empty() ? file.encoding : found;
          if (file.bytes.empty() || (mime_of(file.encoding).empty() && !convert(file)))
          {
            context.warn(String::format("export: glTF cannot have the image '{}', so it is left out",
                                        from.name.empty() ? from.uri : from.name));
            out.index_of.push_back(INVALID_INDEX);
            out.encoding_of.push_back(ImageEncoding::Unknown);
            continue;
          }
        }
        else if (mime_of(from.encoding).empty())
          context.warn(String::format("export: '{}' is of a kind that many programs do not read in glTF", from.uri));
        out.json.begin('{');
        put_name(out.json, from.name);
        if (is_inside)
        {
          out.json.key("bufferView");
          out.json.integer(buffers.add_view(file.bytes, Use::Other, 0));
          out.json.key("mimeType");
          out.json.text(mime_of(file.encoding));
        }
        else
        {
          out.json.key("uri");
          out.json.text(escape_uri(from.uri));
        }
        put_extras(out.json, scene, from.metadata, {});
        out.json.end('}');
        out.index_of.push_back(out.count++);
        out.encoding_of.push_back(is_inside ? file.encoding : from.encoding);
        AU_TRY_DISCARD(context.advance(0.1f));
      }
      return out;
    }

    /** @param out, samplers Get a value for each texture, and for each different sampler. */
    auto put_textures(Json &out, Json &samplers, Extensions &used, const SceneData &scene, const Images &images) -> void
    {
      Welder<4> known;
      for (const Texture &from : scene.textures)
      {
        out.begin('{');
        put_name(out, from.name);
        const Sampler &s = from.sampler;
        const u32 filters = static_cast<u32>(s.min_filter) * 4 + static_cast<u32>(s.mipmap_mode);
        const auto [index, is_new] = known.add(
            {static_cast<u32>(s.mag_filter), filters, static_cast<u32>(s.wrap_u), static_cast<u32>(s.wrap_v)});
        if (is_new)
        {
          const auto wrap = [](Wrap how) -> i64 {
            return how == Wrap::ClampToEdge ? 33071 : how == Wrap::MirroredRepeat ? 33648 : 10497;
          };
          const i64 nearest = s.min_filter == Filter::Nearest ? 0 : 1;
          samplers.begin('{');
          samplers.key("magFilter");
          samplers.integer(s.mag_filter == Filter::Nearest ? 9728 : 9729);
          samplers.key("minFilter");
          samplers.integer(s.mipmap_mode == MipmapMode::None      ? 9728 + nearest
                           : s.mipmap_mode == MipmapMode::Nearest ? 9984 + nearest
                                                                  : 9986 + nearest);
          samplers.key("wrapS");
          samplers.integer(wrap(s.wrap_u));
          samplers.key("wrapT");
          samplers.integer(wrap(s.wrap_v));
          samplers.end('}');
        }
        out.key("sampler");
        out.integer(index);
        if (from.image != INVALID_INDEX && images.index_of[from.image] != INVALID_INDEX)
        {
          const ImageEncoding encoding = images.encoding_of[from.image];
          const StringView extension = encoding == ImageEncoding::Ktx2   ? "KHR_texture_basisu"
                                       : encoding == ImageEncoding::Webp ? "EXT_texture_webp"
                                                                         : "";
          if (!extension.empty())
          {
            used.use(extension, true);
            out.key("extensions");
            out.begin('{');
            out.key(extension);
            out.begin('{');
          }
          out.key("source");
          out.integer(images.index_of[from.image]);
          if (!extension.empty())
          {
            out.end('}');
            out.end('}');
          }
        }
        put_extras(out, scene, from.metadata, {});
        out.end('}');
      }
    }

    // -----------------------------------------------------------------------------
    // Cameras, lights and skeletons
    // -----------------------------------------------------------------------------

    auto put_cameras(Json &out, const SceneData &scene) -> void
    {
      for (const Camera &from : scene.cameras)
      {
        const bool is_flat = from.type == CameraType::Orthographic;
        out.begin('{');
        put_name(out, from.name);
        put_extras(out, scene, from.metadata, {});
        out.key("type");
        out.text(is_flat ? "orthographic" : "perspective");
        out.key(is_flat ? "orthographic" : "perspective");
        out.begin('{');
        const f32 near = is_flat ? std::max(from.znear, 0.0f) : std::max(from.znear, 1.0e-6f);
        if (is_flat)
        {
          put_number(out, "xmag", from.xmag == 0.0f ? 1.0f : from.xmag);
          put_number(out, "ymag", from.ymag == 0.0f ? 1.0f : from.ymag);
        }
        else
        {
          put_number(out, "yfov", from.yfov > 0.0f ? from.yfov : 0.8f);
          if (from.aspect_ratio > 0.0f)
            put_number(out, "aspectRatio", from.aspect_ratio);
        }
        put_number(out, "znear", near);
        if (is_flat || std::isfinite(from.zfar))
          put_number(out, "zfar", from.zfar > near && std::isfinite(from.zfar) ? from.zfar : near + 1000.0f);
        out.end('}');
        out.end('}');
      }
    }

    auto put_lights(Json &out, const SceneData &scene) -> void
    {
      out.key("extensions");
      out.begin('{');
      out.key("KHR_lights_punctual");
      out.begin('{');
      out.key("lights");
      out.begin('[');
      for (const Light &from : scene.lights)
      {
        out.begin('{');
        put_name(out, from.name);
        put_extras(out, scene, from.metadata, {});
        out.key("type");
        out.text(from.type == LightType::Directional ? "directional" : from.type == LightType::Spot ? "spot" : "point");
        const f32 brightest = std::max(std::max(from.color.x, from.color.y), std::max(from.color.z, 1.0f));
        put_vec(out, "color",
                iamath::vec3{std::max(from.color.x, 0.0f) / brightest, std::max(from.color.y, 0.0f) / brightest,
                             std::max(from.color.z, 0.0f) / brightest});
        put_number(out, "intensity", std::max(from.intensity, 0.0f) * brightest);
        if (from.range > 0.0f && from.type != LightType::Directional)
          put_number(out, "range", from.range);
        if (from.type == LightType::Spot)
        {
          const f32 outer = inside(from.outer_cone, 1.0e-4f, 1.5707963f);
          out.key("spot");
          out.begin('{');
          put_number(out, "innerConeAngle", from.inner_cone < outer ? std::max(from.inner_cone, 0.0f) : outer * 0.999f);
          put_number(out, "outerConeAngle", outer);
          out.end('}');
        }
        out.end('}');
      }
      out.end(']');
      out.end('}');
      out.end('}');
    }

    /** @return For each skeleton its skin, or INVALID_INDEX. */
    auto put_skins(Json &out, Buffers &buffers, const SceneData &scene) -> Vec<u32>
    {
      Vec<u32> index_of;
      u32 count = 0;
      for (const Skeleton &from : scene.skeletons)
      {
        if (from.joint_nodes.empty())
        {
          index_of.push_back(INVALID_INDEX);
          continue;
        }
        out.begin('{');
        put_name(out, from.name);
        put_extras(out, scene, from.metadata, {});
        if (from.root_node != INVALID_INDEX)
        {
          out.key("skeleton");
          out.integer(from.root_node);
        }
        out.key("joints");
        out.begin('[');
        for (const u32 joint : from.joint_nodes)
          out.integer(joint);
        out.end(']');
        Vec<f32> matrices;
        for (const iamath::mat4 &matrix : from.inverse_bind)
          for (const f32 x : iamath::to_numbers(matrix))
            matrices.push_back(x);
        out.key("inverseBindMatrices");
        out.integer(buffers.floats(matrices, 16, Use::Other, false));
        out.end('}');
        index_of.push_back(count++);
      }
      return index_of;
    }

    // -----------------------------------------------------------------------------
    // Meshes and nodes
    // -----------------------------------------------------------------------------

    auto can_share(const Mesh &a, const Mesh &b) -> bool
    {
      if (a.skin.empty() != b.skin.empty() || (!a.skin.empty() && a.skeleton != b.skeleton) ||
          a.morph_targets.size() != b.morph_targets.size())
        return false;
      for (usize i = 0; i < a.morph_targets.size(); ++i)
        if (a.morph_targets[i].name != b.morph_targets[i].name ||
            a.morph_default_weights[i] != b.morph_default_weights[i])
          return false;
      return true;
    }

    auto groups_of(const SceneData &scene, const Node &node) -> Vec<Group>
    {
      Vec<Group> out;
      for (const u32 index : node.meshes)
      {
        const Mesh &mesh = scene.meshes[index];
        if (mesh.vertex_count == 0)
          continue; // glTF has no lists without anything in them.
        usize place = 0;
        while (place < out.size() && !can_share(scene.meshes[out[place].meshes[0]], mesh))
          ++place;
        if (place == out.size())
        {
          Group group;
          group.skeleton = mesh.skin.empty() ? INVALID_INDEX : mesh.skeleton;
          out.push_back(std::move(group));
        }
        out[place].meshes.push_back(index);
      }
      return out;
    }

    auto put_primitive(Json &out, Buffers &buffers, const Mesh &from, Context &context) -> void
    {
      out.begin('{');
      out.key("attributes");
      out.begin('{');
      out.key("POSITION");
      out.integer(buffers.positions(from.positions));
      if (!from.normals.empty())
      {
        out.key("NORMAL");
        out.integer(buffers.directions(from.normals));
      }
      if (!from.tangents.empty())
      {
        out.key("TANGENT");
        out.integer(buffers.vectors4(from.tangents));
      }
      for (usize i = 0; i < from.uv_sets.size(); ++i)
      {
        out.key(String::format("TEXCOORD_{}", i));
        out.integer(buffers.vectors2(from.uv_sets[i].uv));
      }
      for (usize i = 0; i < from.color_sets.size(); ++i)
      {
        out.key(String::format("COLOR_{}", i));
        out.integer(buffers.vectors4(from.color_sets[i].rgba));
      }
      for (usize i = 0; i < from.skin.size(); ++i)
      {
        out.key(String::format("JOINTS_{}", i));
        out.integer(buffers.joints(from.skin[i].joints));
        out.key(String::format("WEIGHTS_{}", i));
        out.integer(buffers.vectors4(from.skin[i].weights));
      }
      Names names;
      for (const CustomAttribute &one : from.custom)
      {
        String key(one.name.starts_with("_") ? "" : "_");
        key.append(one.name);
        out.key(names.unique(key));
        out.integer(buffers.custom(one, from.vertex_count, context));
      }
      out.end('}');
      if (from.primitive != Primitive::Points)
      {
        out.key("indices");
        out.integer(buffers.indices(from.indices));
      }
      if (from.primitive != Primitive::Triangles)
      {
        out.key("mode");
        out.integer(from.primitive == Primitive::Lines ? 1 : 0);
      }
      out.key("material");
      out.integer(from.material);
      if (!from.morph_targets.empty())
      {
        out.key("targets");
        out.begin('[');
        for (const MorphTarget &target : from.morph_targets)
        {
          out.begin('{');
          if (!target.position_deltas.empty())
          {
            out.key("POSITION");
            out.integer(buffers.positions(target.position_deltas));
          }
          if (!target.normal_deltas.empty())
          {
            out.key("NORMAL");
            out.integer(buffers.directions(target.normal_deltas));
          }
          if (!target.tangent_deltas.empty())
          {
            out.key("TANGENT");
            out.integer(buffers.directions(target.tangent_deltas));
          }
          out.end('}');
        }
        out.end(']');
      }
      out.end('}');
    }

    auto put_mesh(Json &out, Buffers &buffers, const SceneData &scene, const Vec<u32> &meshes, Context &context) -> void
    {
      const Mesh &first = scene.meshes[meshes[0]];
      Vec<String> targets;
      bool has_names = false;
      for (const MorphTarget &target : first.morph_targets)
      {
        targets.push_back(String(target.name));
        has_names = has_names || !target.name.empty();
      }
      if (!has_names)
        targets.clear();
      out.begin('{');
      put_name(out, first.name);
      put_extras(out, scene, first.metadata, targets);
      out.key("primitives");
      out.begin('[');
      for (const u32 index : meshes)
        put_primitive(out, buffers, scene.meshes[index], context);
      out.end(']');
      if (!first.morph_default_weights.empty())
      {
        out.key("weights");
        out.begin('[');
        for (const f32 weight : first.morph_default_weights)
          out.number(weight);
        out.end(']');
      }
      out.end('}');
    }

    /** @brief What draws morph targets, and how many it has. */
    struct Drawer
    {
      u32 node{0};
      u32 targets{0};
    };

    /** @brief The nodes of the file: those of the scene, and then more for what one node of glTF cannot draw alone. */
    struct Nodes
    {
      Json json{};
      Json meshes{};
      Vec<Vec<Drawer>> drawers{}; ///< For each node of the scene.
      Option<u32> root{};         ///< A node above all others, if there is one.
    };

    auto put_transform(Json &out, const Node &from, bool is_animated) -> void
    {
      if (has_flag(from.flags, NodeFlags::NonTrs) && !is_animated)
      {
        out.key("matrix");
        out.begin('[');
        for (const f32 x : iamath::to_numbers(from.local_matrix))
          out.number(x);
        out.end(']');
        return;
      }
      if (!same(from.translation, iamath::vec3{}))
        put_vec(out, "translation", from.translation);
      const iamath::quat &q = from.rotation;
      if (q.x != 0.0f || q.y != 0.0f || q.z != 0.0f || q.w != 1.0f)
      {
        out.key("rotation");
        out.begin('[');
        for (const f32 x : {q.x, q.y, q.z, q.w})
          out.number(x);
        out.end(']');
      }
      if (!same(from.scale, iamath::vec3{1.0f, 1.0f, 1.0f}))
        put_vec(out, "scale", from.scale);
    }

    /** @brief True if the joints of a skeleton are in several trees. glTF wants one node above all of them. */
    auto needs_root(const SceneData &scene) -> bool
    {
      for (const Skeleton &skeleton : scene.skeletons)
        if (!skeleton.joint_nodes.empty() && skeleton.root_node == INVALID_INDEX)
          return true;
      return false;
    }

    auto nodes_of(const SceneData &scene, Buffers &buffers, const Vec<u32> &skin_of, Context &context) -> Nodes
    {
      Vec<u8> is_animated;
      is_animated.resize(scene.nodes.size(), 0);
      for (const AnimationClip &clip : scene.clips)
        for (const Channel &channel : clip.channels)
          if (channel.path != ChannelPath::MorphWeights)
            is_animated[channel.node] = 1;

      Nodes out;
      Json extra;
      u32 next_extra = static_cast<u32>(scene.nodes.size());
      HashMap<String, u32> mesh_of;
      u32 mesh_count = 0;
      for (u32 n = 0; n < scene.nodes.size(); ++n)
      {
        const Node &from = scene.nodes[n];
        const Vec<Group> groups = groups_of(scene, from);
        Vec<Drawer> drawers;
        Json drawing; // What the node itself draws.
        for (usize i = 0; i < groups.size(); ++i)
        {
          String key;
          for (const u32 index : groups[i].meshes)
            key.append(String::format("{} ", index));
          u32 mesh = mesh_count;
          if (const auto known = mesh_of.get(key))
            mesh = known->get();
          else
          {
            put_mesh(out.meshes, buffers, scene, groups[i].meshes, context);
            mesh_of.insert_or_assign(std::move(key), mesh_count++);
          }
          Json one;
          one.key("mesh");
          one.integer(mesh);
          if (groups[i].skeleton != INVALID_INDEX && skin_of[groups[i].skeleton] != INVALID_INDEX)
          {
            one.key("skin");
            one.integer(skin_of[groups[i].skeleton]);
          }
          const u32 targets = static_cast<u32>(scene.meshes[groups[i].meshes[0]].morph_targets.size());
          if (i == 0)
          {
            drawing = std::move(one);
            drawers.push_back(Drawer{n, targets});
            continue;
          }
          extra.begin('{');
          extra.raw(one.str());
          extra.end('}');
          drawers.push_back(Drawer{next_extra++, targets});
        }

        out.json.begin('{');
        put_name(out.json, from.name);
        put_extras(out.json, scene, from.metadata, {});
        if (!from.children.empty() || drawers.size() > 1)
        {
          out.json.key("children");
          out.json.begin('[');
          for (const u32 child : from.children)
            out.json.integer(child);
          for (usize i = 1; i < drawers.size(); ++i)
            out.json.integer(drawers[i].node);
          out.json.end(']');
        }
        put_transform(out.json, from, is_animated[n] != 0);
        if (from.camera != INVALID_INDEX)
        {
          out.json.key("camera");
          out.json.integer(from.camera);
        }
        if (from.light != INVALID_INDEX)
        {
          out.json.key("extensions");
          out.json.begin('{');
          out.json.key("KHR_lights_punctual");
          out.json.begin('{');
          out.json.key("light");
          out.json.integer(from.light);
          out.json.end('}');
          out.json.end('}');
        }
        if (!drawing.str().empty())
          out.json.raw(drawing.str());
        out.json.end('}');
        out.drawers.push_back(std::move(drawers));
      }
      if (!extra.str().empty())
        out.json.raw(extra.str());
      if (needs_root(scene))
      {
        out.json.begin('{');
        out.json.key("children");
        out.json.begin('[');
        for (const u32 root : scene.root_nodes)
          out.json.integer(root);
        out.json.end(']');
        out.json.end('}');
        out.root = next_extra;
      }
      return out;
    }

    // -----------------------------------------------------------------------------
    // Animation
    // -----------------------------------------------------------------------------

    auto put_sampler(Json &out, Buffers &buffers, const Channel &from, u32 times) -> void
    {
      out.begin('{');
      out.key("input");
      out.integer(times);
      out.key("interpolation");
      out.text(from.interpolation == Interpolation::Step          ? "STEP"
               : from.interpolation == Interpolation::CubicSpline ? "CUBICSPLINE"
                                                                  : "LINEAR");
      Vec<f32> values;
      if (from.interpolation == Interpolation::CubicSpline)
      {
        values.reserve(from.values.size() * 3);
        for (usize key = 0; key < from.times.size(); ++key)
        {
          for (usize i = 0; i < from.width; ++i)
            values.push_back(from.in_tangents[key * from.width + i]);
          for (usize i = 0; i < from.width; ++i)
            values.push_back(from.values[key * from.width + i]);
          for (usize i = 0; i < from.width; ++i)
            values.push_back(from.out_tangents[key * from.width + i]);
        }
      }
      else
        for (const f32 x : from.values)
          values.push_back(x);
      const u32 components = from.path == ChannelPath::MorphWeights ? 1 : from.width;
      out.key("output");
      out.integer(buffers.floats(values, components, Use::Other, false));
      out.end('}');
    }

    auto are_same(Span<const f32> a, Span<const f32> b) -> bool
    {
      if (a.size() != b.size())
        return false;
      for (usize i = 0; i < a.size(); ++i)
        if (a[i] != b[i])
          return false;
      return true;
    }

    auto put_animations(Json &out, Buffers &buffers, const SceneData &scene, const Vec<Vec<Drawer>> &drawers,
                        Context &context) -> void
    {
      bool loses_ends = false;
      for (const AnimationClip &clip : scene.clips)
      {
        loses_ends = loses_ends || clip.pre != Extrapolation::Constant || clip.post != Extrapolation::Constant;
        Json samplers;
        Json channels;
        u32 sampler_count = 0;
        u32 channel_count = 0;
        Span<const f32> last;
        u32 times = INVALID_INDEX;
        for (const Channel &channel : clip.channels)
        {
          if (channel.times.empty() || channel.width == 0)
            continue;
          Vec<u32> targets;
          if (channel.path != ChannelPath::MorphWeights)
            targets.push_back(channel.node);
          else
            for (const Drawer &drawer : drawers[channel.node])
              if (drawer.targets == channel.width)
                targets.push_back(drawer.node);
          if (targets.empty())
            continue;
          if (times == INVALID_INDEX || !are_same(last, channel.times))
          {
            Vec<f32> all;
            for (const f32 t : channel.times)
              all.push_back(t);
            times = buffers.floats(all, 1, Use::Other, true);
            last = channel.times;
          }
          put_sampler(samplers, buffers, channel, times);
          for (const u32 target : targets)
          {
            channels.begin('{');
            channels.key("sampler");
            channels.integer(sampler_count);
            channels.key("target");
            channels.begin('{');
            channels.key("node");
            channels.integer(target);
            channels.key("path");
            channels.text(channel.path == ChannelPath::Translation ? "translation"
                          : channel.path == ChannelPath::Rotation  ? "rotation"
                          : channel.path == ChannelPath::Scale     ? "scale"
                                                                   : "weights");
            channels.end('}');
            channels.end('}');
            ++channel_count;
          }
          ++sampler_count;
        }
        if (channel_count == 0)
        {
          context.warn(String::format("export: the clip '{}' moves nothing, so it is left out", clip.name));
          continue;
        }
        out.begin('{');
        put_name(out, clip.name);
        put_extras(out, scene, clip.metadata, {});
        out.key("samplers");
        out.begin('[');
        out.raw(samplers.str());
        out.end(']');
        out.key("channels");
        out.begin('[');
        out.raw(channels.str());
        out.end(']');
        out.end('}');
      }
      if (loses_ends)
        context.warn(String("export: glTF cannot say that a clip repeats, so that is left out"));
    }

    // -----------------------------------------------------------------------------
    // The document
    // -----------------------------------------------------------------------------

    auto put_list(Json &out, StringView key, const Json &list) -> void
    {
      if (list.str().empty())
        return;
      out.key(key);
      out.begin('[');
      out.raw(list.str());
      out.end(']');
    }

    /** @brief Everything between the outer brackets but the lists. */
    auto put_scene(Json &out, const SceneData &scene, const Option<u32> &root) -> void
    {
      out.key("asset");
      out.begin('{');
      out.key("version");
      out.text("2.0");
      out.key("generator");
      out.text("Impaws");
      if (!scene.info.copyright.empty())
      {
        out.key("copyright");
        out.text(scene.info.copyright);
      }
      out.end('}');
      if (!scene.lights.empty())
        put_lights(out, scene);
      put_extras(out, scene, scene.scene_metadata, {});
      out.key("scene");
      out.integer(0);
      out.key("scenes");
      out.begin('[');
      out.begin('{');
      if (!scene.root_nodes.empty())
      {
        out.key("nodes");
        out.begin('[');
        if (root)
          out.integer(*root);
        else
          for (const u32 one : scene.root_nodes)
            out.integer(one);
        out.end(']');
      }
      out.end('}');
      out.end(']');
    }

    auto glb_of(String json, const Vec<u8> &data) -> Result<Vec<u8>>
    {
      while (json.size() % 4 != 0)
        json.push_back(' ');
      const u64 size = u64{12} + 8 + json.size() + (data.empty() ? 0 : 8 + data.size());
      if (size > 0xFFFFFFFF)
        return fail(Error::with_status(Status::LimitExceeded,
                                       String("export: the scene is larger than the 4 GB of a GLB file")));
      Vec<u8> out;
      out.reserve(as_size(size));
      put_text(out, "glTF");
      put_u32(out, 2);
      put_u32(out, static_cast<u32>(size));
      put_u32(out, static_cast<u32>(json.size()));
      put_text(out, "JSON");
      put_text(out, json);
      if (!data.empty())
      {
        put_u32(out, static_cast<u32>(data.size()));
        put_u32(out, 0x004E4942); // "BIN" and a zero.
        put_text(out, text_of(data));
      }
      return out;
    }
  } // namespace

  auto export_gltf(const SceneData &scene, bool is_binary, StringView stem, const ExportOptions &options,
                   Context &context) -> Result<Vec<ExportedFile>>
  {
    if (scene.origin.x != 0.0 || scene.origin.y != 0.0 || scene.origin.z != 0.0)
      context.warn(String("export: the origin that large coordinates were moved from is not kept"));
    Buffers buffers;
    Extensions used;
    if (!scene.lights.empty())
      used.use("KHR_lights_punctual", false);
    const Images images = AU_TRY(images_of(scene, options, buffers, context));
    Json textures;
    Json samplers;
    put_textures(textures, samplers, used, scene, images);
    Json materials;
    for (const Material &from : scene.materials)
      put_material(materials, used, scene, from);
    Json cameras;
    put_cameras(cameras, scene);
    Json skins;
    const Vec<u32> skin_of = put_skins(skins, buffers, scene);
    const Nodes nodes = nodes_of(scene, buffers, skin_of, context);
    AU_TRY_DISCARD(context.advance(0.6f));
    Json animations;
    put_animations(animations, buffers, scene, nodes.drawers, context);
    Vec<u8> data = buffers.take_bytes();
    const String data_name = String::format("{}.bin", stem);

    Json out;
    out.begin('{');
    put_scene(out, scene, nodes.root);
    put_list(out, "extensionsUsed", used.used());
    put_list(out, "extensionsRequired", used.required());
    put_list(out, "nodes", nodes.json);
    put_list(out, "meshes", nodes.meshes);
    put_list(out, "materials", materials);
    put_list(out, "textures", textures);
    put_list(out, "samplers", samplers);
    put_list(out, "images", images.json);
    put_list(out, "cameras", cameras);
    put_list(out, "skins", skins);
    put_list(out, "animations", animations);
    put_list(out, "accessors", buffers.accessors());
    put_list(out, "bufferViews", buffers.views());
    if (!data.empty())
    {
      out.key("buffers");
      out.begin('[');
      out.begin('{');
      if (!is_binary)
      {
        out.key("uri");
        out.text(escape_uri(data_name));
      }
      out.key("byteLength");
      out.integer(static_cast<i64>(data.size()));
      out.end('}');
      out.end(']');
    }
    out.end('}');

    Vec<ExportedFile> files;
    ExportedFile file;
    if (is_binary)
    {
      file.name = String::format("{}.glb", stem);
      file.bytes = AU_TRY(glb_of(out.str().clone(), data));
      files.push_back(std::move(file));
      return files;
    }
    file.name = String::format("{}.gltf", stem);
    put_text(file.bytes, out.str());
    files.push_back(std::move(file));
    if (!data.empty())
    {
      ExportedFile second;
      second.name = data_name.clone();
      second.bytes = std::move(data);
      files.push_back(std::move(second));
    }
    return files;
  }
} // namespace impaws::internal::exporters

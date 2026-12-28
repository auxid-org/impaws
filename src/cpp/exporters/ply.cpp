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

module impaws.exporters;

namespace impaws::internal::exporters
{
  namespace
  {
    auto srgb_from_linear(f32 x) -> f32
    {
      return x <= 0.0031308f ? x * 12.92f : 1.055f * std::pow(x, 1.0f / 2.4f) - 0.055f;
    }

    /** @brief A colour with 8 bits for each channel, as a screen shows it. */
    auto bytes_of(const iamath::vec4 &c) -> std::array<u8, 4>
    {
      const auto byte = [](f32 x) -> u8 {
        const f32 inside = x > 0.0f ? std::min(x, 1.0f) : 0.0f;
        return static_cast<u8>(inside * 255.0f + 0.5f);
      };
      return {byte(srgb_from_linear(c.x)), byte(srgb_from_linear(c.y)), byte(srgb_from_linear(c.z)), byte(c.w)};
    }

    /** @brief True if 8 bits are enough for a colour, so that an import gives back the same. */
    auto fits_bytes(const iamath::vec4 &c) -> bool
    {
      const std::array<u8, 4> b = bytes_of(c);
      return linear_from_srgb(static_cast<f32>(b[0]) / 255.0f) == c.x &&
             linear_from_srgb(static_cast<f32>(b[1]) / 255.0f) == c.y &&
             linear_from_srgb(static_cast<f32>(b[2]) / 255.0f) == c.z && static_cast<f32>(b[3]) / 255.0f == c.w;
    }

    /** @brief How a file has the values of an attribute. Fractions in whole numbers become real ones. */
    struct AU_LIFETIME(text) Stored
    {
      StringView AU_IN(text) name{};
      usize size{4}; ///< Of a value in the scene.
      bool is_real{true};
      bool is_signed{false};
      f32 strength{0.0f}; ///< The largest whole number of a fraction, or 0.
    };

    auto stored(ScalarType type) -> Stored
    {
      switch (type)
      {
      case ScalarType::U8:
        return {"uchar", 1, false, false, 0.0f};
      case ScalarType::U16:
        return {"ushort", 2, false, false, 0.0f};
      case ScalarType::U32:
        return {"uint", 4, false, false, 0.0f};
      case ScalarType::I8:
        return {"char", 1, false, true, 0.0f};
      case ScalarType::I16:
        return {"short", 2, false, true, 0.0f};
      case ScalarType::I32:
        return {"int", 4, false, true, 0.0f};
      case ScalarType::Unorm8:
        return {"float", 1, true, false, 255.0f};
      case ScalarType::Unorm16:
        return {"float", 2, true, false, 65535.0f};
      case ScalarType::Snorm8:
        return {"float", 1, true, true, 127.0f};
      case ScalarType::Snorm16:
        return {"float", 2, true, true, 32767.0f};
      case ScalarType::F32:
        break;
      }
      return {"float", 4, true, false, 0.0f};
    }

    /** @brief Writes values with spaces between them, or as bytes. */
    class Values
    {
  public:
      explicit Values(bool is_text) : m_is_text(is_text)
      {
      }

      auto real(f32 x) -> void
      {
        if (m_is_text)
          word(String::format("{}", x));
        else
          put_f32(m_bytes, x);
      }

      /** @param size In bytes. */
      auto whole(i64 x, usize size) -> void
      {
        if (m_is_text)
        {
          word(String::format("{}", x));
          return;
        }
        for (usize i = 0; i < size; ++i)
          m_bytes.push_back(static_cast<u8>(x >> (8 * i) & 0xFF));
      }

      auto end_line() -> void
      {
        if (m_is_text)
          m_bytes.push_back('\n');
        m_is_first = true;
      }

      [[nodiscard]] auto bytes() const -> const Vec<u8> &
      {
        return m_bytes;
      }

  private:
      auto word(const String &text) -> void
      {
        if (!m_is_first)
          m_bytes.push_back(' ');
        m_is_first = false;
        put_text(m_bytes, text);
      }

      Vec<u8> m_bytes{};
      bool m_is_text;
      bool m_is_first{true};
    };

    auto put_custom(Values &out, const CustomAttribute &custom, usize vertex) -> void
    {
      const Stored how = stored(custom.type);
      for (usize c = 0; c < custom.components; ++c)
      {
        const usize at = (vertex * custom.components + c) * how.size;
        u32 bits = 0;
        for (usize i = 0; i < how.size; ++i)
          bits |= u32{custom.bytes[at + i]} << (8 * i);
        i64 value = bits;
        if (how.is_signed && (bits >> (8 * how.size - 1) & 1) != 0)
          value -= i64{1} << (8 * how.size);
        if (!how.is_real)
          out.whole(value, how.size);
        else if (how.strength == 0.0f)
          out.real(std::bit_cast<f32>(bits));
        else
          out.real(std::max(static_cast<f32>(value) / how.strength, -1.0f));
      }
    }
  } // namespace

  auto export_ply(const SceneData &scene, StringView stem, const ExportOptions &options, Context &context)
      -> Result<Vec<ExportedFile>>
  {
    warn_about_losses(scene, "PLY", context);
    const Vec<Drawn> drawn = AU_TRY(all_drawn(scene));
    const bool is_text = has_flag(options.flags, ExportFlags::Ascii);

    // The file has one list of vertices, so a stream has to be there for all of them.
    bool has_normals = !drawn.empty();
    bool has_uvs = !drawn.empty();
    bool has_colors = false;
    bool has_byte_colors = true;
    bool loses_streams = false;
    u64 vertices = 0;
    u64 faces = 0;
    u64 edges = 0;
    for (const Drawn &one : drawn)
    {
      const Mesh &mesh = scene.meshes[one.mesh];
      has_normals = has_normals && !mesh.normals.empty();
      has_uvs = has_uvs && !mesh.uv_sets.empty();
      has_colors = has_colors || !mesh.color_sets.empty();
      if (!mesh.color_sets.empty())
        for (const iamath::vec4 &c : mesh.color_sets[0].rgba)
          has_byte_colors = has_byte_colors && fits_bytes(c);
      vertices += mesh.vertex_count;
      faces += mesh.primitive == Primitive::Triangles ? mesh.indices.count() / 3 : 0;
      edges += mesh.primitive == Primitive::Lines ? mesh.indices.count() / 2 : 0;
    }
    for (const Drawn &one : drawn)
    {
      const Mesh &mesh = scene.meshes[one.mesh];
      loses_streams = loses_streams || (!has_normals && !mesh.normals.empty()) || mesh.uv_sets.size() > 1 ||
                      (!has_uvs && !mesh.uv_sets.empty()) || mesh.color_sets.size() > 1 || !mesh.tangents.empty() ||
                      (drawn.size() > 1 && !mesh.custom.empty());
    }
    if (loses_streams)
      context.warn(
          String("export: PLY has one list of vertices with one kind of data, so tangents, further UV sets and "
                 "colours, and what only some meshes have are left out"));

    String header = String::format("ply\nformat {} 1.0\ncomment Written by Impaws\nelement vertex {}\n",
                                   is_text ? "ascii" : "binary_little_endian", vertices);
    header.append("property float x\nproperty float y\nproperty float z\n");
    if (has_normals)
      header.append("property float nx\nproperty float ny\nproperty float nz\n");
    if (has_uvs)
      header.append("property float s\nproperty float t\n");
    if (has_colors)
      for (const StringView channel : {StringView("red"), StringView("green"), StringView("blue"), StringView("alpha")})
        header.append(String::format("property {} {}\n", has_byte_colors ? "uchar" : "float", channel));
    if (drawn.size() == 1)
    {
      Names names;
      for (const CustomAttribute &custom : scene.meshes[drawn[0].mesh].custom)
      {
        const String name = plain_name(custom.name.empty() ? StringView("value") : custom.name, true);
        for (u32 c = 0; c < custom.components; ++c)
          header.append(
              String::format("property {} {}\n", stored(custom.type).name,
                             names.unique(custom.components == 1 ? name.clone() : String::format("{}_{}", name, c))));
      }
    }
    if (faces != 0)
      header.append(String::format("element face {}\nproperty list uchar uint vertex_indices\n", faces));
    if (edges != 0)
      header.append(String::format("element edge {}\nproperty uint vertex1\nproperty uint vertex2\n", edges));
    header.append("end_header\n");

    Values points(is_text);
    Values triangles(is_text);
    Values lines(is_text);
    u32 first = 0;
    for (const Drawn &one : drawn)
    {
      const Mesh &mesh = scene.meshes[one.mesh];
      const Placed at = placed(scene, one);
      for (usize v = 0; v < mesh.vertex_count; ++v)
      {
        const iamath::vec3 &p = at.positions[v];
        points.real(p.x);
        points.real(p.y);
        points.real(p.z);
        if (has_normals)
        {
          const iamath::vec3 &n = at.normals[v];
          points.real(n.x);
          points.real(n.y);
          points.real(n.z);
        }
        if (has_uvs)
        {
          const iamath::vec2 &uv = mesh.uv_sets[0].uv[v];
          points.real(uv.x);
          points.real(1.0f - uv.y); // PLY starts at the bottom.
        }
        if (has_colors)
        {
          const iamath::vec4 c =
              mesh.color_sets.empty() ? iamath::vec4{1.0f, 1.0f, 1.0f, 1.0f} : mesh.color_sets[0].rgba[v];
          if (has_byte_colors)
            for (const u8 channel : bytes_of(c))
              points.whole(channel, 1);
          else
            for (const f32 channel : {c.x, c.y, c.z, c.w})
              points.real(channel);
        }
        if (drawn.size() == 1)
          for (const CustomAttribute &custom : mesh.custom)
            put_custom(points, custom, v);
        points.end_line();
      }
      if (mesh.primitive == Primitive::Triangles)
        for (usize i = 0; i + 2 < at.indices.size(); i += 3)
        {
          triangles.whole(3, 1);
          for (usize k = 0; k < 3; ++k)
            triangles.whole(i64{first} + at.indices[i + k], 4);
          triangles.end_line();
        }
      if (mesh.primitive == Primitive::Lines)
        for (usize i = 0; i + 1 < at.indices.size(); i += 2)
        {
          lines.whole(i64{first} + at.indices[i], 4);
          lines.whole(i64{first} + at.indices[i + 1], 4);
          lines.end_line();
        }
      first += mesh.vertex_count;
    }

    ExportedFile file;
    file.name = String::format("{}.ply", stem);
    put_text(file.bytes, header);
    put_text(file.bytes, text_of(points.bytes()));
    put_text(file.bytes, text_of(triangles.bytes()));
    put_text(file.bytes, text_of(lines.bytes()));
    Vec<ExportedFile> out;
    out.push_back(std::move(file));
    return out;
  }
} // namespace impaws::internal::exporters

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
#include <utility>

module impaws.exporters;

import impaws.process;

namespace impaws::internal::exporters
{
  // -----------------------------------------------------------------------------
  // Bytes
  // -----------------------------------------------------------------------------

  auto put_u16(Vec<u8> &out, u32 value) -> void
  {
    out.push_back(static_cast<u8>(value & 0xFF));
    out.push_back(static_cast<u8>(value >> 8 & 0xFF));
  }

  auto put_u32(Vec<u8> &out, u32 value) -> void
  {
    put_u16(out, value & 0xFFFF);
    put_u16(out, value >> 16);
  }

  auto put_f32(Vec<u8> &out, f32 value) -> void
  {
    put_u32(out, std::bit_cast<u32>(value));
  }

  auto put_text(Vec<u8> &out, StringView text) -> void
  {
    for (const char c : text)
      out.push_back(static_cast<u8>(c));
  }

  // -----------------------------------------------------------------------------
  // Images
  // -----------------------------------------------------------------------------

  namespace
  {
    // The numbers of PNG start with their highest byte.
    auto put_big(Vec<u8> &out, u32 value) -> void
    {
      for (u32 shift = 32; shift > 0; shift -= 8)
        out.push_back(static_cast<u8>(value >> (shift - 8) & 0xFF));
    }

    auto crc_of(const Vec<u8> &bytes, usize start) -> u32
    {
      std::array<u32, 256> table{};
      for (u32 i = 0; i < 256; ++i)
      {
        u32 c = i;
        for (u32 k = 0; k < 8; ++k)
          c = (c & 1) != 0 ? 0xEDB88320u ^ c >> 1 : c >> 1;
        table[i] = c;
      }
      u32 crc = 0xFFFFFFFFu;
      for (usize i = start; i < bytes.size(); ++i)
        crc = table[(crc ^ bytes[i]) & 0xFF] ^ crc >> 8;
      return ~crc;
    }

    auto put_chunk(Vec<u8> &out, StringView type, const Vec<u8> &data) -> void
    {
      put_big(out, static_cast<u32>(data.size()));
      const usize start = out.size();
      put_text(out, type);
      for (const u8 byte : data)
        out.push_back(byte);
      put_big(out, crc_of(out, start));
    }
  } // namespace

  auto png_of(Span<const u8> rgba, u32 width, u32 height) -> Vec<u8>
  {
    AU_REQUIRES(u64{width} * height * 4 == rgba.size());
    const usize row = usize{width} * 4;
    Vec<u8> pixels;
    pixels.reserve((row + 1) * height);
    for (usize y = 0; y < height; ++y)
    {
      pixels.push_back(0); // No filter.
      for (usize x = 0; x < row; ++x)
        pixels.push_back(rgba[y * row + x]);
    }

    Vec<u8> data{0x78, 0x01};
    u32 a = 1;
    u32 b = 0;
    constexpr usize BLOCK = 65535;
    for (usize at = 0; at < pixels.size(); at += BLOCK)
    {
      const usize size = std::min(BLOCK, pixels.size() - at);
      data.push_back(at + size == pixels.size() ? 1 : 0);
      put_u16(data, static_cast<u32>(size));
      put_u16(data, static_cast<u32>(size) ^ 0xFFFF);
      for (usize i = 0; i < size; ++i)
      {
        data.push_back(pixels[at + i]);
        a = (a + pixels[at + i]) % 65521;
        b = (b + a) % 65521;
      }
    }
    put_big(data, b << 16 | a);

    Vec<u8> header;
    put_big(header, width);
    put_big(header, height);
    for (const u32 x : {8u, 6u, 0u, 0u, 0u}) // 8 bits, RGBA.
      header.push_back(static_cast<u8>(x));
    Vec<u8> out{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    put_chunk(out, "IHDR", header);
    put_chunk(out, "IDAT", data);
    put_chunk(out, "IEND", Vec<u8>());
    return out;
  }

  auto file_of(const ImageData &image) -> ImageFile
  {
    ImageFile out;
    out.encoding = image.encoding;
    if (image.encoding == ImageEncoding::Rgba8Raw)
    {
      const u64 size = u64{image.width} * image.height * 4;
      out.encoding = ImageEncoding::Png;
      // A chunk of a PNG cannot be larger.
      if (size != 0 && size == image.bytes.size() && size < 0x70000000)
        out.bytes = png_of(image.bytes, image.width, image.height);
      return out;
    }
    out.bytes.reserve(image.bytes.size());
    for (const u8 byte : image.bytes)
      out.bytes.push_back(byte);
    return out;
  }

  auto extension_of(ImageEncoding encoding) -> StringView
  {
    switch (encoding)
    {
    case ImageEncoding::Png:
    case ImageEncoding::Rgba8Raw:
      return ".png";
    case ImageEncoding::Jpeg:
      return ".jpg";
    case ImageEncoding::Ktx2:
      return ".ktx2";
    case ImageEncoding::Dds:
      return ".dds";
    case ImageEncoding::Webp:
      return ".webp";
    case ImageEncoding::Unknown:
      break;
    }
    return ".bin";
  }

  // -----------------------------------------------------------------------------
  // Geometry
  // -----------------------------------------------------------------------------

  auto all_drawn(const SceneData &scene) -> Result<Vec<Drawn>>
  {
    // Many nodes can draw one mesh, and here each of them gets a copy.
    const u64 most = Limits{}.max_arena_bytes / 16;
    u64 size = 0;
    Vec<Drawn> out;
    for (u32 n = 0; n < scene.nodes.size(); ++n)
      for (const u32 m : scene.nodes[n].meshes)
      {
        const Mesh &mesh = scene.meshes[m];
        size += u64{mesh.vertex_count} + mesh.indices.count();
        if (size > most || size >= INVALID_INDEX)
          return fail(Error::with_status(Status::LimitExceeded,
                                         String("export: all copies of the meshes are too much for one file")));
        if (mesh.vertex_count != 0)
          out.push_back(Drawn{n, m});
      }
    return out;
  }

  auto placed(const SceneData &scene, const Drawn &drawn) -> Placed
  {
    AU_REQUIRES(drawn.node < scene.nodes.size() && drawn.mesh < scene.meshes.size());
    const Mesh &mesh = scene.meshes[drawn.mesh];
    const std::array<f32, 16> matrix = iamath::to_numbers(scene.nodes[drawn.node].world_matrix);
    // A mesh with a skeleton does not follow its node.
    const bool stays = !mesh.skin.empty() || matrix == iamath::to_numbers(iamath::mat4{});
    const process::Place place = process::place_of(stays ? iamath::mat4{} : scene.nodes[drawn.node].world_matrix);
    Placed out;
    out.positions.reserve(mesh.positions.size());
    for (const iamath::vec3 &p : mesh.positions)
      out.positions.push_back(stays ? p : process::along(place.axes, p) + place.move);
    out.normals.reserve(mesh.normals.size());
    for (const iamath::vec3 &n : mesh.normals)
      out.normals.push_back(stays ? n : iamath::normalize(process::along(place.normal_axes, n)).value_or(n));
    const usize count = mesh.indices.count();
    out.indices.reserve(count);
    for (usize i = 0; i < count; ++i)
      out.indices.push_back(mesh.indices.at(i));
    if (place.is_mirrored && mesh.primitive == Primitive::Triangles)
      for (usize i = 0; i + 2 < count; i += 3)
        std::swap(out.indices[i + 1], out.indices[i + 2]);
    return out;
  }

  auto warn_about_losses(const SceneData &scene, StringView format, Context &context) -> void
  {
    String lost;
    const auto add = [&lost](bool is_there, StringView what) -> void {
      if (!is_there)
        return;
      if (!lost.empty())
        lost.append(", ");
      lost.append(what);
    };
    add(!scene.clips.empty(), "animations");
    add(!scene.skeletons.empty(), "skeletons");
    bool has_targets = false;
    for (const Mesh &mesh : scene.meshes)
      has_targets = has_targets || !mesh.morph_targets.empty();
    add(has_targets, "morph targets");
    add(!scene.cameras.empty(), "cameras");
    add(!scene.lights.empty(), "lights");
    if (!lost.empty())
      context.warn(String::format("export: {} has no {}, so they are left out", format, lost));
  }
} // namespace impaws::internal::exporters

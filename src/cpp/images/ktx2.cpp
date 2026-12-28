// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// KTX2: a header, a list of the sizes of an image, and their pixels. Of cube maps, arrays and smaller sizes, only the
// first image is decoded.

module;

#include <auxid/macros.hpp>

#include <algorithm>
#include <array>

module impaws.images;

import impaws.importers;

namespace impaws::internal::images
{
  namespace
  {
    constexpr u32 PACKED_BASIS = 1;
    constexpr u32 PACKED_ZSTD = 2;
    constexpr u32 MODEL_ETC1S = 163;
    constexpr u32 MODEL_UASTC = 166;

    auto damaged() -> Error
    {
      return Error::with_status(Status::ParseError, String("the KTX2 file is damaged"));
    }

    auto unsupported() -> Error
    {
      return Error::with_status(Status::Unsupported, String("the KTX2 file has a format that is not supported"));
    }

    /** @brief A part of the file, or nothing if the file ends before it. */
    auto part_of(Span<const u8> bytes, u64 begin, u64 size) -> Option<Span<const u8>>
    {
      if (begin > bytes.size() || size > bytes.size() - begin)
        return nullopt;
      return bytes.subspan(static_cast<usize>(begin), static_cast<usize>(size));
    }

    /** @brief The numbers of VkFormat that are compressed. */
    auto blocks_of(u32 format) -> Option<Blocks>
    {
      AU_EXAMPLE(blocks_of(145).value_or(Blocks::Bc1) == Blocks::Bc7);
      AU_EXAMPLE(!blocks_of(37).has_value());
      constexpr std::array<Blocks, 16> ALL{Blocks::Bc1, Blocks::Bc1,       Blocks::Bc1, Blocks::Bc1,
                                           Blocks::Bc2, Blocks::Bc2,       Blocks::Bc3, Blocks::Bc3,
                                           Blocks::Bc4, Blocks::Bc4Signed, Blocks::Bc5, Blocks::Bc5Signed,
                                           Blocks::Bc6, Blocks::Bc6Signed, Blocks::Bc7, Blocks::Bc7};
      if (format < 131 || format > 146)
        return nullopt;
      return ALL[format - 131];
    }

    auto decode_plain(Span<const u8> bytes, u32 format, u32 width, u32 height, const Room &room) -> Result<Pixels>
    {
      if (const auto blocks = blocks_of(format))
      {
        Pixels out = AU_TRY(decode_blocks(bytes, *blocks, width, height, room));
        if (format < 133) // BC1 without alpha.
          for (usize i = 3; i < out.bytes.size(); i += 4)
            out.bytes[i] = 255;
        return out;
      }
      switch (format)
      {
      case 9:
      case 15:
        return decode_masked(bytes, Masks{8, {0xFF, 0, 0, 0}}, width, height, room);
      case 16:
      case 22:
        return decode_masked(bytes, Masks{16, {0xFF, 0xFF00, 0, 0}}, width, height, room);
      case 23:
      case 29:
        return decode_masked(bytes, Masks{24, {0xFF, 0xFF00, 0xFF0000, 0}}, width, height, room);
      case 37:
      case 43:
        return decode_masked(bytes, Masks{32, {0xFF, 0xFF00, 0xFF0000, 0xFF000000}}, width, height, room);
      case 44:
      case 50:
        return decode_masked(bytes, Masks{32, {0xFF0000, 0xFF00, 0xFF, 0xFF000000}}, width, height, room);
      case 91:
        return decode_wide(bytes, 11, width, height, room);
      case 97:
        return decode_wide(bytes, 10, width, height, room);
      case 109:
        return decode_wide(bytes, 2, width, height, room);
      default:
        return fail(unsupported());
      }
    }

    /** @brief Where images with only red and green have the green: in the alpha, since that is more exact. */
    auto move_green(Pixels &pixels) -> void
    {
      for (usize i = 0; i + 3 < pixels.bytes.size(); i += 4)
      {
        pixels.bytes[i + 1] = pixels.bytes[i + 3];
        pixels.bytes[i + 2] = 0;
        pixels.bytes[i + 3] = 255;
      }
    }

    /** @brief The parts of the first image of a file with ETC1S. */
    auto slices_of(Span<const u8> AU_IN(file) file, Span<const u8> AU_IN(file) level) -> Result<Slices AU_IN(file)>
    {
      const auto global = part_of(file, read_u64(file, 64), read_u64(file, 72));
      const u64 layers = std::max(read_u32(file, 32), 1u);
      const u64 images = layers * std::max(read_u32(file, 36), 1u) * std::max(read_u32(file, 40), 1u);
      constexpr usize HEADER = 20;
      constexpr usize IMAGE = 20;
      if (!global || global->size() < HEADER || images > (global->size() - HEADER) / IMAGE)
        return fail(damaged());
      Slices out;
      out.endpoints = read_u32(*global, 0) & 0xFFFF;
      out.selectors = read_u32(*global, 0) >> 16;
      out.endpoint_bytes = read_u32(*global, 4);
      out.selector_bytes = read_u32(*global, 8);
      out.table_bytes = read_u32(*global, 12);
      out.tables = global->subspan(HEADER + static_cast<usize>(images) * IMAGE);
      const auto color = part_of(level, read_u32(*global, HEADER + 4), read_u32(*global, HEADER + 8));
      const auto alpha = part_of(level, read_u32(*global, HEADER + 12), read_u32(*global, HEADER + 16));
      if (!color || !alpha)
        return fail(damaged());
      out.color = *color;
      out.alpha = *alpha;
      return out;
    }
  } // namespace

  auto decode_ktx2(Span<const u8> bytes, const Room &room) -> Result<Pixels>
  {
    constexpr usize HEADER = 80;
    constexpr usize LEVEL = 24;
    if (bytes.size() < HEADER + LEVEL)
      return fail(damaged());
    const u32 format = read_u32(bytes, 12);
    const u32 width = read_u32(bytes, 20);
    const u32 height = read_u32(bytes, 24);
    const u32 packing = read_u32(bytes, 44);
    const auto level = part_of(bytes, read_u64(bytes, HEADER), read_u64(bytes, HEADER + 8));
    if (!level)
      return fail(damaged());
    // The largest format has 16 bytes for each pixel.
    AU_TRY(check_size(width, height, 4, room));
    if (read_u32(bytes, 28) > 1)
      return fail(unsupported());

    // What the numbers mean is only described for formats that Vulkan does not have.
    u32 model = 0;
    u32 first = 0;
    u32 second = 0;
    if (format == 0)
    {
      const auto described = part_of(bytes, read_u32(bytes, 48), read_u32(bytes, 52));
      if (!described || described->size() < 44)
        return fail(damaged());
      model = read_u32(*described, 12) & 255;
      first = read_u32(*described, 28) >> 24 & 15;
      second = described->size() >= 60 ? read_u32(*described, 44) >> 24 & 15 : 0;
    }

    if (packing == PACKED_BASIS)
    {
      if (model != MODEL_ETC1S)
        return fail(unsupported());
      const Slices slices = AU_TRY(slices_of(bytes, *level));
      Pixels out = AU_TRY(decode_etc1s(slices, width, height, room));
      constexpr u32 GREEN = 4;
      if (second == GREEN)
        move_green(out);
      return out;
    }

    Vec<u8> unpacked;
    Span<const u8> pixels = *level;
    if (packing == PACKED_ZSTD)
    {
      const u64 size = read_u64(bytes, HEADER + 16);
      // All images of the level are together, so this can be more than one image needs. It still has to fit.
      if (size > room.memory)
        return fail(
            Error::with_status(Status::LimitExceeded, String("the KTX2 file needs more memory than is allowed")));
      unpacked = AU_TRY(unpack_zstd(*level, static_cast<usize>(size)));
      pixels = unpacked;
    }
    else if (packing != 0)
      return fail(unsupported());
    if (format != 0)
      return decode_plain(pixels, format, width, height, room);
    if (model != MODEL_UASTC)
      return fail(unsupported());
    Pixels out = AU_TRY(decode_uastc(pixels, width, height, room));
    constexpr u32 RED_THEN_GREEN = 5;
    if (first == RED_THEN_GREEN)
      move_green(out);
    return out;
  }
} // namespace impaws::internal::images

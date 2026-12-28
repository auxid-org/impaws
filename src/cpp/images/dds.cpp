// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// DDS: a header, and then the pixels as a graphics card has them. Of cube maps, arrays and smaller sizes, only the
// first image is decoded.

module;

#include <auxid/macros.hpp>

#include <array>
#include <bit>

module impaws.images;

import impaws.importers;

namespace impaws::internal::images
{
  namespace
  {
    constexpr auto code_of(StringView text) -> u32
    {
      AU_EXAMPLE(code_of("DX10") == 0x30315844);
      u32 out = 0;
      for (usize i = 0; i < 4 && i < text.size(); ++i)
        out |= u32{static_cast<u8>(text[i])} << (8 * i);
      return out;
    }

    /** @brief The numbers of DXGI_FORMAT that are compressed. */
    auto blocks_of(u32 format) -> Option<Blocks>
    {
      switch (format)
      {
      case 71:
      case 72:
        return Blocks::Bc1;
      case 74:
      case 75:
        return Blocks::Bc2;
      case 77:
      case 78:
        return Blocks::Bc3;
      case 80:
        return Blocks::Bc4;
      case 81:
        return Blocks::Bc4Signed;
      case 83:
        return Blocks::Bc5;
      case 84:
        return Blocks::Bc5Signed;
      case 95:
        return Blocks::Bc6;
      case 96:
        return Blocks::Bc6Signed;
      case 98:
      case 99:
        return Blocks::Bc7;
      default:
        return nullopt;
      }
    }

    /** @brief The codes of older files, as numbers of DXGI_FORMAT. 0 for others. */
    auto format_of_code(u32 code) -> u32
    {
      AU_EXAMPLE(format_of_code(code_of("DXT1")) == 71);
      AU_EXAMPLE(format_of_code(code_of("none")) == 0);
      if (code == code_of("DXT1"))
        return 71;
      if (code == code_of("DXT2") || code == code_of("DXT3"))
        return 74;
      if (code == code_of("DXT4") || code == code_of("DXT5"))
        return 77;
      if (code == code_of("ATI1") || code == code_of("BC4U"))
        return 80;
      if (code == code_of("BC4S"))
        return 81;
      if (code == code_of("ATI2") || code == code_of("BC5U"))
        return 83;
      if (code == code_of("BC5S"))
        return 84;
      return code == 36 ? 11 : code == 113 ? 10 : code == 116 ? 2 : 0;
    }

    auto masks_of(u32 format) -> Option<Masks>
    {
      switch (format)
      {
      case 28:
      case 29:
        return Masks{32, {0xFF, 0xFF00, 0xFF0000, 0xFF000000}};
      case 87:
      case 91:
        return Masks{32, {0xFF0000, 0xFF00, 0xFF, 0xFF000000}};
      case 88:
      case 93:
        return Masks{32, {0xFF0000, 0xFF00, 0xFF, 0}};
      case 61:
        return Masks{8, {0xFF, 0, 0, 0}};
      case 49:
        return Masks{16, {0xFF, 0xFF00, 0, 0}};
      case 85:
        return Masks{16, {0xF800, 0x7E0, 0x1F, 0}};
      default:
        return nullopt;
      }
    }

    /** @brief The bits of a mask as a number up to 255. */
    auto masked(u32 pixel, u32 mask) -> u8
    {
      AU_EXAMPLE(masked(0xF800, 0xF800) == 255);
      AU_EXAMPLE(masked(0x1234, 0xFF) == 0x34);
      AU_EXAMPLE(masked(7, 0) == 0);
      if (mask == 0)
        return 0;
      const u32 shift = static_cast<u32>(std::countr_zero(mask));
      const u64 most = mask >> shift;
      return static_cast<u8>((u64{(pixel & mask) >> shift} * 255 + most / 2) / most);
    }

    auto incomplete() -> Error
    {
      return Error::with_status(Status::ParseError, String("the image does not have all of its pixels"));
    }

    auto unsupported() -> Error
    {
      return Error::with_status(Status::Unsupported, String("the DDS file has a format that is not supported"));
    }

  } // namespace

  auto decode_masked(Span<const u8> bytes, const Masks &masks, u32 width, u32 height, const Room &room)
      -> Result<Pixels>
  {
    if (masks.bits == 0 || masks.bits > 32 || masks.bits % 8 != 0)
      return fail(Error::with_status(Status::Unsupported, String("the image has a pixel size that is not supported")));
    AU_TRY(check_size(width, height, 4, room));
    const usize size = masks.bits / 8;
    const usize count = usize{width} * height;
    if (bytes.size() / size < count)
      return fail(incomplete());
    Pixels out;
    out.width = width;
    out.height = height;
    for (usize i = 0; i < count; ++i)
    {
      u32 pixel = 0;
      for (usize k = 0; k < size; ++k)
        pixel |= u32{bytes[i * size + k]} << (8 * k);
      for (usize c = 0; c < 4; ++c)
        out.bytes.push_back(c == 3 && masks.of[3] == 0 ? u8{255} : masked(pixel, masks.of[c]));
    }
    return out;
  }

  /** @brief Four numbers for each pixel: whole ones or floats with 16 bits, or floats with 32. */
  auto decode_wide(Span<const u8> bytes, u32 format, u32 width, u32 height, const Room &room) -> Result<Pixels>
  {
    const usize size = format == 2 ? 4 : 2;
    AU_TRY(check_size(width, height, 16, room));
    const usize count = usize{width} * height * 4;
    if (bytes.size() / size < count)
      return fail(incomplete());
    Pixels out;
    out.width = width;
    out.height = height;
    for (usize i = 0; i < count; ++i)
    {
      if (format == 2)
      {
        out.floats.push_back(read_f32(bytes, i * 4));
        continue;
      }
      const u16 word = static_cast<u16>(bytes[i * 2] | bytes[i * 2 + 1] << 8);
      if (format == 11)
        out.words.push_back(word);
      else
        out.floats.push_back(half_to_float(word));
    }
    return out;
  }

  auto decode_dds(Span<const u8> bytes, const Room &room) -> Result<Pixels>
  {
    constexpr usize HEADER = 128;
    if (bytes.size() < HEADER || read_u32(bytes, 4) != 124)
      return fail(Error::with_status(Status::ParseError, String("the DDS file has no valid header")));
    const u32 height = read_u32(bytes, 12);
    const u32 width = read_u32(bytes, 16);
    const u32 flags = read_u32(bytes, 80);
    const u32 code = read_u32(bytes, 84);
    constexpr u32 ALPHA = 0x1;
    constexpr u32 ONLY_ALPHA = 0x2;
    constexpr u32 CODE = 0x4;
    constexpr u32 GRAY = 0x20000;
    if ((flags & CODE) == 0)
    {
      Masks masks{read_u32(bytes, 88), {}};
      if ((flags & ONLY_ALPHA) == 0)
        for (usize c = 0; c < 3; ++c)
          masks.of[c] = read_u32(bytes, (flags & GRAY) != 0 ? 92 : 92 + 4 * c);
      if ((flags & (ALPHA | ONLY_ALPHA)) != 0)
        masks.of[3] = read_u32(bytes, 104);
      return decode_masked(bytes.subspan(HEADER), masks, width, height, room);
    }
    const bool is_new = code == code_of("DX10");
    const usize begin = is_new ? HEADER + 20 : HEADER;
    if (bytes.size() < begin)
      return fail(incomplete());
    const u32 format = is_new ? read_u32(bytes, HEADER) : format_of_code(code);
    const Span<const u8> pixels = bytes.subspan(begin);
    if (const auto blocks = blocks_of(format))
      return decode_blocks(pixels, *blocks, width, height, room);
    if (const auto masks = masks_of(format))
      return decode_masked(pixels, *masks, width, height, room);
    if (format == 2 || format == 10 || format == 11)
      return decode_wide(pixels, format, width, height, room);
    return fail(unsupported());
  }
} // namespace impaws::internal::images

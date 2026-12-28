// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// Images: which decoder an image needs, whether there is room for it, and the formats that pixels can have.

module;

#include <auxid/macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

module impaws.images;

import impaws.importers;

namespace impaws::internal::images
{
  namespace
  {
    /** @brief A number between 0 and 1 as a whole number up to @p most. */
    auto scaled(f32 value, f32 most) -> u32
    {
      AU_EXAMPLE(scaled(0.0f, 255.0f) == 0);
      AU_EXAMPLE(scaled(1.0f, 255.0f) == 255);
      AU_EXAMPLE(scaled(7.5f, 255.0f) == 255);
      AU_EXAMPLE(scaled(-1.0f, 255.0f) == 0);
      AU_EXAMPLE(scaled(std::nanf(""), 255.0f) == 0);
      if (!(value > 0.0f))
        return 0;
      return static_cast<u32>(std::min(value, 1.0f) * most + 0.5f);
    }

    /** @brief The nearest number with 8 bits for one with 16. */
    constexpr auto narrow(u16 value) -> u8
    {
      AU_EXAMPLE(narrow(0) == 0);
      AU_EXAMPLE(narrow(0xFFFF) == 0xFF);
      AU_EXAMPLE(narrow(0x8080) == 0x80);
      AU_EXAMPLE(narrow(0x0081) == 1);
      return static_cast<u8>((u32{value} * 255 + 32767) / 65535);
    }

    /** @brief Adds the bytes of a number in the order of the computer, because callers read them as numbers. */
    auto add_bytes(Vec<u8> &out, u32 value, u32 count) -> void
    {
      AU_REQUIRES(count <= 4);
      for (u32 i = 0; i < count; ++i)
        out.push_back(static_cast<u8>(value >> 8 * (std::endian::native == std::endian::little ? i : count - 1 - i)));
    }

    auto add(Vec<u8> &out, u16 value) -> void
    {
      add_bytes(out, value, 2);
    }

    auto add(Vec<u8> &out, f32 value) -> void
    {
      add_bytes(out, std::bit_cast<u32>(value), 4);
    }
  } // namespace

  auto check_size(u32 width, u32 height, u32 bytes_per_pixel, const Room &room) -> Result<void>
  {
    if (width == 0 || height == 0)
      return fail(Error::with_status(Status::ParseError, String("the image has no pixels")));
    if (width > room.side || height > room.side)
      return fail(
          Error::with_status(Status::LimitExceeded, String::format("the image has {} x {} pixels, the limit is {}",
                                                                   width, height, room.side)));
    if (u64{width} * height > room.memory / bytes_per_pixel)
      return fail(Error::with_status(Status::LimitExceeded, String("the image needs too much memory")));
    return {};
  }

  auto decode(Span<const u8> bytes, bool is_wide, const Room &room) -> Result<Pixels>
  {
    const ImageEncoding encoding = encoding_of(bytes);
    if (encoding == ImageEncoding::Png || encoding == ImageEncoding::Jpeg || encoding == ImageEncoding::Webp)
      return decode_file(bytes, encoding, is_wide && encoding == ImageEncoding::Png, room);
    if (encoding == ImageEncoding::Dds)
      return decode_dds(bytes, room);
    if (encoding == ImageEncoding::Ktx2)
      return decode_ktx2(bytes, room);
    return fail(Error::with_status(Status::Unsupported, String("images of this kind cannot be decoded")));
  }

  auto packed(const Pixels &from, PixelFormat format) -> Vec<u8>
  {
    if (format == PixelFormat::Rgba8 && !from.bytes.empty())
      return Vec<u8>(from.bytes);
    Vec<u8> out;
    if (format == PixelFormat::Rgba8)
    {
      for (const u16 value : from.words)
        out.push_back(narrow(value));
      for (const f32 value : from.floats)
        out.push_back(static_cast<u8>(scaled(value, 255.0f)));
    }
    else if (format == PixelFormat::Rgba16)
    {
      for (const u8 value : from.bytes)
        add(out, static_cast<u16>(value * 257));
      for (const u16 value : from.words)
        add(out, value);
      for (const f32 value : from.floats)
        add(out, static_cast<u16>(scaled(value, 65535.0f)));
    }
    else
    {
      for (const u8 value : from.bytes)
        add(out, static_cast<f32>(value) / 255.0f);
      for (const u16 value : from.words)
        add(out, static_cast<f32>(value) / 65535.0f);
      for (const f32 value : from.floats)
        add(out, value);
    }
    return out;
  }
} // namespace impaws::internal::images

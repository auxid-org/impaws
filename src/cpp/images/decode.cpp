// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// The border to Wuffs, which decodes images in a language that is proven to be memory-safe, and to stb_image_resize2.

module;

#include <auxid/macros.hpp>

#include <memory>

#include <stb_image_resize2.h>
#include <wuffs-v0.4.c>

module impaws.images;

AU_PROFILE(trusted, "the border to Wuffs and stb_image_resize2, which are C");

namespace impaws::internal::images
{
  namespace
  {
    auto failed(const wuffs_base__status &status) -> Error
    {
      const char *text = wuffs_base__status__message(&status);
      return Error::with_status(Status::ParseError, String(text != nullptr ? text : "the image is not complete"));
    }

    /** @brief Decodes with one of the decoders of Wuffs, which all have the same functions. */
    template<typename Decoder> auto decode_with(Span<const u8> bytes, bool is_wide, const Room &room) -> Result<Pixels>
    {
      const auto decoder = Decoder::alloc();
      if (!decoder)
        return fail(Error::with_status(Status::OutOfMemory, String("there is no memory for the decoder")));

      // Wuffs only reads from it.
      wuffs_base__io_buffer source = wuffs_base__ptr_u8__reader(const_cast<u8 *>(bytes.data()), bytes.size(), true);
      wuffs_base__image_config config{};
      wuffs_base__status status = decoder->decode_image_config(&config, &source);
      if (!wuffs_base__status__is_ok(&status))
        return fail(failed(status));
      const u32 width = wuffs_base__pixel_config__width(&config.pixcfg);
      const u32 height = wuffs_base__pixel_config__height(&config.pixcfg);
      const u32 size = is_wide ? 8 : 4;
      AU_TRY(check_size(width, height, size, room));
      const u64 count = u64{width} * height * size;
      const u64 needed = decoder->workbuf_len().max_incl;
      if (needed > room.memory - count)
        return fail(Error::with_status(Status::LimitExceeded, String("the image needs too much memory")));

      Vec<u8> work;
      work.resize(static_cast<usize>(needed));
      Vec<u8> out;
      out.resize(static_cast<usize>(count));
      // Wuffs has 16 bits per channel only with blue first.
      wuffs_base__pixel_config__set(&config.pixcfg,
                                    is_wide ? WUFFS_BASE__PIXEL_FORMAT__BGRA_NONPREMUL_4X16LE
                                            : WUFFS_BASE__PIXEL_FORMAT__RGBA_NONPREMUL,
                                    WUFFS_BASE__PIXEL_SUBSAMPLING__NONE, width, height);
      wuffs_base__pixel_buffer target{};
      status = wuffs_base__pixel_buffer__set_from_slice(&target, &config.pixcfg,
                                                        wuffs_base__make_slice_u8(out.data(), out.size()));
      if (!wuffs_base__status__is_ok(&status))
        return fail(failed(status));
      status = decoder->decode_frame(&target, &source, WUFFS_BASE__PIXEL_BLEND__SRC,
                                     wuffs_base__make_slice_u8(work.data(), work.size()), nullptr);
      if (!wuffs_base__status__is_ok(&status))
        return fail(failed(status));

      Pixels pixels;
      pixels.width = width;
      pixels.height = height;
      if (!is_wide)
      {
        pixels.bytes = std::move(out);
        return pixels;
      }
      const auto word = [&out](usize at) -> u16 { return static_cast<u16>(out[at] | out[at + 1] << 8); };
      for (usize i = 0; i + 8 <= out.size(); i += 8)
      {
        pixels.words.push_back(word(i + 4));
        pixels.words.push_back(word(i + 2));
        pixels.words.push_back(word(i));
        pixels.words.push_back(word(i + 6));
      }
      return pixels;
    }
  } // namespace

  auto decode_file(Span<const u8> bytes, ImageEncoding encoding, bool is_wide, const Room &room) -> Result<Pixels>
  {
    if (encoding == ImageEncoding::Png)
      return decode_with<wuffs_png__decoder>(bytes, is_wide, room);
    if (encoding == ImageEncoding::Jpeg)
      return decode_with<wuffs_jpeg__decoder>(bytes, is_wide, room);
    return decode_with<wuffs_webp__decoder>(bytes, is_wide, room);
  }

  auto resize(const Pixels &from, u32 width, u32 height) -> Result<Pixels>
  {
    Pixels out;
    out.width = width;
    out.height = height;
    const usize count = usize{width} * height * 4;
    const void *source = nullptr;
    void *target = nullptr;
    stbir_datatype type = STBIR_TYPE_UINT8;
    if (!from.bytes.empty())
    {
      out.bytes.resize(count);
      source = from.bytes.data();
      target = out.bytes.data();
    }
    else if (!from.words.empty())
    {
      out.words.resize(count);
      source = from.words.data();
      target = out.words.data();
      type = STBIR_TYPE_UINT16;
    }
    else
    {
      out.floats.resize(count);
      source = from.floats.data();
      target = out.floats.data();
      type = STBIR_TYPE_FLOAT;
    }
    if (stbir_resize(source, static_cast<int>(from.width), static_cast<int>(from.height), 0, target,
                     static_cast<int>(width), static_cast<int>(height), 0, STBIR_RGBA, type, STBIR_EDGE_CLAMP,
                     STBIR_FILTER_DEFAULT) == nullptr)
      return fail(Error::with_status(Status::OutOfMemory, String("there is no memory to resize the image")));
    return out;
  }
} // namespace impaws::internal::images

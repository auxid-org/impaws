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

#include <array>

/**
 * @file impaws-images.cppm
 * @brief Internal: the decoders of images, and what they share.
 * @module impaws.images
 */

export module impaws.images;

import auxid;
import impaws.definitions;

export namespace impaws::internal::images
{
  using namespace au;

  /** @brief Decoded pixels: four numbers for each, in the one list that isn't empty. Rows go from top to bottom. */
  struct Pixels
  {
    u32 width{0};
    u32 height{0};
    Vec<u8> bytes{};
    Vec<u16> words{};
    Vec<f32> floats{};
  };

  /** @brief How large an image may be. */
  struct Room
  {
    u32 side{0};   ///< The most pixels of a side.
    u64 memory{0}; ///< The most bytes, for the pixels and for what the decoder needs besides.
  };

  /** @brief Fails if an image has no pixels, or more than there is room for. */
  [[nodiscard]] auto check_size(u32 width, u32 height, u32 bytes_per_pixel, const Room &room) -> Result<void>;

  /**
   * @brief Decodes a PNG, JPEG or WebP file.
   * @param is_wide Give 16 bits per channel, if the file can have more than 8.
   */
  [[nodiscard]] auto decode_file(Span<const u8> bytes, ImageEncoding encoding, bool is_wide, const Room &room)
      -> Result<Pixels>;

  /** @brief Formats that have 4 x 4 pixels in 8 or 16 bytes. */
  enum class Blocks : i32
  {
    Bc1,
    Bc2,
    Bc3,
    Bc4,
    Bc4Signed,
    Bc5,
    Bc5Signed,
    Bc6,
    Bc6Signed,
    Bc7,
  };

  /** @brief Decodes an image that is made of blocks, from left to right and top to bottom. */
  [[nodiscard]] auto decode_blocks(Span<const u8> bytes, Blocks kind, u32 width, u32 height, const Room &room)
      -> Result<Pixels>;

  /** @brief The bits of a block of 16 bytes, the lowest first. */
  class Bits
  {
public:
    Bits(u64 low, u64 high) : m_low(low), m_high(high)
    {
    }

    /** @brief The next bits, at most 16. After the last, they are 0. */
    auto take(u32 count) -> u32
    {
      AU_REQUIRES(count <= 16);
      if (count == 0)
        return 0;
      const u32 out = static_cast<u32>(m_low & ((u64{1} << count) - 1));
      m_low = m_low >> count | m_high << (64 - count);
      m_high >>= count;
      return out;
    }

private:
    u64 m_low{0};
    u64 m_high{0};
  };

  /** @brief Pixels of 8 to 32 bits, and which of the bits each color has. */
  struct Masks
  {
    u32 bits{0};
    std::array<u32, 4> of{};
  };

  /** @brief Decodes pixels of whole bytes in which each color has the bits of a mask. */
  [[nodiscard]] auto decode_masked(Span<const u8> bytes, const Masks &masks, u32 width, u32 height, const Room &room)
      -> Result<Pixels>;

  /**
   * @brief Decodes four numbers for each pixel.
   * @param format As in DXGI_FORMAT: 2 for floats with 32 bits, 10 for floats with 16, 11 for whole numbers with 16.
   */
  [[nodiscard]] auto decode_wide(Span<const u8> bytes, u32 format, u32 width, u32 height, const Room &room)
      -> Result<Pixels>;

  /** @brief 8 bytes as a number, the lowest first. */
  [[nodiscard]] auto read_u64(Span<const u8> bytes, usize at) -> u64;

  /**
   * @brief Unpacks Zstandard data.
   * @param size How many bytes there have to be. More or fewer are an error.
   */
  [[nodiscard]] auto unpack_zstd(Span<const u8> bytes, usize size) -> Result<Vec<u8>>;

  /** @brief A float of 16 bits as one of 32. */
  [[nodiscard]] auto half_to_float(u16 half) -> f32;

  [[nodiscard]] auto decode_dds(Span<const u8> bytes, const Room &room) -> Result<Pixels>;

  /** @brief Decodes the first image of a KTX2 file, with its largest size. */
  [[nodiscard]] auto decode_ktx2(Span<const u8> bytes, const Room &room) -> Result<Pixels>;

  /** @brief The two parts of an ETC1S image: which bytes have its colors, and which its alpha (none if empty). */
  struct AU_LIFETIME(file) Slices
  {
    Span<const u8> AU_IN(file) tables{}; ///< The global data of the file, without its header and the list of images.
    u32 endpoints{0};
    u32 selectors{0};
    u32 endpoint_bytes{0};
    u32 selector_bytes{0};
    u32 table_bytes{0};
    Span<const u8> AU_IN(file) color{};
    Span<const u8> AU_IN(file) alpha{};
  };

  [[nodiscard]] auto decode_etc1s(const Slices &slices, u32 width, u32 height, const Room &room) -> Result<Pixels>;

  /** @brief Decodes blocks of UASTC with 4 x 4 pixels. */
  [[nodiscard]] auto decode_uastc(Span<const u8> bytes, u32 width, u32 height, const Room &room) -> Result<Pixels>;

  /**
   * @brief Decodes any image file that is supported. Its first bytes say what it is.
   * @param is_wide The pixels may have more than 8 bits per channel, if the file does.
   */
  [[nodiscard]] auto decode(Span<const u8> bytes, bool is_wide, const Room &room) -> Result<Pixels>;

  /** @brief Scales pixels. All sizes have to be more than 0 and within what check_size() allows. */
  [[nodiscard]] auto resize(const Pixels &from, u32 width, u32 height) -> Result<Pixels>;

  /** @brief The pixels as bytes of a format, tightly packed. */
  [[nodiscard]] auto packed(const Pixels &from, PixelFormat format) -> Vec<u8>;
} // namespace impaws::internal::images

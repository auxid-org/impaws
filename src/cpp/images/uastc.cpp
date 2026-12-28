// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// UASTC: blocks of 4 x 4 pixels in 16 bytes, in one of 19 ways. It is a part of ASTC with a simpler order of the bits.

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
    // Which part each pixel belongs to: two bits for each, the first pixel lowest.
    constexpr std::array<u32, 30> PARTS_OF_2{0x50505050, 0x40404040, 0x01010101, 0x54505040, 0x05151555, 0x55545450,
                                             0x00010515, 0x01051555, 0x50400000, 0x00000105, 0x55544000, 0x01155555,
                                             0x00000115, 0x00005555, 0x55555500, 0x00555555, 0x55551501, 0x40545555,
                                             0x00405054, 0x00004050, 0x15050100, 0x50545555, 0x15050501, 0x00404050,
                                             0x50545455, 0x14141414, 0x55000055, 0x11111111, 0x00550055, 0x05145041};
    constexpr std::array<u32, 11> PARTS_OF_3{0xA5A50000, 0xAA005555, 0xAA000055, 0x0000AA55, 0x25252525, 0x94949494,
                                             0x58585858, 0x56560202, 0x92929292, 0x55AA0055, 0xA05050A0};
    constexpr std::array<u32, 19> PARTS_OF_MODE_7{0x00005500, 0x10101010, 0x00010505, 0x50504000, 0x55005555,
                                                  0x04040404, 0x55555040, 0x50505054, 0x05500005, 0x00005454,
                                                  0x15150000, 0x05000005, 0x00005054, 0x55554000, 0x14555555,
                                                  0x01050505, 0x01015555, 0x01051450, 0x00005455};

    struct Mode
    {
      u8 code{0};
      u8 code_bits{0};
      u8 skipped{0}; ///< Bits that only help to make other formats from it.
      u8 parts{1};
      u8 planes{1}; ///< 2: one color has weights of its own.
      u8 colors{3}; ///< 2: gray and alpha.
      u8 weight_bits{0};
      u8 range{0}; ///< Which numbers the ends of the colors can have.
    };

    constexpr usize ONE_COLOR = 8;
    constexpr std::array<Mode, 19> MODES{{{0x01, 4, 15, 1, 1, 3, 4, 19},
                                          {0x35, 6, 15, 1, 1, 3, 2, 20},
                                          {0x1D, 5, 15, 2, 1, 3, 3, 8},
                                          {0x03, 5, 15, 3, 1, 3, 2, 7},
                                          {0x13, 5, 15, 2, 1, 3, 2, 12},
                                          {0x0B, 5, 15, 1, 1, 3, 3, 20},
                                          {0x1B, 5, 15, 1, 2, 3, 2, 18},
                                          {0x07, 5, 15, 2, 1, 3, 2, 12},
                                          {0x17, 5, 0, 1, 1, 4, 0, 0},
                                          {0x0F, 5, 23, 2, 1, 4, 2, 8},
                                          {0x02, 3, 17, 1, 1, 4, 4, 13},
                                          {0x00, 2, 17, 1, 2, 4, 2, 13},
                                          {0x06, 3, 17, 1, 1, 4, 3, 19},
                                          {0x1F, 5, 23, 1, 2, 4, 1, 20},
                                          {0x0D, 5, 23, 1, 1, 4, 2, 20},
                                          {0x05, 7, 23, 1, 1, 2, 4, 20},
                                          {0x15, 6, 23, 2, 1, 2, 2, 20},
                                          {0x25, 6, 23, 1, 2, 2, 2, 20},
                                          {0x09, 4, 15, 1, 1, 3, 5, 11}}};

    constexpr std::array<u8, 16> WEIGHTS_4{0, 4, 8, 12, 17, 21, 25, 29, 35, 39, 43, 47, 52, 56, 60, 64};

    /** @brief How far a color is from the first end to the second, in 64ths. */
    constexpr auto weight_of(u32 index, u32 bits) -> u32
    {
      AU_EXAMPLE(weight_of(1, 1) == 64);
      AU_EXAMPLE(weight_of(1, 2) == 21);
      AU_EXAMPLE(weight_of(6, 3) == 55);
      AU_EXAMPLE(weight_of(15, 4) == 64);
      AU_EXAMPLE(weight_of(16, 5) == 34);
      if (bits == 1)
        return index * 64;
      if (bits == 2)
        return index * 21 + index / 2;
      if (bits == 3)
        return index * 9 + index / 4;
      return bits == 4 ? WEIGHTS_4[index & 15] : index * 2 + (index >= 16 ? 2 : 0);
    }

    /** @brief How the numbers of a range are stored: some bits, and three or five of something on top. */
    struct Range
    {
      u8 number{0};
      u8 bits{0};
      u8 choices{1};
      u8 factor{0};
      std::array<char, 10> pattern{}; ///< Which of the bits are repeated where. '0' for none.
    };

    constexpr std::array<Range, 8> RANGES{{{7, 2, 3, 93, {"b000b0bb0"}},
                                           {8, 4, 1, 0, {}},
                                           {11, 5, 1, 0, {}},
                                           {12, 3, 5, 26, {"cb0000cbc"}},
                                           {13, 4, 3, 22, {"dcb000dcb"}},
                                           {18, 5, 5, 6, {"edcb0000e"}},
                                           {19, 6, 3, 5, {"fedcb000f"}},
                                           {20, 8, 1, 0, {}}}};

    auto range_of(u32 number) -> Range
    {
      AU_EXAMPLE(range_of(12).choices == 5);
      for (const Range &range : RANGES)
        if (range.number == number)
          return range;
      return RANGES[7];
    }

    /** @brief A number of a range as one from 0 to 255. */
    auto full_number(u32 low, u32 high, const Range &range) -> u32
    {
      AU_EXAMPLE(full_number(15, 0, range_of(8)) == 255);
      AU_EXAMPLE(full_number(31, 0, range_of(11)) == 255);
      AU_EXAMPLE(full_number(200, 0, range_of(20)) == 200);
      AU_EXAMPLE(full_number(0, 0, range_of(19)) == 0);
      AU_EXAMPLE(full_number(1, 0, range_of(19)) == 255);
      if (range.choices == 1)
      {
        const u32 wide = low << (8 - range.bits);
        return (wide | wide >> range.bits) & 255;
      }
      const u32 all = (low & 1) != 0 ? 511 : 0;
      u32 repeated = 0;
      for (const char letter : range.pattern)
        if (letter != '\0')
          repeated = repeated << 1 | (letter == '0' ? 0u : low >> (letter - 'a') & 1u);
      const u32 value = (high * range.factor + repeated) ^ all;
      return (all & 0x80) | value >> 2;
    }

    constexpr auto mixed(u32 a, u32 b, u32 weight) -> u8
    {
      AU_EXAMPLE(mixed(0, 255, 64) == 255);
      AU_EXAMPLE(mixed(7, 200, 0) == 7);
      return static_cast<u8>((a * 257 * (64 - weight) + b * 257 * weight + 32) >> 14);
    }

    using Color = std::array<u8, 4>;

    /** @brief Decodes one block. False if no block has these bytes. */
    auto add_block(Span<const u8> bytes, std::array<Color, 16> &out) -> bool
    {
      usize number = 0;
      while (number < MODES.size() && (bytes[0] & ((1u << MODES[number].code_bits) - 1)) != MODES[number].code)
        ++number;
      if (number == MODES.size())
        return false;
      const Mode mode = MODES[number];
      Bits bits(read_u64(bytes, 0), read_u64(bytes, 8));
      bits.take(mode.code_bits);
      if (number == ONE_COLOR)
      {
        Color color{};
        for (u8 &value : color)
          value = static_cast<u8>(bits.take(8));
        for (Color &pixel : out)
          pixel = color;
        return true;
      }
      bits.take(mode.skipped / 2);
      bits.take(mode.skipped - mode.skipped / 2);

      u32 parts = 0;
      if (mode.parts > 1)
      {
        const usize pattern = bits.take(mode.parts == 3 ? 4 : 5);
        const usize count = mode.parts == 3 ? PARTS_OF_3.size()
                            : number == 7   ? PARTS_OF_MODE_7.size()
                                            : PARTS_OF_2.size();
        if (pattern >= count)
          return false;
        parts = mode.parts == 3 ? PARTS_OF_3[pattern] : number == 7 ? PARTS_OF_MODE_7[pattern] : PARTS_OF_2[pattern];
      }
      // Gray with alpha always has the second weights for the alpha.
      const usize apart = mode.planes == 1 ? 4 : mode.colors == 2 ? 3 : bits.take(2);

      // The ends of the colors. What does not fit into bits comes first: five numbers from 0 to 2 in 8 bits, or three
      // from 0 to 4 in 7.
      const Range range = range_of(mode.range);
      const usize count = usize{mode.colors} * 2 * mode.parts;
      std::array<u32, 18> high{};
      if (range.choices != 1)
      {
        const usize group = range.choices == 3 ? 5 : 3;
        for (usize i = 0; i < count; i += group)
        {
          constexpr std::array<u8, 6> OF_3{0, 2, 4, 5, 7, 8};
          constexpr std::array<u8, 4> OF_5{0, 3, 5, 7};
          const usize in_group = std::min(group, count - i);
          u32 together = bits.take(range.choices == 3 ? OF_3[in_group] : OF_5[in_group]);
          for (usize k = 0; k < in_group; ++k)
          {
            high[i + k] = together % range.choices;
            together /= range.choices;
          }
        }
      }
      std::array<u32, 18> ends{};
      for (usize i = 0; i < count; ++i)
        ends[i] = full_number(bits.take(range.bits), high[i], range);

      // The first pixel of each part has a weight with one bit less.
      std::array<bool, 4> has_begun{};
      for (u32 i = 0; i < 16; ++i)
      {
        const usize part = parts >> (2 * i) & 3;
        const u32 width = mode.weight_bits - (has_begun[part] ? 0u : 1u);
        has_begun[part] = true;
        const u32 weight = weight_of(bits.take(width), mode.weight_bits);
        const u32 other = mode.planes == 2 ? weight_of(bits.take(width), mode.weight_bits) : weight;
        for (usize c = 0; c < 4; ++c)
        {
          if (c >= mode.colors && mode.colors != 2)
          {
            out[i][c] = 255;
            continue;
          }
          const usize which = mode.colors == 2 ? c / 3 : c;
          const usize at = (part * mode.colors + which) * 2;
          out[i][c] = mixed(ends[at], ends[at + 1], c == apart ? other : weight);
        }
      }
      return true;
    }
  } // namespace

  auto decode_uastc(Span<const u8> bytes, u32 width, u32 height, const Room &room) -> Result<Pixels>
  {
    AU_TRY(check_size(width, height, 4, room));
    const u64 needed = u64{(width + 3) / 4} * ((height + 3) / 4) * 16;
    if (bytes.size() < needed)
      return fail(Error::with_status(Status::ParseError, String("the image does not have all of its pixels")));
    Pixels out;
    out.width = width;
    out.height = height;
    out.bytes.resize(usize{width} * height * 4);
    usize from = 0;
    for (u32 y = 0; y < height; y += 4)
      for (u32 x = 0; x < width; x += 4)
      {
        std::array<Color, 16> colors{};
        if (!add_block(bytes.subspan(from, 16), colors))
          return fail(Error::with_status(Status::ParseError, String("the UASTC image is damaged")));
        from += 16;
        for (u32 i = 0; i < 16; ++i)
        {
          const u32 column = x + i % 4;
          const u32 row = y + i / 4;
          if (column >= width || row >= height)
            continue;
          for (usize c = 0; c < 4; ++c)
            out.bytes[(usize{row} * width + column) * 4 + c] = colors[i][c];
        }
      }
    return out;
  }
} // namespace impaws::internal::images

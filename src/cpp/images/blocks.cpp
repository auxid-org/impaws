// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// The block formats of graphics cards, BC1 to BC7: each 8 or 16 bytes are 4 x 4 pixels.

module;

#include <auxid/macros.hpp>

#include <algorithm>
#include <array>
#include <bit>

module impaws.images;

import impaws.importers;

namespace impaws::internal::images
{
  namespace
  {
    // Which of two or three parts each pixel of a block belongs to: two bits for each, the first pixel lowest.
    constexpr std::array<u32, 64> PARTS_OF_2{
        0x50505050, 0x40404040, 0x54545454, 0x54505040, 0x50404000, 0x55545450, 0x55545040, 0x54504000,
        0x50400000, 0x55555450, 0x55544000, 0x54400000, 0x55555440, 0x55550000, 0x55555500, 0x55000000,
        0x55150100, 0x00004054, 0x15010000, 0x00405054, 0x00004050, 0x15050100, 0x05010000, 0x40505054,
        0x00404050, 0x05010100, 0x14141414, 0x05141450, 0x01155440, 0x00555500, 0x15014054, 0x05414150,
        0x44444444, 0x55005500, 0x11441144, 0x05055050, 0x05500550, 0x11114444, 0x41144114, 0x44111144,
        0x15055054, 0x01055040, 0x05041050, 0x05455150, 0x14414114, 0x50050550, 0x41411414, 0x00141400,
        0x00041504, 0x00105410, 0x10541000, 0x04150400, 0x50410514, 0x41051450, 0x05415014, 0x14054150,
        0x41050514, 0x41505014, 0x40011554, 0x54150140, 0x50505500, 0x00555050, 0x15151010, 0x54540404};
    constexpr std::array<u32, 64> PARTS_OF_3{
        0xAA685050, 0x6A5A5040, 0x5A5A4200, 0x5450A0A8, 0xA5A50000, 0xA0A05050, 0x5555A0A0, 0x5A5A5050,
        0xAA550000, 0xAA555500, 0xAAAA5500, 0x90909090, 0x94949494, 0xA4A4A4A4, 0xA9A59450, 0x2A0A4250,
        0xA5945040, 0x0A425054, 0xA5A5A500, 0x55A0A0A0, 0xA8A85454, 0x6A6A4040, 0xA4A45000, 0x1A1A0500,
        0x0050A4A4, 0xAAA59090, 0x14696914, 0x69691400, 0xA08585A0, 0xAA821414, 0x50A4A450, 0x6A5A0200,
        0xA9A58000, 0x5090A0A8, 0xA8A09050, 0x24242424, 0x00AA5500, 0x24924924, 0x24499224, 0x50A50A50,
        0x500AA550, 0xAAAA4444, 0x66660000, 0xA5A0A5A0, 0x50A050A0, 0x69286928, 0x44AAAA44, 0x66666600,
        0xAA444444, 0x54A854A8, 0x95809580, 0x96969600, 0xA85454A8, 0x80959580, 0xAA141414, 0x96960000,
        0xAAAA1414, 0xA05050A0, 0xA0A5A5A0, 0x96000000, 0x40804080, 0xA9A8A9A8, 0xAAAAAA44, 0x2A4A5254};
    // The pixel of the second and third part whose index has one bit less.
    constexpr std::array<u8, 64> SHORT_2{15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15,
                                         15, 2,  8,  2,  2,  8,  8,  15, 2,  8,  2,  2,  8,  8,  2,  2,
                                         15, 15, 6,  8,  2,  8,  15, 15, 2,  8,  2,  2,  2,  15, 15, 6,
                                         6,  2,  6,  8,  15, 15, 2,  2,  15, 15, 15, 15, 15, 2,  2,  15};
    constexpr std::array<u8, 64> SHORT_3{3, 3,  15, 15, 8, 3,  15, 15, 8,  8,  6,  6,  6,  5,  3,  3,
                                         3, 3,  8,  15, 3, 3,  6,  10, 5,  8,  8,  6,  8,  5,  15, 15,
                                         8, 15, 3,  5,  6, 10, 8,  15, 15, 3,  15, 5,  15, 15, 15, 15,
                                         3, 15, 5,  5,  5, 8,  5,  10, 5,  10, 8,  13, 15, 12, 3,  3};
    constexpr std::array<u8, 64> SHORT_3_LAST{15, 8, 8,  3,  15, 15, 3,  8,  15, 15, 15, 15, 15, 15, 15, 8,
                                              15, 8, 15, 3,  15, 8,  15, 8,  3,  15, 6,  10, 15, 15, 10, 8,
                                              15, 3, 15, 10, 10, 8,  9,  10, 6,  15, 8,  15, 3,  6,  6,  8,
                                              15, 3, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 3,  15, 15, 8};

    /** @brief Where some bits of a BC6H block belong: to a number (color + 3 * endpoint), from a bit on. */
    struct Field
    {
      u8 number{0};
      u8 shift{0};
      u8 count{0};
      bool is_reversed{false};
    };

    // The fields of all modes, in the order of the file.
    constexpr std::array<Field, 236> FIELDS{
        {{7, 4, 1},        {8, 4, 1},  {11, 4, 1},       {0, 0, 10}, {1, 0, 10},      {2, 0, 10},       {3, 0, 5},
         {10, 4, 1},       {7, 0, 4},  {4, 0, 5},        {11, 0, 1}, {10, 0, 4},      {5, 0, 5},        {11, 1, 1},
         {8, 0, 4},        {6, 0, 5},  {11, 2, 1},       {9, 0, 5},  {11, 3, 1},      {7, 5, 1},        {10, 4, 1},
         {10, 5, 1},       {0, 0, 7},  {11, 0, 1},       {11, 1, 1}, {8, 4, 1},       {1, 0, 7},        {8, 5, 1},
         {11, 2, 1},       {7, 4, 1},  {2, 0, 7},        {11, 3, 1}, {11, 5, 1},      {11, 4, 1},       {3, 0, 6},
         {7, 0, 4},        {4, 0, 6},  {10, 0, 4},       {5, 0, 6},  {8, 0, 4},       {6, 0, 6},        {9, 0, 6},
         {0, 0, 10},       {1, 0, 10}, {2, 0, 10},       {3, 0, 5},  {0, 10, 1},      {7, 0, 4},        {4, 0, 4},
         {1, 10, 1},       {11, 0, 1}, {10, 0, 4},       {5, 0, 4},  {2, 10, 1},      {11, 1, 1},       {8, 0, 4},
         {6, 0, 5},        {11, 2, 1}, {9, 0, 5},        {11, 3, 1}, {0, 0, 10},      {1, 0, 10},       {2, 0, 10},
         {3, 0, 4},        {0, 10, 1}, {10, 4, 1},       {7, 0, 4},  {4, 0, 5},       {1, 10, 1},       {10, 0, 4},
         {5, 0, 4},        {2, 10, 1}, {11, 1, 1},       {8, 0, 4},  {6, 0, 4},       {11, 0, 1},       {11, 2, 1},
         {9, 0, 4},        {7, 4, 1},  {11, 3, 1},       {0, 0, 10}, {1, 0, 10},      {2, 0, 10},       {3, 0, 4},
         {0, 10, 1},       {8, 4, 1},  {7, 0, 4},        {4, 0, 4},  {1, 10, 1},      {11, 0, 1},       {10, 0, 4},
         {5, 0, 5},        {2, 10, 1}, {8, 0, 4},        {6, 0, 4},  {11, 1, 1},      {11, 2, 1},       {9, 0, 4},
         {11, 4, 1},       {11, 3, 1}, {0, 0, 9},        {8, 4, 1},  {1, 0, 9},       {7, 4, 1},        {2, 0, 9},
         {11, 4, 1},       {3, 0, 5},  {10, 4, 1},       {7, 0, 4},  {4, 0, 5},       {11, 0, 1},       {10, 0, 4},
         {5, 0, 5},        {11, 1, 1}, {8, 0, 4},        {6, 0, 5},  {11, 2, 1},      {9, 0, 5},        {11, 3, 1},
         {0, 0, 8},        {10, 4, 1}, {8, 4, 1},        {1, 0, 8},  {11, 2, 1},      {7, 4, 1},        {2, 0, 8},
         {11, 3, 1},       {11, 4, 1}, {3, 0, 6},        {7, 0, 4},  {4, 0, 5},       {11, 0, 1},       {10, 0, 4},
         {5, 0, 5},        {11, 1, 1}, {8, 0, 4},        {6, 0, 6},  {9, 0, 6},       {0, 0, 8},        {11, 0, 1},
         {8, 4, 1},        {1, 0, 8},  {7, 5, 1},        {7, 4, 1},  {2, 0, 8},       {10, 5, 1},       {11, 4, 1},
         {3, 0, 5},        {10, 4, 1}, {7, 0, 4},        {4, 0, 6},  {10, 0, 4},      {5, 0, 5},        {11, 1, 1},
         {8, 0, 4},        {6, 0, 5},  {11, 2, 1},       {9, 0, 5},  {11, 3, 1},      {0, 0, 8},        {11, 1, 1},
         {8, 4, 1},        {1, 0, 8},  {8, 5, 1},        {7, 4, 1},  {2, 0, 8},       {11, 5, 1},       {11, 4, 1},
         {3, 0, 5},        {10, 4, 1}, {7, 0, 4},        {4, 0, 5},  {11, 0, 1},      {10, 0, 4},       {5, 0, 6},
         {8, 0, 4},        {6, 0, 5},  {11, 2, 1},       {9, 0, 5},  {11, 3, 1},      {0, 0, 6},        {10, 4, 1},
         {11, 0, 1},       {11, 1, 1}, {8, 4, 1},        {1, 0, 6},  {7, 5, 1},       {8, 5, 1},        {11, 2, 1},
         {7, 4, 1},        {2, 0, 6},  {10, 5, 1},       {11, 3, 1}, {11, 5, 1},      {11, 4, 1},       {3, 0, 6},
         {7, 0, 4},        {4, 0, 6},  {10, 0, 4},       {5, 0, 6},  {8, 0, 4},       {6, 0, 6},        {9, 0, 6},
         {0, 0, 10},       {1, 0, 10}, {2, 0, 10},       {3, 0, 10}, {4, 0, 10},      {5, 0, 10},       {0, 0, 10},
         {1, 0, 10},       {2, 0, 10}, {3, 0, 9},        {0, 10, 1}, {4, 0, 9},       {1, 10, 1},       {5, 0, 9},
         {2, 10, 1},       {0, 0, 10}, {1, 0, 10},       {2, 0, 10}, {3, 0, 8},       {0, 10, 2, true}, {4, 0, 8},
         {1, 10, 2, true}, {5, 0, 8},  {2, 10, 2, true}, {0, 0, 10}, {1, 0, 10},      {2, 0, 10},       {3, 0, 4},
         {0, 10, 6, true}, {4, 0, 4},  {1, 10, 6, true}, {5, 0, 4},  {2, 10, 6, true}}};
    constexpr std::array<u8, 15> FIELDS_BEGIN{0, 19, 42, 60, 80, 100, 119, 138, 159, 180, 203, 209, 218, 227, 236};
    constexpr std::array<u8, 14> MODE_CODES{0, 1, 2, 6, 10, 14, 18, 22, 26, 30, 3, 7, 11, 15};

    // How far each index is from the first color of a part to the second, in 64ths.
    constexpr std::array<u8, 4> WEIGHTS_2{0, 21, 43, 64};
    constexpr std::array<u8, 8> WEIGHTS_3{0, 9, 18, 27, 37, 46, 55, 64};
    constexpr std::array<u8, 16> WEIGHTS_4{0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

    constexpr auto weight_of(u32 index, u32 bits) -> i32
    {
      AU_EXAMPLE(weight_of(3, 2) == 64);
      AU_EXAMPLE(weight_of(1, 3) == 9);
      AU_EXAMPLE(weight_of(15, 4) == 64);
      return bits == 2 ? WEIGHTS_2[index & 3] : bits == 3 ? WEIGHTS_3[index & 7] : WEIGHTS_4[index & 15];
    }

    constexpr auto mixed(i32 a, i32 b, i32 weight) -> i32
    {
      AU_EXAMPLE(mixed(10, 20, 0) == 10);
      AU_EXAMPLE(mixed(10, 20, 64) == 20);
      return (a * (64 - weight) + b * weight + 32) >> 6;
    }

    using Color = std::array<u8, 4>;

    // ---- BC1 to BC5 ----

    /** @brief Four colors, from two with 5, 6 and 5 bits. */
    auto palette_of(u32 a, u32 b, bool is_always_opaque) -> std::array<Color, 4>
    {
      const std::array<u32, 3> first{a >> 11 & 31, a >> 5 & 63, a & 31};
      const std::array<u32, 3> second{b >> 11 & 31, b >> 5 & 63, b & 31};
      std::array<Color, 4> out{};
      const bool has_four = a > b || is_always_opaque;
      for (usize c = 0; c < 3; ++c)
      {
        const u32 most = c == 1 ? 63 : 31;
        const u32 x = first[c];
        const u32 y = second[c];
        out[0][c] = static_cast<u8>((x * 255 * 2 + most) / (most * 2));
        out[1][c] = static_cast<u8>((y * 255 * 2 + most) / (most * 2));
        out[2][c] = static_cast<u8>(has_four ? ((2 * x + y) * 255 * 2 + most * 3) / (most * 6)
                                             : ((x + y) * 255 + most) / (most * 2));
        out[3][c] = static_cast<u8>(has_four ? ((x + 2 * y) * 255 * 2 + most * 3) / (most * 6) : 0);
      }
      for (Color &color : out)
        color[3] = 255;
      if (!has_four)
        out[3][3] = 0;
      return out;
    }

    auto add_colors(Span<const u8> block, bool is_always_opaque, std::array<Color, 16> &out) -> void
    {
      const u32 ends = read_u32(block, 0);
      const std::array<Color, 4> palette = palette_of(ends & 0xFFFF, ends >> 16, is_always_opaque);
      const u32 indices = read_u32(block, 4);
      for (u32 i = 0; i < 16; ++i)
        out[i] = palette[indices >> (2 * i) & 3];
    }

    /** @brief The 16 numbers of a BC4 block, which is also a half of BC3 and BC5: from 0 to 255, or -127 to 127. */
    auto numbers_of(Span<const u8> block, bool is_signed) -> std::array<f32, 16>
    {
      const u64 bits = read_u64(block, 0);
      const auto end = [is_signed](u64 value) -> i32 {
        const i32 number = static_cast<i32>(value & 0xFF);
        return !is_signed ? number : std::max(number >= 128 ? number - 256 : number, -127);
      };
      const i32 a = end(bits);
      const i32 b = end(bits >> 8);
      const i32 steps = a > b ? 7 : 5;
      std::array<f32, 8> palette{};
      palette[0] = static_cast<f32>(a);
      palette[1] = static_cast<f32>(b);
      for (i32 i = 1; i < steps; ++i)
        palette[static_cast<usize>(i) + 1] = static_cast<f32>(a * (steps - i) + b * i) / static_cast<f32>(steps);
      if (steps == 5)
      {
        palette[6] = is_signed ? -127.0f : 0.0f;
        palette[7] = is_signed ? 127.0f : 255.0f;
      }
      std::array<f32, 16> out{};
      for (u32 i = 0; i < 16; ++i)
        out[i] = palette[static_cast<usize>(bits >> (16 + 3 * i) & 7)];
      return out;
    }

    auto rounded(f32 value) -> u8
    {
      AU_EXAMPLE(rounded(254.5f) == 255);
      AU_EXAMPLE(rounded(0.0f) == 0);
      return static_cast<u8>(std::min(std::max(value, 0.0f), 255.0f) + 0.5f);
    }

    // ---- BC7 ----

    struct Mode7
    {
      u8 parts{1};
      u8 part_bits{0};
      u8 color_bits{0};
      u8 alpha_bits{0};
      u8 extra_bits{0}; ///< 1: a lowest bit for each end. 2: one for both ends of a part.
      u8 index_bits{2};
      u8 second_bits{0}; ///< Of a second index for each pixel, for the alpha.
    };

    constexpr std::array<Mode7, 8> MODES_7{{{3, 4, 4, 0, 1, 3, 0},
                                            {2, 6, 6, 0, 2, 3, 0},
                                            {3, 6, 5, 0, 0, 2, 0},
                                            {2, 6, 7, 0, 1, 2, 0},
                                            {1, 0, 5, 6, 0, 2, 3},
                                            {1, 0, 7, 8, 0, 2, 2},
                                            {1, 0, 7, 7, 1, 4, 0},
                                            {2, 6, 5, 5, 1, 2, 0}}};

    /** @brief A number with fewer bits as one with 8, whose lowest bits repeat the highest. */
    constexpr auto widened(u32 value, u32 bits) -> i32
    {
      AU_EXAMPLE(widened(31, 5) == 255);
      AU_EXAMPLE(widened(0, 5) == 0);
      AU_EXAMPLE(widened(200, 8) == 200);
      AU_EXAMPLE(widened(16, 5) == 132);
      const u32 high = value << (8 - bits);
      return static_cast<i32>(high | high >> bits);
    }

    /** @brief The part of a pixel, and whether its index has one bit less. */
    auto part_of(u32 parts, u32 partition, u32 pixel) -> std::pair<u32, bool>
    {
      AU_EXAMPLE(part_of(1, 0, 0) == std::pair<u32, bool>(0, true));
      AU_EXAMPLE(part_of(1, 0, 5) == std::pair<u32, bool>(0, false));
      AU_EXAMPLE(part_of(2, 0, 15) == std::pair<u32, bool>(1, true));
      if (parts == 1)
        return {0, pixel == 0};
      const u32 place = partition & 63;
      if (parts == 2)
        return {PARTS_OF_2[place] >> (2 * pixel) & 3, pixel == 0 || pixel == SHORT_2[place]};
      return {PARTS_OF_3[place] >> (2 * pixel) & 3,
              pixel == 0 || pixel == SHORT_3[place] || pixel == SHORT_3_LAST[place]};
    }

    auto add_bc7(Span<const u8> block, std::array<Color, 16> &out) -> void
    {
      Bits bits(read_u64(block, 0), read_u64(block, 8));
      usize number = 0;
      while (number < 8 && bits.take(1) == 0)
        ++number;
      if (number == 8)
        return; // Not a mode: nothing, as graphics cards do.
      const Mode7 mode = MODES_7[number];
      const u32 partition = bits.take(mode.part_bits);
      const u32 rotation = mode.second_bits != 0 ? bits.take(2) : 0;
      const bool is_swapped = number == 4 && bits.take(1) != 0;

      const usize count = usize{mode.parts} * 2;
      std::array<std::array<u32, 4>, 6> raw{};
      for (usize c = 0; c < 4; ++c)
        for (usize e = 0; e < count; ++e)
          raw[e][c] = bits.take(c < 3 ? mode.color_bits : mode.alpha_bits);
      std::array<u32, 6> extra{};
      if (mode.extra_bits == 1)
        for (usize e = 0; e < count; ++e)
          extra[e] = bits.take(1);
      if (mode.extra_bits == 2)
        for (usize e = 0; e < count; e += 2)
        {
          extra[e] = bits.take(1);
          extra[e + 1] = extra[e];
        }
      std::array<std::array<i32, 4>, 6> ends{};
      const u32 more = mode.extra_bits != 0 ? 1 : 0;
      for (usize e = 0; e < count; ++e)
        for (usize c = 0; c < 4; ++c)
        {
          const u32 width = c < 3 ? mode.color_bits : mode.alpha_bits;
          ends[e][c] = width == 0 ? 255 : widened(raw[e][c] << more | (more != 0 ? extra[e] : 0), width + more);
        }

      std::array<u32, 16> first{};
      std::array<u32, 16> second{};
      for (u32 i = 0; i < 16; ++i)
        first[i] = bits.take(mode.index_bits - (part_of(mode.parts, partition, i).second ? 1u : 0u));
      if (mode.second_bits != 0)
        for (u32 i = 0; i < 16; ++i)
          second[i] = bits.take(mode.second_bits - (i == 0 ? 1u : 0u));
      for (u32 i = 0; i < 16; ++i)
      {
        const usize part = usize{part_of(mode.parts, partition, i).first} * 2;
        const i32 one = weight_of(first[i], mode.index_bits);
        const i32 other = mode.second_bits != 0 ? weight_of(second[i], mode.second_bits) : one;
        for (usize c = 0; c < 4; ++c)
          out[i][c] = static_cast<u8>(mixed(ends[part][c], ends[part + 1][c], (c == 3) != is_swapped ? other : one));
        if (rotation != 0)
        {
          const u8 alpha = out[i][3];
          out[i][3] = out[i][rotation - 1];
          out[i][rotation - 1] = alpha;
        }
      }
    }

    // ---- BC6H ----

    // How many bits the first end has, and the others for red, green and blue.
    constexpr std::array<std::array<u8, 4>, 14> SIZES_6{{{10, 5, 5, 5},
                                                         {7, 6, 6, 6},
                                                         {11, 5, 4, 4},
                                                         {11, 4, 5, 4},
                                                         {11, 4, 4, 5},
                                                         {9, 5, 5, 5},
                                                         {8, 6, 5, 5},
                                                         {8, 5, 6, 5},
                                                         {8, 5, 5, 6},
                                                         {6, 6, 6, 6},
                                                         {10, 10, 10, 10},
                                                         {11, 9, 9, 9},
                                                         {12, 8, 8, 8},
                                                         {16, 4, 4, 4}}};

    /** @brief The lowest bits of a number as one with a sign. */
    constexpr auto with_sign(i32 value, u32 bits) -> i32
    {
      AU_EXAMPLE(with_sign(15, 4) == -1);
      AU_EXAMPLE(with_sign(7, 4) == 7);
      AU_EXAMPLE(with_sign(0x8000, 16) == -32768);
      const i32 half = 1 << (bits - 1);
      return ((value & (2 * half - 1)) ^ half) - half;
    }

    /** @brief A number of an end with all of its 16 bits. */
    constexpr auto spread(i32 value, u32 bits, bool is_signed) -> i32
    {
      AU_EXAMPLE(spread(0, 10, false) == 0);
      AU_EXAMPLE(spread(1023, 10, false) == 0xFFFF);
      AU_EXAMPLE(spread(511, 10, true) == 0x7FFF);
      AU_EXAMPLE(spread(-511, 10, true) == -0x7FFF);
      if (value == 0 || bits >= 16)
        return value;
      if (!is_signed)
        return bits >= 15 ? value : value == (1 << bits) - 1 ? 0xFFFF : ((value << 16) + 0x8000) >> bits;
      const i32 size = value < 0 ? -value : value;
      const i32 wide = size >= (1 << (bits - 1)) - 1 ? 0x7FFF : ((size << 15) + 0x4000) >> (bits - 1);
      return value < 0 ? -wide : wide;
    }

    auto add_bc6(Span<const u8> block, bool is_signed, std::array<std::array<f32, 4>, 16> &out) -> void
    {
      for (std::array<f32, 4> &pixel : out)
        pixel = {0.0f, 0.0f, 0.0f, 1.0f};
      Bits bits(read_u64(block, 0), read_u64(block, 8));
      u32 code = bits.take(2);
      if (code > 1)
        code |= bits.take(3) << 2;
      usize mode = 0;
      while (mode < MODE_CODES.size() && MODE_CODES[mode] != code)
        ++mode;
      if (mode == MODE_CODES.size())
        return; // Reserved: black, as graphics cards do.

      std::array<i32, 12> ends{};
      for (usize i = FIELDS_BEGIN[mode]; i < FIELDS_BEGIN[mode + 1]; ++i)
      {
        const Field field = FIELDS[i];
        u32 value = bits.take(field.count);
        if (field.is_reversed)
        {
          u32 turned = 0;
          for (u32 k = 0; k < field.count; ++k)
            turned |= (value >> k & 1) << (field.count - 1 - k);
          value = turned;
        }
        ends[field.number] |= static_cast<i32>(value << field.shift);
      }
      const u32 parts = mode < 10 ? 2 : 1;
      const u32 partition = parts == 2 ? bits.take(5) : 0;
      const std::array<u8, 4> sizes = SIZES_6[mode];
      const u32 size = sizes[0];
      const bool is_difference = mode != 9 && mode != 10;
      for (usize c = 0; c < 3; ++c)
      {
        if (is_signed)
          ends[c] = with_sign(ends[c], size);
        for (usize e = 1; e < usize{parts} * 2; ++e)
        {
          i32 value = ends[e * 3 + c];
          if (is_difference || is_signed)
            value = with_sign(value, sizes[c + 1]);
          if (is_difference)
          {
            value = (value + ends[c]) & ((1 << size) - 1);
            if (is_signed)
              value = with_sign(value, size);
          }
          ends[e * 3 + c] = value;
        }
      }
      const u32 index_bits = parts == 2 ? 3 : 4;
      for (u32 i = 0; i < 16; ++i)
      {
        const auto [part, is_short] = part_of(parts, partition, i);
        const i32 weight = weight_of(bits.take(index_bits - (is_short ? 1u : 0u)), index_bits);
        for (usize c = 0; c < 3; ++c)
        {
          const usize first = usize{part} * 6 + c;
          const i32 value =
              mixed(spread(ends[first], size, is_signed), spread(ends[first + 3], size, is_signed), weight);
          const i32 half = is_signed ? ((value < 0 ? -value : value) * 31) >> 5 : (value * 31) >> 6;
          out[i][c] = half_to_float(static_cast<u16>(half | (value < 0 ? 0x8000 : 0)));
        }
      }
    }

    /** @brief Calls @p one for each block with its bytes, and where it starts in the image. */
    template<typename One>
    auto each_block(Span<const u8> bytes, usize size, u32 width, u32 height, const One &one) -> void
    {
      usize at = 0;
      for (u32 y = 0; y < height; y += 4)
        for (u32 x = 0; x < width; x += 4)
        {
          one(bytes.subspan(at, size), x, y);
          at += size;
        }
    }
  } // namespace

  auto read_u64(Span<const u8> bytes, usize at) -> u64
  {
    return u64{read_u32(bytes, at)} | u64{read_u32(bytes, at + 4)} << 32;
  }

  auto half_to_float(u16 half) -> f32
  {
    AU_EXAMPLE(half_to_float(0x3C00) == 1.0f);
    AU_EXAMPLE(half_to_float(0xC000) == -2.0f);
    AU_EXAMPLE(half_to_float(0x0001) == 0x1p-24f);
    AU_EXAMPLE(half_to_float(0x7BFF) == 65504.0f);
    const u32 sign = (u32{half} & 0x8000u) << 16;
    const u32 exponent = u32{half} >> 10 & 31;
    const u32 rest = u32{half} & 1023;
    if (exponent == 0)
    {
      const f32 small = static_cast<f32>(rest) * 0x1p-24f;
      return sign != 0 ? -small : small;
    }
    return std::bit_cast<f32>(sign | (exponent == 31 ? 255u : exponent + 112) << 23 | rest << 13);
  }

  auto decode_blocks(Span<const u8> bytes, Blocks kind, u32 width, u32 height, const Room &room) -> Result<Pixels>
  {
    const bool is_float =
        kind == Blocks::Bc4Signed || kind == Blocks::Bc5Signed || kind == Blocks::Bc6 || kind == Blocks::Bc6Signed;
    AU_TRY(check_size(width, height, is_float ? 16 : 4, room));
    const usize size = kind == Blocks::Bc1 || kind == Blocks::Bc4 || kind == Blocks::Bc4Signed ? 8 : 16;
    const u64 needed = u64{(width + 3) / 4} * ((height + 3) / 4) * size;
    if (bytes.size() < needed)
      return fail(Error::with_status(Status::ParseError, String("the image does not have all of its pixels")));

    Pixels out;
    out.width = width;
    out.height = height;
    const usize count = usize{width} * height * 4;
    if (is_float)
      out.floats.resize(count);
    else
      out.bytes.resize(count);
    each_block(bytes, size, width, height, [&out, kind, width, height, is_float](Span<const u8> block, u32 x, u32 y) {
      std::array<Color, 16> colors{};
      std::array<std::array<f32, 4>, 16> numbers{};
      if (kind == Blocks::Bc1 || kind == Blocks::Bc2 || kind == Blocks::Bc3)
        add_colors(kind == Blocks::Bc1 ? block : block.subspan(8), kind != Blocks::Bc1, colors);
      if (kind == Blocks::Bc2)
        for (u32 i = 0; i < 16; ++i)
          colors[i][3] = static_cast<u8>((read_u64(block, 0) >> (4 * i) & 15) * 17);
      if (kind == Blocks::Bc3)
      {
        const std::array<f32, 16> alpha = numbers_of(block, false);
        for (u32 i = 0; i < 16; ++i)
          colors[i][3] = rounded(alpha[i]);
      }
      if (kind == Blocks::Bc4 || kind == Blocks::Bc5 || kind == Blocks::Bc4Signed || kind == Blocks::Bc5Signed)
      {
        const bool has_two = kind == Blocks::Bc5 || kind == Blocks::Bc5Signed;
        const std::array<f32, 16> red = numbers_of(block, is_float);
        const std::array<f32, 16> green = has_two ? numbers_of(block.subspan(8), is_float) : std::array<f32, 16>{};
        for (u32 i = 0; i < 16; ++i)
        {
          colors[i] = {is_float ? u8{0} : rounded(red[i]), is_float ? u8{0} : rounded(green[i]), 0, 255};
          numbers[i] = {red[i] / 127.0f, green[i] / 127.0f, 0.0f, 1.0f};
        }
      }
      if (kind == Blocks::Bc6 || kind == Blocks::Bc6Signed)
        add_bc6(block, kind == Blocks::Bc6Signed, numbers);
      if (kind == Blocks::Bc7)
        add_bc7(block, colors);
      for (u32 i = 0; i < 16; ++i)
      {
        const u32 column = x + i % 4;
        const u32 row = y + i / 4;
        if (column >= width || row >= height)
          continue;
        const usize at = (usize{row} * width + column) * 4;
        for (usize c = 0; c < 4; ++c)
          if (is_float)
            out.floats[at + c] = numbers[i][c];
          else
            out.bytes[at + c] = colors[i][c];
      }
    });
    return out;
  }
} // namespace impaws::internal::images

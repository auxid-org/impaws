// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// ETC1S: blocks of 4 x 4 pixels with one color in four brightnesses. A file has a list of the colors and a list of the
// patterns, and each block two numbers in them, that are packed well (the format calls this BasisLZ).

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
    auto damaged() -> Error
    {
      return Error::with_status(Status::ParseError, String("the ETC1S image is damaged"));
    }

    /** @brief Bits of any number of bytes, the lowest first. After the last, they are 0. */
    class AU_LIFETIME(data) Stream
    {
  public:
      explicit Stream(Span<const u8> AU_IN(data) bytes) : m_bytes(bytes)
      {
      }

      /** @brief The next bits, at most 24. */
      auto peek(u32 count) -> u32
      {
        AU_REQUIRES(count <= 24);
        while (m_count < count)
        {
          m_bits |= (m_at < m_bytes.size() ? u32{m_bytes[m_at]} : 0u) << m_count;
          m_count += 8;
          ++m_at;
        }
        return m_bits & ((u32{1} << count) - 1);
      }

      auto take(u32 count) -> u32
      {
        AU_REQUIRES(count <= 24);
        const u32 out = peek(count);
        m_bits >>= count;
        m_count -= count;
        return out;
      }

      /** @brief A number in parts of some bits, each with a bit that says whether there are more. */
      auto take_parts(u32 bits) -> u32
      {
        AU_REQUIRES(bits > 0 && bits < 24);
        u32 out = 0;
        for (u32 shift = 0; shift < 32; shift += bits)
        {
          const u32 part = take(bits + 1);
          out |= (part & ((u32{1} << bits) - 1)) << shift;
          if (part >> bits == 0)
            break;
        }
        return out;
      }

  private:
      Span<const u8> AU_IN(data) m_bytes{};
      usize m_at{0};
      u32 m_bits{0};
      u32 m_count{0};
    };

    constexpr u32 MOST_BITS = 16;
    constexpr u32 FAST_BITS = 10;

    /** @brief A code with up to 16 bits for each symbol. */
    struct Codes
    {
      Vec<u32> fast{};                        ///< For the next 10 bits: the symbol * 32 + its bits. 0 for longer codes.
      std::array<u32, MOST_BITS + 1> first{}; ///< The first code of each length.
      std::array<u32, MOST_BITS + 1> count{};
      std::array<u32, MOST_BITS + 1> begin{}; ///< Where the symbols of each length begin.
      Vec<u32> symbols{};
    };

    /** @brief The codes for how many bits each symbol has. No symbols if that is impossible. */
    auto codes_of(Span<const u8> sizes) -> Codes
    {
      Codes out;
      u32 total = 0;
      for (const u8 size : sizes)
        if (size != 0 && size <= MOST_BITS)
        {
          ++out.count[size];
          total += u32{1} << (MOST_BITS - size);
        }
      u32 code = 0;
      for (u32 size = 1; size <= MOST_BITS; ++size)
      {
        out.first[size] = code;
        out.begin[size] = static_cast<u32>(out.symbols.size());
        for (usize s = 0; s < sizes.size(); ++s)
          if (sizes[s] == size)
            out.symbols.push_back(static_cast<u32>(s));
        code = (code + out.count[size]) << 1;
      }
      if (total != u32{1} << MOST_BITS && out.symbols.size() != 1)
      {
        out.symbols.clear();
        return out;
      }
      out.fast.resize(usize{1} << FAST_BITS);
      for (u32 size = 1; size <= FAST_BITS; ++size)
        for (u32 i = 0; i < out.count[size]; ++i)
        {
          u32 turned = 0;
          for (u32 k = 0; k < size; ++k)
            turned |= ((out.first[size] + i) >> k & 1) << (size - 1 - k);
          const u32 value = out.symbols[out.begin[size] + i] * 32 + size;
          for (usize at = turned; at < out.fast.size(); at += usize{1} << size)
            out.fast[at] = value;
        }
      return out;
    }

    constexpr u32 NONE = ~u32{0};

    /** @brief The next symbol, or NONE if there is no such code. */
    auto next_symbol(Stream &stream, const Codes &codes) -> u32
    {
      if (codes.symbols.empty())
        return NONE;
      const u32 fast = codes.fast[stream.peek(FAST_BITS)];
      if (fast != 0)
      {
        stream.take(fast & 31);
        return fast >> 5;
      }
      const u32 bits = stream.peek(MOST_BITS);
      u32 code = 0;
      for (u32 size = 1; size <= MOST_BITS; ++size)
      {
        code = code << 1 | (bits >> (size - 1) & 1);
        if (code >= codes.first[size] && code - codes.first[size] < codes.count[size])
        {
          stream.take(size);
          return codes.symbols[codes.begin[size] + code - codes.first[size]];
        }
      }
      return NONE;
    }

    /** @brief Reads how many bits each symbol has. */
    auto read_codes(Stream &stream) -> Result<Codes>
    {
      constexpr std::array<u8, 21> ORDER{17, 18, 19, 20, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15, 16};
      const usize count = stream.take(14);
      const usize listed = stream.take(5);
      if (count == 0 || listed == 0 || listed > ORDER.size())
        return fail(damaged());
      std::array<u8, 21> first{};
      for (usize i = 0; i < listed; ++i)
        first[ORDER[i]] = static_cast<u8>(stream.take(3));
      const Codes lengths = codes_of(first);
      Vec<u8> sizes;
      while (sizes.size() < count)
      {
        const u32 symbol = next_symbol(stream, lengths);
        if (symbol == NONE)
          return fail(damaged());
        if (symbol <= MOST_BITS)
        {
          sizes.push_back(static_cast<u8>(symbol));
          continue;
        }
        const bool is_zero = symbol < 19;
        if (!is_zero && (sizes.empty() || sizes[sizes.size() - 1] == 0))
          return fail(damaged());
        const u8 size = is_zero ? u8{0} : sizes[sizes.size() - 1];
        const usize times = symbol == 17   ? stream.take(3) + 3
                            : symbol == 18 ? stream.take(7) + 11
                            : symbol == 19 ? stream.take(2) + 3
                                           : stream.take(7) + 7;
        if (times > count - sizes.size())
          return fail(damaged());
        for (usize i = 0; i < times; ++i)
          sizes.push_back(size);
      }
      Codes out = codes_of(sizes);
      if (out.symbols.empty())
        return fail(damaged());
      return out;
    }

    struct Endpoint
    {
      std::array<u8, 3> color{}; ///< With 5 bits.
      u8 brightness{0};
    };

    struct Palettes
    {
      Vec<Endpoint> endpoints{};
      Vec<u32> selectors{}; ///< Which of the four brightnesses each pixel has: 2 bits, the first pixel lowest.
      Codes predictions{};
      Codes differences{};
      Codes patterns{};
      Codes repeats{};
      usize history{0};
    };

    auto read_endpoints(Span<const u8> bytes, usize count) -> Result<Vec<Endpoint>>
    {
      Stream stream(bytes);
      const Codes dark = AU_TRY(read_codes(stream));
      const Codes middle = AU_TRY(read_codes(stream));
      const Codes bright = AU_TRY(read_codes(stream));
      const Codes brightness = AU_TRY(read_codes(stream));
      const bool is_gray = stream.take(1) != 0;
      Vec<Endpoint> out;
      Endpoint last{{16, 16, 16}, 0};
      for (usize i = 0; i < count; ++i)
      {
        const u32 step = next_symbol(stream, brightness);
        if (step == NONE)
          return fail(damaged());
        last.brightness = static_cast<u8>((last.brightness + step) & 7);
        for (usize c = 0; c < (is_gray ? 1u : 3u); ++c)
        {
          const u32 before = last.color[c];
          const u32 more = next_symbol(stream, before <= 9 ? dark : before <= 21 ? middle : bright);
          if (more == NONE)
            return fail(damaged());
          last.color[c] = static_cast<u8>((before + more) & 31);
        }
        if (is_gray)
          last.color = {last.color[0], last.color[0], last.color[0]};
        out.push_back(last);
      }
      return out;
    }

    auto read_selectors(Span<const u8> bytes, usize count) -> Result<Vec<u32>>
    {
      Stream stream(bytes);
      if (stream.take(2) != 0)
        return fail(
            Error::with_status(Status::Unsupported, String("ETC1S images with shared lists are not supported")));
      const bool is_plain = stream.take(1) != 0;
      Codes codes;
      if (!is_plain)
      {
        auto read = read_codes(stream);
        if (read)
          codes = std::move(*read);
        else if (count > 1)
          return fail(damaged());
      }
      Vec<u32> out;
      u32 last = 0;
      for (usize i = 0; i < count; ++i)
      {
        u32 value = 0;
        for (u32 k = 0; k < 4; ++k)
        {
          const u32 byte = is_plain || i == 0 ? stream.take(8) : next_symbol(stream, codes);
          if (byte > 255)
            return fail(damaged());
          value |= byte << (8 * k);
        }
        last = is_plain ? value : last ^ value;
        out.push_back(last);
      }
      return out;
    }

    auto read_palettes(const Slices &slices) -> Result<Palettes>
    {
      const usize first = slices.endpoint_bytes;
      const usize second = slices.selector_bytes;
      const usize third = slices.table_bytes;
      if (slices.endpoints == 0 || slices.selectors == 0 || first > slices.tables.size() ||
          second > slices.tables.size() - first || third > slices.tables.size() - first - second)
        return fail(damaged());
      Palettes out;
      out.endpoints = AU_TRY(read_endpoints(slices.tables.subspan(0, first), slices.endpoints));
      out.selectors = AU_TRY(read_selectors(slices.tables.subspan(first, second), slices.selectors));
      Stream stream(slices.tables.subspan(first + second, third));
      out.predictions = AU_TRY(read_codes(stream));
      out.differences = AU_TRY(read_codes(stream));
      out.patterns = AU_TRY(read_codes(stream));
      out.repeats = AU_TRY(read_codes(stream));
      out.history = stream.take(13);
      if (out.history == 0)
        return fail(damaged());
      return out;
    }

    /** @brief The color that a block has for each of the four numbers of a pattern. */
    auto colors_of(const Endpoint &endpoint) -> std::array<std::array<u8, 3>, 4>
    {
      constexpr std::array<std::array<i32, 2>, 8> STEPS{
          {{2, 8}, {5, 17}, {9, 29}, {13, 42}, {18, 60}, {24, 80}, {33, 106}, {47, 183}}};
      const std::array<i32, 2> steps = STEPS[endpoint.brightness & 7];
      const std::array<i32, 4> added{-steps[1], -steps[0], steps[0], steps[1]};
      std::array<std::array<u8, 3>, 4> out{};
      for (usize i = 0; i < 4; ++i)
        for (usize c = 0; c < 3; ++c)
        {
          const i32 base = endpoint.color[c] << 3 | endpoint.color[c] >> 2;
          out[i][c] = static_cast<u8>(std::min(std::max(base + added[i], 0), 255));
        }
      return out;
    }

    /** @brief The patterns that were used last. The first half has those that were used again. */
    class History
    {
  public:
      explicit History(usize size)
      {
        m_values.resize(size);
        m_next = size / 2;
      }

      [[nodiscard]] auto size() const -> usize
      {
        return m_values.size();
      }

      auto add(u32 value) -> void
      {
        m_values[m_next] = value;
        ++m_next;
        if (m_next == m_values.size())
          m_next = m_values.size() / 2;
      }

      /** @brief A pattern, which moves forward since it is used again. */
      auto use(usize index) -> u32
      {
        const u32 value = m_values[index];
        m_values[index] = m_values[index / 2];
        m_values[index / 2] = value;
        return value;
      }

  private:
      Vec<u32> m_values{};
      usize m_next{0};
    };

    /** @brief Decodes the colors of an image, or its alpha, which is stored as an image of its own. */
    auto add_slice(Span<const u8> bytes, const Palettes &palettes, bool is_alpha, Pixels &out) -> Status
    {
      const u32 columns = (out.width + 3) / 4;
      const u32 rows = (out.height + 3) / 4;
      const u32 patterns = static_cast<u32>(palettes.selectors.size());
      const u32 endpoints = static_cast<u32>(palettes.endpoints.size());
      constexpr u32 SAME_PREDICTION = 256;
      Stream stream(bytes);
      History history(palettes.history);
      Vec<u32> above; // The color of each block of the last row, and what the next row has to know.
      above.resize(columns);
      Vec<u32> later;
      later.resize(columns);
      u32 last_prediction = 0;
      u32 same_predictions = 0;
      u32 same_patterns = 0;
      u32 endpoint = 0;
      for (u32 y = 0; y < rows; ++y)
      {
        u32 before = 0; // The color of the block above and to the left.
        u32 prediction = 0;
        for (u32 x = 0; x < columns; ++x)
        {
          // One symbol tells for 2 x 2 blocks where their colors come from.
          if (x % 2 == 0 && y % 2 == 0)
          {
            if (same_predictions != 0)
              --same_predictions;
            else
            {
              const u32 symbol = next_symbol(stream, palettes.predictions);
              if (symbol > SAME_PREDICTION)
                return Status::ParseError;
              if (symbol == SAME_PREDICTION)
                same_predictions = stream.take_parts(4) + 2;
              else
                last_prediction = symbol;
            }
            prediction = last_prediction;
            later[x] = last_prediction >> 4;
          }
          else if (x % 2 == 0)
            prediction = later[x];
          const u32 source = prediction & 3;
          prediction >>= 2;
          if ((source == 0 && x == 0) || (source == 1 && y == 0) || (source == 2 && (x == 0 || y == 0)))
            return Status::ParseError;
          if (source == 1)
            endpoint = above[x];
          if (source == 2)
            endpoint = before;
          if (source == 3)
          {
            const u32 step = next_symbol(stream, palettes.differences);
            if (step == NONE)
              return Status::ParseError;
            endpoint += step;
            if (endpoint >= endpoints)
              endpoint -= endpoints;
          }
          before = above[x];
          above[x] = endpoint;

          u32 pattern = patterns;
          if (same_patterns != 0)
            --same_patterns;
          else
          {
            pattern = next_symbol(stream, palettes.patterns);
            if (pattern == patterns + history.size())
            {
              const u32 times = next_symbol(stream, palettes.repeats);
              if (times == NONE)
                return Status::ParseError;
              same_patterns = (times == 63 ? stream.take_parts(7) : times) + 2;
              pattern = patterns;
            }
          }
          if (pattern < patterns)
            history.add(pattern);
          else if (pattern - patterns < history.size())
            pattern = history.use(pattern - patterns);
          else
            return Status::ParseError;
          if (endpoint >= endpoints || pattern >= patterns)
            return Status::ParseError;

          const std::array<std::array<u8, 3>, 4> colors = colors_of(palettes.endpoints[endpoint]);
          const u32 selector = palettes.selectors[pattern];
          for (u32 i = 0; i < 16; ++i)
          {
            const u32 column = x * 4 + i % 4;
            const u32 row = y * 4 + i / 4;
            if (column >= out.width || row >= out.height)
              continue;
            const usize at = (usize{row} * out.width + column) * 4;
            const std::array<u8, 3> color = colors[selector >> (2 * i) & 3];
            if (is_alpha)
              out.bytes[at + 3] = color[1];
            else
              for (usize c = 0; c < 3; ++c)
                out.bytes[at + c] = color[c];
          }
        }
      }
      return Status::Ok;
    }
  } // namespace

  auto decode_etc1s(const Slices &slices, u32 width, u32 height, const Room &room) -> Result<Pixels>
  {
    AU_TRY(check_size(width, height, 4, room));
    const Palettes palettes = AU_TRY(read_palettes(slices));
    Pixels out;
    out.width = width;
    out.height = height;
    out.bytes.resize(usize{width} * height * 4);
    for (usize i = 3; i < out.bytes.size(); i += 4)
      out.bytes[i] = 255;
    if (add_slice(slices.color, palettes, false, out) != Status::Ok)
      return fail(damaged());
    if (!slices.alpha.empty() && add_slice(slices.alpha, palettes, true, out) != Status::Ok)
      return fail(damaged());
    return out;
  }
} // namespace impaws::internal::images

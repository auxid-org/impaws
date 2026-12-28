// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// Zstandard, as RFC 8878 describes it. Checksums are skipped, and dictionaries are not supported.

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
    constexpr usize MOST_IN_BLOCK = 128 * 1024;

    auto damaged() -> Error
    {
      return Error::with_status(Status::ParseError, String("the Zstandard data is damaged"));
    }

    /** @brief The place of the highest bit that is set. */
    constexpr auto highest_bit(u32 value) -> u32
    {
      AU_REQUIRES(value != 0);
      AU_EXAMPLE(highest_bit(1) == 0);
      AU_EXAMPLE(highest_bit(255) == 7);
      return static_cast<u32>(std::bit_width(value)) - 1;
    }

    /** @brief Up to 32 bits from a place on. Bits outside of the data are 0. */
    auto bits_at(Span<const u8> bytes, i64 place, u32 count) -> u32
    {
      AU_REQUIRES(count <= 32);
      if (count == 0)
        return 0;
      u64 value = 0;
      const i64 first = place >= 0 ? place / 8 : -((7 - place) / 8);
      for (i64 i = 0; i < 5; ++i)
      {
        const i64 at = first + i;
        if (at >= 0 && at < static_cast<i64>(bytes.size()))
          value |= u64{bytes[static_cast<usize>(at)]} << (8 * i);
      }
      return static_cast<u32>(value >> (place - first * 8) & ((u64{1} << count) - 1));
    }

    /** @brief Bits that are read from the last one back to the first. */
    class AU_LIFETIME(data) BackBits
    {
  public:
      explicit BackBits(Span<const u8> AU_IN(data) bytes) : m_bytes(bytes)
      {
        // The highest bit that is set in the last byte only marks the end.
        if (!bytes.empty() && bytes[bytes.size() - 1] != 0)
          m_left = static_cast<i64>(bytes.size() - 1) * 8 + highest_bit(bytes[bytes.size() - 1]);
      }

      /** @brief How many bits are left. Less than 0 if more were taken than there are. */
      [[nodiscard]] auto left() const -> i64
      {
        return m_left;
      }

      [[nodiscard]] auto peek(u32 count) const -> u32
      {
        AU_REQUIRES(count <= 32);
        return bits_at(m_bytes, m_left - count, count);
      }

      auto skip(u32 count) -> void
      {
        m_left -= count;
      }

      auto take(u32 count) -> u32
      {
        AU_REQUIRES(count <= 32);
        const u32 out = peek(count);
        skip(count);
        return out;
      }

  private:
      Span<const u8> AU_IN(data) m_bytes{};
      i64 m_left{-1};
    };

    // ---- Tables of states (FSE) ----

    struct State
    {
      u8 symbol{0};
      u8 bits{0};
      u16 base{0};
    };

    struct States
    {
      u32 log{0};
      Vec<State> states{};
    };

    /** @brief The table for how often each symbol comes. -1 is "less than once". Empty if the numbers are impossible.
     */
    auto states_of(Span<const i16> counts, u32 log) -> States
    {
      const u32 size = u32{1} << log;
      States out;
      Vec<State> states;
      states.resize(size);
      std::array<u32, 256> next{};
      u32 high = size;
      for (usize s = 0; s < counts.size() && s < next.size(); ++s)
        if (counts[s] == -1)
        {
          if (high == 0)
            return out;
          --high;
          states[high].symbol = static_cast<u8>(s);
          next[s] = 1;
        }
      const u32 step = (size >> 1) + (size >> 3) + 3;
      u32 at = 0;
      for (usize s = 0; s < counts.size() && s < next.size(); ++s)
      {
        if (counts[s] <= 0)
          continue;
        next[s] = static_cast<u32>(counts[s]);
        for (i16 i = 0; i < counts[s]; ++i)
        {
          states[at].symbol = static_cast<u8>(s);
          // There is a free place, since the counts add up to the size.
          for (u32 tries = 0; tries <= size; ++tries)
          {
            at = (at + step) & (size - 1);
            if (at < high)
              break;
          }
          if (at >= high)
            return out;
        }
      }
      if (at != 0)
        return out;
      for (State &state : states)
      {
        const u32 number = next[state.symbol];
        if (number == 0)
          return out;
        ++next[state.symbol];
        const u32 bits = log - std::min(highest_bit(number), log);
        state.bits = static_cast<u8>(bits);
        state.base = static_cast<u16>((number << bits) - size);
      }
      out.log = log;
      out.states = std::move(states);
      return out;
    }

    /** @brief Reads the description of a table, and moves @p at behind it. */
    auto read_states(Span<const u8> bytes, usize &at, u32 most_log, usize most_symbols) -> Result<States>
    {
      i64 place = static_cast<i64>(at) * 8;
      const i64 end = static_cast<i64>(bytes.size()) * 8;
      const u32 log = bits_at(bytes, place, 4) + 5;
      place += 4;
      if (log > most_log)
        return fail(damaged());
      i32 left = 1 << log;
      Vec<i16> counts;
      while (left > 0 && counts.size() < most_symbols && place < end)
      {
        const u32 bits = highest_bit(static_cast<u32>(left) + 1) + 1;
        u32 value = bits_at(bytes, place, bits);
        const u32 low = (u32{1} << (bits - 1)) - 1;
        const u32 limit = (u32{1} << bits) - 1 - (static_cast<u32>(left) + 1);
        place += bits;
        if ((value & low) < limit)
        {
          --place;
          value &= low;
        }
        else if (value > low)
          value -= limit;
        const i32 count = static_cast<i32>(value) - 1;
        left -= count < 0 ? 1 : count;
        counts.push_back(static_cast<i16>(count));
        while (count == 0 && place < end)
        {
          const u32 more = bits_at(bytes, place, 2);
          place += 2;
          for (u32 i = 0; i < more; ++i)
            counts.push_back(i16{0});
          if (more != 3)
            break;
        }
      }
      if (left != 0 || counts.size() > most_symbols || place > end)
        return fail(damaged());
      at = static_cast<usize>((place + 7) / 8);
      States out = states_of(counts, log);
      if (out.states.empty())
        return fail(damaged());
      return out;
    }

    // ---- Literals, with codes of 1 to 11 bits (Huffman) ----

    struct Codes
    {
      u32 most_bits{0};
      Vec<std::array<u8, 2>> of{}; ///< For all of the next bits: the symbol, and how many of the bits it has.
    };

    /** @brief The codes for the weights of all symbols but the last, whose weight follows from them. */
    auto codes_of(Vec<u8> weights) -> Result<Codes>
    {
      u32 sum = 0;
      for (const u8 weight : weights)
      {
        if (weight > 11)
          return fail(damaged());
        sum += weight == 0 ? 0 : u32{1} << (weight - 1);
      }
      if (sum == 0 || sum >= (1 << 11) || weights.size() > 255)
        return fail(damaged());
      const u32 most = highest_bit(sum) + 1;
      const u32 left = (u32{1} << most) - sum;
      if (!std::has_single_bit(left))
        return fail(damaged());
      weights.push_back(static_cast<u8>(highest_bit(left) + 1));

      Codes out;
      out.most_bits = most;
      // The symbols with the longest codes come first.
      for (u32 weight = 1; weight <= most; ++weight)
        for (usize s = 0; s < weights.size(); ++s)
          if (weights[s] == weight)
            for (u32 i = 0; i < u32{1} << (weight - 1); ++i)
              out.of.push_back({static_cast<u8>(s), static_cast<u8>(most + 1 - weight)});
      if (out.of.size() != usize{1} << most)
        return fail(damaged());
      return out;
    }

    auto read_codes(Span<const u8> bytes, usize &at) -> Result<Codes>
    {
      if (at >= bytes.size())
        return fail(damaged());
      const usize kind = bytes[at];
      ++at;
      Vec<u8> weights;
      if (kind >= 128)
      {
        const usize count = kind - 127;
        if (bytes.size() - at < (count + 1) / 2)
          return fail(damaged());
        for (usize i = 0; i < count; ++i)
          weights.push_back(static_cast<u8>(i % 2 == 0 ? bytes[at + i / 2] >> 4 : bytes[at + i / 2] & 15));
        at += (count + 1) / 2;
        return codes_of(std::move(weights));
      }
      if (bytes.size() - at < kind)
        return fail(damaged());
      const Span<const u8> part = bytes.subspan(at, kind);
      at += kind;
      usize begin = 0;
      const States table = AU_TRY(read_states(part, begin, 6, 256));
      BackBits bits(part.subspan(begin));
      if (bits.left() < 0)
        return fail(damaged());
      std::array<u32, 2> state{};
      state[0] = bits.take(table.log);
      state[1] = bits.take(table.log);
      // Two states take turns, until there are no bits left for the next one.
      for (usize turn = 0; weights.size() < 255; turn ^= 1)
      {
        const State now = table.states[state[turn]];
        weights.push_back(now.symbol);
        state[turn] = now.base + bits.take(now.bits);
        if (bits.left() < 0)
        {
          weights.push_back(table.states[state[turn ^ 1]].symbol);
          return codes_of(std::move(weights));
        }
      }
      return fail(damaged());
    }

    auto add_literals(Span<const u8> bytes, const Codes &codes, usize count, Vec<u8> &out) -> Status
    {
      BackBits bits(bytes);
      for (usize i = 0; i < count; ++i)
      {
        if (bits.left() <= 0)
          return Status::ParseError;
        const std::array<u8, 2> code = codes.of[bits.peek(codes.most_bits)];
        out.push_back(code[0]);
        bits.skip(code[1]);
      }
      return bits.left() == 0 ? Status::Ok : Status::ParseError;
    }

    // ---- Blocks ----

    /** @brief What later blocks of a frame can use again. */
    struct Memory
    {
      Codes codes{};
      std::array<States, 3> tables{}; ///< For how many literals, how far back, and how many bytes to repeat.
      std::array<usize, 3> offsets{1, 4, 8};
    };

    auto read_literals(Span<const u8> bytes, usize &at, Codes &codes) -> Result<Vec<u8>>
    {
      if (bytes.empty())
        return fail(damaged());
      const u32 kind = bytes[0] & 3u;
      const u32 form = bytes[0] >> 2 & 3u;
      Vec<u8> out;
      if (kind < 2)
      {
        const usize header = form == 1 ? 2 : form == 3 ? 3 : 1;
        const usize count = header == 1 ? bytes[0] >> 3 : bits_at(bytes, 4, header == 2 ? 12 : 20);
        const usize size = kind == 0 ? count : 1;
        if (count > MOST_IN_BLOCK || bytes.size() < header + size)
          return fail(damaged());
        for (usize i = 0; i < count; ++i)
          out.push_back(bytes[header + (kind == 0 ? i : 0)]);
        at = header + size;
        return out;
      }
      const usize header = form < 2 ? 3 : form == 2 ? 4 : 5;
      const u32 width = form < 2 ? 10 : form == 2 ? 14 : 18;
      const usize count = bits_at(bytes, 4, width);
      const usize size = bits_at(bytes, 4 + i64{width}, width);
      if (count > MOST_IN_BLOCK || bytes.size() < header || bytes.size() - header < size)
        return fail(damaged());
      const Span<const u8> part = bytes.subspan(header, size);
      at = header + size;
      usize begin = 0;
      if (kind == 2)
        codes = AU_TRY(read_codes(part, begin));
      if (codes.of.empty())
        return fail(damaged());
      const Span<const u8> streams = part.subspan(begin);
      if (form == 0)
      {
        if (add_literals(streams, codes, count, out) != Status::Ok)
          return fail(damaged());
        return out;
      }
      if (streams.size() < 6)
        return fail(damaged());
      usize from = 6;
      const usize each = (count + 3) / 4;
      for (usize i = 0; i < 4; ++i)
      {
        const usize length = i < 3 ? bits_at(streams, static_cast<i64>(i) * 16, 16) : streams.size() - from;
        if (streams.size() - from < length || count < each * 3)
          return fail(damaged());
        if (add_literals(streams.subspan(from, length), codes, i < 3 ? each : count - each * 3, out) != Status::Ok)
          return fail(damaged());
        from += length;
      }
      return out;
    }

    constexpr std::array<i16, 36> USUAL_LITERALS{4, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1,  1,  2,  2,
                                                 2, 2, 2, 2, 2, 2, 2, 3, 2, 1, 1, 1, 1, 1, -1, -1, -1, -1};
    constexpr std::array<i16, 29> USUAL_OFFSETS{1, 1, 1, 1, 1, 1, 2, 2, 2, 1,  1,  1,  1,  1, 1,
                                                1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1};
    constexpr std::array<i16, 53> USUAL_LENGTHS{1, 4, 3, 2, 2, 2, 2, 2, 2, 1, 1,  1,  1,  1,  1,  1,  1, 1,
                                                1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,  1,  1,  1,  1,  1,  1, 1,
                                                1, 1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1, -1, -1};
    constexpr std::array<u32, 36> LITERALS_FROM{0,  1,  2,   3,   4,   5,    6,    7,    8,    9,     10,    11,
                                                12, 13, 14,  15,  16,  18,   20,   22,   24,   28,    32,    40,
                                                48, 64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384, 32768, 65536};
    constexpr std::array<u8, 36> LITERALS_BITS{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,  0,  0,  0,  0,  1,  1,
                                               1, 1, 2, 2, 3, 3, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    constexpr std::array<u32, 53> LENGTHS_FROM{
        3,  4,  5,  6,  7,  8,  9,  10,  11,  12,  13,   14,   15,   16,   17,    18,    19,   20,
        21, 22, 23, 24, 25, 26, 27, 28,  29,  30,  31,   32,   33,   34,   35,    37,    39,   41,
        43, 47, 51, 59, 67, 83, 99, 131, 259, 515, 1027, 2051, 4099, 8195, 16387, 32771, 65539};
    constexpr std::array<u8, 53> LENGTHS_BITS{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,  0,  0,  0,  0,  0,  0, 0,
                                              0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,  0,  0,  0,  1,  1,  1, 1,
                                              2, 2, 3, 3, 4, 4, 5, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

    /** @brief Reads the table of one of the three kinds of numbers. */
    auto read_table(Span<const u8> bytes, usize &at, u32 mode, usize kind, States &table) -> Status
    {
      constexpr std::array<u32, 3> LOGS{9, 8, 9};
      constexpr std::array<usize, 3> SYMBOLS{36, 32, 53};
      if (mode == 0)
        table = kind == 0   ? states_of(USUAL_LITERALS, 6)
                : kind == 1 ? states_of(USUAL_OFFSETS, 5)
                            : states_of(USUAL_LENGTHS, 6);
      if (mode == 1)
      {
        if (at >= bytes.size() || bytes[at] >= SYMBOLS[kind])
          return Status::ParseError;
        States one;
        one.states.push_back(State{bytes[at], 0, 0});
        table = std::move(one);
        ++at;
      }
      if (mode == 2)
      {
        auto read = read_states(bytes, at, LOGS[kind], SYMBOLS[kind]);
        if (!read)
          return Status::ParseError;
        table = std::move(*read);
      }
      return table.states.empty() ? Status::ParseError : Status::Ok;
    }

    /** @brief How far back to copy from. The last three distances have the numbers 1 to 3. */
    auto offset_of(usize number, bool has_literals, std::array<usize, 3> &last) -> usize
    {
      if (number > 3)
      {
        last = {number - 3, last[0], last[1]};
        return last[0];
      }
      const usize which = has_literals ? number : number + 1;
      if (which == 2)
        last = {last[1], last[0], last[2]};
      if (which == 3)
        last = {last[2], last[0], last[1]};
      if (which == 4)
        last = {last[0] - 1, last[0], last[1]};
      return last[0];
    }

    auto unpack_block(Span<const u8> bytes, usize most, Memory &memory, usize frame, Vec<u8> &out) -> Status
    {
      usize at = 0;
      const auto literals = read_literals(bytes, at, memory.codes);
      if (!literals || at >= bytes.size())
        return Status::ParseError;
      usize count = bytes[at];
      ++at;
      if (count >= 128)
      {
        const usize more = count == 255 ? 2 : 1;
        if (bytes.size() - at < more)
          return Status::ParseError;
        count = more == 2 ? usize{bytes[at]} + usize{bytes[at + 1]} * 256 + 0x7F00 : (count - 128) * 256 + bytes[at];
        at += more;
      }
      usize used = 0;
      if (count != 0)
      {
        if (at >= bytes.size())
          return Status::ParseError;
        const u32 modes = bytes[at];
        ++at;
        for (usize kind = 0; kind < 3; ++kind)
          if (read_table(bytes, at, modes >> (6 - 2 * kind) & 3, kind, memory.tables[kind]) != Status::Ok)
            return Status::ParseError;
        BackBits bits(bytes.subspan(std::min(at, bytes.size())));
        std::array<u32, 3> state{};
        for (usize kind = 0; kind < 3; ++kind)
          state[kind] = bits.take(memory.tables[kind].log);
        for (usize i = 0; i < count; ++i)
        {
          if (bits.left() < 0)
            return Status::ParseError;
          const State literal = memory.tables[0].states[state[0]];
          const State offset = memory.tables[1].states[state[1]];
          const State length = memory.tables[2].states[state[2]];
          const usize number = (usize{1} << offset.symbol) + bits.take(offset.symbol);
          const usize copied = LENGTHS_FROM[length.symbol] + bits.take(LENGTHS_BITS[length.symbol]);
          const usize fresh = LITERALS_FROM[literal.symbol] + bits.take(LITERALS_BITS[literal.symbol]);
          if (i + 1 < count)
          {
            state[0] = literal.base + bits.take(literal.bits);
            state[2] = length.base + bits.take(length.bits);
            state[1] = offset.base + bits.take(offset.bits);
          }
          if (fresh > literals->size() - used || out.size() > most || fresh + copied > most - out.size())
            return Status::ParseError;
          for (usize k = 0; k < fresh; ++k)
            out.push_back((*literals)[used + k]);
          used += fresh;
          const usize back = offset_of(number, fresh != 0, memory.offsets);
          if (back == 0 || back > out.size() - frame)
            return Status::ParseError;
          for (usize k = 0; k < copied; ++k)
          {
            const u8 byte = out[out.size() - back];
            out.push_back(byte);
          }
        }
        if (bits.left() != 0)
          return Status::ParseError;
      }
      if (out.size() > most || literals->size() - used > most - out.size())
        return Status::ParseError;
      for (usize k = used; k < literals->size(); ++k)
        out.push_back((*literals)[k]);
      return Status::Ok;
    }

    /** @brief Unpacks one frame, and moves @p at behind it. */
    auto unpack_frame(Span<const u8> bytes, usize &at, usize most, Vec<u8> &out) -> Status
    {
      if (at >= bytes.size())
        return Status::ParseError;
      const u32 flags = bytes[at];
      const bool is_single = (flags & 0x20) != 0;
      constexpr std::array<usize, 4> NAMES{0, 1, 2, 4};
      constexpr std::array<usize, 4> SIZES{0, 2, 4, 8};
      const usize name = NAMES[flags & 3];
      const usize size = flags >> 6 == 0 && is_single ? 1 : SIZES[flags >> 6];
      const usize header = 1 + (is_single ? 0u : 1u) + name + size;
      if ((flags & 8) != 0 || bytes.size() - at < header)
        return Status::ParseError;
      for (usize i = 0; i < name; ++i)
        if (bytes[at + (is_single ? 1 : 2) + i] != 0)
          return Status::ParseError; // It needs a dictionary.
      at += header;

      Memory memory;
      const usize frame = out.size();
      for (bool is_last = false; !is_last;)
      {
        if (bytes.size() - at < 3)
          return Status::ParseError;
        const u32 block = bits_at(bytes, static_cast<i64>(at) * 8, 24);
        at += 3;
        is_last = (block & 1) != 0;
        const u32 kind = block >> 1 & 3;
        const usize length = block >> 3;
        const usize stored = kind == 1 ? 1 : length;
        if (kind == 3 || length > MOST_IN_BLOCK || bytes.size() - at < stored)
          return Status::ParseError;
        if (kind == 2)
        {
          if (unpack_block(bytes.subspan(at, stored), most, memory, frame, out) != Status::Ok)
            return Status::ParseError;
        }
        else
        {
          if (length > most - out.size())
            return Status::ParseError;
          for (usize i = 0; i < length; ++i)
            out.push_back(bytes[at + (kind == 0 ? i : 0)]);
        }
        at += stored;
      }
      const usize check = (flags & 4) != 0 ? 4 : 0;
      if (bytes.size() - at < check)
        return Status::ParseError;
      at += check;
      return Status::Ok;
    }
  } // namespace

  auto unpack_zstd(Span<const u8> bytes, usize size) -> Result<Vec<u8>>
  {
    Vec<u8> out;
    usize at = 0;
    while (at < bytes.size())
    {
      if (bytes.size() - at < 8)
        return fail(damaged());
      const u32 magic = read_u32(bytes, at);
      at += 4;
      if (magic >> 4 == 0x184D2A5)
      {
        const usize skipped = read_u32(bytes, at);
        at += 4;
        if (bytes.size() - at < skipped)
          return fail(damaged());
        at += skipped;
        continue;
      }
      if (magic != 0xFD2FB528 || unpack_frame(bytes, at, size, out) != Status::Ok)
        return fail(damaged());
    }
    if (out.size() != size)
      return fail(damaged());
    return out;
  }
} // namespace impaws::internal::images

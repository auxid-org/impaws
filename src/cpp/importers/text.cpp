// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// Text that stands for other text or bytes, as in JSON and URIs, and what kind of image something is.

module;

#include <auxid/macros.hpp>

#include <array>
#include <utility>

module impaws.importers;

namespace impw::internal
{
  namespace
  {
    constexpr u32 REPLACEMENT = 0xFFFDu; ///< What stands for something that isn't a character.

    auto hex_digit(char c) -> Option<u32>
    {
      AU_EXAMPLE(hex_digit('f').value_or(0) == 15);
      AU_EXAMPLE(!hex_digit('g').has_value());
      if (c >= '0' && c <= '9')
        return static_cast<u32>(c - '0');
      if (c >= 'a' && c <= 'f')
        return static_cast<u32>(c - 'a') + 10;
      if (c >= 'A' && c <= 'F')
        return static_cast<u32>(c - 'A') + 10;
      return nullopt;
    }

    /** @brief The number that @p count hexadecimal digits at @p at stand for. */
    auto read_hex(StringView text, usize at, usize count) -> Option<u32>
    {
      AU_EXAMPLE(read_hex("x00e9", 1, 4).value_or(0) == 0xE9);
      AU_EXAMPLE(!read_hex("12", 0, 4).has_value());
      if (at > text.size() || text.size() - at < count || count > 8)
        return nullopt;
      u32 out = 0;
      for (usize i = 0; i < count; ++i)
      {
        const auto digit = hex_digit(text[at + i]);
        if (!digit)
          return nullopt;
        out = out << 4 | *digit;
      }
      return out;
    }

    auto append_utf8(String &out, u32 code) -> void
    {
      if (code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF) || code == 0)
        code = REPLACEMENT;
      if (code < 0x80)
      {
        out.push_back(static_cast<char>(code));
        return;
      }
      if (code < 0x800)
        out.push_back(static_cast<char>(0xC0 | code >> 6));
      else
      {
        if (code < 0x10000)
          out.push_back(static_cast<char>(0xE0 | code >> 12));
        else
        {
          out.push_back(static_cast<char>(0xF0 | code >> 18));
          out.push_back(static_cast<char>(0x80 | (code >> 12 & 0x3F)));
        }
        out.push_back(static_cast<char>(0x80 | (code >> 6 & 0x3F)));
      }
      out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    }

    auto base64_digit(char c) -> Option<u32>
    {
      AU_EXAMPLE(base64_digit('/').value_or(0) == 63);
      AU_EXAMPLE(!base64_digit('=').has_value());
      if (c >= 'A' && c <= 'Z')
        return static_cast<u32>(c - 'A');
      if (c >= 'a' && c <= 'z')
        return static_cast<u32>(c - 'a') + 26;
      if (c >= '0' && c <= '9')
        return static_cast<u32>(c - '0') + 52;
      if (c == '+')
        return 62u;
      if (c == '/')
        return 63u;
      return nullopt;
    }
  } // namespace

  auto unescape_json(StringView text) -> String
  {
    AU_EXAMPLE(unescape_json("a\\/b\\n") == "a/b\n");
    AU_EXAMPLE(unescape_json("\\u00e9") == "\xC3\xA9");
    AU_EXAMPLE(unescape_json("\\ud83d\\ude00") == "\xF0\x9F\x98\x80");
    AU_EXAMPLE(unescape_json("\\ud83dx") == "\xEF\xBF\xBDx");
    AU_EXAMPLE(unescape_json("a\\") == "a\xEF\xBF\xBD");
    String out;
    usize at = 0;
    while (at < text.size())
    {
      const char c = text[at++];
      if (c != '\\')
      {
        out.push_back(c);
        continue;
      }
      const char kind = at < text.size() ? text[at++] : '\0';
      if (kind == '"' || kind == '\\' || kind == '/')
        out.push_back(kind);
      else if (kind == 'n')
        out.push_back('\n');
      else if (kind == 't')
        out.push_back('\t');
      else if (kind == 'r')
        out.push_back('\r');
      else if (kind == 'b')
        out.push_back('\b');
      else if (kind == 'f')
        out.push_back('\f');
      else if (kind == 'u')
      {
        const auto first = read_hex(text, at, 4);
        if (first)
          at += 4;
        u32 code = first.value_or(REPLACEMENT);
        // Characters above U+FFFF are two escapes.
        if (code >= 0xD800 && code < 0xDC00 && text.substr(at).starts_with("\\u"))
        {
          const u32 second = read_hex(text, at + 2, 4).value_or(0);
          if (second >= 0xDC00 && second < 0xE000)
          {
            code = 0x10000 + ((code - 0xD800) << 10) + (second - 0xDC00);
            at += 6;
          }
        }
        append_utf8(out, code);
      }
      else
        append_utf8(out, REPLACEMENT);
    }
    return out;
  }

  auto unescape_uri(StringView text) -> String
  {
    AU_EXAMPLE(unescape_uri("my%20wood.png") == "my wood.png");
    AU_EXAMPLE(unescape_uri("50%.png") == "50%.png");
    String out;
    usize at = 0;
    while (at < text.size())
    {
      const auto code = text[at] == '%' ? read_hex(text, at + 1, 2) : Option<u32>();
      out.push_back(code.has_value() ? static_cast<char>(*code) : text[at]);
      at += code.has_value() ? 3 : 1;
    }
    return out;
  }

  auto decode_base64(StringView text) -> Option<Vec<u8>>
  {
    AU_EXAMPLE(decode_base64("AQID").value_or(Vec<u8>()).size() == 3);
    AU_EXAMPLE(decode_base64("AQI=").value_or(Vec<u8>()).size() == 2);
    AU_EXAMPLE(decode_base64("AQ").value_or(Vec<u8>()).size() == 1);
    AU_EXAMPLE(!decode_base64("AQ!D").has_value());
    AU_EXAMPLE(!decode_base64("AQIDA").has_value());
    for (u32 i = 0; i < 2 && text.ends_with("="); ++i)
      text = text.substr(0, text.size() - 1);
    if (text.size() % 4 == 1)
      return nullopt;
    Vec<u8> out;
    out.reserve(text.size() / 4 * 3 + 2);
    u32 bits = 0;
    u32 count = 0;
    for (const char c : text)
    {
      const auto digit = base64_digit(c);
      if (!digit)
        return nullopt;
      bits = (bits << 6 | *digit) & 0xFFFF;
      count += 6;
      if (count >= 8)
      {
        count -= 8;
        out.push_back(static_cast<u8>(bits >> count & 0xFF));
      }
    }
    return out;
  }

  auto encoding_of(StringView path) -> EImageEncoding
  {
    AU_EXAMPLE(encoding_of("a.b/c.JPG") == EImageEncoding::Jpeg);
    AU_EXAMPLE(encoding_of("png") == EImageEncoding::Unknown);
    const auto ends = [path](StringView lower) -> bool {
      if (path.size() < lower.size())
        return false;
      const StringView end = path.substr(path.size() - lower.size());
      for (usize i = 0; i < lower.size(); ++i)
        if ((end[i] >= 'A' && end[i] <= 'Z' ? static_cast<char>(end[i] - 'A' + 'a') : end[i]) != lower[i])
          return false;
      return true;
    };
    if (ends(".png"))
      return EImageEncoding::Png;
    if (ends(".jpg") || ends(".jpeg"))
      return EImageEncoding::Jpeg;
    if (ends(".ktx2"))
      return EImageEncoding::Ktx2;
    if (ends(".dds"))
      return EImageEncoding::Dds;
    if (ends(".webp"))
      return EImageEncoding::Webp;
    return EImageEncoding::Unknown;
  }

  auto encoding_of(Span<const u8> bytes) -> EImageEncoding
  {
    const StringView text = text_of(bytes);
    if (text.starts_with("\x89PNG\r\n\x1A\n"))
      return EImageEncoding::Png;
    if (text.starts_with("\xFF\xD8\xFF"))
      return EImageEncoding::Jpeg;
    if (text.starts_with("\xABKTX 20\xBB\r\n\x1A\n"))
      return EImageEncoding::Ktx2;
    if (text.starts_with("DDS "))
      return EImageEncoding::Dds;
    if (text.starts_with("RIFF") && text.size() >= 12 && text.substr(8, 4) == "WEBP")
      return EImageEncoding::Webp;
    return EImageEncoding::Unknown;
  }
} // namespace impw::internal

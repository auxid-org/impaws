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

#include <algorithm>
#include <cmath>
#include <utility>

module impaws.exporters;

namespace impaws::internal::exporters
{
  namespace
  {
    auto quoted(StringView text) -> String
    {
      AU_EXAMPLE(quoted("a\"b\\") == "\"a\\\"b\\\\\"");
      AU_EXAMPLE(quoted("\n") == "\"\\u000a\"");
      constexpr StringView DIGITS = "0123456789abcdef";
      String out("\"");
      for (const char c : text)
      {
        const u8 byte = static_cast<u8>(c);
        if (byte < 0x20)
        {
          out.append("\\u00");
          out.push_back(DIGITS[byte >> 4]);
          out.push_back(DIGITS[byte & 15]);
          continue;
        }
        if (c == '"' || c == '\\')
          out.push_back('\\');
        out.push_back(c);
      }
      out.push_back('"');
      return out;
    }

    auto is_digit(char c) -> bool
    {
      return c >= '0' && c <= '9';
    }

    /** @brief Goes through a text that may be JSON. */
    class AU_LIFETIME(text) Reader
    {
  public:
      explicit Reader(StringView AU_IN(text) text) : m_text(text)
      {
      }

      /** @brief The next character that is not a space, or 0 at the end. */
      auto peek() -> char
      {
        while (m_at < m_text.size() &&
               (m_text[m_at] == ' ' || m_text[m_at] == '\t' || m_text[m_at] == '\n' || m_text[m_at] == '\r'))
          ++m_at;
        return here();
      }

      auto take(char c) -> bool
      {
        if (peek() != c || m_at >= m_text.size())
          return false;
        ++m_at;
        return true;
      }

      [[nodiscard]] auto is_at_end() const -> bool
      {
        return m_at >= m_text.size();
      }

      auto string() -> bool
      {
        if (!take('"'))
          return false;
        while (m_at < m_text.size())
        {
          const char c = m_text[m_at++];
          if (c == '"')
            return true;
          if (static_cast<u8>(c) < 0x20)
            return false;
          if (c != '\\')
            continue;
          const char kind = here();
          ++m_at;
          if (kind == 'u')
          {
            for (u32 i = 0; i < 4; ++i, ++m_at)
              if (!is_digit(here()) && !(here() >= 'a' && here() <= 'f') && !(here() >= 'A' && here() <= 'F'))
                return false;
          }
          else if (kind == '\0' || !StringView("\"\\/bfnrt").contains(kind))
            return false;
        }
        return false;
      }

      /** @brief A string, a number, true, false or null. */
      auto simple() -> bool
      {
        const char c = peek();
        if (c == '"')
          return string();
        for (const StringView word : {StringView("true"), StringView("false"), StringView("null")})
          if (m_text.substr(m_at).starts_with(word))
          {
            m_at += word.size();
            return true;
          }
        if (c == '-')
          ++m_at;
        if (here() == '0')
          ++m_at;
        else if (!digits())
          return false;
        if (here() == '.')
        {
          ++m_at;
          if (!digits())
            return false;
        }
        if (here() == 'e' || here() == 'E')
        {
          ++m_at;
          if (here() == '+' || here() == '-')
            ++m_at;
          return digits();
        }
        return true;
      }

  private:
      [[nodiscard]] auto here() const -> char
      {
        return m_at < m_text.size() ? m_text[m_at] : '\0';
      }

      auto digits() -> bool
      {
        const usize start = m_at;
        while (is_digit(here()))
          ++m_at;
        return m_at > start;
      }

      StringView AU_IN(text) m_text;
      usize m_at{0};
    };
  } // namespace

  auto Json::separate() -> void
  {
    if (!m_is_first)
      m_text.push_back(',');
    m_is_first = false;
  }

  auto Json::begin(char bracket) -> void
  {
    separate();
    m_text.push_back(bracket);
    m_is_first = true;
  }

  auto Json::end(char bracket) -> void
  {
    m_text.push_back(bracket);
    m_is_first = false;
  }

  auto Json::key(StringView name) -> void
  {
    separate();
    m_text.append(quoted(name));
    m_text.push_back(':');
    m_is_first = true;
  }

  auto Json::text(StringView value) -> void
  {
    separate();
    m_text.append(quoted(value));
  }

  auto Json::number(f32 value) -> void
  {
    separate();
    // JSON has no way to write the others.
    m_text.append(std::isfinite(value) ? String::format("{}", value) : String("0"));
  }

  auto Json::number(f64 value) -> void
  {
    separate();
    m_text.append(std::isfinite(value) ? String::format("{}", value) : String("0"));
  }

  auto Json::integer(i64 value) -> void
  {
    separate();
    m_text.append(String::format("{}", value));
  }

  auto Json::truth(bool value) -> void
  {
    separate();
    m_text.append(value ? "true" : "false");
  }

  auto Json::raw(StringView json) -> void
  {
    separate();
    m_text.append(json);
  }

  auto is_json(StringView text) -> bool
  {
    AU_EXAMPLE(is_json("{\"a\": [1, -2.5e3, true, {}], \"b\": null}"));
    AU_EXAMPLE(is_json(" \"text\" "));
    AU_EXAMPLE(!is_json("{\"a\": 1"));
    AU_EXAMPLE(!is_json("{a: 1}"));
    AU_EXAMPLE(!is_json("[1, ]"));
    AU_EXAMPLE(!is_json("1 2"));
    AU_EXAMPLE(!is_json(""));
    Reader in(text);
    Vec<char> open;
    bool wants_value = true;
    while (true)
    {
      if (wants_value)
      {
        if (in.take('{'))
        {
          open.push_back('}');
          if (in.take('}'))
          {
            open.pop_back();
            wants_value = false;
          }
          else if (!in.string() || !in.take(':'))
            return false;
          continue;
        }
        if (in.take('['))
        {
          open.push_back(']');
          if (in.take(']'))
          {
            open.pop_back();
            wants_value = false;
          }
          continue;
        }
        if (!in.simple())
          return false;
        wants_value = false;
        continue;
      }
      if (open.empty())
        return in.peek() == '\0' && in.is_at_end();
      const char closing = open[open.size() - 1];
      if (in.take(closing))
        open.pop_back();
      else if (!in.take(',') || (closing == '}' && (!in.string() || !in.take(':'))))
        return false;
      else
        wants_value = true;
    }
  }

  auto escape_uri(StringView path) -> String
  {
    AU_EXAMPLE(escape_uri("tex/my wood.png") == "tex/my%20wood.png");
    AU_EXAMPLE(escape_uri("50%.png") == "50%25.png");
    constexpr StringView DIGITS = "0123456789ABCDEF";
    String out;
    for (const char c : path)
    {
      const u8 byte = static_cast<u8>(c);
      if (is_digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '/' || c == '-' || c == '_' ||
          c == '.' || c == '~')
      {
        out.push_back(c);
        continue;
      }
      out.push_back('%');
      out.push_back(DIGITS[byte >> 4]);
      out.push_back(DIGITS[byte & 15]);
    }
    return out;
  }

  auto encode_base64(Span<const u8> bytes) -> String
  {
    AU_EXAMPLE(encode_base64(Vec<u8>{77, 97, 110}) == "TWFu");
    AU_EXAMPLE(encode_base64(Vec<u8>{77}) == "TQ==");
    constexpr StringView DIGITS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    String out;
    for (usize i = 0; i < bytes.size(); i += 3)
    {
      const u32 b = i + 1 < bytes.size() ? bytes[i + 1] : 0u;
      const u32 c = i + 2 < bytes.size() ? bytes[i + 2] : 0u;
      const u32 all = u32{bytes[i]} << 16 | b << 8 | c;
      out.push_back(DIGITS[all >> 18 & 63]);
      out.push_back(DIGITS[all >> 12 & 63]);
      out.push_back(i + 1 < bytes.size() ? DIGITS[all >> 6 & 63] : '=');
      out.push_back(i + 2 < bytes.size() ? DIGITS[all & 63] : '=');
    }
    return out;
  }

  auto plain_name(StringView name, bool is_word) -> String
  {
    AU_EXAMPLE(plain_name(" a\nb c ", false) == "a_b c");
    AU_EXAMPLE(plain_name("a b", true) == "a_b");
    const StringView text = name.trim();
    String out;
    for (const char c : text)
      out.push_back(static_cast<u8>(c) < 0x20 || c == 0x7F || (is_word && c == ' ') ? '_' : c);
    return out;
  }

  auto Names::unique(const String &name) -> String
  {
    u32 count = 1;
    if (const auto known = m_used.get(name))
      count = known->get() + 1;
    String out = count == 1 ? name.clone() : String::format("{}_{}", name, count);
    while (count > 1 && m_used.get(out))
      out = String::format("{}_{}", name, ++count);
    m_used.insert_or_assign(name.clone(), count);
    if (count > 1)
      m_used.insert_or_assign(out.clone(), 1);
    return out;
  }
} // namespace impaws::internal::exporters

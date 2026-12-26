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

module impaws;

namespace impaws
{
  using namespace au;

  static_assert(has_flag(ProcessSteps::GenerateNormals | ProcessSteps::WeldVertices, ProcessSteps::WeldVertices));
  static_assert(!has_flag(ProcessSteps::GenerateNormals, ProcessSteps::WeldVertices));
  static_assert((MaterialFlags::DoubleSided & MaterialFlags::Unlit) == MaterialFlags::None);

  namespace
  {
    constexpr auto to_lower(char c) -> char
    {
      return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    }

    auto equals_ignore_case(StringView text, StringView expected) -> bool
    {
      AU_EXAMPLE(equals_ignore_case("GlTF", "gltf"));
      AU_EXAMPLE(!equals_ignore_case("glt", "gltf"));
      if (text.size() != expected.size())
        return false;
      for (usize i = 0; i < text.size(); ++i)
      {
        if (to_lower(text[i]) != expected[i])
          return false;
      }
      return true;
    }

    auto starts_with_bytes(Span<const u8> bytes, usize offset, StringView expected) -> bool
    {
      if (bytes.size() < offset || bytes.size() - offset < expected.size())
        return false;
      for (usize i = 0; i < expected.size(); ++i)
      {
        if (bytes[offset + i] != static_cast<u8>(expected[i]))
          return false;
      }
      return true;
    }

    constexpr auto is_space(u8 c) -> bool
    {
      return c == ' ' || c == '\t' || c == '\r' || c == '\n';
    }
  } // namespace

  // -----------------------------------------------------------------------------
  // Formats
  // -----------------------------------------------------------------------------

  auto format_from_extension(StringView extension) -> Format
  {
    AU_EXAMPLE(format_from_extension(".STL") == Format::Stl);
    AU_EXAMPLE(format_from_extension("ply") == Format::Ply);
    AU_EXAMPLE(format_from_extension("") == Format::Unknown);
    if (!extension.empty() && extension[0] == '.')
      extension = extension.substr(1);

    if (equals_ignore_case(extension, "gltf"))
      return Format::Gltf;
    if (equals_ignore_case(extension, "glb"))
      return Format::Glb;
    if (equals_ignore_case(extension, "fbx"))
      return Format::Fbx;
    if (equals_ignore_case(extension, "obj"))
      return Format::Obj;
    if (equals_ignore_case(extension, "stl"))
      return Format::Stl;
    if (equals_ignore_case(extension, "ply"))
      return Format::Ply;
    return Format::Unknown;
  }

  auto detect_format(Span<const u8> bytes) -> Format
  {
    if (starts_with_bytes(bytes, 0, "glTF"))
      return Format::Glb;
    if (starts_with_bytes(bytes, 0, "Kaydara FBX Binary"))
      return Format::Fbx;
    if (starts_with_bytes(bytes, 0, "ply\n") || starts_with_bytes(bytes, 0, "ply\r\n"))
      return Format::Ply;

    // Text formats may start with a UTF-8 byte order mark and white space.
    usize start = starts_with_bytes(bytes, 0, "\xEF\xBB\xBF") ? 3 : 0;
    while (start < bytes.size() && is_space(bytes[start]))
      ++start;
    if (start >= bytes.size())
      return Format::Unknown;

    if (bytes[start] == static_cast<u8>('{'))
      return Format::Gltf;
    if (starts_with_bytes(bytes, start, "solid"))
      return Format::Stl;
    return Format::Unknown;
  }
} // namespace impaws

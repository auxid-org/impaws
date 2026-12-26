// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

/**
 * @file impaws.cppm
 * @brief Impaws public module interface: import, process, export and image decoding (namespace impaws).
 * @module impaws
 */

export module impaws;

export import auxid;
export import impaws.definitions;
export import impaws.scene;

export namespace impaws
{
  using namespace au;

  // -----------------------------------------------------------------------------
  // Formats
  // -----------------------------------------------------------------------------

  /**
   * @brief Finds the format for a file extension or format hint, case-insensitively.
   * @param extension "glb", ".glb", "gltf", "fbx", "obj", "stl" or "ply".
   * @return The format, or Format::Unknown.
   */
  [[nodiscard]] auto format_from_extension(StringView extension) -> Format;

  /**
   * @brief Finds the format of a file from its first bytes.
   * @param bytes The start of the file (64 bytes are enough).
   * @return The format, or Format::Unknown if the bytes don't identify one.
   */
  [[nodiscard]] auto detect_format(Span<const u8> bytes) -> Format;
} // namespace impaws

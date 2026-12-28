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
#include <utility>

/**
 * @file impaws-exporters.cppm
 * @brief What writes the formats. Every one gets a scene that was checked, and gives the files with the main one first.
 */

export module impaws.exporters;

import auxid;
import iamath;
import impaws.definitions;
import impaws.importers;

export namespace impaws::internal::exporters
{
  using namespace au;

  // -----------------------------------------------------------------------------
  // Text
  // -----------------------------------------------------------------------------

  /** @brief Writes JSON, and puts the commas where they belong. */
  class Json
  {
public:
    /** @param bracket '{' or '['. */
    auto begin(char bracket) -> void;
    auto end(char bracket) -> void;
    auto key(StringView name) -> void;
    auto text(StringView value) -> void;
    auto number(f32 value) -> void;
    auto number(f64 value) -> void;
    auto integer(i64 value) -> void;
    auto truth(bool value) -> void;
    /** @brief Something that is JSON already. */
    auto raw(StringView json) -> void;

    [[nodiscard]] auto str() const -> const String &
    {
      return m_text;
    }

private:
    auto separate() -> void;

    String m_text{};
    bool m_is_first{true};
  };

  /** @brief Whether a text is one value in JSON, and nothing else. */
  [[nodiscard]] auto is_json(StringView text) -> bool;

  /** @brief A path as a URI. What unescape_uri() gives back is the path again. */
  [[nodiscard]] auto escape_uri(StringView path) -> String;

  [[nodiscard]] auto encode_base64(Span<const u8> bytes) -> String;

  /** @brief A name for a format whose names end with the line, or with a space if @p is_word. */
  [[nodiscard]] auto plain_name(StringView name, bool is_word) -> String;

  /** @brief Gives every name only once: the second "a" becomes "a_2". */
  class Names
  {
public:
    [[nodiscard]] auto unique(const String &name) -> String;

private:
    HashMap<String, u32> m_used{};
  };

  // -----------------------------------------------------------------------------
  // Bytes
  // -----------------------------------------------------------------------------

  auto put_u16(Vec<u8> &out, u32 value) -> void;
  auto put_u32(Vec<u8> &out, u32 value) -> void;
  auto put_f32(Vec<u8> &out, f32 value) -> void;
  auto put_text(Vec<u8> &out, StringView text) -> void;

  // -----------------------------------------------------------------------------
  // Images
  // -----------------------------------------------------------------------------

  /** @brief A PNG file with these pixels, without compression. */
  [[nodiscard]] auto png_of(Span<const u8> rgba, u32 width, u32 height) -> Vec<u8>;

  /** @brief An image as a file. */
  struct ImageFile
  {
    Vec<u8> bytes{}; ///< Empty if there is no data.
    ImageEncoding encoding{ImageEncoding::Unknown};
  };

  /** @brief The file of an image that is in the scene. What is only pixels becomes a PNG. */
  [[nodiscard]] auto file_of(const ImageData &image) -> ImageFile;

  /** @brief Such as ".png". */
  [[nodiscard]] auto extension_of(ImageEncoding encoding) -> StringView;

  // -----------------------------------------------------------------------------
  // Geometry
  // -----------------------------------------------------------------------------

  /** @brief A mesh where a node draws it. */
  struct Drawn
  {
    u32 node{0};
    u32 mesh{0};
  };

  /** @brief A mesh in the space of the world, for formats that have no nodes. */
  struct Placed
  {
    Vec<iamath::vec3> positions{};
    Vec<iamath::vec3> normals{};
    Vec<u32> indices{}; ///< Mirrored triangles are turned over, so that they still face out.
  };

  /** @brief Everything that is drawn, in the order of the nodes. Fails if it is too much for one file. */
  [[nodiscard]] auto all_drawn(const SceneData &scene) -> Result<Vec<Drawn>>;

  [[nodiscard]] auto placed(const SceneData &scene, const Drawn &drawn) -> Placed;

  /** @brief Warns about what a format without nodes cannot keep. */
  auto warn_about_losses(const SceneData &scene, StringView format, Context &context) -> void;

  // -----------------------------------------------------------------------------
  // Exporters
  // -----------------------------------------------------------------------------

  /** @brief What all of them get. @p stem is the name of the main file without its extension. */
  [[nodiscard]] auto export_gltf(const SceneData &scene, bool is_binary, StringView stem, const ExportOptions &options,
                                 Context &context) -> Result<Vec<ExportedFile>>;
  [[nodiscard]] auto export_obj(const SceneData &scene, StringView stem, Context &context) -> Result<Vec<ExportedFile>>;
  [[nodiscard]] auto export_ply(const SceneData &scene, StringView stem, const ExportOptions &options, Context &context)
      -> Result<Vec<ExportedFile>>;
  [[nodiscard]] auto export_stl(const SceneData &scene, StringView stem, const ExportOptions &options, Context &context)
      -> Result<Vec<ExportedFile>>;
} // namespace impaws::internal::exporters

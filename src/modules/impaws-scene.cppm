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

#include <utility>

/**
 * @file impaws-scene.cppm
 * @brief The Scene, and what can be done with one (namespace impaws).
 * @module impaws.scene
 */

export module impaws.scene;

import auxid;
import iamath;
import impaws.arena;
import impaws.definitions;

namespace impaws
{
  using namespace au;

  export class Scene;

  namespace internal
  {
    /**
     * @brief Makes a Scene that keeps the arena alive.
     * @param arena The memory. Make it with make_arc<Arena>(max_bytes).
     * @param data The spans and strings in it are all in @p arena, or static.
     */
    export [[nodiscard]] auto make_scene(const Arc<Arena> &AU_IN(arena) arena, const SceneData AU_IN(arena) & data)
        -> Scene;
  } // namespace internal

  /**
   * @brief An imported scene. It owns all of its data, and can't be changed.
   *
   * Read the data through operator-> or data(). Every span and string in it stays valid until the Scene is destroyed.
   * Any number of threads can read a Scene at once.
   *
   * Every operation has a short form, and one that also takes
   *   - a Report, which receives the errors and warnings, on success and on failure, and
   *   - a Host, which reads files, hears about progress, and hears of every report entry at once.
   */
  export class AU_TRUSTED("owns the arena that its data is in, and only gives out references that end with it") Scene
  {
public:
    /**
     * @brief Imports a scene from a file. Files that the host leaves to the default are only read in and below the
     * file's directory.
     * @param path Path of the main file, UTF-8.
     * @return The scene, or the error.
     */
    [[nodiscard]] static auto load(StringView path, const ImportOptions &options, Report &report, Host &host)
        -> Result<Scene>;
    [[nodiscard]] static auto load(StringView path, const ImportOptions &options = {}) -> Result<Scene>;

    /**
     * @brief Imports a scene from memory.
     *
     * Files the model refers to (.mtl, .bin, textures) are read through Host::read_file, unless
     * ImportFlags::NoExternalFiles is set. The returned scene has been validated.
     * @param bytes The file's contents. Only read during the call.
     * @param format_hint A file extension such as "glb"; empty to detect the format from the bytes.
     * @return The scene, or the error.
     */
    [[nodiscard]] static auto parse(Span<const u8> bytes, StringView format_hint, const ImportOptions &options,
                                    Report &report, Host &host) -> Result<Scene>;
    [[nodiscard]] static auto parse(Span<const u8> bytes, StringView format_hint, const ImportOptions &options = {})
        -> Result<Scene>;

    /** @brief The scene's data. Panics if the Scene was moved from. */
    [[nodiscard]] auto data() const -> const SceneData &
    {
      if (m_data == nullptr)
        panic("impaws::Scene::data() called on a Scene that was moved from");
      return *m_data;
    }

    /** @brief Same as data(). */
    [[nodiscard]] auto operator*() const -> const SceneData &
    {
      return data();
    }

    /** @brief Same as &data(). */
    [[nodiscard]] auto operator->() const -> const SceneData *
    {
      return &data();
    }

    /**
     * @brief Runs optional processing steps and returns a new scene. This one stays as it is.
     * @param options The steps to run and their parameters.
     * @return The new scene, or the error.
     */
    [[nodiscard]] auto process(const ProcessOptions &options, Report &report, Host &host) const -> Result<Scene>;
    [[nodiscard]] auto process(const ProcessOptions &options) const -> Result<Scene>;

    /**
     * @brief Exports the scene to memory.
     *
     * glTF keeps everything but baked clips. OBJ, STL and PLY have no nodes, so every mesh is written where its node
     * draws it. The report has a warning for what a format cannot keep.
     * @param format Gltf, Glb, Obj, Stl or Ply.
     * @return The files written, main file first (for example "scene.gltf" then "scene.bin"). External images are not
     * among them: the files refer to them as the source does.
     */
    [[nodiscard]] auto export_memory(Format format, const ExportOptions &options, Report &report, Host &host) const
        -> Result<Vec<ExportedFile>>;
    [[nodiscard]] auto export_memory(Format format, const ExportOptions &options = {}) const
        -> Result<Vec<ExportedFile>>;

    /**
     * @brief Exports the scene to a file. Extra files (.bin, .mtl) are written next to it, and so are the external
     * images, unless a file with their name is there already.
     * @param path Path of the main file, UTF-8. Its extension picks the format.
     */
    [[nodiscard]] auto export_file(StringView path, const ExportOptions &options, Report &report, Host &host) const
        -> Result<void>;
    [[nodiscard]] auto export_file(StringView path, const ExportOptions &options = {}) const -> Result<void>;

    /**
     * @brief Decodes one of the scene's images to pixels. The scene isn't changed.
     * @param image Index into SceneData::images.
     * @return The pixels, owned by the caller, or the error.
     */
    [[nodiscard]] auto decode_image(u32 image, const DecodeOptions &options, Report &report, Host &host) const
        -> Result<DecodedImage>;
    [[nodiscard]] auto decode_image(u32 image, const DecodeOptions &options = {}) const -> Result<DecodedImage>;

private:
    friend auto internal::make_scene(const Arc<internal::Arena> &AU_IN(arena) arena,
                                     const SceneData AU_IN(arena) & data) -> Scene;

    Scene(Arc<internal::Arena> arena, Box<SceneData> data) : m_arena(std::move(arena)), m_data(std::move(data))
    {
    }

    // The arena comes first, so that it goes last.
    Arc<internal::Arena> m_arena;
    Box<SceneData> m_data;
    Option<String> m_directory{}; // Where the files that the scene refers to are, if it was loaded from one.
  };
} // namespace impaws

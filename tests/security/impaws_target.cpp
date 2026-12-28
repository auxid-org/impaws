// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

#include "target.hpp"

#include <impaws/impaws.h>

#include <cstdlib>

namespace
{
  // Reads what an index leads to, as a program that draws the model would.
  auto visit(const ImpawsScene *scene) -> void
  {
    ImpawsSceneCounts counts = impaws_scene_counts_init();
    impaws_scene_get_counts(scene, &counts);
    for (std::uint32_t m = 0; m < counts.meshes; ++m)
    {
      ImpawsMesh mesh = impaws_mesh_init();
      if (impaws_scene_get_mesh(scene, m, &mesh) != IMPAWS_STATUS_OK)
        continue;
      const std::uint32_t count = mesh.indices.count == 0 ? mesh.positions.count : mesh.indices.count;
      for (std::uint32_t i = 0; i < count; ++i)
      {
        const std::uint32_t v = mesh.indices.count == 0 ? i
                                : mesh.indices.index_size == 2
                                    ? static_cast<const std::uint16_t *>(mesh.indices.data)[i]
                                    : static_cast<const std::uint32_t *>(mesh.indices.data)[i];
        const volatile float x = mesh.positions.data[v].x;
        static_cast<void>(x);
      }
    }
  }

  // Everything else that can be done with a scene: decoding its images, processing it and exporting it. This is not a
  // part of the comparison. The bytes of the file pick the steps and the format, so a file always does the same.
  auto do_everything(const ImpawsScene *scene, const std::uint8_t *data, std::size_t size) -> void
  {
    std::uint32_t choice = 2166136261u;
    for (std::size_t i = 0; i < size; ++i)
      choice = (choice ^ data[i]) * 16777619u;

    ImpawsSceneCounts counts = impaws_scene_counts_init();
    impaws_scene_get_counts(scene, &counts);
    for (std::uint32_t i = 0; i < counts.images; ++i)
    {
      ImpawsDecodedImage *image = nullptr;
      impaws_scene_decode_image(scene, i, nullptr, &image, nullptr);
      impaws_decoded_image_destroy(image);
    }

    ImpawsProcessOptions steps = impaws_process_options_init();
    steps.steps = (choice & 0x2000u) != 0 ? 0x1FFFu : choice & 0x1FFFu;
    steps.bake_layout = (choice & 0x4000u) != 0 ? IMPAWS_BAKE_LAYOUT_SKIN_MATRICES : IMPAWS_BAKE_LAYOUT_LOCAL_TRS;
    ImpawsScene *processed = nullptr;
    if (impaws_scene_process(scene, &steps, &processed, nullptr) == IMPAWS_STATUS_OK)
      visit(processed);

    constexpr ImpawsFormat FORMATS[] = {IMPAWS_FORMAT_GLB, IMPAWS_FORMAT_GLTF, IMPAWS_FORMAT_OBJ, IMPAWS_FORMAT_STL,
                                        IMPAWS_FORMAT_PLY};
    ImpawsExportOptions options = impaws_export_options_init();
    options.flags = (choice >> 15) & 3u;
    ImpawsExportResult *files = nullptr;
    impaws_scene_export_memory(processed != nullptr ? processed : scene, FORMATS[(choice >> 17) % 5], &options, &files,
                               nullptr);
    impaws_export_result_destroy(files);
    impaws_scene_destroy(processed);
  }
} // namespace

auto import_model(const std::uint8_t *data, std::size_t size, const char *format) -> bool
{
  ImpawsScene *scene = nullptr;
  if (impaws_scene_parse(data, size, format, nullptr, &scene, nullptr) != IMPAWS_STATUS_OK)
    return false;
  visit(scene);
  static const bool is_everything = std::getenv("EVERYTHING") != nullptr;
  if (is_everything)
    do_everything(scene, data, size);
  impaws_scene_destroy(scene);
  return true;
}

auto load_model(const char *path) -> bool
{
  ImpawsScene *scene = nullptr;
  const bool is_accepted = impaws_scene_load(path, nullptr, &scene, nullptr) == IMPAWS_STATUS_OK;
  impaws_scene_destroy(scene);
  return is_accepted;
}

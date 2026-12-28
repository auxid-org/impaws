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
} // namespace

auto import_model(const std::uint8_t *data, std::size_t size, const char *format) -> bool
{
  ImpawsScene *scene = nullptr;
  if (impaws_scene_parse(data, size, format, nullptr, &scene, nullptr) != IMPAWS_STATUS_OK)
    return false;
  visit(scene);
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

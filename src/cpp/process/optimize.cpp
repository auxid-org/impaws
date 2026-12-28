// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.
// The border to meshoptimizer, which finds good orders for triangles and vertices.

module;

#include <auxid/macros.hpp>

#include <cstddef>
#include <utility>

#include "meshoptimizer.h"

module impaws.process;

AU_PROFILE(trusted, "meshoptimizer is a C library that trusts its input, so all indices are checked before");

namespace impaws::internal::process
{
  namespace
  {
    /** @brief True if some vertex has so many triangles that the thorough method would take very long. */
    auto has_crowded_vertex(const MeshEdit &mesh) -> bool
    {
      Vec<u32> counts;
      counts.resize(mesh.positions.size(), 0);
      for (const u32 index : mesh.indices)
        if (++counts[index] > 1024)
          return true;
      return false;
    }
  } // namespace

  auto optimize_order(MeshEdit &mesh, bool for_cache, bool for_overdraw, bool for_fetch) -> void
  {
    const usize count = mesh.positions.size();
    if (mesh.from.primitive != Primitive::Triangles || mesh.indices.empty() || mesh.indices.size() % 3 != 0)
      return;
    for (const u32 index : mesh.indices)
      AU_REQUIRES(index < count);

    Vec<u32> ordered;
    ordered.resize(mesh.indices.size());
    // The order for less overdraw starts from the one for the cache.
    if (for_cache || for_overdraw)
    {
      if (has_crowded_vertex(mesh))
        meshopt_optimizeVertexCacheFifo(ordered.data(), mesh.indices.data(), ordered.size(), count, 16);
      else
        meshopt_optimizeVertexCache(ordered.data(), mesh.indices.data(), ordered.size(), count);
      std::swap(mesh.indices, ordered);
    }
    if (for_overdraw)
    {
      static_assert(offsetof(iamath::vec3, x) == 0 && sizeof(iamath::vec3) == 12);
      // At most 5% more work for the cache.
      meshopt_optimizeOverdraw(ordered.data(), mesh.indices.data(), ordered.size(), &mesh.positions[0].x, count,
                               sizeof(iamath::vec3), 1.05f);
      std::swap(mesh.indices, ordered);
    }
    if (for_fetch)
    {
      Vec<u32> new_index;
      new_index.resize(count);
      const usize used = meshopt_optimizeVertexFetchRemap(new_index.data(), mesh.indices.data(), ordered.size(), count);
      Vec<u32> sources;
      sources.resize(used);
      for (usize v = 0; v < count; ++v)
        if (new_index[v] != INVALID_INDEX)
          sources[new_index[v]] = static_cast<u32>(v);
      for (u32 &index : mesh.indices)
        index = new_index[index];
      take_vertices(mesh, sources);
    }
  }
} // namespace impaws::internal::process

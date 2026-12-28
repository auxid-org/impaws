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
 * @file impaws-process.cppm
 * @brief Internal: the steps of Scene::process().
 * @module impaws.process
 */

export module impaws.process;

import auxid;
import iamath;
import impaws.definitions;
import impaws.arena;
import impaws.importers;

export namespace impaws::internal::process
{
  using namespace au;

  /** @brief The deltas of one morph target. Each list is empty or has one for each vertex. */
  struct TargetEdit
  {
    Vec<iamath::vec3> positions{};
    Vec<iamath::vec3> normals{};
    Vec<iamath::vec3> tangents{};
  };

  /** @brief A mesh that can be changed. Its lists take the place of those in @p from. */
  struct AU_LIFETIME(arena) MeshEdit
  {
    Mesh AU_IN(arena) from{}; ///< For everything that has no list here, such as names.
    Vec<u32> indices{};
    Vec<iamath::vec3> positions{};
    Vec<iamath::vec3> normals{};
    Vec<iamath::vec4> tangents{};
    Vec<Vec<iamath::vec2>> uv_sets{};
    Vec<Vec<iamath::vec4>> color_sets{};
    Vec<Vec<iamath::u16vec4>> joints{};
    Vec<Vec<iamath::vec4>> weights{};
    Vec<TargetEdit> targets{};
    Vec<Vec<u8>> custom{};
  };

  [[nodiscard]] auto edit_of(const Mesh AU_IN(arena) & mesh) -> MeshEdit AU_IN(arena);

  /** @brief Puts the mesh in the arena, with new bounds. */
  [[nodiscard]] auto keep_mesh(const Arena &AU_IN(arena) arena, const MeshEdit AU_IN(arena) & mesh)
      -> Result<Mesh AU_IN(arena)>;

  /** @brief Gives the mesh new vertices: number i is a copy of what was number sources[i]. The indices stay. */
  auto take_vertices(MeshEdit &mesh, const Vec<u32> &sources) -> void;

  /** @brief A transform for the points and directions of a mesh. */
  struct Place
  {
    std::array<iamath::vec3, 3> axes{};
    std::array<iamath::vec3, 3> normal_axes{}; ///< For normals, which stay upright even if the scale is not uniform.
    iamath::vec3 move{};
    bool is_mirrored{false};
  };

  [[nodiscard]] auto place_of(const iamath::mat4 &matrix) -> Place;
  [[nodiscard]] auto along(const std::array<iamath::vec3, 3> &axes, const iamath::vec3 &v) -> iamath::vec3;

  /** @brief Gives rows of numbers the same index if they are equal, in the order in which they first come. */
  class RowWelder
  {
public:
    /** @param width How many numbers each row has. */
    explicit RowWelder(usize width) : m_width(width)
    {
    }

    /** @return The index of @p row, and whether it is new. */
    auto add(const Vec<u32> &row) -> std::pair<u32, bool>;

private:
    [[nodiscard]] auto slot_of(const Vec<u32> &row) const -> usize;
    auto grow() -> void;

    usize m_width;
    u32 m_count{0};
    Vec<u32> m_rows{};
    Vec<u64> m_hashes{};
    Vec<u32> m_slots{};
  };

  // Steps for one mesh. Each leaves meshes alone that it has nothing to do for.
  auto generate_normals(MeshEdit &mesh, f32 smoothing_angle) -> void;
  auto generate_tangents(MeshEdit &mesh) -> void;
  auto limit_weights(MeshEdit &mesh, u32 most) -> void;
  auto weld_vertices(MeshEdit &mesh, f32 epsilon) -> void;
  auto optimize_order(MeshEdit &mesh, bool for_cache, bool for_overdraw, bool for_fetch) -> void;

  /**
   * @brief The tangent of each corner of a list of triangles, as MikkTSpace has them.
   * @param uv The texture coordinates, with v = 0 at the top.
   */
  [[nodiscard]] auto tangents_of(const Vec<iamath::vec3> &positions, const Vec<iamath::vec3> &normals,
                                 const Vec<iamath::vec2> &uv, const Vec<u32> &indices) -> Vec<iamath::vec4>;

  // Steps for the whole scene.
  [[nodiscard]] auto merge_duplicates(const Arena &AU_IN(arena) arena, const SceneData AU_IN(arena) & scene)
      -> Result<SceneData AU_IN(arena)>;
  [[nodiscard]] auto flatten(const Arena &AU_IN(arena) arena, const SceneData AU_IN(arena) & scene)
      -> Result<SceneData AU_IN(arena)>;
  [[nodiscard]] auto convert(const Arena &AU_IN(arena) arena, const SceneData AU_IN(arena) & scene, ProcessSteps steps)
      -> Result<SceneData AU_IN(arena)>;
  [[nodiscard]] auto bake(const Arena &AU_IN(arena) arena, const SceneData AU_IN(arena) & scene,
                          const ProcessOptions &options) -> Result<SceneData AU_IN(arena)>;

  /** @brief Runs the steps that @p options asks for. What they don't change is shared with @p scene. */
  [[nodiscard]] auto run(const Arena &AU_IN(arena) arena, const SceneData AU_IN(arena) & scene,
                         const ProcessOptions &options, Context &context) -> Result<SceneData AU_IN(arena)>;
} // namespace impaws::internal::process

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
#include <auxid/validator.hpp>

/**
 * @file example-model.cppm
 * @brief What the examples take from a model. This is the part to read for how to use Impaws: example-model.cpp puts a
 * scene of any format into a few arrays that every graphics API can draw.
 */

export module example.model;

import auxid;
import iamath;
import impaws;

export namespace example
{
  using namespace au;

  struct Vertex
  {
    iamath::vec3 position{};
    iamath::vec3 normal{};
    iamath::vec2 uv{};    ///< From the top left of the image.
    iamath::vec3 color{}; ///< Of the material. The shaders multiply it with the texture.
  };

  struct SkinnedVertex
  {
    iamath::vec3 position{};
    iamath::vec3 normal{};
    iamath::vec2 uv{};
    iamath::vec3 color{};
    iamath::u16vec4 joints{}; ///< Numbers of matrices of AnimatedModel::pose().
    iamath::vec4 weights{};   ///< Their sum is 1.
  };

  /** @brief The shaders have room for this many matrices, which is 16 KiB. Every graphics API here allows that. */
  constexpr u32 MAX_JOINTS = 256;

  /** @brief Some of the triangles, all with one material. */
  struct Part
  {
    u32 first_index{0};
    u32 index_count{0};
    u32 material{0};
  };

  struct Material
  {
    /** @brief The image of the texture as it is in the file, such as a PNG. Empty if there is none. */
    Vec<u8> image{};
  };

  struct Bounds
  {
    iamath::vec3 min{};
    iamath::vec3 max{};
  };

  /** @brief A model that does not move. All of it is in the space of the world. */
  struct Model
  {
    Vec<Vertex> vertices{};
    Vec<u32> indices{};
    Vec<Part> parts{};
    Vec<Material> materials{};
    Bounds bounds{};
  };

  [[nodiscard]] auto load_model(StringView path) -> Result<Model>;

  /** @brief A model with its skeletons and animations. The GPU moves the vertices, with the matrices of pose(). */
  class AnimatedModel
  {
public:
    [[nodiscard]] static auto load(StringView path) -> Result<AnimatedModel>;

    [[nodiscard]] auto vertices() const -> Span<const SkinnedVertex>;
    [[nodiscard]] auto indices() const -> Span<const u32>;
    [[nodiscard]] auto parts() const -> Span<const Part>;
    [[nodiscard]] auto materials() const -> Span<const Material>;
    /** @brief Of the model as it is without an animation. */
    [[nodiscard]] auto bounds() const -> Bounds;

    /** @brief The clip with this name, or nothing. */
    [[nodiscard]] auto find_clip(StringView name) const -> Option<u32>;
    [[nodiscard]] auto clip_count() const -> u32;
    /** @brief In seconds. */
    [[nodiscard]] auto clip_duration(u32 clip) const -> f32;
    [[nodiscard]] auto joint_count() const -> u32;

    /** @brief One matrix for each joint, from the space of the mesh to that of the world. The clip repeats. */
    [[nodiscard]] auto pose(u32 clip, f32 seconds) const -> Vec<iamath::mat4>;
    /** @brief As the file has it, without an animation. */
    [[nodiscard]] auto rest_pose() const -> Vec<iamath::mat4>;

private:
    struct Joint
    {
      u32 node{0};
      iamath::mat4 inverse_bind{};
    };

    explicit AnimatedModel(impaws::Scene scene);

    auto add_joints() -> void;
    auto add_meshes() -> void;
    auto add_mesh(u32 node, u32 mesh) -> void;

    // The clips and the nodes stay in it.
    impaws::Scene m_scene;
    // The joints of all skeletons, one after the other, and then one for each node.
    Vec<Joint> m_joints{};
    Vec<u32> m_first_joint_of_skeleton{};
    u32 m_first_node_joint{0};
    Vec<SkinnedVertex> m_vertices{};
    Vec<u32> m_indices{};
    Vec<Part> m_parts{};
    Vec<Material> m_materials{};
    Bounds m_bounds{};
  };

  /** @brief One vertex after what the vertex shader does with it. */
  [[nodiscard]] auto moved(const SkinnedVertex &vertex, Span<const iamath::mat4> pose) -> Vertex;

  /** @brief From the world to the screen. It sees all of the model, from this angle around it in radians. */
  [[nodiscard]] auto camera(const Bounds &bounds, f32 angle, f32 aspect, iamath::DepthRange depth) -> iamath::mat4;
} // namespace example

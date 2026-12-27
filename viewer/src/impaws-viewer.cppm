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
 * @file impaws-viewer.cppm
 * @brief What the viewer does without a GPU and without a page, so that tests can run it alone.
 * @module impaws.viewer
 */

export module impaws.viewer;

import auxid;
import iamath;
import impaws;

export namespace impaws::viewer
{
  using namespace au;

  // -----------------------------------------------------------------------------
  // Files
  // -----------------------------------------------------------------------------

  /**
   * @brief The files that the user has opened, all in memory. A model finds the files it refers to among them.
   */
  class FileSet final : public Host
  {
public:
    auto add(StringView path, Vec<u8> bytes) -> void;
    /** @brief A file whose bytes the caller fills in, before the next call. */
    [[nodiscard]] auto add_empty(StringView path, usize size) -> Span<u8>;
    auto clear() -> void;

    /** @brief The number of the file to show: the first one that is a model, glTF, FBX and OBJ before STL and PLY. */
    [[nodiscard]] auto find_model() const -> Option<usize>;
    /** @brief Paths are relative to this file from now on. */
    auto set_model(usize file) -> void;

    /**
     * @brief Finds a file by its path, seen from the model. If there is none, the one with the same name will do,
     * because a user often opens the files of a model without their directories.
     */
    [[nodiscard]] auto find(StringView path) const -> Option<usize>;

    [[nodiscard]] auto path_of(usize file) const -> StringView;
    [[nodiscard]] auto bytes_of(usize file) const -> Span<const u8>;

    [[nodiscard]] auto read_file(StringView path, u64 max_bytes) -> Result<Option<Vec<u8>>> override;

private:
    struct File
    {
      String path{};
      Vec<u8> bytes{};
    };

    Vec<File> m_files{};
    // With a slash at its end, or empty.
    String m_directory{};
  };

  // -----------------------------------------------------------------------------
  // Animation
  // -----------------------------------------------------------------------------

  /** @brief Where everything is at one time. */
  struct Pose
  {
    Vec<iamath::mat4> worlds{}; ///< One for each node, from its space to the world.
    Vec<Vec<f32>> weights{};    ///< For each node, those of the morph targets. Empty if it has those of its meshes.
  };

  /** @brief As the file has it without an animation. */
  [[nodiscard]] auto rest_pose(const SceneData &scene) -> Pose;

  /** @brief What an animation makes of it. Before the first key and after the last one, nothing moves. */
  [[nodiscard]] auto pose_at(const SceneData &scene, u32 clip, f32 seconds) -> Pose;

  /** @brief The time of an animation that is played, like that of a video. */
  class Playback
  {
public:
    /** @brief Starts at the beginning of something with this length in seconds. */
    auto start(f32 duration) -> void;
    auto play() -> void;
    auto pause() -> void;
    /** @brief Goes to a time, and plays on if it did. */
    auto seek(f32 seconds) -> void;
    auto set_speed(f32 speed) -> void;
    auto set_looping(bool is_looping) -> void;
    /** @brief This much time has gone by. Without looping, it stops at the end. */
    auto advance(f32 seconds) -> void;

    [[nodiscard]] auto time() const -> f32;
    [[nodiscard]] auto duration() const -> f32;
    [[nodiscard]] auto speed() const -> f32;
    [[nodiscard]] auto is_playing() const -> bool;
    [[nodiscard]] auto is_looping() const -> bool;

private:
    f32 m_time{0.0f};
    f32 m_duration{0.0f};
    f32 m_speed{1.0f};
    bool m_is_playing{false};
    bool m_is_looping{true};
  };

  // -----------------------------------------------------------------------------
  // Geometry
  // -----------------------------------------------------------------------------

  struct Vertex
  {
    iamath::vec3 position{};
    iamath::vec3 normal{};
    iamath::vec2 uv{};
  };

  struct Geometry
  {
    Vec<Vertex> vertices{};
    Vec<u32> indices{}; ///< Three for each triangle.
    Aabb bounds{};
  };

  /** @brief Whether the viewer can draw it: it has triangles, and not only lines or points. */
  [[nodiscard]] auto is_drawable(const Mesh &mesh) -> bool;

  /** @brief Whether its vertices move on their own, by joints or by morph targets. */
  [[nodiscard]] auto is_deformed(const Mesh &mesh) -> bool;

  /**
   * @brief The triangles of a mesh that a node draws, with the texture coordinates of its base color. A mesh with a
   * skeleton is in the space of the world. A mesh without normals gets flat ones.
   */
  [[nodiscard]] auto make_geometry(const SceneData &scene, const Pose &pose, u32 node, u32 mesh) -> Geometry;

  /** @brief Moves the vertices of make_geometry() for the same node and mesh to another pose. */
  auto move_geometry(const SceneData &scene, const Pose &pose, u32 node, u32 mesh, Geometry &geometry) -> void;

  /** @brief Where a node puts a mesh. For one with a skeleton, that is where it is already. */
  [[nodiscard]] auto placement(const SceneData &scene, const Pose &pose, u32 node, u32 mesh) -> iamath::mat4;

  /** @brief The box around a box that was moved. */
  [[nodiscard]] auto moved(const Aabb &box, const iamath::mat4 &by) -> Aabb;
  [[nodiscard]] auto joined(const Aabb &a, const Aabb &b) -> Aabb;

  /** @brief How far everything drawn reaches from the middle of the view. */
  constexpr f32 VIEW_RADIUS = 5.0f;
  /** @brief How many radiuses away the camera sees all of a sphere. */
  constexpr f32 WHOLE_VIEW = 3.1f;

  /**
   * @brief Moves and scales a model of any size to the middle, with VIEW_RADIUS. The lights, the shadows and the depth
   * buffer then work as well for a screw as for a city.
   */
  [[nodiscard]] auto fit_to_view(const Aabb &box) -> iamath::mat4;

  // -----------------------------------------------------------------------------
  // Materials
  // -----------------------------------------------------------------------------

  /** @brief The image of the base color of a material, or INVALID_INDEX. */
  [[nodiscard]] auto base_color_image(const SceneData &scene, u32 material) -> u32;

  /** @brief The media type of an image, for the browser. Empty if browsers cannot decode it. */
  [[nodiscard]] auto media_type(ImageEncoding encoding) -> StringView;

  // -----------------------------------------------------------------------------
  // Description
  // -----------------------------------------------------------------------------

  [[nodiscard]] auto format_name(Format format) -> StringView;

  /** @brief What the scene has and the viewer does not draw as it is, one sentence for each. */
  [[nodiscard]] auto what_is_missing(const SceneData &scene) -> Vec<String>;

  // -----------------------------------------------------------------------------
  // Nodes
  // -----------------------------------------------------------------------------

  /**
   * @brief The nodes of a scene as a list that can be opened and closed. Every node comes after its parent and before
   * the next one that is not below it, as in SceneData.
   */
  class NodeTree
  {
public:
    NodeTree() = default;
    explicit NodeTree(const SceneData &scene);

    /** @brief The nodes to list, from the top. With a filter, those with it in their names. */
    [[nodiscard]] auto rows() const -> Span<const u32>;
    [[nodiscard]] auto depth(u32 node) const -> u32;
    [[nodiscard]] auto has_children(u32 node) const -> bool;
    [[nodiscard]] auto is_open(u32 node) const -> bool;
    /** @brief Whether @p node is @p ancestor, or somewhere below it. */
    [[nodiscard]] auto is_within(u32 node, u32 ancestor) const -> bool;
    auto set_open(u32 node, bool is_open) -> void;
    auto set_filter(const SceneData &scene, StringView text) -> void;

    /** @brief Hides a node with everything below it, or takes that back. */
    auto set_hidden(u32 node, bool is_hidden) -> void;
    /** @brief Whether the node itself was hidden. */
    [[nodiscard]] auto is_hidden(u32 node) const -> bool;
    /** @brief Whether neither the node nor anything above it was hidden. */
    [[nodiscard]] auto is_shown(u32 node) const -> bool;

private:
    struct Item
    {
      u32 parent{INVALID_INDEX};
      u32 depth{0};
      u32 end{0}; ///< The first node after it that is not below it.
      bool is_open{false};
      bool is_hidden{false};
      bool is_shown{true};
    };

    auto list_open() -> void;

    Vec<Item> m_items{};
    Vec<u32> m_rows{};
    bool m_has_filter{false};
  };

  // -----------------------------------------------------------------------------
  // Camera
  // -----------------------------------------------------------------------------

  /** @brief Turns around a point. Movements are in parts of the height of the canvas. */
  class OrbitCamera
  {
public:
    auto orbit(f32 right, f32 down) -> void;
    auto pan(f32 right, f32 down) -> void;
    /** @brief More than 1 is closer. */
    auto zoom(f32 factor) -> void;
    /** @brief Looks at a box from where it is now. */
    auto frame(const Aabb &box) -> void;
    /** @brief Looks at everything, from the front and a bit above. */
    auto reset() -> void;

    [[nodiscard]] auto eye() const -> iamath::vec3;
    [[nodiscard]] auto view() const -> iamath::mat4;
    [[nodiscard]] auto projection(f32 aspect) const -> iamath::mat4;

private:
    [[nodiscard]] auto rotation() const -> iamath::quat;

    iamath::vec3 m_target{};
    f32 m_yaw{0.6f};
    f32 m_pitch{0.35f};
    f32 m_distance{VIEW_RADIUS * WHOLE_VIEW};
  };
} // namespace impaws::viewer

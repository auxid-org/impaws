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

/**
 * @file impaws-gltf.cppm
 * @brief Internal: a glTF file as plain records, before it becomes a scene.
 * @module impaws.gltf
 */

export module impaws.gltf;

import auxid;
import iamath;
import impaws.definitions;

export namespace impaws::internal::gltf
{
  using namespace au;

  // The records refer to each other by index, with INVALID_INDEX for "none". parse() has checked that every index
  // exists. Nothing else is checked: offsets, sizes and counts are what the file says.

  enum class Component : i32
  {
    I8 = 0,
    U8,
    I16,
    U16,
    U32,
    F32,
  };

  enum class Mode : i32
  {
    Points = 0,
    Lines,
    LineLoop,
    LineStrip,
    Triangles,
    TriangleStrip,
    TriangleFan,
  };

  enum class AttributeKind : i32
  {
    Unknown = 0,
    Position,
    Normal,
    Tangent,
    TexCoord,
    Color,
    Joints,
    Weights,
    Custom, ///< Starts with "_".
  };

  struct Buffer
  {
    u64 size{0};
    String uri{}; ///< Empty for the binary part of a .glb file.
  };

  /** @brief How meshoptimizer compressed a buffer view. */
  enum class Codec : i32
  {
    Attributes = 0,
    Triangles,
    Indices,
  };

  /** @brief How the numbers were changed before that, so that they get smaller. */
  enum class ViewFilter : i32
  {
    None = 0,
    Octahedral,
    Quaternion,
    Exponential,
    Color,
  };

  /** @brief Where the data of a compressed view really is. */
  struct Compression
  {
    u32 buffer{0};
    u64 offset{0};
    u64 size{0};
    u64 stride{0};
    u64 count{0};
    Codec codec{Codec::Attributes};
    ViewFilter filter{ViewFilter::None};
  };

  struct View
  {
    u32 buffer{0};
    u64 offset{0};
    u64 size{0};
    Option<Compression> compression{}; ///< With EXT_meshopt_compression or KHR_meshopt_compression.
  };

  /** @brief Replaces some elements of an accessor. */
  struct Sparse
  {
    u64 count{0};
    u32 indices_view{0};
    u64 indices_offset{0};
    Component indices_type{Component::U32};
    u32 values_view{0};
    u64 values_offset{0};
  };

  struct Accessor
  {
    Component component{Component::F32};
    u32 components{1}; ///< 1 to 4, or 4, 9 or 16 for a matrix.
    bool normalized{false};
    u32 view{INVALID_INDEX}; ///< All zero without one.
    u64 offset{0};
    u64 stride{0}; ///< Bytes from one element to the next; never 0.
    u64 count{0};
    Option<Sparse> sparse{};
  };

  struct Attribute
  {
    AttributeKind kind{AttributeKind::Unknown};
    u32 set{0}; ///< 1 for TEXCOORD_1.
    u32 accessor{0};
    String name{};
  };

  struct MeshPrimitive
  {
    Mode mode{Mode::Triangles};
    u32 indices{INVALID_INDEX};
    u32 material{INVALID_INDEX};
    Vec<Attribute> attributes{};
    u32 draco_view{INVALID_INDEX}; ///< With KHR_draco_mesh_compression: the view with the compressed mesh.
    Vec<Attribute>
        draco_attributes{}; ///< What is in it. Instead of an accessor, each has the number that it has there.
    Vec<Vec<Attribute>> targets{};
  };

  struct MeshRecord
  {
    String name{};
    Vec<MeshPrimitive> primitives{};
    Vec<f32> weights{};
    Vec<String> target_names{};
    String extras{}; ///< JSON, or empty.
  };

  struct SkinRecord
  {
    String name{};
    Vec<u32> joints{};
    u32 inverse_bind{INVALID_INDEX};
    String extras{};
  };

  struct NodeRecord
  {
    String name{};
    Vec<u32> children{}; ///< No node has two parents.
    u32 mesh{INVALID_INDEX};
    u32 skin{INVALID_INDEX};
    u32 camera{INVALID_INDEX};
    u32 light{INVALID_INDEX};
    Vec<f32> weights{};
    iamath::vec3 translation{};
    iamath::vec4 rotation{iamath::vec4{0.0f, 0.0f, 0.0f, 1.0f}}; ///< x, y, z, w, of any length.
    iamath::vec3 scale{1.0f, 1.0f, 1.0f};
    Option<std::array<f32, 16>> matrix{}; ///< Instead of the three above. Column by column.
    bool is_child{false};
    String extras{};
  };

  struct SceneRecord
  {
    Vec<u32> nodes{};
    String extras{};
  };

  struct ImageRecord
  {
    String name{};
    String uri{};
    u32 view{INVALID_INDEX};
    String mime{};
    String extras{};
  };

  struct TextureRecord
  {
    String name{};
    u32 image{INVALID_INDEX};
    Sampler sampler{};
    String extras{};
  };

  struct AU_TRUSTED("the only text in its data is the name, which is always empty") MaterialRecord
  {
    String name{};
    Material data{}; ///< Without its name and metadata.
    String extras{};
  };

  struct AU_TRUSTED("the only text in its data is the name, which is always empty") CameraRecord
  {
    String name{};
    Camera data{};
    String extras{};
  };

  struct AU_TRUSTED("the only text in its data is the name, which is always empty") LightRecord
  {
    String name{};
    Light data{};
    String extras{};
  };

  struct ChannelRecord
  {
    u32 node{INVALID_INDEX};
    ChannelPath path{ChannelPath::Translation};
    Interpolation interpolation{Interpolation::Linear};
    u32 input{0};
    u32 output{0};
  };

  struct AnimationRecord
  {
    String name{};
    Vec<ChannelRecord> channels{};
    String extras{};
  };

  struct Document
  {
    String version{};
    String generator{};
    String copyright{};
    bool is_binary{false};
    u64 bin_offset{0}; ///< Where the binary part of a .glb file is in it.
    u64 bin_size{0};
    u32 scene{INVALID_INDEX}; ///< The default scene.
    String extras{};

    Vec<String> extensions_used{};
    Vec<String> extensions_required{};

    Vec<Buffer> buffers{};
    Vec<View> views{};
    Vec<Accessor> accessors{};
    Vec<ImageRecord> images{};
    Vec<TextureRecord> textures{};
    Vec<MaterialRecord> materials{};
    Vec<MeshRecord> meshes{};
    Vec<SkinRecord> skins{};
    Vec<CameraRecord> cameras{};
    Vec<LightRecord> lights{};
    Vec<NodeRecord> nodes{};
    Vec<SceneRecord> scenes{};
    Vec<AnimationRecord> animations{};
  };

  /**
   * @brief Parses a .gltf or .glb file.
   * @param bytes The whole file.
   * @param max_memory The parser fails instead of taking more than this many bytes.
   */
  [[nodiscard]] auto parse(Span<const u8> bytes, u64 max_memory) -> Result<Document>;

  /**
   * @brief Reads data that meshoptimizer has compressed.
   * @param bytes The compressed data, which can come from anywhere.
   * @param how What the file says about it.
   * @return how.count elements of how.stride bytes.
   */
  [[nodiscard]] auto unpack(Span<const u8> bytes, const Compression &how) -> Result<Vec<u8>>;
} // namespace impaws::internal::gltf

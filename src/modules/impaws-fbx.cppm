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
 * @file impaws-fbx.cppm
 * @brief Internal: an FBX file as plain records, before it becomes a scene.
 * @module impaws.fbx
 */

export module impaws.fbx;

import auxid;
import iamath;
import impaws.definitions;
import impaws.importers;

export namespace impaws::internal::fbx
{
  using namespace au;

  // The records refer to each other by index, with INVALID_INDEX for "none". parse() has checked that every index
  // exists, and has made everything right-handed, with +Y up and in metres. Numbers can be anything, also not finite.

  /** @brief A property that someone added to an object. */
  struct PropRecord
  {
    String name{};
    MetaType type{MetaType::Bool}; ///< Never Bytes.
    i64 i{0};                      ///< Also for Bool.
    f64 f{0.0};
    iamath::vec3 v{};
    String string{};
  };

  /** @brief Nodes come after their parents. The first is the root, which every FBX file has. */
  struct NodeRecord
  {
    String name{};
    u32 parent{INVALID_INDEX};
    u32 mesh{INVALID_INDEX};
    u32 camera{INVALID_INDEX};
    u32 light{INVALID_INDEX};
    iamath::vec3 translation{};
    iamath::vec4 rotation{iamath::vec4{0.0f, 0.0f, 0.0f, 1.0f}}; ///< x, y, z, w.
    iamath::vec3 scale{1.0f, 1.0f, 1.0f};
    Vec<u32> materials{}; ///< What Mesh::face_materials refers to when this node draws it.
    Vec<PropRecord> props{};
  };

  enum class LayerKind : i32
  {
    Normal = 0,
    Tangent,
    Bitangent,
    TexCoord,
    Color,
  };

  /** @brief One attribute of the corners of a mesh. */
  struct Layer
  {
    LayerKind kind{LayerKind::Normal};
    String name{};
    Vec<iamath::vec4> values{}; ///< With 0 for the components that it doesn't have.
    Vec<u32> indices{};         ///< One for each corner.
  };

  /** @brief A polygon: some corners after each other. */
  struct Face
  {
    u32 begin{0};
    u32 count{0};    ///< Not 0.
    u32 material{0}; ///< A place in NodeRecord::materials, which may not exist.
  };

  /** @brief A part of a position. */
  struct Source
  {
    u32 place{0};
    f32 weight{0.0f};
  };

  /** @brief Which positions of a mesh before its subdivision each of its positions is made from. */
  struct Sources
  {
    u32 count{0};     ///< How many positions there were. 0 for a mesh that isn't subdivided.
    Vec<u32> begin{}; ///< Where the parts of each position start. One more at the end.
    Vec<Source> parts{};
  };

  struct MeshRecord
  {
    String name{};
    Vec<iamath::vec3> positions{};
    Vec<u32> corners{}; ///< Which position each has.
    Vec<Face> faces{};
    Vec<Layer> layers{};
    Vec<u32> materials{};
    u32 skin{INVALID_INDEX};
    Vec<u32> channels{}; ///< Of morph targets.
    Sources sources{};   ///< What the shapes of the channels move, if it isn't empty.
    Vec<PropRecord> props{};
  };

  struct Cluster
  {
    u32 node{INVALID_INDEX};
    std::array<f32, 16> inverse_bind{}; ///< Column by column.
  };

  struct Weight
  {
    u32 cluster{0};
    f32 weight{0.0f};
  };

  struct SkinRecord
  {
    String name{};
    Vec<Cluster> clusters{};
    Vec<u32> begin{};      ///< Where the weights of each position start. One more at the end.
    Vec<Weight> weights{}; ///< The largest of each position first.
    bool is_linear{true};
  };

  struct ShapeRecord
  {
    String name{};
    Vec<u32> places{}; ///< The positions that it moves. Those that don't exist in a mesh are to be ignored.
    Vec<iamath::vec3> positions{};
    Vec<iamath::vec3> normals{}; ///< Empty, or as many as positions.
  };

  /** @brief The weight at which a shape is there as a whole. In between, the two next to each other are mixed. */
  struct ShapeKey
  {
    u32 shape{0};
    f64 weight{1.0};
  };

  /** @brief One slider of a face: usually one shape, and sometimes several that follow each other. */
  struct ShapeChannel
  {
    String name{};
    f64 weight{0.0};
    Vec<ShapeKey> keys{}; ///< By weight.
  };

  struct ImageRecord
  {
    String path{};      ///< As the file has it, relative to the file. Often wrong.
    String full_path{}; ///< Where it was on the computer that wrote the file.
    Vec<u8> bytes{};    ///< Not empty if it is in the file.
  };

  struct TextureRecord
  {
    String name{};
    u32 image{INVALID_INDEX};
    bool clamp_u{false};
    bool clamp_v{false};
    String uv_set{};                        ///< The name of a layer, or empty for the first.
    Option<std::array<f32, 6>> transform{}; ///< u' = [0]u + [1]v + [2], and v' = [3]u + [4]v + [5].
  };

  /** @brief A value, a texture that replaces it, or both. */
  struct Map
  {
    bool is_set{false};
    iamath::vec3 value{}; ///< The same three times if it is one number.
    u32 texture{INVALID_INDEX};
  };

  struct MaterialRecord
  {
    String name{};
    bool is_pbr{false}; ///< Then base_color to sheen_roughness count, otherwise diffuse to bump.
    bool has_metalness{false};
    bool is_double_sided{false};
    bool is_unlit{false};
    LegacyShading shading{LegacyShading::Unknown};

    Map base_factor{};
    Map base_color{};
    Map metalness{};
    Map roughness{};
    Map glossiness{};
    Map opacity{};
    Map occlusion{};
    Map ior{};
    Map specular_strength{};
    Map specular_tint{};
    Map transmission{};
    Map coat{};
    Map coat_roughness{};
    Map coat_normal{};
    Map sheen{};
    Map sheen_color{};
    Map sheen_roughness{};
    Map pbr_emission_factor{};
    Map pbr_emission_color{};
    Map pbr_normal{};

    Map diffuse_factor{};
    Map diffuse_color{};
    Map specular_factor{};
    Map specular_color{};
    Map shininess{};
    Map ambient_factor{};
    Map ambient_color{};
    Map emission_factor{};
    Map emission_color{};
    Map transparency_factor{};
    Map transparency_color{};
    Map normal{};
    Map bump{};

    Vec<PropRecord> props{};
  };

  struct AU_TRUSTED("the only text in its data is the name, which is always empty") CameraRecord
  {
    String name{};
    Camera data{};
  };

  struct AU_TRUSTED("the only text in its data is the name, which is always empty") LightRecord
  {
    String name{};
    Light data{};
    bool has_shape{false}; ///< It is an area or a volume, and data only has its middle.
  };

  struct Keys
  {
    Vec<f64> times{}; ///< In seconds. They don't go back.
    Vec<iamath::vec4> values{};
  };

  struct NodeKeys
  {
    u32 node{0};
    Keys translation{};
    Keys rotation{}; ///< x, y, z, w.
    Keys scale{};
  };

  struct ChannelKeys
  {
    u32 channel{0};
    Keys weight{}; ///< In x.
  };

  struct AnimationRecord
  {
    String name{};
    f64 begin{0.0};
    f64 end{0.0};
    Vec<NodeKeys> nodes{};
    Vec<ChannelKeys> channels{};
  };

  /** @brief Where all positions of a mesh are at some times, as another file says. */
  struct CacheRecord
  {
    u32 mesh{0};
    Vec<f64> times{};                ///< In seconds. They go forward.
    Vec<Vec<iamath::vec3>> frames{}; ///< As many as times, each with as many positions as the mesh had in the file.
  };

  struct Document
  {
    u32 version{0}; ///< For example 7400.
    String generator{};
    UpAxis up{UpAxis::Unknown};
    bool is_left_handed{false};
    f64 unit{1.0}; ///< In metres.
    f64 frame_rate{0.0};
    Vec<String> warnings{};

    Vec<NodeRecord> nodes{};
    Vec<MeshRecord> meshes{};
    Vec<SkinRecord> skins{};
    Vec<ShapeRecord> shapes{};
    Vec<ShapeChannel> channels{};
    Vec<ImageRecord> images{};
    Vec<TextureRecord> textures{};
    Vec<MaterialRecord> materials{};
    Vec<CameraRecord> cameras{};
    Vec<LightRecord> lights{};
    Vec<AnimationRecord> animations{};
    Vec<CacheRecord> caches{};
  };

  /**
   * @brief Parses a binary or text FBX file.
   * @param bytes The whole file.
   * @param options Its curve_tolerance is how far a curve may be from the keys that replace it.
   * @param context Reads the geometry caches, which are files of their own.
   */
  [[nodiscard]] auto parse(Span<const u8> bytes, const ImportOptions &options, Context &context) -> Result<Document>;

  /** @brief Turns the caches into morph targets, one for each frame, with a slider that is 1 at its time. */
  auto add_cache_shapes(Document &document) -> void;
} // namespace impaws::internal::fbx

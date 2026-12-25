// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// FBX. ufbx has parsed the file, resolved its transforms and turned its curves into keys. Here that becomes a scene.

module;

#include <auxid/macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <utility>

module impaws.importers;

import impaws.fbx;

namespace impw::internal
{
  using namespace fbx;

  namespace
  {
    constexpr u32 MAX_SETS = 16;            ///< Of texture coordinates or colours of a mesh.
    constexpr u64 MAX_DRAWN = u64{1} << 31; ///< Corners of all meshes, counted again for each time they are welded.
    constexpr u32 MAX_WARNINGS = 20;        ///< Of ufbx.
    constexpr u64 MAX_CROSSINGS = 10'000'000;

    auto too_large(StringView what) -> Error
    {
      return make_error(EStatus::LimitExceeded, String::format("FBX: {}", what));
    }

    /** @brief The last part of a path, whichever slashes it has. */
    auto file_name(StringView path) -> StringView
    {
      AU_EXAMPLE(file_name("C:\\textures\\wood.png") == "wood.png");
      AU_EXAMPLE(file_name("a/b.png") == "b.png");
      AU_EXAMPLE(file_name("b.png") == "b.png");
      usize start = 0;
      for (usize i = 0; i < path.size(); ++i)
        if (path[i] == '/' || path[i] == '\\')
          start = i + 1;
      return path.substr(start);
    }

    /** @brief How much of each shape of a channel is there at a weight. Between two shapes, both are mixed. */
    auto shares_at(const ShapeChannel &channel, f64 weight) -> Vec<f32>
    {
      AU_ENSURES(result, result.size() == channel.keys.size());
      const usize count = channel.keys.size();
      Vec<f32> out;
      out.resize(count, 0.0f);
      // The shapes go outwards from no shape at all, which has the weight 0. Index `count` stands for that one.
      usize negative = 0; // How many have a weight below 0. They come first.
      while (negative < count && channel.keys[negative].weight < 0.0)
        ++negative;
      usize inner = count;
      usize outer = count;
      if (weight > 0.0)
        for (usize i = negative; i < count; ++i)
        {
          inner = outer;
          outer = i;
          if (channel.keys[i].weight > weight)
            break;
        }
      else
        for (usize i = negative; i > 0; --i)
        {
          inner = outer;
          outer = i - 1;
          if (channel.keys[i - 1].weight < weight)
            break;
        }
      // Past the last shape on this side, or on a side without one, the closest pair goes on in a straight line.
      if (outer == count && count != 0)
        outer = weight > 0.0 ? count - 1 : 0;
      const f64 from = inner == count ? 0.0 : channel.keys[inner].weight;
      const f64 to = outer == count ? 0.0 : channel.keys[outer].weight;
      if (to == from)
        return out;
      const f64 share = (weight - from) / (to - from);
      if (inner != count)
        out[inner] = static_cast<f32>(1.0 - share);
      if (outer != count)
        out[outer] = static_cast<f32>(share);
      return out;
    }

    auto mix(const iamath::vec4 &a, const iamath::vec4 &b, f64 share) -> iamath::vec4
    {
      const auto between = [share](f32 x, f32 y) -> f32 { return static_cast<f32>(x + (f64{y} - x) * share); };
      return iamath::vec4{between(a.x, b.x), between(a.y, b.y), between(a.z, b.z), between(a.w, b.w)};
    }

    /** @brief The keys with their times from @p begin on. What is before that is cut off. */
    auto keys_from(const Keys &from, f64 begin) -> Keys
    {
      AU_ENSURES(result, result.times.size() == result.values.size());
      Keys out;
      const usize count = std::min(from.times.size(), from.values.size());
      for (usize i = 0; i < count; ++i)
      {
        const f64 time = from.times[i] - begin;
        if (!std::isfinite(time))
          continue;
        if (time >= 0.0)
        {
          out.times.push_back(time);
          out.values.push_back(from.values[i]);
          continue;
        }
        const bool is_last = i + 1 == count;
        const f64 next = is_last ? 0.0 : from.times[i + 1] - begin;
        if (!is_last && !(next > 0.0))
          continue;
        out.times.push_back(0.0);
        out.values.push_back(is_last ? from.values[i] : mix(from.values[i], from.values[i + 1], -time / (next - time)));
      }
      return out;
    }

    /** @brief The value of keys at times that only go forward. */
    class AU_LIFETIME(keys) Curve
    {
  public:
      explicit Curve(const Keys &AU_IN(keys) keys) : m_keys(keys)
      {
      }

      auto at(f64 time) -> f64
      {
        const usize count = m_keys.times.size();
        if (count == 0)
          return 0.0;
        while (m_next < count && m_keys.times[m_next] <= time)
          ++m_next;
        if (m_next == 0)
          return m_keys.values[0].x;
        const f64 before = m_keys.values[m_next - 1].x;
        if (m_next == count)
          return before;
        const f64 start = m_keys.times[m_next - 1];
        return before + (m_keys.values[m_next].x - before) * (time - start) / (m_keys.times[m_next] - start);
      }

  private:
      const Keys &AU_IN(keys) m_keys;
      usize m_next{0};
    };

    /** @brief FBX turns and moves a texture with v going up, and a TextureTransform with v going down. */
    auto transform_of(const std::array<f32, 6> &m) -> Option<TextureTransform>
    {
      const f64 a = m[0], b = -m[1], c = -m[3], d = m[4];
      TextureTransform out{};
      const f64 scale = std::sqrt(a * a + c * c);
      const f64 angle = scale > 0.0 ? std::atan2(-c, a) : 0.0;
      out.offset = iamath::vec2{m[1] + m[2], 1.0f - m[4] - m[5]};
      out.rotation = static_cast<f32>(angle);
      out.scale = iamath::vec2{static_cast<f32>(scale), static_cast<f32>(b * std::sin(angle) + d * std::cos(angle))};
      const f64 shear = d * std::sin(angle) - b * std::cos(angle);
      if (!std::isfinite(scale) || !std::isfinite(out.scale.y) || !std::isfinite(out.offset.x) ||
          !std::isfinite(out.offset.y) || !(std::fabs(shear) <= 1.0e-4 * (std::fabs(b) + std::fabs(d) + 1.0)))
        return nullopt;
      return out;
    }

    /** @brief The colour of a map times the number of another. A texture replaces the colour. */
    auto color_of(const Map &color, const Map &factor, const iamath::vec3 &otherwise) -> iamath::vec3
    {
      const f32 strength = factor.is_set ? factor.value.x : 1.0f;
      const iamath::vec3 base = color.texture != INVALID_INDEX ? iamath::vec3{1.0f, 1.0f, 1.0f}
                                : color.is_set                 ? color.value
                                                               : otherwise;
      return iamath::vec3{base.x * strength, base.y * strength, base.z * strength};
    }

    auto number_of(const Map &map, f32 otherwise) -> f32
    {
      return map.texture != INVALID_INDEX ? 1.0f : map.is_set ? map.value.x : otherwise;
    }

    auto is_same(const iamath::vec3 &a, const iamath::vec3 &b) -> bool
    {
      return a.x == b.x && a.y == b.y && a.z == b.z;
    }

    auto average(const iamath::vec3 &v) -> f32
    {
      return (v.x + v.y + v.z) / 3.0f;
    }

    /** @brief How a mesh is drawn: with which weights, and which of its joints stands for which cluster. */
    struct Joints
    {
      u32 skeleton{INVALID_INDEX};
      Vec<u32> of_cluster{};      ///< INVALID_INDEX for one without a node.
      u32 unmoved{INVALID_INDEX}; ///< The joint for vertices without a weight, which stay with the mesh.
    };

    /** @brief The corners of a mesh, where those that are the same in every way have the same number. */
    struct Welded
    {
      Vec<u32> number{}; ///< For each corner.
      Vec<u32> corner{}; ///< The first corner with each number.
    };

    /** @brief Some faces of a mesh that become one mesh of the scene. */
    struct Part
    {
      u32 material{0}; ///< A place in the list of the node.
      EPrimitive primitive{EPrimitive::Triangles};
      Vec<u32> faces{};
    };

    /** @brief One key of one channel of a mesh, which becomes a morph target. */
    struct Target
    {
      u32 channel{0};
      u32 key{0};
    };

    class AU_LIFETIME(arena) FbxBuilder
    {
  public:
      explicit FbxBuilder(const Arena &AU_IN(arena) arena) : m_arena(arena)
      {
      }

      auto build(const Document &in, const Limits &limits, Context &context) -> Result<SceneData AU_IN(arena)>;

  private:
      auto order_nodes(const Document &in, const Limits &limits) -> Result<void>;
      auto add_images(const Document &in, Context &context) -> Result<void>;
      auto add_material(const Document &in, u32 index, Context &context) -> Result<void>;
      auto add_cameras_and_lights(const Document &in, Context &context) -> Result<void>;
      auto add_node(const Document &in, u32 index, const Limits &limits, Context &context) -> Result<void>;
      auto add_meshes(const Document &in, u32 node, const Limits &limits, Context &context)
          -> Result<Span<const u32> AU_IN(arena)>;
      auto add_part(const Document &in, u32 node, const Welded &welded, const Part &part, const Joints &joints,
                    const Limits &limits) -> Result<void>;
      auto add_skeleton(const Document &in, u32 node) -> Result<Joints>;
      auto add_weights(const Document &in, const SkinRecord &skin, const Joints &joints, const Vec<u32> &places,
                       Mesh AU_IN(arena) & mesh) -> Result<void>;
      auto add_morph_targets(const Document &in, const MeshRecord &from, const Vec<u32> &places,
                             Mesh AU_IN(arena) & mesh) -> Result<void>;
      auto add_clip(const Document &in, const AnimationRecord &from, const Limits &limits) -> Result<void>;
      auto add_channel(u32 node, EChannelPath path, const Keys &keys, const iamath::vec4 &rest,
                       Vec<Channel AU_IN(arena)> &out) -> Result<void>;
      auto morph_channel(const Document &in, const MeshRecord &mesh, const AnimationRecord &from,
                         const HashMap<u32, u32> &animated, const Limits &limits) -> Result<Channel AU_IN(arena)>;
      auto metadata_of(const Vec<PropRecord> &props) -> Result<MetaRange>;
      auto default_material() -> u32;

      const Arena &AU_IN(arena) m_arena;
      Vec<u32> m_order{};   ///< The nodes of the file, in the order of the scene.
      Vec<u32> m_place{};   ///< Where each node of the file is in the scene, or INVALID_INDEX.
      Vec<u32> m_parents{}; ///< For each node of the scene.
      Vec<u32> m_roots{};
      Vec<Vec<u32>> m_children{}; ///< For each node of the file.
      Vec<u32> m_mesh_of{};       ///< For each material, the first mesh that has it.
      Welder<2> m_drawn{};        ///< Which mesh belongs to which node, if it isn't the same for all.
      Vec<Span<const u32> AU_IN(arena)> m_drawn_meshes{};
      Triangulator m_triangulator{};
      u64 m_corners{0};
      u64 m_crossings{0};
      u32 m_default_material{INVALID_INDEX};

      Vec<Node AU_IN(arena)> m_nodes{};
      Vec<Mesh AU_IN(arena)> m_meshes{};
      Vec<Material AU_IN(arena)> m_materials{};
      Vec<Texture AU_IN(arena)> m_textures{};
      Vec<ImageData AU_IN(arena)> m_images{};
      Vec<Skeleton AU_IN(arena)> m_skeletons{};
      Vec<AnimationClip AU_IN(arena)> m_clips{};
      Vec<Camera AU_IN(arena)> m_cameras{};
      Vec<Light AU_IN(arena)> m_lights{};
      Vec<MetadataEntry AU_IN(arena)> m_metadata{};
    };

    auto FbxBuilder::metadata_of(const Vec<PropRecord> &props) -> Result<MetaRange>
    {
      const MetaRange range{static_cast<u32>(m_metadata.size()), static_cast<u32>(props.size())};
      for (const PropRecord &prop : props)
      {
        MetadataEntry entry{};
        entry.key = AU_TRY(m_arena.keep_text(prop.name));
        entry.type = prop.type;
        entry.b = prop.i != 0;
        entry.i = prop.i;
        entry.f = prop.f;
        entry.v = prop.v;
        entry.string = AU_TRY(m_arena.keep_text(prop.string));
        m_metadata.push_back(entry);
      }
      return props.empty() ? MetaRange{} : range;
    }

    /** @brief The metadata of one number. */
    auto number_prop(StringView name, f64 value) -> Vec<PropRecord>
    {
      Vec<PropRecord> out;
      PropRecord prop;
      prop.name = String(name);
      prop.type = EMetaType::F64;
      prop.f = value;
      out.push_back(std::move(prop));
      return out;
    }

    auto FbxBuilder::default_material() -> u32
    {
      if (m_default_material == INVALID_INDEX)
      {
        Material material{};
        material.name = "default";
        material.metallic_factor = 0.0f;
        m_default_material = static_cast<u32>(m_materials.size());
        m_materials.push_back(material);
      }
      return m_default_material;
    }

    // Parents come before their children, and the whole branch of a child before the next child.
    auto FbxBuilder::order_nodes(const Document &in, const Limits &limits) -> Result<void>
    {
      if (in.nodes.empty())
        return {};
      m_children.resize(in.nodes.size());
      for (usize i = 1; i < in.nodes.size(); ++i)
        if (const u32 parent = in.nodes[i].parent; parent != INVALID_INDEX)
          m_children[parent].push_back(static_cast<u32>(i));

      // The root of FBX is only there to hold the others, and says nothing unless something is attached to it.
      const NodeRecord &top = in.nodes[0];
      bool keep_top = top.mesh != INVALID_INDEX || top.camera != INVALID_INDEX || top.light != INVALID_INDEX ||
                      !is_same(top.translation, iamath::vec3{}) ||
                      !is_same(top.scale, iamath::vec3{1.0f, 1.0f, 1.0f}) || std::fabs(top.rotation.w) != 1.0f;
      for (const SkinRecord &skin : in.skins)
        for (const Cluster &cluster : skin.clusters)
          keep_top = keep_top || cluster.node == 0;

      struct Waiting
      {
        u32 node{0};
        u32 parent{INVALID_INDEX};
        u32 depth{1};
      };

      Vec<Waiting> waiting;
      for (usize i = in.nodes.size(); i > 1; --i)
        if (in.nodes[i - 1].parent == INVALID_INDEX || (!keep_top && in.nodes[i - 1].parent == 0))
          waiting.push_back(Waiting{static_cast<u32>(i - 1)});
      if (keep_top)
        waiting.push_back(Waiting{});

      m_place.resize(in.nodes.size(), INVALID_INDEX);
      while (!waiting.empty())
      {
        const Waiting next = waiting[waiting.size() - 1];
        waiting.pop_back();
        if (next.depth > limits.max_node_depth)
          return fail(too_large(String::format("the nodes are more than {} deep", limits.max_node_depth)));
        const u32 place = static_cast<u32>(m_order.size());
        m_place[next.node] = place;
        m_order.push_back(next.node);
        m_parents.push_back(next.parent);
        if (next.parent == INVALID_INDEX)
          m_roots.push_back(place);
        const Vec<u32> &children = m_children[next.node];
        for (usize i = children.size(); i > 0; --i)
          waiting.push_back(Waiting{children[i - 1], place, next.depth + 1});
      }
      return {};
    }

    auto FbxBuilder::add_images(const Document &in, Context &context) -> Result<void>
    {
      for (const ImageRecord &from : in.images)
      {
        ImageData image{};
        const StringView path = from.path.empty() ? StringView(from.full_path) : StringView(from.path);
        image.name = AU_TRY(m_arena.keep_text(file_name(path)));
        if (!from.bytes.empty())
        {
          image.bytes = AU_TRY(m_arena.keep_bytes(from.bytes));
          image.encoding = encoding_of(image.bytes);
        }
        else
        {
          image.source = EImageSource::External;
          // Many files have a path of the computer that wrote them. The image is most likely next to the model then.
          auto allowed = resolve_reference("", path);
          if (!allowed)
            allowed = resolve_reference("", file_name(path));
          if (allowed)
          {
            image.uri = AU_TRY(m_arena.keep_text(*allowed));
            image.encoding = encoding_of(StringView(*allowed));
          }
          else
            context.warn(String("FBX: a texture has no file name"));
        }
        m_images.push_back(image);
      }
      for (const TextureRecord &from : in.textures)
      {
        Texture texture{};
        texture.name = AU_TRY(m_arena.keep_text(from.name));
        texture.image = from.image < m_images.size() ? from.image : INVALID_INDEX;
        texture.sampler.wrap_u = from.clamp_u ? EWrap::ClampToEdge : EWrap::Repeat;
        texture.sampler.wrap_v = from.clamp_v ? EWrap::ClampToEdge : EWrap::Repeat;
        m_textures.push_back(texture);
        if (from.transform && !transform_of(*from.transform))
          context.warn(String::format("FBX: the texture '{}' is slanted, which is left out",
                                      StringView(from.name).substr(0, 60)));
      }
      return {};
    }

    /** @brief Which set of texture coordinates of a mesh has a name. The first one, if none does. */
    auto uv_set_of(const Document &in, u32 mesh, StringView name) -> u32
    {
      if (mesh >= in.meshes.size() || name.empty())
        return 0;
      u32 set = 0;
      for (const Layer &layer : in.meshes[mesh].layers)
      {
        if (layer.kind != ELayer::TexCoord)
          continue;
        if (layer.name == name)
          return set < MAX_SETS ? set : 0;
        ++set;
      }
      return 0;
    }

    auto FbxBuilder::add_material(const Document &in, u32 index, Context &context) -> Result<void>
    {
      const MaterialRecord &from = in.materials[index];
      const u32 mesh = m_mesh_of[index];
      const auto ref = [&in, mesh](const Map &map) -> TextureRef {
        TextureRef out{};
        if (map.texture >= in.textures.size())
          return out;
        const TextureRecord &texture = in.textures[map.texture];
        out.texture = map.texture;
        out.uv_set = uv_set_of(in, mesh, texture.uv_set);
        if (texture.transform)
          out.transform = transform_of(*texture.transform).value_or(TextureTransform{});
        return out;
      };

      Material m{};
      m.name = AU_TRY(m_arena.keep_text(from.name));
      m.metadata = AU_TRY(metadata_of(from.props));
      if (from.is_double_sided)
        m.flags = m.flags | EMaterialFlags::DoubleSided;
      if (from.is_unlit)
        m.flags = m.flags | EMaterialFlags::Unlit;

      iamath::vec3 base{};
      iamath::vec3 glow{};
      f32 opacity = 1.0f;
      TextureRef opacity_texture{};
      if (from.is_pbr)
      {
        base = color_of(from.base_color, from.base_factor, iamath::vec3{1.0f, 1.0f, 1.0f});
        m.base_color_texture = ref(from.base_color);
        m.metallic_factor = from.has_metalness ? number_of(from.metalness, 0.0f) : 0.0f;
        const bool is_glossy = from.glossiness.is_set && !from.roughness.is_set;
        m.roughness_factor = is_glossy ? 1.0f - from.glossiness.value.x : number_of(from.roughness, 0.5f);

        const TextureRef roughness = ref(from.roughness);
        const TextureRef metalness = from.has_metalness ? ref(from.metalness) : TextureRef{};
        const u32 first = static_cast<u32>(m_metadata.size());
        if (roughness.texture == metalness.texture)
          m.metallic_roughness_texture = roughness;
        else
        {
          // One texture has both here. Two of them can't be put together without decoding them, so the program gets
          // to know which ones they are.
          for (const auto &[key, texture] : {std::pair<StringView, u32>{"roughness_texture", roughness.texture},
                                             std::pair<StringView, u32>{"metallic_texture", metalness.texture}})
          {
            if (texture == INVALID_INDEX)
              continue;
            MetadataEntry entry{};
            entry.key = AU_TRY(m_arena.keep_text(key));
            entry.type = EMetaType::I64;
            entry.i = texture;
            m_metadata.push_back(entry);
          }
          const u32 added = static_cast<u32>(m_metadata.size()) - first;
          m.metadata = MetaRange{first - m.metadata.count, m.metadata.count + added};
          context.warn(String::format("FBX: the material '{}' has its roughness and metalness in different textures, "
                                      "which are only in its metadata",
                                      StringView(from.name).substr(0, 60)));
        }
        m.normal_texture = ref(from.pbr_normal);
        m.occlusion_texture = ref(from.occlusion);
        glow = color_of(from.pbr_emission_color, from.pbr_emission_factor, iamath::vec3{});
        m.emissive_texture = ref(from.pbr_emission_color);
        opacity = from.opacity.is_set && from.opacity.texture == INVALID_INDEX ? average(from.opacity.value) : 1.0f;
        opacity_texture = ref(from.opacity);

        if (from.ior.is_set && from.ior.value.x >= 1.0f)
        {
          m.extensions = m.extensions | EMaterialExtensions::Ior;
          m.ior = from.ior.value.x;
        }
        if (from.specular_strength.is_set || from.specular_tint.is_set)
        {
          m.extensions = m.extensions | EMaterialExtensions::Specular;
          m.specular.factor = number_of(from.specular_strength, 1.0f);
          m.specular.color_factor = color_of(from.specular_tint, Map{}, iamath::vec3{1.0f, 1.0f, 1.0f});
          m.specular.color_texture = ref(from.specular_tint);
        }
        if (number_of(from.transmission, 0.0f) > 0.0f)
        {
          m.extensions = m.extensions | EMaterialExtensions::Transmission;
          m.transmission.factor = number_of(from.transmission, 0.0f);
          m.transmission.texture = ref(from.transmission);
        }
        if (number_of(from.coat, 0.0f) > 0.0f)
        {
          m.extensions = m.extensions | EMaterialExtensions::Clearcoat;
          m.clearcoat.factor = number_of(from.coat, 0.0f);
          m.clearcoat.texture = ref(from.coat);
          m.clearcoat.roughness_factor = number_of(from.coat_roughness, 0.0f);
          m.clearcoat.roughness_texture = ref(from.coat_roughness);
          m.clearcoat.normal_texture = ref(from.coat_normal);
        }
        if (number_of(from.sheen, 0.0f) > 0.0f)
        {
          m.extensions = m.extensions | EMaterialExtensions::Sheen;
          m.sheen.color_factor = color_of(from.sheen_color, from.sheen, iamath::vec3{1.0f, 1.0f, 1.0f});
          m.sheen.color_texture = ref(from.sheen_color);
          m.sheen.roughness_factor = number_of(from.sheen_roughness, 0.3f);
          m.sheen.roughness_texture = ref(from.sheen_roughness);
        }
      }
      else
      {
        base = color_of(from.diffuse_color, from.diffuse_factor, iamath::vec3{1.0f, 1.0f, 1.0f});
        m.base_color_texture = ref(from.diffuse_color);
        m.metallic_factor = 0.0f;
        const f32 shininess = from.shininess.is_set ? std::max(from.shininess.value.x, 0.0f) : 0.0f;
        const bool is_phong = from.shading == ELegacyShading::Phong;
        // How wide a Phong highlight is, as roughness.
        m.roughness_factor = is_phong ? std::sqrt(2.0f / (shininess + 2.0f)) : 1.0f;
        m.normal_texture = ref(from.normal);
        glow = color_of(from.emission_color, from.emission_factor, iamath::vec3{});
        m.emissive_texture = ref(from.emission_color);
        if (from.transparency_color.is_set || from.transparency_factor.is_set)
        {
          const f32 color = from.transparency_color.is_set ? average(from.transparency_color.value) : 1.0f;
          const f32 factor = from.transparency_factor.is_set ? from.transparency_factor.value.x : 1.0f;
          opacity = 1.0f - color * factor;
          // Some programs write 1 for materials that are not transparent, and nobody exports what can't be seen.
          if (!(opacity > 0.0f))
            opacity = 1.0f;
        }
        opacity_texture = ref(from.transparency_color);
        if (opacity_texture.texture == INVALID_INDEX)
          opacity_texture = ref(from.transparency_factor);

        m.extensions = EMaterialExtensions::Legacy;
        LegacyParams &old = m.legacy;
        old.shading = from.shading;
        const auto plain = [](const Map &color, const Map &factor) -> iamath::vec3 {
          return color_of(Map{color.is_set, color.value, INVALID_INDEX}, factor, iamath::vec3{});
        };
        old.diffuse = plain(from.diffuse_color, from.diffuse_factor);
        old.specular = plain(from.specular_color, from.specular_factor);
        old.ambient = plain(from.ambient_color, from.ambient_factor);
        old.emissive = plain(from.emission_color, from.emission_factor);
        old.shininess = shininess;
        old.opacity = opacity;
        old.diffuse_texture = m.base_color_texture;
        old.specular_texture = ref(from.specular_color);
        old.ambient_texture = ref(from.ambient_color);
        old.emissive_texture = m.emissive_texture;
        old.shininess_texture = ref(from.shininess);
        old.opacity_texture = opacity_texture;
        old.bump_texture = ref(from.bump);
      }

      m.base_color_factor = iamath::vec4{base.x, base.y, base.z, opacity};
      const f32 strongest = std::max(std::max(glow.x, glow.y), glow.z);
      if (strongest > 1.0f && std::isfinite(strongest))
      {
        m.extensions = m.extensions | EMaterialExtensions::EmissiveStrength;
        m.emissive_strength = strongest;
        glow = iamath::vec3{glow.x / strongest, glow.y / strongest, glow.z / strongest};
      }
      m.emissive_factor = glow;
      if (opacity < 1.0f || opacity_texture.texture != INVALID_INDEX)
        m.alpha_mode = EAlphaMode::Blend;
      if (opacity_texture.texture != INVALID_INDEX &&
          (m.base_color_texture.texture == INVALID_INDEX ||
           m_textures[opacity_texture.texture].image != m_textures[m.base_color_texture.texture].image))
        context.warn(String::format("FBX: the material '{}' has its opacity in a texture of its own, and only the "
                                    "alpha of the base colour counts",
                                    StringView(from.name).substr(0, 60)));
      m_materials.push_back(m);
      return {};
    }

    auto FbxBuilder::add_cameras_and_lights(const Document &in, Context &context) -> Result<void>
    {
      for (const CameraRecord &from : in.cameras)
      {
        Camera camera = from.data;
        camera.name = AU_TRY(m_arena.keep_text(from.name));
        m_cameras.push_back(camera);
      }
      for (const LightRecord &from : in.lights)
      {
        Light light = from.data;
        light.name = AU_TRY(m_arena.keep_text(from.name));
        m_lights.push_back(light);
        if (from.has_shape)
          context.warn(String::format("FBX: the light '{}' is an area or a volume, and becomes a point",
                                      StringView(from.name).substr(0, 60)));
      }
      return {};
    }

    auto FbxBuilder::add_node(const Document &in, u32 index, const Limits &limits, Context &context) -> Result<void>
    {
      const u32 number = m_order[index];
      const NodeRecord &from = in.nodes[number];
      Node node{};
      node.name = AU_TRY(m_arena.keep_text(from.name));
      node.parent = m_parents[index];
      node.camera = from.camera;
      node.light = from.light;
      node.metadata = AU_TRY(metadata_of(from.props));
      Vec<u32> children;
      for (const u32 child : m_children[number])
        children.push_back(m_place[child]);
      node.children = AU_TRY(m_arena.keep(children));
      node.translation = from.translation;
      node.rotation = unit_quat(from.rotation);
      node.scale = from.scale;
      node.local_matrix = iamath::compose(node.translation, node.rotation, node.scale);
      node.world_matrix =
          node.parent == INVALID_INDEX ? node.local_matrix : m_nodes[node.parent].world_matrix * node.local_matrix;
      if (from.mesh != INVALID_INDEX)
        node.meshes = AU_TRY(add_meshes(in, number, limits, context));
      m_nodes.push_back(node);
      return {};
    }

    /** @brief True if a position of the mesh has no weight. */
    auto has_unmoved(const SkinRecord &skin, const MeshRecord &mesh) -> bool
    {
      for (usize place = 0; place < mesh.positions.size(); ++place)
      {
        if (place + 1 >= skin.begin.size())
          return true;
        bool is_moved = false;
        for (u32 i = skin.begin[place]; i < skin.begin[place + 1] && !is_moved; ++i)
          is_moved = skin.weights[i].weight > 0.0f && skin.clusters[skin.weights[i].cluster].node != INVALID_INDEX;
        if (!is_moved)
          return true;
      }
      return false;
    }

    /** @brief Finds the corners that are the same. Those of different positions never are, as they can move apart. */
    auto weld(const MeshRecord &mesh) -> Welded
    {
      AU_ENSURES(result, result.number.size() == mesh.corners.size());
      Welded out;
      out.number = mesh.corners;
      for (const Layer &layer : mesh.layers)
      {
        // By value: many programs write a value of its own for each corner.
        Welder<4> values;
        Vec<u32> same;
        for (const iamath::vec4 &v : layer.values)
          same.push_back(values.add({weld_bits(v.x), weld_bits(v.y), weld_bits(v.z), weld_bits(v.w)}).first);
        Welder<2> pairs;
        for (usize i = 0; i < out.number.size(); ++i)
          out.number[i] = pairs.add({out.number[i], same[layer.indices[i]]}).first;
      }
      Welder<1> numbers;
      for (usize i = 0; i < out.number.size(); ++i)
      {
        const auto [number, is_new] = numbers.add({out.number[i]});
        out.number[i] = number;
        if (is_new)
          out.corner.push_back(static_cast<u32>(i));
      }
      return out;
    }

    auto parts_of(const MeshRecord &mesh) -> Vec<Part>
    {
      Vec<Part> out;
      Welder<2> known;
      for (usize i = 0; i < mesh.faces.size(); ++i)
      {
        const Face &face = mesh.faces[i];
        const EPrimitive primitive = face.count == 1   ? EPrimitive::Points
                                     : face.count == 2 ? EPrimitive::Lines
                                                       : EPrimitive::Triangles;
        const auto [part, is_new] = known.add({face.material, static_cast<u32>(primitive)});
        if (is_new)
        {
          Part added;
          added.material = face.material;
          added.primitive = primitive;
          out.push_back(std::move(added));
        }
        out[part].faces.push_back(static_cast<u32>(i));
      }
      return out;
    }

    // Nodes with the same mesh share it, unless they have other materials or vertices that only follow the node.
    auto FbxBuilder::add_meshes(const Document &in, u32 node, const Limits &limits, Context &context)
        -> Result<Span<const u32> AU_IN(arena)>
    {
      const NodeRecord &owner = in.nodes[node];
      const MeshRecord &from = in.meshes[owner.mesh];
      const bool is_own =
          owner.materials != from.materials || (from.skin != INVALID_INDEX && has_unmoved(in.skins[from.skin], from));
      const auto [drawn, is_new] = m_drawn.add({owner.mesh, is_own ? node : INVALID_INDEX});
      if (!is_new)
        return m_drawn_meshes[drawn];

      m_corners += from.corners.size();
      if (from.corners.size() > limits.max_indices || m_corners > MAX_DRAWN)
        return fail(too_large("there are more vertices than the limit"));
      if (from.is_subdivided)
        context.warn(String::format("FBX: the mesh '{}' is subdivided when it is drawn, and only what it is made from "
                                    "is imported",
                                    StringView(owner.name).substr(0, 60)));
      Joints joints;
      if (from.skin != INVALID_INDEX)
      {
        joints = AU_TRY(add_skeleton(in, node));
        if (!in.skins[from.skin].is_linear)
          context.warn(String::format("FBX: the skin of '{}' uses dual quaternions, and becomes a linear one",
                                      StringView(owner.name).substr(0, 60)));
      }
      const Welded welded = weld(from);
      const u32 first = static_cast<u32>(m_meshes.size());
      for (const Part &part : parts_of(from))
        AU_TRY_DISCARD(add_part(in, node, welded, part, joints, limits));
      Vec<u32> added;
      for (u32 i = first; i < m_meshes.size(); ++i)
        added.push_back(i);
      const Span<const u32> kept = AU_TRY(m_arena.keep(added));
      m_drawn_meshes.push_back(kept);
      return kept;
    }

    auto FbxBuilder::add_part(const Document &in, u32 node, const Welded &welded, const Part &part,
                              const Joints &joints, const Limits &limits) -> Result<void>
    {
      const NodeRecord &owner = in.nodes[node];
      const MeshRecord &from = in.meshes[owner.mesh];

      // The vertices of this part, each as one of the corners that it comes from.
      Vec<u32> vertices;
      Vec<u32> indices;
      HashMap<u32, u32> vertex_of; // By number.
      Vec<u32> polygon;
      Vec<u32> triangles;
      for (const u32 number : part.faces)
      {
        const Face &face = from.faces[number];
        triangles.clear();
        if (part.primitive == EPrimitive::Triangles)
        {
          polygon.clear();
          for (u32 i = 0; i < face.count; ++i)
            polygon.push_back(from.corners[face.begin + i]);
          m_triangulator.cut(from.positions, polygon, triangles);
        }
        else
          for (u32 i = 0; i < face.count; ++i)
            triangles.push_back(i);
        for (const u32 at : triangles)
        {
          const u32 corner = face.begin + at;
          const u32 next = static_cast<u32>(vertices.size());
          const auto known = vertex_of.get(welded.number[corner]);
          const u32 vertex = known ? known->get() : next;
          if (vertex == next)
          {
            vertices.push_back(welded.corner[welded.number[corner]]);
            vertex_of.insert_or_assign(welded.number[corner], vertex);
          }
          indices.push_back(vertex);
        }
      }
      if (vertices.size() > limits.max_vertices)
        return fail(too_large("a mesh has more vertices than the limit"));

      Mesh mesh{};
      const StringView name = from.name.empty() ? StringView(owner.name) : StringView(from.name);
      mesh.name = AU_TRY(m_arena.keep_text(name));
      mesh.metadata = AU_TRY(metadata_of(from.props));
      mesh.primitive = part.primitive;
      mesh.vertex_count = static_cast<u32>(vertices.size());
      mesh.material = part.material < owner.materials.size() ? owner.materials[part.material] : default_material();
      if (part.primitive != EPrimitive::Points)
        mesh.indices = AU_TRY(keep_indices(m_arena, indices, vertices.size()));

      Vec<u32> places; // Which position each vertex has.
      Vec<iamath::vec3> positions;
      for (const u32 corner : vertices)
      {
        places.push_back(from.corners[corner]);
        positions.push_back(from.positions[from.corners[corner]]);
      }
      mesh.positions = AU_TRY(m_arena.keep(positions));
      mesh.bounds = bounds_of(mesh.positions);

      Vec<iamath::vec3> normals;
      Vec<iamath::vec4> tangents;
      Vec<UvSet> uvs;
      Vec<ColorSet> colors;
      for (const Layer &layer : from.layers)
      {
        const auto value = [&layer, &vertices](usize vertex) -> iamath::vec4 {
          return layer.values[layer.indices[vertices[vertex]]];
        };
        switch (layer.kind)
        {
        case ELayer::Normal:
          for (usize i = 0; i < vertices.size(); ++i)
          {
            const iamath::vec4 v = value(i);
            normals.push_back(iamath::vec3{v.x, v.y, v.z});
          }
          break;
        case ELayer::Tangent:
          for (usize i = 0; i < vertices.size(); ++i)
          {
            const iamath::vec4 v = value(i);
            tangents.push_back(iamath::vec4{v.x, v.y, v.z, 1.0f});
          }
          break;
        case ELayer::Bitangent:
          for (usize i = 0; i < vertices.size() && i < normals.size() && i < tangents.size(); ++i)
          {
            const iamath::vec4 v = value(i);
            const iamath::vec3 side = cross(normals[i], iamath::vec3{tangents[i].x, tangents[i].y, tangents[i].z});
            if (dot(side, iamath::vec3{v.x, v.y, v.z}) < 0.0f)
              tangents[i].w = -1.0f;
          }
          break;
        case ELayer::TexCoord:
          if (uvs.size() < MAX_SETS)
          {
            Vec<iamath::vec2> uv;
            for (usize i = 0; i < vertices.size(); ++i)
            {
              const iamath::vec4 v = value(i);
              uv.push_back(iamath::vec2{v.x, 1.0f - v.y}); // From the bottom left to the top left.
            }
            UvSet set{};
            set.name = AU_TRY(m_arena.keep_text(layer.name));
            set.uv = AU_TRY(m_arena.keep(uv));
            uvs.push_back(set);
          }
          break;
        case ELayer::Color:
          if (colors.size() < MAX_SETS)
          {
            Vec<iamath::vec4> rgba;
            for (usize i = 0; i < vertices.size(); ++i)
              rgba.push_back(value(i));
            ColorSet set{};
            set.name = AU_TRY(m_arena.keep_text(layer.name));
            set.rgba = AU_TRY(m_arena.keep(rgba));
            colors.push_back(set);
          }
          break;
        }
      }
      mesh.normals = AU_TRY(m_arena.keep(normals));
      mesh.tangents = AU_TRY(m_arena.keep(tangents));
      mesh.uv_sets = AU_TRY(m_arena.keep(uvs));
      mesh.color_sets = AU_TRY(m_arena.keep(colors));
      if (joints.skeleton != INVALID_INDEX)
        AU_TRY_DISCARD(add_weights(in, in.skins[from.skin], joints, places, mesh));
      AU_TRY_DISCARD(add_morph_targets(in, from, places, mesh));
      m_meshes.push_back(mesh);
      return {};
    }

    auto FbxBuilder::add_skeleton(const Document &in, u32 node) -> Result<Joints>
    {
      const MeshRecord &mesh = in.meshes[in.nodes[node].mesh];
      const SkinRecord &skin = in.skins[mesh.skin];
      Joints joints;
      Vec<u32> nodes;
      Vec<iamath::mat4> given;
      for (const Cluster &cluster : skin.clusters)
      {
        const bool exists = cluster.node < m_place.size() && m_place[cluster.node] != INVALID_INDEX;
        joints.of_cluster.push_back(exists ? static_cast<u32>(nodes.size()) : INVALID_INDEX);
        if (!exists)
          continue;
        nodes.push_back(m_place[cluster.node]);
        given.push_back(iamath::from_numbers(cluster.inverse_bind));
      }
      if (has_unmoved(skin, mesh))
      {
        // The transform of a node with a skin doesn't count, so the node itself has to be a joint for these.
        joints.unmoved = static_cast<u32>(nodes.size());
        nodes.push_back(m_place[node]);
        given.push_back(iamath::mat4{});
      }
      if (nodes.empty())
        return joints;
      if (nodes.size() > 65535)
        return fail(too_large("a skin has too many joints"));

      const JointOrder order = order_joints(nodes, m_parents);
      for (u32 &joint : joints.of_cluster)
        if (joint != INVALID_INDEX)
          joint = order.new_index[joint];
      if (joints.unmoved != INVALID_INDEX)
        joints.unmoved = order.new_index[joints.unmoved];
      Vec<iamath::mat4> inverse_bind;
      inverse_bind.resize(given.size(), iamath::mat4{});
      for (usize i = 0; i < given.size(); ++i)
        inverse_bind[order.new_index[i]] = given[i];

      Skeleton skeleton{};
      skeleton.name = AU_TRY(m_arena.keep_text(skin.name));
      skeleton.root_node = order.root;
      skeleton.joint_nodes = AU_TRY(m_arena.keep(order.nodes));
      skeleton.joint_parents = AU_TRY(m_arena.keep(order.parents));
      skeleton.inverse_bind = AU_TRY(m_arena.keep(inverse_bind));
      joints.skeleton = static_cast<u32>(m_skeletons.size());
      m_skeletons.push_back(skeleton);
      return joints;
    }

    auto FbxBuilder::add_weights(const Document &in, const SkinRecord &skin, const Joints &joints,
                                 const Vec<u32> &places, Mesh AU_IN(arena) & mesh) -> Result<void>
    {
      AU_UNUSED(in);
      Vec<Vec<u32>> joint_sets;
      Vec<Vec<f32>> weight_sets;
      for (usize set = 0; set < 2; ++set)
      {
        joint_sets.push_back(Vec<u32>());
        weight_sets.push_back(Vec<f32>());
        joint_sets[set].resize(places.size() * 4, 0);
        weight_sets[set].resize(places.size() * 4, 0.0f);
      }
      bool needs_second = false;
      for (usize v = 0; v < places.size(); ++v)
      {
        const u32 place = places[v];
        usize count = 0;
        f64 sum = 0.0;
        if (usize{place} + 1 < skin.begin.size())
          for (u32 i = skin.begin[place]; i < skin.begin[place + 1] && count < 8; ++i)
          {
            const Weight &weight = skin.weights[i];
            const u32 joint = joints.of_cluster[weight.cluster];
            if (joint == INVALID_INDEX || !(weight.weight > 0.0f) || !std::isfinite(weight.weight))
              continue;
            joint_sets[count / 4][v * 4 + count % 4] = joint;
            weight_sets[count / 4][v * 4 + count % 4] = weight.weight;
            sum += weight.weight;
            ++count;
          }
        if (count == 0)
        {
          joint_sets[0][v * 4] = joints.unmoved == INVALID_INDEX ? 0 : joints.unmoved;
          weight_sets[0][v * 4] = 1.0f;
          continue;
        }
        needs_second = needs_second || count > 4;
        for (Vec<f32> &set : weight_sets)
          for (usize c = 0; c < 4; ++c)
            set[v * 4 + c] = static_cast<f32>(set[v * 4 + c] / sum);
      }
      if (!needs_second)
      {
        joint_sets.pop_back();
        weight_sets.pop_back();
      }
      mesh.skin = AU_TRY(keep_influences(m_arena, joint_sets, weight_sets));
      mesh.skeleton = joints.skeleton;
      return {};
    }

    auto targets_of(const Document &in, const MeshRecord &mesh) -> Vec<Target>
    {
      Vec<Target> out;
      for (const u32 channel : mesh.channels)
        for (u32 key = 0; key < in.channels[channel].keys.size(); ++key)
          out.push_back(Target{channel, key});
      return out;
    }

    auto FbxBuilder::add_morph_targets(const Document &in, const MeshRecord &from, const Vec<u32> &places,
                                       Mesh AU_IN(arena) & mesh) -> Result<void>
    {
      if (from.channels.empty())
        return {};
      Vec<iamath::vec3> moved; // By position. All zero between the targets.
      moved.resize(from.positions.size());
      const auto at_vertices = [&moved, &places](const ShapeRecord &shape, const Vec<iamath::vec3> &deltas) {
        for (usize i = 0; i < deltas.size(); ++i)
          if (shape.places[i] < moved.size())
            moved[shape.places[i]] = deltas[i];
        Vec<iamath::vec3> out;
        for (const u32 place : places)
          out.push_back(moved[place]);
        for (const u32 place : shape.places)
          if (place < moved.size())
            moved[place] = iamath::vec3{};
        return out;
      };

      Vec<MorphTarget> targets;
      Vec<f32> weights;
      for (const Target &at : targets_of(in, from))
      {
        const ShapeChannel &channel = in.channels[at.channel];
        const ShapeRecord &shape = in.shapes[channel.keys[at.key].shape];
        MorphTarget target{};
        // The name of the slider, and for the steps on the way to its end that of the shape.
        const bool is_end = at.key + 1 == channel.keys.size() && !channel.name.empty();
        target.name = AU_TRY(m_arena.keep_text(is_end ? StringView(channel.name) : StringView(shape.name)));
        target.position_deltas = AU_TRY(m_arena.keep(at_vertices(shape, shape.positions)));
        if (!shape.normals.empty() && !mesh.normals.empty())
          target.normal_deltas = AU_TRY(m_arena.keep(at_vertices(shape, shape.normals)));
        targets.push_back(target);
        weights.push_back(shares_at(channel, channel.weight)[at.key]);
      }
      mesh.morph_targets = AU_TRY(m_arena.keep(targets));
      mesh.morph_default_weights = AU_TRY(m_arena.keep(weights));
      return {};
    }

    /** @brief Adds the curve of a node, unless it only says where the node is anyway. */
    auto FbxBuilder::add_channel(u32 node, EChannelPath path, const Keys &keys, const iamath::vec4 &rest,
                                 Vec<Channel AU_IN(arena)> &out) -> Result<void>
    {
      const bool is_rotation = path == EChannelPath::Rotation;
      const u32 width = is_rotation ? 4 : 3;
      Vec<f32> times;
      Vec<f32> values;
      bool is_rest = true;
      for (usize i = 0; i < keys.times.size(); ++i)
      {
        const f32 time = static_cast<f32>(keys.times[i]);
        if (!std::isfinite(time) || (!times.empty() && !(time > times[times.size() - 1])))
          continue;
        iamath::vec4 value = keys.values[i];
        if (is_rotation)
        {
          const iamath::quat q = unit_quat(value);
          value = iamath::vec4{q.x, q.y, q.z, q.w};
          // q and -q are the same rotation, and the one that is closer to the last key gives the shorter way.
          const usize last = values.size();
          const iamath::vec4 before =
              last < 4 ? rest : iamath::vec4{values[last - 4], values[last - 3], values[last - 2], values[last - 1]};
          if (value.x * before.x + value.y * before.y + value.z * before.z + value.w * before.w < 0.0f)
            value = iamath::vec4{-value.x, -value.y, -value.z, -value.w};
        }
        const auto is_near = [](f32 a, f32 b) -> bool { return std::fabs(a - b) <= 1.0e-6f * (1.0f + std::fabs(b)); };
        is_rest = is_rest && is_near(value.x, rest.x) && is_near(value.y, rest.y) && is_near(value.z, rest.z) &&
                  (!is_rotation || is_near(value.w, rest.w));
        times.push_back(time);
        values.push_back(value.x);
        values.push_back(value.y);
        values.push_back(value.z);
        if (is_rotation)
          values.push_back(value.w);
      }
      if (times.empty() || is_rest)
        return {};
      Channel channel{};
      channel.node = node;
      channel.path = path;
      channel.width = width;
      channel.times = AU_TRY(m_arena.keep(times));
      channel.values = AU_TRY(m_arena.keep(values));
      out.push_back(channel);
      return {};
    }

    // A channel has the weights of all targets at each key, so the curves of all sliders of a mesh go together.
    auto FbxBuilder::morph_channel(const Document &in, const MeshRecord &mesh, const AnimationRecord &from,
                                   const HashMap<u32, u32> &animated, const Limits &limits)
        -> Result<Channel AU_IN(arena)>
    {
      Vec<Option<Keys>> keys; // For each channel of the mesh.
      Vec<u32> all_times;     // Their bits, which have the same order as the numbers, because none is below 0.
      const auto add_time = [&all_times](f64 time) -> void {
        if (const f32 t = static_cast<f32>(time); std::isfinite(t) && t >= 0.0f)
          all_times.push_back(weld_bits(t));
      };
      for (const u32 number : mesh.channels)
      {
        const auto found = animated.get(number);
        if (!found)
        {
          keys.push_back(nullopt);
          continue;
        }
        Keys cut = keys_from(from.channels[found->get()].weight, from.begin);
        const Vec<ShapeKey> &shapes = in.channels[number].keys;
        for (usize i = 0; i < cut.times.size(); ++i)
        {
          add_time(cut.times[i]);
          if (i == 0 || shapes.size() < 2)
            continue;
          // Where a slider passes a shape, the shares of the shapes have a corner.
          const f64 start = cut.values[i - 1].x;
          const f64 end = cut.values[i].x;
          m_crossings += shapes.size();
          if (m_crossings > MAX_CROSSINGS)
            return fail(too_large("the animations of the morph targets are too long"));
          for (usize s = 0; s <= shapes.size(); ++s)
          {
            const f64 weight = s == shapes.size() ? 0.0 : shapes[s].weight;
            if ((start < weight && weight < end) || (end < weight && weight < start))
              add_time(cut.times[i - 1] + (cut.times[i] - cut.times[i - 1]) * (weight - start) / (end - start));
          }
        }
        keys.push_back(std::move(cut));
      }
      std::ranges::sort(all_times);

      Vec<f32> times;
      for (usize i = 0; i < all_times.size(); ++i)
        if (i == 0 || all_times[i] != all_times[i - 1])
          times.push_back(std::bit_cast<f32>(all_times[i]));
      const usize width = targets_of(in, mesh).size();
      Channel channel{};
      channel.path = EChannelPath::MorphWeights;
      channel.width = static_cast<u32>(width);
      if (times.empty() || width == 0)
        return channel;
      if (u64{times.size()} > limits.max_arena_bytes / sizeof(f32) / width)
        return fail(too_large("the animations of the morph targets need more memory than the limit"));

      Vec<f32> values;
      values.resize(times.size() * width, 0.0f);
      usize offset = 0;
      for (usize c = 0; c < mesh.channels.size(); ++c)
      {
        const ShapeChannel &slider = in.channels[mesh.channels[c]];
        const bool moves = keys[c].has_value();
        const Keys none;
        Curve curve(moves ? *keys[c] : none);
        for (usize i = 0; i < times.size(); ++i)
        {
          const Vec<f32> shares = shares_at(slider, moves ? curve.at(times[i]) : slider.weight);
          for (usize s = 0; s < shares.size(); ++s)
            values[i * width + offset + s] = shares[s];
        }
        offset += slider.keys.size();
      }
      channel.times = AU_TRY(m_arena.keep(times));
      channel.values = AU_TRY(m_arena.keep(values));
      return channel;
    }

    auto FbxBuilder::add_clip(const Document &in, const AnimationRecord &from, const Limits &limits) -> Result<void>
    {
      AnimationClip clip{};
      clip.name = AU_TRY(m_arena.keep_text(from.name));
      if (from.begin != 0.0) // A clip starts at 0, wherever it was in the file.
        clip.metadata = AU_TRY(metadata_of(number_prop("start_time", from.begin)));

      Vec<Channel> channels;
      for (const NodeKeys &keys : from.nodes)
      {
        const u32 node = keys.node < m_place.size() ? m_place[keys.node] : INVALID_INDEX;
        if (node == INVALID_INDEX)
          continue;
        const iamath::vec3 t = m_nodes[node].translation;
        const iamath::quat r = m_nodes[node].rotation;
        const iamath::vec3 s = m_nodes[node].scale;
        AU_TRY_DISCARD(add_channel(node, EChannelPath::Translation, keys_from(keys.translation, from.begin),
                                   iamath::vec4{t.x, t.y, t.z, 0.0f}, channels));
        AU_TRY_DISCARD(add_channel(node, EChannelPath::Rotation, keys_from(keys.rotation, from.begin),
                                   iamath::vec4{r.x, r.y, r.z, r.w}, channels));
        AU_TRY_DISCARD(add_channel(node, EChannelPath::Scale, keys_from(keys.scale, from.begin),
                                   iamath::vec4{s.x, s.y, s.z, 0.0f}, channels));
      }

      HashMap<u32, u32> animated; // Which of from.channels moves a slider.
      for (usize i = 0; i < from.channels.size(); ++i)
        animated.insert_or_assign(from.channels[i].channel, static_cast<u32>(i));
      HashMap<u32, u32> done; // For each mesh, where its channel is.
      for (u32 node = 0; node < m_order.size(); ++node)
      {
        const u32 number = in.nodes[m_order[node]].mesh;
        if (number == INVALID_INDEX || m_nodes[node].meshes.empty())
          continue;
        if (const auto known = done.get(number))
        {
          Channel again = channels[known->get()];
          again.node = node;
          channels.push_back(again);
          continue;
        }
        const MeshRecord &mesh = in.meshes[number];
        bool moves = false;
        for (const u32 slider : mesh.channels)
          moves = moves || animated.get(slider).has_value();
        if (!moves)
          continue;
        Channel channel = AU_TRY(morph_channel(in, mesh, from, animated, limits));
        if (channel.times.empty())
          continue;
        channel.node = node;
        done.insert_or_assign(number, static_cast<u32>(channels.size()));
        channels.push_back(channel);
      }

      if (channels.empty())
        return {}; // Many programs write an animation in which nothing moves.
      const f32 length = static_cast<f32>(from.end - from.begin);
      clip.duration = std::isfinite(length) ? std::max(length, 0.0f) : 0.0f;
      for (const Channel &channel : channels)
        clip.duration = std::max(clip.duration, channel.times[channel.times.size() - 1]);
      clip.channels = AU_TRY(m_arena.keep(channels));
      m_clips.push_back(clip);
      return {};
    }

    auto FbxBuilder::build(const Document &in, const Limits &limits, Context &context) -> Result<SceneData AU_IN(arena)>
    {
      for (usize i = 0; i < in.warnings.size() && i < MAX_WARNINGS; ++i)
        context.warn(String::format("FBX: {}", in.warnings[i]));
      if (in.has_curves)
        context.warn(String("FBX: curves and NURBS surfaces are left out"));
      if (in.has_caches)
        context.warn(String("FBX: the vertices of a mesh are animated by another file, which is left out"));

      m_mesh_of.resize(in.materials.size(), INVALID_INDEX);
      for (const NodeRecord &node : in.nodes)
        if (node.mesh != INVALID_INDEX)
          for (const u32 material : node.materials)
            if (material < m_mesh_of.size() && m_mesh_of[material] == INVALID_INDEX)
              m_mesh_of[material] = node.mesh;

      AU_TRY_DISCARD(order_nodes(in, limits));
      AU_TRY_DISCARD(add_images(in, context));
      for (u32 i = 0; i < in.materials.size(); ++i)
        AU_TRY_DISCARD(add_material(in, i, context));
      AU_TRY_DISCARD(add_cameras_and_lights(in, context));
      for (u32 i = 0; i < m_order.size(); ++i)
        AU_TRY_DISCARD(add_node(in, i, limits, context));
      for (const AnimationRecord &animation : in.animations)
        AU_TRY_DISCARD(add_clip(in, animation, limits));
      if (m_triangulator.gave_up())
        context.warn(String("FBX: some polygons are too large to be cut into triangles exactly"));
      if (m_materials.empty())
        AU_UNUSED(default_material());

      SceneData scene{};
      scene.info.source_format = EFormat::Fbx;
      scene.info.format_version = AU_TRY(m_arena.keep_text(String::format("{}", in.version)));
      scene.info.generator = AU_TRY(m_arena.keep_text(in.generator));
      scene.info.source_up_axis = in.up;
      scene.info.source_handedness = in.is_left_handed ? EHandedness::Left : EHandedness::Right;
      scene.info.source_unit_to_metres = in.unit;
      if (std::isfinite(in.frame_rate) && in.frame_rate > 0.0)
        scene.scene_metadata = AU_TRY(metadata_of(number_prop("frames_per_second", in.frame_rate)));
      scene.nodes = AU_TRY(m_arena.keep(m_nodes));
      scene.root_nodes = AU_TRY(m_arena.keep(m_roots));
      scene.meshes = AU_TRY(m_arena.keep(m_meshes));
      scene.materials = AU_TRY(m_arena.keep(m_materials));
      scene.textures = AU_TRY(m_arena.keep(m_textures));
      scene.images = AU_TRY(m_arena.keep(m_images));
      scene.skeletons = AU_TRY(m_arena.keep(m_skeletons));
      scene.clips = AU_TRY(m_arena.keep(m_clips));
      scene.cameras = AU_TRY(m_arena.keep(m_cameras));
      scene.lights = AU_TRY(m_arena.keep(m_lights));
      scene.metadata = AU_TRY(m_arena.keep(m_metadata));
      return scene;
    }
  } // namespace

  auto import_fbx(const Arena &AU_IN(arena) arena, Span<const u8> bytes, const ImportOptions &options, Context &context)
      -> Result<SceneData AU_IN(arena)>
  {
    const Document document = AU_TRY(parse(bytes, options.limits, f64{options.curve_tolerance}));
    FbxBuilder builder(arena);
    return builder.build(document, options.limits, context);
  }
} // namespace impw::internal

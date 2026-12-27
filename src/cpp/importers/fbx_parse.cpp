// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// The border to ufbx, which parses FBX files and works out their transforms and curves. Here its pointers become
// indices, and what fbx.cpp relies on is checked.

module;

#include <auxid/macros.hpp>

#include "ufbx.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

module impaws.fbx;

import impaws.importers;
import impaws.arena;

AU_PROFILE(trusted, "ufbx is a C library: its lists are a pointer and a count, and every pointer in a scene is null or "
                    "leads to an element of the same scene, which is freed after everything is copied");

namespace impaws::internal::fbx
{
  namespace
  {
    /** @brief Frees what ufbx returned. */
    template<typename T, void (*FREE)(T *)> class AU_TRUSTED("owns the data, and frees it") Owned
    {
  public:
      explicit Owned(T *data) : m_data(data)
      {
      }

      Owned(const Owned &) = delete;
      auto operator=(const Owned &) -> Owned & = delete;

      ~Owned()
      {
        FREE(m_data);
      }

  private:
      T *m_data;
    };

    auto broken(StringView what) -> Error
    {
      return Error::with_status(Status::ParseError, String::format("FBX: {}", what));
    }

    auto text(const ufbx_string &from) -> String
    {
      return String(StringView(from.data, from.length));
    }

    /** @brief The number of an element among those of its type. */
    template<typename T> auto index_of(const T *element) -> u32
    {
      return element == nullptr ? INVALID_INDEX : element->typed_id;
    }

    auto f(ufbx_real x) -> f32
    {
      return static_cast<f32>(x);
    }

    auto vec3(const ufbx_vec3 &v) -> iamath::vec3
    {
      return {f(v.x), f(v.y), f(v.z)};
    }

    auto props_of(const ufbx_props &from) -> Vec<PropRecord>
    {
      Vec<PropRecord> out;
      for (const ufbx_prop &prop : from.props)
      {
        if ((prop.flags & UFBX_PROP_FLAG_USER_DEFINED) == 0)
          continue;
        PropRecord record;
        record.name = text(prop.name);
        record.i = prop.value_int;
        record.f = prop.value_real;
        record.v = vec3(prop.value_vec3);
        switch (prop.type)
        {
        case UFBX_PROP_BOOLEAN:
          record.type = MetaType::Bool;
          break;
        case UFBX_PROP_INTEGER:
          record.type = MetaType::I64;
          break;
        case UFBX_PROP_NUMBER:
        case UFBX_PROP_DISTANCE:
          record.type = MetaType::F64;
          break;
        case UFBX_PROP_VECTOR:
        case UFBX_PROP_COLOR:
        case UFBX_PROP_COLOR_WITH_ALPHA:
        case UFBX_PROP_TRANSLATION:
        case UFBX_PROP_ROTATION:
        case UFBX_PROP_SCALING:
          record.type = MetaType::Vec3;
          break;
        case UFBX_PROP_STRING:
        case UFBX_PROP_DATE_TIME:
          record.type = MetaType::String;
          record.string = text(prop.value_str);
          break;
        default:
          continue;
        }
        out.push_back(std::move(record));
      }
      return out;
    }

    auto materials_of(const ufbx_material_list &from) -> Vec<u32>
    {
      Vec<u32> out;
      for (const ufbx_material *material : from)
        out.push_back(index_of(material));
      return out;
    }

    auto node_of(const ufbx_node &from) -> NodeRecord
    {
      NodeRecord out;
      out.name = text(from.name);
      out.parent = index_of(from.parent);
      out.mesh = index_of(from.mesh);
      out.camera = index_of(from.camera);
      out.light = index_of(from.light);
      const ufbx_transform &at = from.local_transform;
      out.translation = vec3(at.translation);
      out.rotation = {f(at.rotation.x), f(at.rotation.y), f(at.rotation.z), f(at.rotation.w)};
      out.scale = vec3(at.scale);
      out.materials = materials_of(from.materials);
      out.props = props_of(from.props);
      return out;
    }

    auto wide(const ufbx_vec2 &v) -> iamath::vec4
    {
      return {f(v.x), f(v.y), 0.0f, 0.0f};
    }

    auto wide(const ufbx_vec3 &v) -> iamath::vec4
    {
      return {f(v.x), f(v.y), f(v.z), 0.0f};
    }

    auto wide(const ufbx_vec4 &v) -> iamath::vec4
    {
      return {f(v.x), f(v.y), f(v.z), f(v.w)};
    }

    auto wide(const ufbx_quat &v) -> iamath::vec4
    {
      return {f(v.x), f(v.y), f(v.z), f(v.w)};
    }

    template<typename T>
    auto add_layer(MeshRecord &mesh, LayerKind kind, const ufbx_string &name, const T &from) -> Result<void>
    {
      if (!from.exists)
        return {};
      Layer layer;
      layer.kind = kind;
      layer.name = text(name);
      for (const auto &value : from.values)
        layer.values.push_back(wide(value));
      for (const u32 index : from.indices)
      {
        if (index >= layer.values.size())
          return fail(broken("a corner of a mesh has an attribute that does not exist"));
        layer.indices.push_back(index);
      }
      if (layer.indices.size() != mesh.corners.size())
        return fail(broken("a mesh does not have an attribute for each corner"));
      mesh.layers.push_back(std::move(layer));
      return {};
    }

    auto mesh_of(const ufbx_mesh &from) -> Result<MeshRecord>
    {
      MeshRecord out;
      out.name = text(from.name);
      out.props = props_of(from.props);
      out.materials = materials_of(from.materials);
      out.is_subdivided =
          from.subdivision_display_mode != UFBX_SUBDIVISION_DISPLAY_DISABLED && from.subdivision_preview_levels != 0;
      for (const ufbx_vec3 &position : from.vertices)
        out.positions.push_back(vec3(position));
      for (const u32 corner : from.vertex_indices)
      {
        if (corner >= out.positions.size())
          return fail(broken("a corner of a mesh has a position that does not exist"));
        out.corners.push_back(corner);
      }
      for (usize i = 0; i < from.faces.count; ++i)
      {
        const ufbx_face &face = from.faces.data[i];
        if (face.index_begin > out.corners.size() || face.num_indices > out.corners.size() - face.index_begin)
          return fail(broken("a face of a mesh has corners that do not exist"));
        const bool is_hole = i < from.face_hole.count && from.face_hole.data[i];
        if (face.num_indices != 0 && !is_hole)
          out.faces.push_back(
              Face{face.index_begin, face.num_indices, i < from.face_material.count ? from.face_material.data[i] : 0});
      }

      AU_TRY_DISCARD(add_layer(out, LayerKind::Normal, ufbx_empty_string, from.vertex_normal));
      // Without all three, a tangent doesn't say which way the texture is turned.
      if (from.vertex_normal.exists && from.vertex_tangent.exists && from.vertex_bitangent.exists)
      {
        AU_TRY_DISCARD(add_layer(out, LayerKind::Tangent, ufbx_empty_string, from.vertex_tangent));
        AU_TRY_DISCARD(add_layer(out, LayerKind::Bitangent, ufbx_empty_string, from.vertex_bitangent));
      }
      for (const ufbx_uv_set &set : from.uv_sets)
        AU_TRY_DISCARD(add_layer(out, LayerKind::TexCoord, set.name, set.vertex_uv));
      for (const ufbx_color_set &set : from.color_sets)
        AU_TRY_DISCARD(add_layer(out, LayerKind::Color, set.name, set.vertex_color));

      if (from.skin_deformers.count != 0)
        out.skin = index_of(from.skin_deformers.data[0]);
      for (const ufbx_blend_deformer *deformer : from.blend_deformers)
        for (const ufbx_blend_channel *channel : deformer->channels)
          out.channels.push_back(index_of(channel));
      return out;
    }

    auto skin_of(const ufbx_skin_deformer &from) -> Result<SkinRecord>
    {
      SkinRecord out;
      out.name = text(from.name);
      out.is_linear =
          from.skinning_method == UFBX_SKINNING_METHOD_RIGID || from.skinning_method == UFBX_SKINNING_METHOD_LINEAR;
      for (const ufbx_skin_cluster *cluster : from.clusters)
      {
        const ufbx_matrix &m = cluster->geometry_to_bone;
        out.clusters.push_back(Cluster{index_of(cluster->bone_node),
                                       {f(m.m00), f(m.m10), f(m.m20), 0.0f, f(m.m01), f(m.m11), f(m.m21), 0.0f,
                                        f(m.m02), f(m.m12), f(m.m22), 0.0f, f(m.m03), f(m.m13), f(m.m23), 1.0f}});
      }
      for (const ufbx_skin_vertex &vertex : from.vertices)
      {
        out.begin.push_back(static_cast<u32>(out.weights.size()));
        if (vertex.weight_begin > from.weights.count || vertex.num_weights > from.weights.count - vertex.weight_begin)
          return fail(broken("a skin has weights that do not exist"));
        for (u32 i = 0; i < vertex.num_weights; ++i)
        {
          const ufbx_skin_weight &weight = from.weights.data[vertex.weight_begin + i];
          if (weight.cluster_index >= out.clusters.size())
            return fail(broken("a weight of a skin has a joint that does not exist"));
          out.weights.push_back(Weight{weight.cluster_index, f(weight.weight)});
        }
      }
      out.begin.push_back(static_cast<u32>(out.weights.size()));
      return out;
    }

    auto shape_of(const ufbx_blend_shape &from) -> Result<ShapeRecord>
    {
      ShapeRecord out;
      out.name = text(from.name);
      const usize count = from.offset_vertices.count;
      if (from.position_offsets.count != count ||
          (from.normal_offsets.count != 0 && from.normal_offsets.count != count))
        return fail(broken("a morph target is not complete"));
      for (usize i = 0; i < count; ++i)
      {
        const f32 weight = i < from.offset_weights.count ? f(from.offset_weights.data[i]) : 1.0f;
        out.places.push_back(from.offset_vertices.data[i]);
        out.positions.push_back(vec3(from.position_offsets.data[i]) * weight);
        if (from.normal_offsets.count != 0)
          out.normals.push_back(vec3(from.normal_offsets.data[i]) * weight);
      }
      return out;
    }

    auto channel_of(const ufbx_blend_channel &from) -> ShapeChannel
    {
      ShapeChannel out;
      out.name = text(from.name);
      out.weight = from.weight;
      for (const ufbx_blend_keyframe &key : from.keyframes)
        out.keys.push_back(ShapeKey{index_of(key.shape), key.target_weight});
      return out;
    }

    auto texture_of(const ufbx_texture &from) -> TextureRecord
    {
      TextureRecord out;
      out.name = text(from.name);
      out.image = from.has_file ? from.file_index : INVALID_INDEX;
      out.clamp_u = from.wrap_u == UFBX_WRAP_CLAMP;
      out.clamp_v = from.wrap_v == UFBX_WRAP_CLAMP;
      out.uv_set = text(from.uv_set);
      if (from.has_uv_transform)
      {
        const ufbx_matrix &m = from.uv_to_texture;
        out.transform = std::array<f32, 6>{f(m.m00), f(m.m01), f(m.m03), f(m.m10), f(m.m11), f(m.m13)};
      }
      return out;
    }

    /** @brief The index of the file behind a texture. Of several on top of each other, the first counts. */
    auto file_of(const ufbx_texture *texture) -> u32
    {
      if (texture == nullptr)
        return INVALID_INDEX;
      if (texture->has_file)
        return index_of(texture);
      for (const ufbx_texture *file : texture->file_textures)
        if (file->has_file)
          return index_of(file);
      return INVALID_INDEX;
    }

    auto map_of(const ufbx_material_map &from) -> Map
    {
      Map out;
      if (from.feature_disabled)
        return out;
      out.is_set = from.has_value;
      out.value = from.value_components <= 1 ? iamath::filled(f(from.value_real)) : vec3(from.value_vec3);
      if (from.texture_enabled)
        out.texture = file_of(from.texture);
      return out;
    }

    auto shading_of(ufbx_shader_type type) -> LegacyShading
    {
      return type == UFBX_SHADER_FBX_LAMBERT                                      ? LegacyShading::Lambert
             : type == UFBX_SHADER_FBX_PHONG || type == UFBX_SHADER_BLENDER_PHONG ? LegacyShading::Phong
                                                                                  : LegacyShading::Unknown;
    }

    auto material_of(const ufbx_material &from) -> MaterialRecord
    {
      MaterialRecord out;
      out.name = text(from.name);
      out.props = props_of(from.props);
      out.is_pbr = from.features.pbr.enabled;
      out.has_metalness = from.features.metalness.enabled;
      out.is_double_sided = from.features.double_sided.enabled;
      out.is_unlit = from.features.unlit.enabled;
      out.shading = shading_of(from.shader_type);

      const ufbx_material_pbr_maps &pbr = from.pbr;
      out.base_factor = map_of(pbr.base_factor);
      out.base_color = map_of(pbr.base_color);
      out.metalness = map_of(pbr.metalness);
      out.roughness = map_of(pbr.roughness);
      out.glossiness = map_of(pbr.glossiness);
      out.opacity = map_of(pbr.opacity);
      out.occlusion = map_of(pbr.ambient_occlusion);
      out.ior = map_of(pbr.specular_ior);
      out.specular_strength = map_of(pbr.specular_factor);
      out.specular_tint = map_of(pbr.specular_color);
      if (from.features.transmission.enabled)
        out.transmission = map_of(pbr.transmission_factor);
      if (from.features.coat.enabled)
      {
        out.coat = map_of(pbr.coat_factor);
        out.coat_roughness = map_of(pbr.coat_roughness);
        out.coat_normal = map_of(pbr.coat_normal);
      }
      if (from.features.sheen.enabled)
      {
        out.sheen = map_of(pbr.sheen_factor);
        out.sheen_color = map_of(pbr.sheen_color);
        out.sheen_roughness = map_of(pbr.sheen_roughness);
      }
      out.pbr_emission_factor = map_of(pbr.emission_factor);
      out.pbr_emission_color = map_of(pbr.emission_color);
      out.pbr_normal = map_of(pbr.normal_map);

      const ufbx_material_fbx_maps &fbx = from.fbx;
      out.diffuse_factor = map_of(fbx.diffuse_factor);
      out.diffuse_color = map_of(fbx.diffuse_color);
      out.specular_factor = map_of(fbx.specular_factor);
      out.specular_color = map_of(fbx.specular_color);
      out.shininess = map_of(fbx.specular_exponent);
      out.ambient_factor = map_of(fbx.ambient_factor);
      out.ambient_color = map_of(fbx.ambient_color);
      out.emission_factor = map_of(fbx.emission_factor);
      out.emission_color = map_of(fbx.emission_color);
      out.transparency_factor = map_of(fbx.transparency_factor);
      out.transparency_color = map_of(fbx.transparency_color);
      out.normal = map_of(fbx.normal_map);
      out.bump = map_of(fbx.bump);
      return out;
    }

    constexpr f32 RADIANS = 0.017453292519943295f; ///< In a degree.

    auto camera_of(const ufbx_camera &from) -> Camera
    {
      Camera out{};
      out.type = from.projection_mode == UFBX_PROJECTION_MODE_ORTHOGRAPHIC ? CameraType::Orthographic
                                                                           : CameraType::Perspective;
      out.yfov = f(from.field_of_view_deg.y) * RADIANS;
      out.aspect_ratio = f(from.aspect_ratio);
      out.xmag = f(from.orthographic_size.x) * 0.5f;
      out.ymag = f(from.orthographic_size.y) * 0.5f;
      out.znear = f(from.near_plane);
      out.zfar = f(from.far_plane);
      return out;
    }

    auto light_of(const ufbx_light &from) -> Light
    {
      Light out{};
      out.type = from.type == UFBX_LIGHT_DIRECTIONAL ? LightType::Directional
                 : from.type == UFBX_LIGHT_SPOT      ? LightType::Spot
                                                     : LightType::Point;
      out.color = vec3(from.color);
      out.intensity = from.cast_light ? f(from.intensity) : 0.0f;
      // FBX has the angle from side to side, and a Light has the one from the middle.
      out.outer_cone = f(from.outer_angle) * 0.5f * RADIANS;
      out.inner_cone = std::min(f(from.inner_angle) * 0.5f * RADIANS, out.outer_cone);
      return out;
    }

    /** @brief What the file says. ufbx only has the axes after its conversion. */
    auto up_axis(const ufbx_props &settings) -> UpAxis
    {
      const bool is_negative = ufbx_find_int(&settings, "UpAxisSign", 1) < 0;
      switch (ufbx_find_int(&settings, "UpAxis", -1))
      {
      case 0:
        return is_negative ? UpAxis::NegativeX : UpAxis::PositiveX;
      case 1:
        return is_negative ? UpAxis::NegativeY : UpAxis::PositiveY;
      case 2:
        return is_negative ? UpAxis::NegativeZ : UpAxis::PositiveZ;
      default:
        return UpAxis::Unknown;
      }
    }

    auto error_of(const ufbx_error &error) -> Error
    {
      switch (error.type)
      {
      case UFBX_ERROR_OUT_OF_MEMORY:
      case UFBX_ERROR_MEMORY_LIMIT:
      case UFBX_ERROR_ALLOCATION_LIMIT:
        return Error::with_status(Status::LimitExceeded, String("FBX: the file needs more memory than the limit"));
      case UFBX_ERROR_NODE_DEPTH_LIMIT:
        return Error::with_status(Status::LimitExceeded, String("FBX: the nodes are deeper than the limit"));
      case UFBX_ERROR_UNSUPPORTED_VERSION:
        return Error::with_status(Status::Unsupported, String("FBX: this version of the format is not supported"));
      default:
        return broken(StringView(error.description.data, error.description.length));
      }
    }

    template<typename T> auto keys_of(const T &from) -> Keys
    {
      Keys out;
      for (const auto &key : from)
      {
        out.times.push_back(key.time);
        out.values.push_back(wide(key.value));
      }
      return out;
    }

    /** @brief The morph channel whose weight a property is, or INVALID_INDEX. */
    auto slider_of(const ufbx_element &element, StringView prop) -> u32
    {
      if (element.type == UFBX_ELEMENT_BLEND_CHANNEL)
        return prop == UFBX_DeformPercent ? element.typed_id : INVALID_INDEX;
      // Before version 6 of FBX, the mesh has a property for each channel, with the same name.
      if (const ufbx_mesh *mesh = ufbx_as_mesh(&element))
        for (const ufbx_blend_deformer *deformer : mesh->blend_deformers)
          for (const ufbx_blend_channel *channel : deformer->channels)
            if (StringView(channel->name.data, channel->name.length) == prop)
              return channel->typed_id;
      return INVALID_INDEX;
    }

    /** @brief Lets ufbx take up to @p max_bytes for each of the two. */
    auto set_memory(u64 max_bytes, ufbx_allocator_opts &temporary, ufbx_allocator_opts &result) -> void
    {
      temporary.memory_limit = as_size(std::max<u64>(max_bytes, 1));
      result.memory_limit = temporary.memory_limit;
#if __has_feature(address_sanitizer)
      // Everything in a block of its own, because AddressSanitizer knows only where a block ends.
      temporary.huge_threshold = 1;
      result.huge_threshold = 1;
#endif
    }

    /**
     * @brief How much memory a file of @p size bytes can need, but not more than @p max_bytes.
     *
     * ufbx reserves what a file says that an array has, before it looks for it. Deflate makes at most 1032 bytes of
     * one, and ufbx keeps some of them more than once.
     */
    auto memory_for(usize size, u64 max_bytes) -> u64
    {
      AU_ENSURES(result, result <= max_bytes);
      constexpr u64 ALWAYS = u64{64} << 20;
      constexpr u64 EACH = 4096;
      const u64 bytes = std::min<u64>(size, std::numeric_limits<u64>::max() / EACH - ALWAYS);
      return std::min(max_bytes, ALWAYS + bytes * EACH);
    }

    /** @brief How many keys ufbx may put between two others, so that all animations together stay within reason. */
    auto most_keys_between(const ufbx_scene &scene, f64 rate) -> usize
    {
      AU_ENSURES(result, result >= 32 && result <= 100000);
      constexpr f64 MOST = 100000.0; // Almost an hour.
      constexpr f64 LEAST = 32.0;
      constexpr f64 ALL = 5.0e6;
      f64 total = 0.0;
      // The same curve can be used often, and costs time each time.
      for (const ufbx_anim_stack *stack : scene.anim_stacks)
        for (const ufbx_anim_layer *layer : stack->layers)
          for (const ufbx_anim_prop &prop : layer->anim_props)
            for (const ufbx_anim_curve *curve : prop.anim_value->curves)
              for (usize i = 1; curve != nullptr && i < curve->keyframes.count; ++i)
                total +=
                    std::clamp((curve->keyframes.data[i].time - curve->keyframes.data[i - 1].time) * rate, 0.0, MOST);
      return static_cast<usize>(total > ALL ? std::max(LEAST, MOST * (ALL / total)) : MOST);
    }

    /** @brief The curves of all animations, as keys with straight lines between them. */
    auto add_animations(const ufbx_scene &scene, u64 max_memory, f64 tolerance, Document &out) -> Result<void>
    {
      // What isn't a straight line gets keys at least 30 times a second, and always at whole frames, where the program
      // that made the file has shown it.
      const f64 frames = scene.settings.frames_per_second;
      const f64 rate = frames >= 1.0 && frames <= 240.0 ? frames * std::ceil(30.0 / frames) : 30.0;
      // Many animations can use the same curves, so they share the limit.
      u64 left = max_memory;
      const usize most_between = most_keys_between(scene, rate);
      for (const ufbx_anim_stack *stack : scene.anim_stacks)
      {
        ufbx_bake_opts options{};
        set_memory(left, options.temp_allocator, options.result_allocator);
        options.resample_rate = rate;
        options.max_keyframe_segments = most_between; // Otherwise 32, however far apart two keys are.
        options.key_reduction_enabled = true;
        options.key_reduction_rotation = true;
        options.key_reduction_threshold = tolerance;
        ufbx_error error;
        ufbx_baked_anim *baked = ufbx_bake_anim(&scene, stack->anim, &options, &error);
        if (baked == nullptr)
          return fail(error_of(error));
        const Owned<ufbx_baked_anim, &ufbx_free_baked_anim> owned(baked);
        left -= std::min<u64>(left, baked->metadata.result_memory_used);

        AnimationRecord animation;
        animation.name = text(stack->name);
        animation.begin = stack->time_begin;
        animation.end = stack->time_end;
        for (const ufbx_baked_node &node : baked->nodes)
          animation.nodes.push_back(NodeKeys{node.typed_id, keys_of(node.translation_keys), keys_of(node.rotation_keys),
                                             keys_of(node.scale_keys)});
        for (const ufbx_baked_element &element : baked->elements)
          for (const ufbx_baked_prop &prop : element.props)
          {
            const u32 channel =
                slider_of(*scene.elements.data[element.element_id], StringView(prop.name.data, prop.name.length));
            if (channel == INVALID_INDEX)
              continue;
            Keys keys = keys_of(prop.keys);
            for (iamath::vec4 &value : keys.values)
              value = value * 0.01f;
            animation.channels.push_back(ChannelKeys{channel, std::move(keys)});
          }
        out.animations.push_back(std::move(animation));
      }
      return {};
    }

    auto document_of(const ufbx_scene &scene) -> Result<Document>
    {
      Document out;
      out.version = scene.metadata.version;
      out.generator = text(scene.metadata.creator);
      out.up = up_axis(scene.settings.props);
      out.is_left_handed = scene.metadata.mirror_axis != UFBX_MIRROR_AXIS_NONE;
      out.unit = ufbx_find_real(&scene.settings.props, "UnitScaleFactor", 1.0) * 0.01;
      out.frame_rate = scene.settings.frames_per_second;
      for (const ufbx_warning &warning : scene.metadata.warnings)
        out.warnings.push_back(text(warning.description));
      out.has_curves = scene.nurbs_curves.count != 0 || scene.nurbs_surfaces.count != 0 || scene.line_curves.count != 0;
      out.has_caches = scene.cache_deformers.count != 0;

      for (const ufbx_node *from : scene.nodes)
      {
        if (from->parent != nullptr && from->parent->typed_id >= from->typed_id)
          return fail(broken("a node comes before its parent"));
        out.nodes.push_back(node_of(*from));
      }
      for (const ufbx_mesh *from : scene.meshes)
        out.meshes.push_back(AU_TRY(mesh_of(*from)));
      for (const ufbx_skin_deformer *from : scene.skin_deformers)
        out.skins.push_back(AU_TRY(skin_of(*from)));
      for (const ufbx_blend_shape *from : scene.blend_shapes)
        out.shapes.push_back(AU_TRY(shape_of(*from)));
      for (const ufbx_blend_channel *from : scene.blend_channels)
        out.channels.push_back(channel_of(*from));
      for (const ufbx_texture_file &from : scene.texture_files)
      {
        ImageRecord image;
        image.path = text(from.relative_filename);
        image.full_path = text(from.absolute_filename);
        const Span<const u8> bytes(static_cast<const u8 *>(from.content.data), from.content.size);
        for (const u8 byte : bytes)
          image.bytes.push_back(byte);
        out.images.push_back(std::move(image));
      }
      for (const ufbx_texture *from : scene.textures)
        out.textures.push_back(texture_of(*from));
      for (const ufbx_material *from : scene.materials)
        out.materials.push_back(material_of(*from));
      for (const ufbx_camera *from : scene.cameras)
        out.cameras.push_back(CameraRecord{text(from->name), camera_of(*from)});
      for (const ufbx_light *from : scene.lights)
        out.lights.push_back(LightRecord{text(from->name), light_of(*from),
                                         from->type == UFBX_LIGHT_AREA || from->type == UFBX_LIGHT_VOLUME});
      return out;
    }
  } // namespace

  auto parse(Span<const u8> bytes, const Limits &limits, f64 tolerance) -> Result<Document>
  {
    ufbx_load_opts options{};
    set_memory(memory_for(bytes.size(), limits.max_arena_bytes), options.temp_allocator, options.result_allocator);
    options.node_depth_limit = limits.max_node_depth;
    options.file_format = UFBX_FILE_FORMAT_FBX;
    options.target_axes = ufbx_axes_right_handed_y_up;
    options.target_camera_axes = ufbx_axes_right_handed_y_up;
    options.target_light_axes = ufbx_axes_right_handed_y_up;
    options.target_unit_meters = 1.0;
    options.handedness_conversion_axis = UFBX_MIRROR_AXIS_X;
    // The nodes get no scale from the unit, and those that FBX can't do without get a node of their own.
    options.space_conversion = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
    options.geometry_transform_handling = UFBX_GEOMETRY_TRANSFORM_HANDLING_MODIFY_GEOMETRY;
    options.inherit_mode_handling = UFBX_INHERIT_MODE_HANDLING_COMPENSATE;
    options.normalize_normals = true;
    options.normalize_tangents = true;
    ufbx_error error;
    ufbx_scene *scene = ufbx_load_memory(bytes.data(), bytes.size(), &options, &error);
    if (scene == nullptr)
      return fail(error_of(error));
    const Owned<ufbx_scene, &ufbx_free_scene> owned(scene);
    Document out = AU_TRY(document_of(*scene));
    AU_TRY_DISCARD(add_animations(*scene, limits.max_arena_bytes, tolerance, out));
    return out;
  }
} // namespace impaws::internal::fbx

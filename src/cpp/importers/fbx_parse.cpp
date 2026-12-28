// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// The border to ufbx, which parses FBX files, works out their transforms and curves, and makes triangles and lines of
// smooth surfaces. Here its pointers become
// indices, and what fbx.cpp relies on is checked.

module;

#include <auxid/macros.hpp>

#include "ufbx.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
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
      // Only what the corners use.
      usize used = 0;
      for (const u32 index : from.indices)
      {
        if (index >= from.values.count)
          return fail(broken("a corner of a mesh has an attribute that does not exist"));
        used = std::max<usize>(used, usize{index} + 1);
        layer.indices.push_back(index);
      }
      for (usize i = 0; i < used; ++i)
        layer.values.push_back(wide(from.values.data[i]));
      if (layer.indices.size() != mesh.corners.size())
        return fail(broken("a mesh does not have an attribute for each corner"));
      mesh.layers.push_back(std::move(layer));
      return {};
    }

    /** @brief The records of a mesh, which can also be one that ufbx has made from another. */
    auto mesh_of(const ufbx_mesh &from) -> Result<MeshRecord>
    {
      MeshRecord out;
      out.name = text(from.name);
      out.props = props_of(from.props);
      out.materials = materials_of(from.materials);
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

    /** @brief True if every key has a time. ufbx would look for the next key forever after one that has none. */
    auto has_times(const ufbx_scene &scene) -> bool
    {
      for (const ufbx_anim_curve *curve : scene.anim_curves)
        for (const ufbx_keyframe &key : curve->keyframes)
          if (!std::isfinite(key.time))
            return false;
      return true;
    }

    /** @brief The curves of all animations, as keys with straight lines between them. */
    auto add_animations(const ufbx_scene &scene, u64 max_memory, f64 tolerance, Document &out) -> Result<void>
    {
      if (!has_times(scene))
        return fail(broken("the time of a key is not a number"));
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

    // ---- Smooth surfaces and curves ----

    // What all meshes together may become. Programs draw subdivided meshes with less than this, but a small file can
    // ask for any number.
    constexpr u64 MAX_CORNERS = 4'000'000;

    /** @brief What is left for the meshes that are made here. */
    struct Room
    {
      u64 corners{0};
      u64 memory{0};
    };

    auto short_name(const ufbx_string &from) -> StringView
    {
      return StringView(from.data, from.length).substr(0, 60);
    }

    auto sources_of(const ufbx_subdivision_result &from, usize count, usize positions) -> Result<Sources>
    {
      Sources out;
      out.count = static_cast<u32>(count);
      if (from.source_vertex_ranges.count < positions)
        return fail(broken("a subdivided mesh is not complete"));
      for (usize i = 0; i < positions; ++i)
      {
        const ufbx_subdivision_weight_range &range = from.source_vertex_ranges.data[i];
        out.begin.push_back(static_cast<u32>(out.parts.size()));
        for (u32 k = 0; k < range.num_weights; ++k)
        {
          const ufbx_subdivision_weight &weight = from.source_vertex_weights.data[range.weight_begin + k];
          if (weight.index >= count)
            return fail(broken("a subdivided mesh is not complete"));
          out.parts.push_back(Source{weight.index, f(weight.weight)});
        }
      }
      out.begin.push_back(static_cast<u32>(out.parts.size()));
      return out;
    }

    /** @brief The same skin, with weights for the positions of the subdivided mesh. */
    auto subdivided_skin(const SkinRecord &skin, const ufbx_subdivision_result &from, usize positions)
        -> Result<SkinRecord>
    {
      SkinRecord out;
      out.name = skin.name.clone();
      out.clusters = Vec<Cluster>(skin.clusters);
      out.is_linear = skin.is_linear;
      if (from.skin_cluster_ranges.count < positions)
        return fail(broken("a subdivided mesh is not complete"));
      for (usize i = 0; i < positions; ++i)
      {
        const ufbx_subdivision_weight_range &range = from.skin_cluster_ranges.data[i];
        const usize begin = out.weights.size();
        out.begin.push_back(static_cast<u32>(begin));
        for (u32 k = 0; k < range.num_weights; ++k)
        {
          const ufbx_subdivision_weight &weight = from.skin_cluster_weights.data[range.weight_begin + k];
          if (weight.index >= out.clusters.size())
            return fail(broken("a weight of a skin has a joint that does not exist"));
          out.weights.push_back(Weight{weight.index, f(weight.weight)});
        }
        std::sort(out.weights.begin() + static_cast<std::ptrdiff_t>(begin), out.weights.end(),
                  [](const Weight &a, const Weight &b) -> bool { return a.weight > b.weight; });
      }
      out.begin.push_back(static_cast<u32>(out.weights.size()));
      return out;
    }

    /**
     * @brief How many inputs ufbx may need for one point when it subdivides a mesh.
     *
     * With room for all of them from the start, its list never has to grow. A point needs one input for itself and two
     * for each corner at it, and the most corners are at a vertex, in the middle of a face, or on an edge, which has
     * two for each of its faces.
     */
    auto most_inputs(const ufbx_mesh &mesh) -> usize
    {
      Vec<u32> corners;
      corners.resize(mesh.num_vertices);
      usize most = 0;
      for (const u32 vertex : mesh.vertex_indices)
        if (vertex < corners.size())
          most = std::max<usize>(most, ++corners[vertex]);
      for (const ufbx_face &face : mesh.faces)
        most = std::max<usize>(most, face.num_indices);
      return 8 + 4 * most;
    }

    /** @brief The mesh as it is drawn: subdivided, if the file says so. */
    auto finished(const ufbx_mesh &from, bool may_subdivide, Room &room, Document &document) -> Result<MeshRecord>
    {
      const bool is_smooth = from.subdivision_display_mode == UFBX_SUBDIVISION_DISPLAY_SMOOTH ||
                             from.subdivision_display_mode == UFBX_SUBDIVISION_DISPLAY_HULL_AND_SMOOTH;
      if (!may_subdivide || !is_smooth || from.subdivision_preview_levels == 0 || from.num_indices == 0)
        return mesh_of(from);
      // Each level has four times as many corners as the last. Every shape has to be worked out for all of them.
      usize shapes = 0;
      for (const ufbx_blend_deformer *deformer : from.blend_deformers)
        for (const ufbx_blend_channel *channel : deformer->channels)
          shapes += channel->keyframes.count;
      u64 cost = u64{from.num_indices} * (1 + shapes / 4);
      u32 level = 0;
      for (; level < from.subdivision_preview_levels && cost * 4 <= room.corners; ++level)
        cost *= 4;
      if (level < from.subdivision_preview_levels)
        document.warnings.push_back(String::format("the mesh '{}' is subdivided {} times instead of {}, as it gets too "
                                                   "large",
                                                   short_name(from.name), level, from.subdivision_preview_levels));
      if (level == 0)
        return mesh_of(from);
      room.corners -= cost;

      ufbx_subdivide_opts options{};
      set_memory(room.memory, options.temp_allocator, options.result_allocator);
      const bool has_skin = from.skin_deformers.count != 0;
      if (has_skin && from.skin_deformers.data[0]->vertices.count < from.num_vertices)
        return fail(broken("a skin doesn't have all vertices of its mesh"));
      const bool is_moved = shapes != 0 || from.cache_deformers.count != 0;
      // The weights of a skin are worked out from those of the vertices.
      options.evaluate_source_vertices = is_moved || has_skin;
      options.max_source_vertices = 32;
      options.evaluate_skin_weights = has_skin;
      options.max_skin_weights = 32;
      ufbx_error error;
      ufbx_mesh roomy = from; // Only this number is different, and ufbx uses it for nothing else here.
      roomy.max_face_triangles = std::max(roomy.max_face_triangles, most_inputs(from));
      ufbx_mesh *fine = ufbx_subdivide_mesh(&roomy, level, &options, &error);
      if (fine == nullptr)
        return fail(error_of(error));
      const Owned<ufbx_mesh, &ufbx_free_mesh> owned(fine);
      MeshRecord out = AU_TRY(mesh_of(*fine));
      const ufbx_subdivision_result *result = fine->subdivision_result;
      if ((is_moved || has_skin) && result == nullptr)
        return fail(broken("a subdivided mesh is not complete"));
      if (is_moved)
        out.sources = AU_TRY(sources_of(*result, from.num_vertices, out.positions.size()));
      if (has_skin && out.skin != INVALID_INDEX)
      {
        SkinRecord skin = AU_TRY(subdivided_skin(document.skins[out.skin], *result, out.positions.size()));
        out.skin = static_cast<u32>(document.skins.size());
        document.skins.push_back(std::move(skin));
      }
      return out;
    }

    /** @brief Adds a mesh, unless it has numbers that make no sense. Returns its index, or INVALID_INDEX. */
    auto add_made(MeshRecord mesh, const ufbx_string &name, Document &document) -> u32
    {
      for (const iamath::vec3 &p : mesh.positions)
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
        {
          document.warnings.push_back(String::format("the curve or surface '{}' is not valid", short_name(name)));
          return INVALID_INDEX;
        }
      document.meshes.push_back(std::move(mesh));
      return static_cast<u32>(document.meshes.size() - 1);
    }

    /** @brief How many pieces each span becomes: what the file asks for, within reason. A straight one stays whole. */
    auto pieces_of(const ufbx_nurbs_basis &basis, u32 wanted) -> u32
    {
      return basis.order <= 2 ? 1 : std::clamp(wanted, 1u, 64u);
    }

    auto add_surface(const ufbx_nurbs_surface &from, Room &room, Document &document) -> Result<u32>
    {
      ufbx_tessellate_surface_opts options{};
      set_memory(room.memory, options.temp_allocator, options.result_allocator);
      u32 u = pieces_of(from.basis_u, from.span_subdivision_u);
      u32 v = pieces_of(from.basis_v, from.span_subdivision_v);
      const auto corners = [&from, &u, &v]() -> u64 {
        return std::min<u64>(from.basis_u.spans.count, 1u << 24) * u *
               (std::min<u64>(from.basis_v.spans.count, 1u << 24) * v) * 4;
      };
      while (corners() > room.corners && (u > 1 || v > 1))
      {
        u = std::max(u / 2, 1u);
        v = std::max(v / 2, 1u);
      }
      if (corners() > room.corners)
      {
        document.warnings.push_back(String::format("the NURBS surface '{}' is too large", short_name(from.name)));
        return INVALID_INDEX;
      }
      room.corners -= corners();
      options.span_subdivision_u = u;
      options.span_subdivision_v = v;
      ufbx_error error;
      ufbx_mesh *made = ufbx_tessellate_nurbs_surface(&from, &options, &error);
      if (made == nullptr)
      {
        document.warnings.push_back(String::format("the NURBS surface '{}' is not valid", short_name(from.name)));
        return INVALID_INDEX;
      }
      const Owned<ufbx_mesh, &ufbx_free_mesh> owned(made);
      // At the pole of a sphere, for example, there is no such direction, only rounding errors.
      made->vertex_tangent.exists = false;
      MeshRecord mesh = AU_TRY(mesh_of(*made));
      mesh.name = text(from.name);
      mesh.props = props_of(from.props);
      return add_made(std::move(mesh), from.name, document);
    }

    auto add_line(const ufbx_line_curve &from, String name, Room &room, Document &document) -> Result<u32>
    {
      MeshRecord mesh;
      mesh.name = std::move(name);
      mesh.props = props_of(from.props);
      if (u64{from.point_indices.count} * 2 > room.corners)
      {
        document.warnings.push_back(String::format("the curve '{}' is too large", short_name(from.name)));
        return INVALID_INDEX;
      }
      room.corners -= u64{from.point_indices.count} * 2;
      for (const ufbx_vec3 &position : from.control_points)
        mesh.positions.push_back(vec3(position));
      for (const u32 point : from.point_indices)
      {
        if (point >= mesh.positions.size())
          return fail(broken("a curve goes through a point that does not exist"));
        mesh.corners.push_back(point);
      }
      u64 total = 0;
      for (const ufbx_line_segment &segment : from.segments)
      {
        if (segment.index_begin > mesh.corners.size() ||
            segment.num_indices > mesh.corners.size() - segment.index_begin)
          return fail(broken("a curve goes through a point that does not exist"));
        total += segment.num_indices;
        if (total > mesh.corners.size())
          return fail(broken("a curve has the same part twice"));
        for (u32 i = 1; i < segment.num_indices; ++i)
          mesh.faces.push_back(Face{segment.index_begin + i - 1, 2, 0});
      }
      if (mesh.faces.empty())
        return INVALID_INDEX;
      return add_made(std::move(mesh), from.name, document);
    }

    auto add_curve(const ufbx_nurbs_curve &from, Room &room, Document &document) -> Result<u32>
    {
      constexpr u32 PIECES = 8;
      ufbx_tessellate_curve_opts options{};
      set_memory(room.memory, options.temp_allocator, options.result_allocator);
      options.span_subdivision = pieces_of(from.basis, PIECES);
      if (u64{from.basis.spans.count} * PIECES * 2 > room.corners)
      {
        document.warnings.push_back(String::format("the curve '{}' is too large", short_name(from.name)));
        return INVALID_INDEX;
      }
      ufbx_error error;
      ufbx_line_curve *made = ufbx_tessellate_nurbs_curve(&from, &options, &error);
      if (made == nullptr)
      {
        document.warnings.push_back(String::format("the curve '{}' is not valid", short_name(from.name)));
        return INVALID_INDEX;
      }
      const Owned<ufbx_line_curve, &ufbx_free_line_curve> owned(made);
      const u32 added = AU_TRY(add_line(*made, text(from.name), room, document));
      if (added != INVALID_INDEX)
        document.meshes[added].props = props_of(from.props);
      return added;
    }

    // ---- Geometry caches ----

    /** @brief The files that a cache is made of, each read once. ufbx only gets those that the context gives out. */
    class AU_TRUSTED("only lives in add_caches(), like what it refers to") CacheFiles
    {
  public:
      CacheFiles(const ImportOptions &options, Context &context) : m_options(options), m_context(context)
      {
      }

      /** @brief What ufbx calls to open a file. */
      static auto open(void *self, ufbx_stream *stream, const char *path, size_t length,
                       const ufbx_open_file_info *info) -> bool
      {
        AU_UNUSED(info);
        const Vec<u8> *bytes = static_cast<CacheFiles *>(self)->find(StringView(path, length));
        if (bytes == nullptr)
          return false;
        ufbx_open_memory_opts options{};
        options.no_copy = true;
        return ufbx_open_memory(stream, bytes->data(), bytes->size(), &options, nullptr);
      }

  private:
      struct File
      {
        String path{};
        Option<Vec<u8>> bytes{};
      };

      auto find(StringView path) -> const Vec<u8> *
      {
        constexpr u32 MOST_MISSES = 32;
        const Option<String> place = resolve_reference("", path);
        if (!place)
          return nullptr;
        for (const std::unique_ptr<File> &file : m_files)
          if (file->path == StringView(*place))
            return file->bytes ? &*file->bytes : nullptr;
        // A cache can have a file for each frame, and some may be missing. But not all of them.
        if (m_misses >= MOST_MISSES)
          return nullptr;
        auto file = std::make_unique<File>();
        file->path = place->clone();
        file->bytes = m_context.read_file(*place, m_options);
        m_misses = file->bytes ? 0 : m_misses + 1;
        m_files.push_back(std::move(file));
        const File &added = *m_files.back();
        return added.bytes ? &*added.bytes : nullptr;
      }

      const ImportOptions &m_options;
      Context &m_context;
      u32 m_misses{0};
      Vec<std::unique_ptr<File>> m_files{}; // By pointer, because ufbx keeps reading from one while others are added.
    };

    auto channel_for(const ufbx_geometry_cache &cache, StringView name) -> const ufbx_cache_channel *
    {
      // Some programs write another name, which doesn't matter if there is only one.
      if (cache.channels.count == 1)
        return &cache.channels.data[0];
      for (const ufbx_cache_channel &channel : cache.channels)
        if (StringView(channel.name.data, channel.name.length) == name)
          return &channel;
      return nullptr;
    }

    // What all caches together may have. As morph targets, each of these needs some more memory than here.
    constexpr u64 MAX_CACHED = 8'000'000;
    constexpr usize MAX_FRAMES = 1024;

    /** @brief Reads the frames of a channel. If there are too many, only some of them. */
    auto frames_of(const ufbx_cache_channel &channel, const ufbx_mesh &mesh, ufbx_open_file_cb files, u64 &left,
                   Document &document) -> CacheRecord
    {
      CacheRecord out;
      const usize count = channel.frames.count;
      const usize most = static_cast<usize>(std::min<u64>(MAX_FRAMES, left / std::max<usize>(mesh.num_vertices, 1)));
      if (count == 0 || most < 2)
        return out;
      const usize kept = std::min(count, most);
      if (kept < count)
        document.warnings.push_back(String::format("the geometry cache of '{}' has {} frames, and only {} are imported",
                                                   short_name(mesh.name), u64{count}, u64{kept}));
      Vec<ufbx_vec3> positions;
      positions.resize(mesh.num_vertices);
      ufbx_geometry_cache_data_opts options{};
      options.open_file_cb = files;
      for (usize i = 0; i < kept; ++i)
      {
        const ufbx_cache_frame &frame = channel.frames.data[kept < 2 ? 0 : i * (count - 1) / (kept - 1)];
        if (!std::isfinite(frame.time) || (!out.times.empty() && !(frame.time > out.times.back())))
          continue;
        if (frame.data_count != mesh.num_vertices ||
            ufbx_read_geometry_cache_vec3(&frame, positions.data(), positions.size(), &options) != positions.size())
          continue;
        Vec<iamath::vec3> values;
        bool is_valid = true;
        for (const ufbx_vec3 &p : positions)
        {
          values.push_back(vec3(p));
          is_valid = is_valid && std::isfinite(values.back().x) && std::isfinite(values.back().y) &&
                     std::isfinite(values.back().z);
        }
        if (!is_valid)
          continue;
        out.times.push_back(frame.time);
        out.frames.push_back(std::move(values));
      }
      left -= std::min<u64>(left, u64{out.frames.size()} * mesh.num_vertices);
      return out;
    }

    /** @brief Reads the positions that other files have for the meshes. Without them, the meshes just don't move. */
    auto add_caches(const ufbx_scene &scene, const ImportOptions &options, Context &context, Document &document) -> void
    {
      constexpr usize MOST = 256;
      if (scene.cache_deformers.count == 0 || has_flag(options.flags, ImportFlags::NoExternalFiles))
        return;
      CacheFiles files(options, context);
      ufbx_open_file_cb open{};
      open.fn = &CacheFiles::open;
      open.user = &files;
      u64 left = std::min(MAX_CACHED, options.limits.max_arena_bytes / 256);
      usize tried = 0;
      for (const ufbx_mesh *mesh : scene.meshes)
        for (const ufbx_cache_deformer *deformer : mesh->cache_deformers)
        {
          if (deformer->file == nullptr || mesh->num_vertices == 0 || tried++ >= MOST)
            continue;
          ufbx_geometry_cache_opts how{};
          set_memory(options.limits.max_arena_bytes / 16, how.temp_allocator, how.result_allocator);
          how.open_file_cb = open;
          how.frames_per_second = scene.settings.frames_per_second;
          how.mirror_axis = scene.metadata.mirror_axis;
          how.use_scale_factor = true;
          how.scale_factor = scene.metadata.geometry_scale;
          const ufbx_string &path = deformer->file->relative_filename.length != 0 ? deformer->file->relative_filename
                                                                                  : deformer->file->filename;
          ufbx_error error;
          ufbx_geometry_cache *cache = ufbx_load_geometry_cache_len(path.data, path.length, &how, &error);
          if (cache == nullptr)
          {
            // Often many meshes have the same file.
            String warning = String::format("the geometry cache '{}' cannot be read", short_name(path));
            if (document.warnings.empty() || document.warnings.back() != warning)
              document.warnings.push_back(std::move(warning));
            continue;
          }
          const Owned<ufbx_geometry_cache, &ufbx_free_geometry_cache> owned(cache);
          const ufbx_cache_channel *channel =
              channel_for(*cache, StringView(deformer->channel.data, deformer->channel.length));
          if (channel == nullptr || (channel->interpretation != UFBX_CACHE_INTERPRETATION_POINTS &&
                                     channel->interpretation != UFBX_CACHE_INTERPRETATION_VERTEX_POSITION))
            continue; // Normals, for example, which are worked out from the positions.
          CacheRecord record = frames_of(*channel, *mesh, open, left, document);
          if (record.frames.empty())
          {
            document.warnings.push_back(
                String::format("the geometry cache of '{}' has nothing that fits it", short_name(mesh->name)));
            continue;
          }
          record.mesh = mesh->typed_id;
          document.caches.push_back(std::move(record));
          break;
        }
    }

    auto document_of(const ufbx_scene &scene, const ImportOptions &options) -> Result<Document>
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
      if (scene.nurbs_trim_surfaces.count != 0)
        out.warnings.push_back(String("NURBS surfaces with a part cut out are left out"));

      for (const ufbx_skin_deformer *from : scene.skin_deformers)
        out.skins.push_back(AU_TRY(skin_of(*from)));
      Room room{MAX_CORNERS, options.limits.max_arena_bytes};
      // ZBrush asks for it in every file, also for a die that has to keep its edges, and is the one that doesn't write
      // which program it is.
      const bool has_program =
          scene.metadata.original_application.name.length != 0 || scene.metadata.latest_application.name.length != 0;
      const bool may_subdivide = has_program && !has_flag(options.flags, ImportFlags::NoSubdivision);
      for (const ufbx_mesh *from : scene.meshes)
        out.meshes.push_back(AU_TRY(finished(*from, may_subdivide, room, out)));
      Vec<u32> surfaces;
      for (const ufbx_nurbs_surface *from : scene.nurbs_surfaces)
        surfaces.push_back(AU_TRY(add_surface(*from, room, out)));
      Vec<u32> nurbs;
      for (const ufbx_nurbs_curve *from : scene.nurbs_curves)
        nurbs.push_back(AU_TRY(add_curve(*from, room, out)));
      Vec<u32> lines;
      for (const ufbx_line_curve *from : scene.line_curves)
        lines.push_back(AU_TRY(add_line(*from, text(from->name), room, out)));

      for (const ufbx_node *from : scene.nodes)
      {
        if (from->parent != nullptr && from->parent->typed_id >= from->typed_id)
          return fail(broken("a node comes before its parent"));
        NodeRecord node = node_of(*from);
        if (from->attrib != nullptr && node.mesh == INVALID_INDEX)
        {
          const ufbx_element_type type = from->attrib_type;
          node.mesh = type == UFBX_ELEMENT_NURBS_SURFACE ? surfaces[from->attrib->typed_id]
                      : type == UFBX_ELEMENT_NURBS_CURVE ? nurbs[from->attrib->typed_id]
                      : type == UFBX_ELEMENT_LINE_CURVE  ? lines[from->attrib->typed_id]
                                                         : INVALID_INDEX;
          if (node.mesh != INVALID_INDEX && node.materials.empty())
            node.materials = Vec<u32>(out.meshes[node.mesh].materials);
        }
        out.nodes.push_back(std::move(node));
      }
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

  auto parse(Span<const u8> bytes, const ImportOptions &import_options, Context &context) -> Result<Document>
  {
    const Limits &limits = import_options.limits;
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
    Document out = AU_TRY(document_of(*scene, import_options));
    AU_TRY_DISCARD(add_animations(*scene, limits.max_arena_bytes, f64{import_options.curve_tolerance}, out));
    add_caches(*scene, import_options, context, out);
    return out;
  }
} // namespace impaws::internal::fbx

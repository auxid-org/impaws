// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// The border to cgltf, which parses the JSON of glTF files. Here its pointers become indices, and nothing more: cgltf
// also has functions that read the buffers, but they trust sizes that can overflow, so gltf.cpp does that itself.

module;

#include <auxid/macros.hpp>

#include "cgltf.h"

#include <array>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <utility>

module impaws.gltf;

import impaws.importers;
import impaws.arena;

AU_PROFILE(trusted, "cgltf is a C library: its lists are a pointer and a count, and after it has parsed a file, every "
                    "pointer between records is null or leads to one of the same file");

// What cgltf reads numbers with, see vendor/cgltf.c.
extern "C" auto number_for_cgltf_double(const char *text) -> double
{
  return impaws::internal::parse_f64(au::StringView(text)).value_or(0.0);
}

namespace impaws::internal::gltf
{
  namespace
  {
    /** @brief What cgltf may still take. */
    struct Budget
    {
      u64 left;
    };

    auto take(void *user, cgltf_size size) -> void *
    {
      Budget *budget = static_cast<Budget *>(user);
      if (size > budget->left)
        return nullptr;
      budget->left -= size;
      return std::malloc(size == 0 ? 1 : size);
    }

    auto give_back(void *, void *memory) -> void
    {
      std::free(memory);
    }

    /** @brief Frees what cgltf_parse() returned. */
    class AU_TRUSTED("owns the data, and frees it") Parsed
    {
  public:
      explicit Parsed(cgltf_data *data) : m_data(data)
      {
      }

      Parsed(const Parsed &) = delete;
      auto operator=(const Parsed &) -> Parsed & = delete;

      ~Parsed()
      {
        cgltf_free(m_data);
      }

  private:
      cgltf_data *m_data;
    };

    /** @brief A list of cgltf, for range-based loops. */
    template<typename T> auto list(T *first, cgltf_size count) -> Span<T>
    {
      return first == nullptr ? Span<T>() : Span<T>(first, count);
    }

    template<typename T> auto index_of(const T *item, const T *first) -> u32
    {
      return item == nullptr ? INVALID_INDEX : static_cast<u32>(item - first);
    }

    auto raw_text(const char *text) -> String
    {
      return text == nullptr ? String() : String(text);
    }

    auto text(const char *json) -> String
    {
      return json == nullptr ? String() : unescape_json(StringView(json));
    }

    auto vec3(const float (&v)[3]) -> iamath::vec3
    {
      return {v[0], v[1], v[2]};
    }

    auto component_of(cgltf_component_type type) -> Option<Component>
    {
      switch (type)
      {
      case cgltf_component_type_r_8:
        return Component::I8;
      case cgltf_component_type_r_8u:
        return Component::U8;
      case cgltf_component_type_r_16:
        return Component::I16;
      case cgltf_component_type_r_16u:
        return Component::U16;
      case cgltf_component_type_r_32u:
        return Component::U32;
      case cgltf_component_type_r_32f:
        return Component::F32;
      default:
        return nullopt;
      }
    }

    auto mode_of(cgltf_primitive_type type) -> Option<Mode>
    {
      switch (type)
      {
      case cgltf_primitive_type_points:
        return Mode::Points;
      case cgltf_primitive_type_lines:
        return Mode::Lines;
      case cgltf_primitive_type_line_loop:
        return Mode::LineLoop;
      case cgltf_primitive_type_line_strip:
        return Mode::LineStrip;
      case cgltf_primitive_type_triangles:
        return Mode::Triangles;
      case cgltf_primitive_type_triangle_strip:
        return Mode::TriangleStrip;
      case cgltf_primitive_type_triangle_fan:
        return Mode::TriangleFan;
      default:
        return nullopt;
      }
    }

    auto attribute_of(cgltf_attribute_type type) -> AttributeKind
    {
      switch (type)
      {
      case cgltf_attribute_type_position:
        return AttributeKind::Position;
      case cgltf_attribute_type_normal:
        return AttributeKind::Normal;
      case cgltf_attribute_type_tangent:
        return AttributeKind::Tangent;
      case cgltf_attribute_type_texcoord:
        return AttributeKind::TexCoord;
      case cgltf_attribute_type_color:
        return AttributeKind::Color;
      case cgltf_attribute_type_joints:
        return AttributeKind::Joints;
      case cgltf_attribute_type_weights:
        return AttributeKind::Weights;
      case cgltf_attribute_type_custom:
        return AttributeKind::Custom;
      default:
        return AttributeKind::Unknown;
      }
    }

    /**
     * @brief The number in an enum of cgltf, which copies some from the file as they are. An enum can't be read while
     * it has a value that it doesn't know.
     */
    template<typename T> auto number_of(const T &value) -> i32
    {
      i32 number = 0;
      static_assert(sizeof(number) == sizeof(value));
      std::memcpy(&number, &value, sizeof(number));
      return number;
    }

    auto wrap_of(i32 mode) -> Wrap
    {
      return mode == cgltf_wrap_mode_clamp_to_edge     ? Wrap::ClampToEdge
             : mode == cgltf_wrap_mode_mirrored_repeat ? Wrap::MirroredRepeat
                                                       : Wrap::Repeat;
    }

    auto sampler_of(const cgltf_sampler *from) -> Sampler
    {
      Sampler out{};
      if (from == nullptr)
        return out;
      out.wrap_u = wrap_of(number_of(from->wrap_s));
      out.wrap_v = wrap_of(number_of(from->wrap_t));
      if (number_of(from->mag_filter) == cgltf_filter_type_nearest)
        out.mag_filter = Filter::Nearest;
      switch (number_of(from->min_filter))
      {
      case cgltf_filter_type_nearest:
        out.min_filter = Filter::Nearest;
        out.mipmap_mode = MipmapMode::None;
        break;
      case cgltf_filter_type_linear:
        out.mipmap_mode = MipmapMode::None;
        break;
      case cgltf_filter_type_nearest_mipmap_nearest:
        out.min_filter = Filter::Nearest;
        out.mipmap_mode = MipmapMode::Nearest;
        break;
      case cgltf_filter_type_linear_mipmap_nearest:
        out.mipmap_mode = MipmapMode::Nearest;
        break;
      case cgltf_filter_type_nearest_mipmap_linear:
        out.min_filter = Filter::Nearest;
        break;
      default:
        break;
      }
      return out;
    }

    auto attributes_of(const cgltf_data &data, const cgltf_attribute *first, cgltf_size count) -> Vec<Attribute>
    {
      Vec<Attribute> out;
      for (const cgltf_attribute &from : list(first, count))
      {
        Attribute attribute;
        attribute.kind = attribute_of(from.type);
        attribute.set = static_cast<u32>(from.index);
        attribute.accessor = index_of(from.data, data.accessors);
        attribute.name = text(from.name);
        out.push_back(std::move(attribute));
      }
      return out;
    }

    auto view_of(const cgltf_data &data, const cgltf_buffer_view &from) -> Result<View>
    {
      View out{index_of(from.buffer, data.buffers), from.offset, from.size, nullopt};
      if (from.has_meshopt_compression == 0)
        return out;
      const cgltf_meshopt_compression &how = from.meshopt_compression;
      Compression to;
      to.buffer = index_of(how.buffer, data.buffers);
      to.offset = how.offset;
      to.size = how.size;
      to.stride = how.stride;
      to.count = how.count;
      switch (how.mode)
      {
      case cgltf_meshopt_compression_mode_attributes:
        to.codec = Codec::Attributes;
        break;
      case cgltf_meshopt_compression_mode_triangles:
        to.codec = Codec::Triangles;
        break;
      case cgltf_meshopt_compression_mode_indices:
        to.codec = Codec::Indices;
        break;
      default:
        return fail(Error::with_status(Status::ParseError, String("glTF: a compressed buffer view has no valid mode")));
      }
      switch (how.filter)
      {
      case cgltf_meshopt_compression_filter_none:
        to.filter = ViewFilter::None;
        break;
      case cgltf_meshopt_compression_filter_octahedral:
        to.filter = ViewFilter::Octahedral;
        break;
      case cgltf_meshopt_compression_filter_quaternion:
        to.filter = ViewFilter::Quaternion;
        break;
      case cgltf_meshopt_compression_filter_exponential:
        to.filter = ViewFilter::Exponential;
        break;
      case cgltf_meshopt_compression_filter_color:
        to.filter = ViewFilter::Color;
        break;
      default:
        return fail(
            Error::with_status(Status::ParseError, String("glTF: a compressed buffer view has no valid filter")));
      }
      out.compression = to;
      return out;
    }

    auto accessor_of(const cgltf_data &data, const cgltf_accessor &from) -> Result<Accessor>
    {
      const auto component = component_of(from.component_type);
      const usize components = cgltf_num_components(from.type);
      if (!component || from.type == cgltf_type_invalid || from.stride == 0)
        return fail(Error::with_status(Status::ParseError, String("glTF: an accessor has no valid type")));
      Accessor out;
      out.component = *component;
      out.components = static_cast<u32>(components);
      out.normalized = from.normalized != 0;
      out.view = index_of(from.buffer_view, data.buffer_views);
      out.offset = from.offset;
      out.stride = from.stride;
      out.count = from.count;
      if (from.is_sparse != 0)
      {
        const auto indices_type = component_of(from.sparse.indices_component_type);
        if (!indices_type)
          return fail(
              Error::with_status(Status::ParseError, String("glTF: a sparse accessor has no valid type of indices")));
        Sparse sparse;
        sparse.count = from.sparse.count;
        sparse.indices_view = index_of(from.sparse.indices_buffer_view, data.buffer_views);
        sparse.indices_offset = from.sparse.indices_byte_offset;
        sparse.indices_type = *indices_type;
        sparse.values_view = index_of(from.sparse.values_buffer_view, data.buffer_views);
        sparse.values_offset = from.sparse.values_byte_offset;
        out.sparse = sparse;
      }
      return out;
    }

    auto texture_ref(const cgltf_data &data, const cgltf_texture_view &from) -> TextureRef
    {
      TextureRef out{};
      out.texture = index_of(from.texture, data.textures);
      if (from.texture == nullptr)
        return out;
      out.uv_set = from.texcoord < 0 ? 0 : static_cast<u32>(from.texcoord);
      out.scale = from.scale;
      if (from.has_transform != 0)
      {
        out.transform.offset = {from.transform.offset[0], from.transform.offset[1]};
        out.transform.rotation = from.transform.rotation;
        out.transform.scale = {from.transform.scale[0], from.transform.scale[1]};
        if (from.transform.has_texcoord != 0 && from.transform.texcoord >= 0)
          out.uv_set = static_cast<u32>(from.transform.texcoord);
      }
      return out;
    }

    auto material_of(const cgltf_data &data, const cgltf_material &from) -> Material
    {
      Material m{};
      const auto add = [&m](MaterialExtensions extension) { m.extensions = m.extensions | extension; };
      const auto texture = [&data](const cgltf_texture_view &view) { return texture_ref(data, view); };

      m.alpha_mode = from.alpha_mode == cgltf_alpha_mode_mask    ? AlphaMode::Mask
                     : from.alpha_mode == cgltf_alpha_mode_blend ? AlphaMode::Blend
                                                                 : AlphaMode::Opaque;
      m.alpha_cutoff = from.alpha_cutoff;
      if (from.double_sided != 0)
        m.flags = m.flags | MaterialFlags::DoubleSided;
      if (from.unlit != 0)
        m.flags = m.flags | MaterialFlags::Unlit;
      if (from.has_pbr_metallic_roughness != 0)
      {
        const cgltf_pbr_metallic_roughness &pbr = from.pbr_metallic_roughness;
        const float (&c)[4] = pbr.base_color_factor;
        m.base_color_factor = {c[0], c[1], c[2], c[3]};
        m.base_color_texture = texture(pbr.base_color_texture);
        m.metallic_factor = pbr.metallic_factor;
        m.roughness_factor = pbr.roughness_factor;
        m.metallic_roughness_texture = texture(pbr.metallic_roughness_texture);
      }
      else if (from.has_pbr_specular_glossiness != 0)
      {
        // Archived by Khronos, but still in many files. Its texture has other channels, so only the factors are used.
        const cgltf_pbr_specular_glossiness &pbr = from.pbr_specular_glossiness;
        const float (&c)[4] = pbr.diffuse_factor;
        m.base_color_factor = {c[0], c[1], c[2], c[3]};
        m.base_color_texture = texture(pbr.diffuse_texture);
        m.metallic_factor = 0.0f;
        m.roughness_factor = 1.0f - pbr.glossiness_factor;
        m.specular.color_factor = vec3(pbr.specular_factor);
        add(MaterialExtensions::Specular);
      }
      m.normal_texture = texture(from.normal_texture);
      m.occlusion_texture = texture(from.occlusion_texture);
      m.emissive_texture = texture(from.emissive_texture);
      m.emissive_factor = vec3(from.emissive_factor);

      if (from.has_emissive_strength != 0)
      {
        add(MaterialExtensions::EmissiveStrength);
        m.emissive_strength = from.emissive_strength.emissive_strength;
      }
      if (from.has_ior != 0)
      {
        add(MaterialExtensions::Ior);
        m.ior = from.ior.ior;
      }
      if (from.has_specular != 0)
      {
        add(MaterialExtensions::Specular);
        m.specular.factor = from.specular.specular_factor;
        m.specular.texture = texture(from.specular.specular_texture);
        m.specular.color_factor = vec3(from.specular.specular_color_factor);
        m.specular.color_texture = texture(from.specular.specular_color_texture);
      }
      if (from.has_clearcoat != 0)
      {
        add(MaterialExtensions::Clearcoat);
        m.clearcoat.factor = from.clearcoat.clearcoat_factor;
        m.clearcoat.texture = texture(from.clearcoat.clearcoat_texture);
        m.clearcoat.roughness_factor = from.clearcoat.clearcoat_roughness_factor;
        m.clearcoat.roughness_texture = texture(from.clearcoat.clearcoat_roughness_texture);
        m.clearcoat.normal_texture = texture(from.clearcoat.clearcoat_normal_texture);
      }
      if (from.has_sheen != 0)
      {
        add(MaterialExtensions::Sheen);
        m.sheen.color_factor = vec3(from.sheen.sheen_color_factor);
        m.sheen.color_texture = texture(from.sheen.sheen_color_texture);
        m.sheen.roughness_factor = from.sheen.sheen_roughness_factor;
        m.sheen.roughness_texture = texture(from.sheen.sheen_roughness_texture);
      }
      if (from.has_transmission != 0)
      {
        add(MaterialExtensions::Transmission);
        m.transmission.factor = from.transmission.transmission_factor;
        m.transmission.texture = texture(from.transmission.transmission_texture);
      }
      if (from.has_volume != 0)
      {
        add(MaterialExtensions::Volume);
        m.volume.thickness_factor = from.volume.thickness_factor;
        m.volume.thickness_texture = texture(from.volume.thickness_texture);
        // cgltf has the largest number for "infinite", and Impaws has 0.
        const f32 distance = from.volume.attenuation_distance;
        m.volume.attenuation_distance = distance < std::numeric_limits<f32>::max() ? distance : 0.0f;
        m.volume.attenuation_color = vec3(from.volume.attenuation_color);
      }
      if (from.has_anisotropy != 0)
      {
        add(MaterialExtensions::Anisotropy);
        m.anisotropy.strength = from.anisotropy.anisotropy_strength;
        m.anisotropy.rotation = from.anisotropy.anisotropy_rotation;
        m.anisotropy.texture = texture(from.anisotropy.anisotropy_texture);
      }
      if (from.has_iridescence != 0)
      {
        add(MaterialExtensions::Iridescence);
        m.iridescence.factor = from.iridescence.iridescence_factor;
        m.iridescence.texture = texture(from.iridescence.iridescence_texture);
        m.iridescence.ior = from.iridescence.iridescence_ior;
        m.iridescence.thickness_min = from.iridescence.iridescence_thickness_min;
        m.iridescence.thickness_max = from.iridescence.iridescence_thickness_max;
        m.iridescence.thickness_texture = texture(from.iridescence.iridescence_thickness_texture);
      }
      return m;
    }

    auto camera_of(const cgltf_camera &from) -> Camera
    {
      Camera out{};
      if (from.type == cgltf_camera_type_orthographic)
      {
        const cgltf_camera_orthographic &o = from.data.orthographic;
        out.type = CameraType::Orthographic;
        out.xmag = o.xmag;
        out.ymag = o.ymag;
        out.znear = o.znear;
        out.zfar = o.zfar;
      }
      else if (from.type == cgltf_camera_type_perspective)
      {
        const cgltf_camera_perspective &p = from.data.perspective;
        out.yfov = p.yfov;
        out.aspect_ratio = p.has_aspect_ratio != 0 ? p.aspect_ratio : 0.0f;
        out.znear = p.znear;
        out.zfar = p.has_zfar != 0 ? p.zfar : std::numeric_limits<f32>::infinity();
      }
      return out;
    }

    auto light_of(const cgltf_light &from) -> Light
    {
      Light out{};
      out.type = from.type == cgltf_light_type_directional ? LightType::Directional
                 : from.type == cgltf_light_type_spot      ? LightType::Spot
                                                           : LightType::Point;
      out.color = vec3(from.color);
      out.intensity = from.intensity;
      out.range = from.range;
      out.inner_cone = from.spot_inner_cone_angle;
      out.outer_cone = from.spot_outer_cone_angle;
      return out;
    }

    auto mesh_of(const cgltf_data &data, const cgltf_mesh &from) -> Result<MeshRecord>
    {
      MeshRecord out;
      out.name = text(from.name);
      out.extras = raw_text(from.extras.data);
      for (const float weight : list(from.weights, from.weights_count))
        out.weights.push_back(weight);
      for (const char *name : list(from.target_names, from.target_names_count))
        out.target_names.push_back(text(name));
      for (const cgltf_primitive &primitive : list(from.primitives, from.primitives_count))
      {
        const auto mode = mode_of(primitive.type);
        if (!mode)
          return fail(Error::with_status(Status::ParseError, String("glTF: a primitive has an unknown mode")));
        MeshPrimitive to;
        to.mode = *mode;
        to.indices = index_of(primitive.indices, data.accessors);
        to.material = index_of(primitive.material, data.materials);
        to.attributes = attributes_of(data, primitive.attributes, primitive.attributes_count);
        if (const auto &draco = primitive.draco_mesh_compression; primitive.has_draco_mesh_compression != 0)
        {
          to.draco_view = index_of(draco.buffer_view, data.buffer_views);
          to.draco_attributes = attributes_of(data, draco.attributes, draco.attributes_count);
        }
        for (const cgltf_morph_target &target : list(primitive.targets, primitive.targets_count))
          to.targets.push_back(attributes_of(data, target.attributes, target.attributes_count));
        out.primitives.push_back(std::move(to));
      }
      return out;
    }

    auto node_of(const cgltf_data &data, const cgltf_node &from) -> NodeRecord
    {
      NodeRecord out;
      out.name = text(from.name);
      out.extras = raw_text(from.extras.data);
      for (const cgltf_node *child : list(from.children, from.children_count))
        out.children.push_back(index_of(child, data.nodes));
      out.is_child = from.parent != nullptr;
      out.mesh = index_of(from.mesh, data.meshes);
      out.skin = index_of(from.skin, data.skins);
      out.camera = index_of(from.camera, data.cameras);
      out.light = index_of(from.light, data.lights);
      for (const float weight : list(from.weights, from.weights_count))
        out.weights.push_back(weight);
      if (from.has_translation != 0)
        out.translation = vec3(from.translation);
      if (from.has_rotation != 0)
        out.rotation = {from.rotation[0], from.rotation[1], from.rotation[2], from.rotation[3]};
      if (from.has_scale != 0)
        out.scale = vec3(from.scale);
      if (from.has_matrix != 0)
      {
        std::array<f32, 16> matrix{};
        for (usize i = 0; i < 16; ++i)
          matrix[i] = from.matrix[i];
        out.matrix = matrix;
      }
      return out;
    }

    auto animation_of(const cgltf_data &data, const cgltf_animation &from) -> AnimationRecord
    {
      AnimationRecord out;
      out.name = text(from.name);
      out.extras = raw_text(from.extras.data);
      for (const cgltf_animation_channel &channel : list(from.channels, from.channels_count))
      {
        ChannelRecord to;
        to.node = index_of(channel.target_node, data.nodes);
        to.input = index_of(channel.sampler->input, data.accessors);
        to.output = index_of(channel.sampler->output, data.accessors);
        to.interpolation = channel.sampler->interpolation == cgltf_interpolation_type_step ? Interpolation::Step
                           : channel.sampler->interpolation == cgltf_interpolation_type_cubic_spline
                               ? Interpolation::CubicSpline
                               : Interpolation::Linear;
        switch (channel.target_path)
        {
        case cgltf_animation_path_type_translation:
          to.path = ChannelPath::Translation;
          break;
        case cgltf_animation_path_type_rotation:
          to.path = ChannelPath::Rotation;
          break;
        case cgltf_animation_path_type_scale:
          to.path = ChannelPath::Scale;
          break;
        case cgltf_animation_path_type_weights:
          to.path = ChannelPath::MorphWeights;
          break;
        default:
          to.node = INVALID_INDEX; // For an extension. A channel without a node is left out.
          break;
        }
        out.channels.push_back(to);
      }
      return out;
    }

    auto document_of(const cgltf_data &data, Span<const u8> bytes) -> Result<Document>
    {
      Document out;
      out.version = text(data.asset.version);
      out.generator = text(data.asset.generator);
      out.copyright = text(data.asset.copyright);
      out.extras = raw_text(data.extras.data);
      out.is_binary = data.file_type == cgltf_file_type_glb;
      if (data.bin != nullptr)
      {
        out.bin_offset = static_cast<u64>(static_cast<const u8 *>(data.bin) - bytes.data());
        out.bin_size = data.bin_size;
      }
      out.scene = index_of(data.scene, data.scenes);
      for (const char *name : list(data.extensions_used, data.extensions_used_count))
        out.extensions_used.push_back(text(name));
      for (const char *name : list(data.extensions_required, data.extensions_required_count))
        out.extensions_required.push_back(text(name));

      for (const cgltf_buffer &from : list(data.buffers, data.buffers_count))
        out.buffers.push_back(Buffer{from.size, text(from.uri)});
      for (const cgltf_buffer_view &from : list(data.buffer_views, data.buffer_views_count))
        out.views.push_back(AU_TRY(view_of(data, from)));
      for (const cgltf_accessor &from : list(data.accessors, data.accessors_count))
        out.accessors.push_back(AU_TRY(accessor_of(data, from)));
      for (const cgltf_image &from : list(data.images, data.images_count))
        out.images.push_back(ImageRecord{text(from.name), text(from.uri), index_of(from.buffer_view, data.buffer_views),
                                         text(from.mime_type), raw_text(from.extras.data)});
      for (const cgltf_texture &from : list(data.textures, data.textures_count))
      {
        // The plain image is there for programs that don't know the extension, and every program can decode it.
        const cgltf_image *image = from.image != nullptr          ? from.image
                                   : from.basisu_image != nullptr ? from.basisu_image
                                                                  : from.webp_image;
        out.textures.push_back(TextureRecord{text(from.name), index_of(image, data.images), sampler_of(from.sampler),
                                             raw_text(from.extras.data)});
      }
      for (const cgltf_material &from : list(data.materials, data.materials_count))
        out.materials.push_back(MaterialRecord{text(from.name), material_of(data, from), raw_text(from.extras.data)});
      for (const cgltf_mesh &from : list(data.meshes, data.meshes_count))
        out.meshes.push_back(AU_TRY(mesh_of(data, from)));
      for (const cgltf_skin &from : list(data.skins, data.skins_count))
      {
        SkinRecord skin;
        skin.name = text(from.name);
        skin.extras = raw_text(from.extras.data);
        skin.inverse_bind = index_of(from.inverse_bind_matrices, data.accessors);
        for (const cgltf_node *joint : list(from.joints, from.joints_count))
          skin.joints.push_back(index_of(joint, data.nodes));
        out.skins.push_back(std::move(skin));
      }
      for (const cgltf_camera &from : list(data.cameras, data.cameras_count))
        out.cameras.push_back(CameraRecord{text(from.name), camera_of(from), raw_text(from.extras.data)});
      for (const cgltf_light &from : list(data.lights, data.lights_count))
        out.lights.push_back(LightRecord{text(from.name), light_of(from), raw_text(from.extras.data)});
      for (const cgltf_node &from : list(data.nodes, data.nodes_count))
        out.nodes.push_back(node_of(data, from));
      for (const cgltf_scene &from : list(data.scenes, data.scenes_count))
      {
        SceneRecord scene;
        scene.extras = raw_text(from.extras.data);
        for (const cgltf_node *node : list(from.nodes, from.nodes_count))
          scene.nodes.push_back(index_of(node, data.nodes));
        out.scenes.push_back(std::move(scene));
      }
      for (const cgltf_animation &from : list(data.animations, data.animations_count))
        out.animations.push_back(animation_of(data, from));
      return out;
    }
  } // namespace

  auto parse(Span<const u8> bytes, u64 max_memory) -> Result<Document>
  {
    // JSON may not start with a byte order mark, but some editors write one.
    if (bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF)
      bytes = bytes.subspan(3);

    Budget budget{max_memory};
    cgltf_options options{};
    options.memory.alloc_func = &take;
    options.memory.free_func = &give_back;
    options.memory.user_data = &budget;
    cgltf_data *data = nullptr;
    switch (cgltf_parse(&options, bytes.data(), bytes.size(), &data))
    {
    case cgltf_result_success:
      break;
    case cgltf_result_out_of_memory:
      return fail(Error::with_status(Status::LimitExceeded, String("glTF: the file needs more memory than the limit")));
    case cgltf_result_legacy_gltf:
      return fail(Error::with_status(Status::Unsupported, String("glTF: version 1 of the format is not supported")));
    case cgltf_result_data_too_short:
      return fail(Error::with_status(Status::ParseError, String("glTF: the file is not complete")));
    case cgltf_result_invalid_json:
      return fail(Error::with_status(Status::ParseError, String("glTF: the JSON is not valid")));
    default:
      return fail(Error::with_status(Status::ParseError, String("glTF: the file is not valid")));
    }
    const Parsed parsed(data);
    return document_of(*data, bytes);
  }
} // namespace impaws::internal::gltf

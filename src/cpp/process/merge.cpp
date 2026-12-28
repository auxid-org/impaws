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

#include <bit>
#include <cstring>
#include <type_traits>
#include <utility>

module impaws.process;

namespace impaws::internal::process
{
  namespace
  {
    /** @brief The bytes of numbers, to compare them. */
    template<typename T>
    AU_TRUSTED("u8 may alias any type, and the result refers to the same memory")
    auto bytes_of(Span<const T> values) -> Span<const u8>
    {
      static_assert(std::has_unique_object_representations_v<T> || sizeof(T) % sizeof(f32) == 0);
      return Span<const u8>(reinterpret_cast<const u8 *>(values.data()), values.size() * sizeof(T));
    }

    AU_TRUSTED("char and u8 may alias any type, and the result refers to the same text")

    auto bytes_of(StringView text) -> Span<const u8>
    {
      return Span<const u8>(reinterpret_cast<const u8 *>(text.data()), text.size());
    }

    /** @brief Lists what a record has: numbers in a row, and long data as numbers of equal ones. */
    class Contents
    {
  public:
      auto add(u32 number) -> void
      {
        m_row.push_back(number);
      }

      auto add(f32 number) -> void
      {
        m_row.push_back(weld_bits(number));
      }

      auto add(const iamath::vec3 &v) -> void
      {
        add(v.x);
        add(v.y);
        add(v.z);
      }

      auto add(const MetaRange &range) -> void
      {
        // Records without metadata are alike, wherever their empty range is.
        add(range.count == 0 ? 0u : range.begin);
        add(range.count);
      }

      auto add(const TextureRef &ref) -> void
      {
        add(ref.texture);
        // The rest has no meaning without a texture.
        const TextureRef how = ref.texture == INVALID_INDEX ? TextureRef{} : ref;
        add(how.uv_set);
        add(how.scale);
        add(how.transform.offset.x);
        add(how.transform.offset.y);
        add(how.transform.rotation);
        add(how.transform.scale.x);
        add(how.transform.scale.y);
      }

      [[nodiscard]] auto row() const -> const Vec<u32> &
      {
        return m_row;
      }

  private:
      Vec<u32> m_row{};
    };

    auto contents_of(const Material &m) -> Contents
    {
      Contents out;
      out.add(static_cast<u32>(m.alpha_mode));
      out.add(m.alpha_cutoff);
      out.add(static_cast<u32>(m.flags));
      out.add(static_cast<u32>(m.extensions));
      out.add(m.base_color_factor.x);
      out.add(m.base_color_factor.y);
      out.add(m.base_color_factor.z);
      out.add(m.base_color_factor.w);
      out.add(m.base_color_texture);
      out.add(m.metallic_factor);
      out.add(m.roughness_factor);
      out.add(m.metallic_roughness_texture);
      out.add(m.normal_texture);
      out.add(m.occlusion_texture);
      out.add(m.emissive_factor);
      out.add(m.emissive_strength);
      out.add(m.emissive_texture);
      out.add(m.ior);
      out.add(m.specular.factor);
      out.add(m.specular.texture);
      out.add(m.specular.color_factor);
      out.add(m.specular.color_texture);
      out.add(m.clearcoat.factor);
      out.add(m.clearcoat.texture);
      out.add(m.clearcoat.roughness_factor);
      out.add(m.clearcoat.roughness_texture);
      out.add(m.clearcoat.normal_texture);
      out.add(m.sheen.color_factor);
      out.add(m.sheen.color_texture);
      out.add(m.sheen.roughness_factor);
      out.add(m.sheen.roughness_texture);
      out.add(m.transmission.factor);
      out.add(m.transmission.texture);
      out.add(m.volume.thickness_factor);
      out.add(m.volume.thickness_texture);
      out.add(m.volume.attenuation_distance);
      out.add(m.volume.attenuation_color);
      out.add(m.anisotropy.strength);
      out.add(m.anisotropy.rotation);
      out.add(m.anisotropy.texture);
      out.add(m.iridescence.factor);
      out.add(m.iridescence.texture);
      out.add(m.iridescence.ior);
      out.add(m.iridescence.thickness_min);
      out.add(m.iridescence.thickness_max);
      out.add(m.iridescence.thickness_texture);
      out.add(static_cast<u32>(m.legacy.shading));
      out.add(m.legacy.diffuse);
      out.add(m.legacy.specular);
      out.add(m.legacy.ambient);
      out.add(m.legacy.emissive);
      out.add(m.legacy.shininess);
      out.add(m.legacy.opacity);
      out.add(m.legacy.diffuse_texture);
      out.add(m.legacy.specular_texture);
      out.add(m.legacy.ambient_texture);
      out.add(m.legacy.emissive_texture);
      out.add(m.legacy.shininess_texture);
      out.add(m.legacy.opacity_texture);
      out.add(m.legacy.bump_texture);
      out.add(m.metadata);
      return out;
    }

    /** @brief Two records with the same number of bytes in each list are the same if these lists are. */
    auto lists_of(const Mesh AU_IN(arena) & mesh) -> Vec<Span<const u8> AU_IN(arena)>
    {
      Vec<Span<const u8>> out;
      out.push_back(bytes_of(mesh.indices.narrow));
      out.push_back(bytes_of(mesh.indices.wide));
      out.push_back(bytes_of(mesh.positions));
      out.push_back(bytes_of(mesh.normals));
      out.push_back(bytes_of(mesh.tangents));
      out.push_back(bytes_of(mesh.morph_default_weights));
      for (const UvSet &set : mesh.uv_sets)
      {
        out.push_back(bytes_of(set.name));
        out.push_back(bytes_of(set.uv));
      }
      for (const ColorSet &set : mesh.color_sets)
      {
        out.push_back(bytes_of(set.name));
        out.push_back(bytes_of(set.rgba));
      }
      for (const SkinInfluences &set : mesh.skin)
      {
        out.push_back(bytes_of(set.joints));
        out.push_back(bytes_of(set.weights));
      }
      for (const MorphTarget &target : mesh.morph_targets)
      {
        out.push_back(bytes_of(target.name));
        out.push_back(bytes_of(target.position_deltas));
        out.push_back(bytes_of(target.normal_deltas));
        out.push_back(bytes_of(target.tangent_deltas));
      }
      for (const CustomAttribute &custom : mesh.custom)
      {
        out.push_back(bytes_of(custom.name));
        out.push_back(custom.bytes);
      }
      return out;
    }

    auto numbers_of(const Mesh &mesh) -> Contents
    {
      Contents out;
      out.add(static_cast<u32>(mesh.primitive));
      out.add(mesh.vertex_count);
      out.add(mesh.material);
      out.add(mesh.skeleton);
      out.add(static_cast<u32>(mesh.uv_sets.size()));
      out.add(static_cast<u32>(mesh.color_sets.size()));
      out.add(static_cast<u32>(mesh.skin.size()));
      out.add(static_cast<u32>(mesh.morph_targets.size()));
      for (const CustomAttribute &custom : mesh.custom)
      {
        out.add(static_cast<u32>(custom.type));
        out.add(custom.components);
      }
      out.add(mesh.metadata);
      return out;
    }

    auto hash_of(const Contents &numbers, const Vec<Span<const u8>> &lists) -> u64
    {
      u64 hash = 0x9E37'79B9'7F4A'7C15u;
      const auto mix = [&hash](u64 word) -> void {
        hash = (hash ^ word) * 0xFF51'AFD7'ED55'8CCDu;
        hash ^= hash >> 32;
      };
      for (const u32 number : numbers.row())
        mix(number);
      for (const Span<const u8> &list : lists)
      {
        mix(list.size());
        usize at = 0;
        for (; list.size() - at >= 4; at += 4)
          mix(read_u32(list, at));
        for (; at < list.size(); ++at)
          mix(list[at]);
      }
      return hash;
    }

    AU_TRUSTED("compares as many bytes as both have")

    auto is_same(Span<const u8> a, Span<const u8> b) -> bool
    {
      return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size()) == 0);
    }

    auto is_same(const Mesh &a, const Mesh &b) -> bool
    {
      const Contents numbers_a = numbers_of(a);
      const Contents numbers_b = numbers_of(b);
      if (!is_same(bytes_of(Span<const u32>(numbers_a.row())), bytes_of(Span<const u32>(numbers_b.row()))))
        return false;
      const Vec<Span<const u8>> lists_a = lists_of(a);
      const Vec<Span<const u8>> lists_b = lists_of(b);
      if (lists_a.size() != lists_b.size())
        return false;
      for (usize i = 0; i < lists_a.size(); ++i)
        if (!is_same(lists_a[i], lists_b[i]))
          return false;
      return true;
    }

    auto is_same(const ImageData &a, const ImageData &b) -> bool
    {
      return a.source == b.source && a.encoding == b.encoding && a.width == b.width && a.height == b.height &&
             a.uri == b.uri && a.metadata.count == 0 && b.metadata.count == 0 && is_same(a.bytes, b.bytes);
    }

    /** @brief The hash as a key. Of different records with the same hash, only the first one can have copies. */
    auto key_of(u64 hash) -> Welder<2>::Key
    {
      return {static_cast<u32>(hash), static_cast<u32>(hash >> 32)};
    }

    /** @brief Which records stay, and the new number of each. */
    struct Merged
    {
      Vec<u32> new_index{};
      Vec<u32> sources{};
    };

    auto merge_images(Span<const ImageData> images) -> Merged
    {
      Merged out;
      Welder<2> hashes;
      Vec<u32> first;
      for (usize i = 0; i < images.size(); ++i)
      {
        Vec<Span<const u8>> lists;
        lists.push_back(images[i].bytes);
        lists.push_back(bytes_of(images[i].uri));
        const auto [number, is_new] = hashes.add(key_of(hash_of(Contents(), lists)));
        if (is_new)
          first.push_back(static_cast<u32>(i));
        const u32 like = first[number];
        const bool is_copy = !is_new && is_same(images[like], images[i]);
        out.new_index.push_back(is_copy ? out.new_index[like] : static_cast<u32>(out.sources.size()));
        if (!is_copy)
          out.sources.push_back(static_cast<u32>(i));
      }
      return out;
    }

    auto merge_meshes(Span<const Mesh> meshes) -> Merged
    {
      Merged out;
      Welder<2> hashes;
      Vec<u32> first;
      for (usize i = 0; i < meshes.size(); ++i)
      {
        const auto [number, is_new] = hashes.add(key_of(hash_of(numbers_of(meshes[i]), lists_of(meshes[i]))));
        if (is_new)
          first.push_back(static_cast<u32>(i));
        const u32 like = first[number];
        const bool is_copy = !is_new && is_same(meshes[like], meshes[i]);
        out.new_index.push_back(is_copy ? out.new_index[like] : static_cast<u32>(out.sources.size()));
        if (!is_copy)
          out.sources.push_back(static_cast<u32>(i));
      }
      return out;
    }

    /** @brief The records that stay. */
    template<typename T>
    auto kept(const Arena &AU_IN(arena) arena, Span<const T> AU_IN(arena) from, const Vec<u32> &sources)
        -> Result<Span<const T> AU_IN(arena)>
    {
      Vec<T> out;
      for (const u32 source : sources)
        out.push_back(from[source]);
      return arena.keep(out);
    }

    auto renumber(TextureRef &ref, const Vec<u32> &new_index) -> void
    {
      if (ref.texture != INVALID_INDEX)
        ref.texture = new_index[ref.texture];
    }

    auto renumber(Material &m, const Vec<u32> &textures) -> void
    {
      renumber(m.base_color_texture, textures);
      renumber(m.metallic_roughness_texture, textures);
      renumber(m.normal_texture, textures);
      renumber(m.occlusion_texture, textures);
      renumber(m.emissive_texture, textures);
      renumber(m.specular.texture, textures);
      renumber(m.specular.color_texture, textures);
      renumber(m.clearcoat.texture, textures);
      renumber(m.clearcoat.roughness_texture, textures);
      renumber(m.clearcoat.normal_texture, textures);
      renumber(m.sheen.color_texture, textures);
      renumber(m.sheen.roughness_texture, textures);
      renumber(m.transmission.texture, textures);
      renumber(m.volume.thickness_texture, textures);
      renumber(m.anisotropy.texture, textures);
      renumber(m.iridescence.texture, textures);
      renumber(m.iridescence.thickness_texture, textures);
      renumber(m.legacy.diffuse_texture, textures);
      renumber(m.legacy.specular_texture, textures);
      renumber(m.legacy.ambient_texture, textures);
      renumber(m.legacy.emissive_texture, textures);
      renumber(m.legacy.shininess_texture, textures);
      renumber(m.legacy.opacity_texture, textures);
      renumber(m.legacy.bump_texture, textures);
    }
  } // namespace

  auto merge_duplicates(const Arena &AU_IN(arena) arena, const SceneData AU_IN(arena) & scene)
      -> Result<SceneData AU_IN(arena)>
  {
    SceneData out = scene;
    // Each kind refers to the one before it, so equal ones have equal numbers by then.
    const Merged images = merge_images(scene.images);
    out.images = AU_TRY(kept(arena, scene.images, images.sources));

    Vec<u32> new_texture;
    Vec<Texture> textures;
    RowWelder texture_rows(8);
    for (const Texture &from : scene.textures)
    {
      Texture texture = from;
      if (from.image != INVALID_INDEX)
        texture.image = images.new_index[from.image];
      Contents row;
      row.add(texture.image);
      row.add(static_cast<u32>(texture.sampler.mag_filter));
      row.add(static_cast<u32>(texture.sampler.min_filter));
      row.add(static_cast<u32>(texture.sampler.mipmap_mode));
      row.add(static_cast<u32>(texture.sampler.wrap_u));
      row.add(static_cast<u32>(texture.sampler.wrap_v));
      row.add(texture.metadata);
      const auto [index, is_new] = texture_rows.add(row.row());
      new_texture.push_back(index);
      if (is_new)
        textures.push_back(texture);
    }
    out.textures = AU_TRY(arena.keep(textures));

    Vec<u32> new_material;
    Vec<Material> materials;
    RowWelder material_rows(contents_of(Material{}).row().size());
    for (const Material &from : scene.materials)
    {
      Material material = from;
      renumber(material, new_texture);
      const Contents row = contents_of(material);
      const auto [index, is_new] = material_rows.add(row.row());
      new_material.push_back(index);
      if (is_new)
        materials.push_back(material);
    }
    out.materials = AU_TRY(arena.keep(materials));

    Vec<Mesh> all;
    for (const Mesh &from : scene.meshes)
    {
      Mesh mesh = from;
      mesh.material = new_material[from.material];
      all.push_back(mesh);
    }
    const Span<const Mesh> numbered = AU_TRY(arena.keep(all));
    const Merged meshes = merge_meshes(numbered);
    out.meshes = AU_TRY(kept(arena, numbered, meshes.sources));

    Vec<Node> nodes;
    for (const Node &from : scene.nodes)
    {
      Vec<u32> drawn;
      for (const u32 mesh : from.meshes)
        drawn.push_back(meshes.new_index[mesh]);
      Node node = from;
      node.meshes = AU_TRY(arena.keep(drawn));
      nodes.push_back(node);
    }
    out.nodes = AU_TRY(arena.keep(nodes));
    return out;
  }
} // namespace impaws::internal::process

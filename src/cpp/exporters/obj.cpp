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

#include <utility>

module impaws.exporters;

namespace impaws::internal::exporters
{
  namespace
  {
    /** @brief Writes the materials, and the files of the images that they use. */
    class MtlWriter
    {
  public:
      MtlWriter(const SceneData &scene, StringView stem) : m_stem(stem)
      {
        m_names.resize(scene.images.size());
      }

      auto add(const SceneData &scene, const Material &from, const String &name) -> void
      {
        const bool is_old = has_flag(from.extensions, MaterialExtensions::Legacy);
        const LegacyParams &old = from.legacy;
        const iamath::vec4 &base = from.base_color_factor;
        m_text.append(String::format("newmtl {}\n", name));
        color("Kd", is_old ? old.diffuse : iamath::vec3{base.x, base.y, base.z});
        if (is_old)
        {
          color("Ka", old.ambient);
          if (old.shading != LegacyShading::Lambert)
            color("Ks", old.specular);
          number("Ns", old.shininess);
        }
        const f32 strength =
            has_flag(from.extensions, MaterialExtensions::EmissiveStrength) ? from.emissive_strength : 1.0f;
        color("Ke", is_old ? old.emissive : from.emissive_factor * strength);
        number("d", is_old ? old.opacity : base.w);
        number("Pr", from.roughness_factor);
        number("Pm", from.metallic_factor);
        if (has_flag(from.extensions, MaterialExtensions::Ior))
          number("Ni", from.ior);

        map(scene, "map_Kd", is_old ? old.diffuse_texture : from.base_color_texture);
        map(scene, "map_Ke", is_old ? old.emissive_texture : from.emissive_texture);
        map(scene, "norm", from.normal_texture);
        if (is_old)
        {
          map(scene, "map_Ka", old.ambient_texture);
          map(scene, "map_Ks", old.specular_texture);
          map(scene, "map_Ns", old.shininess_texture);
          map(scene, "map_d", old.opacity_texture);
          map(scene, "map_Bump", old.bump_texture);
        }
        else if (from.alpha_mode != AlphaMode::Opaque)
          map(scene, "map_d", from.base_color_texture);
      }

      /** @brief The text and the images. Call it once, at the end. */
      auto finish(Vec<ExportedFile> &out) -> void
      {
        ExportedFile file;
        file.name = String::format("{}.mtl", m_stem);
        put_text(file.bytes, m_text);
        out.push_back(std::move(file));
        Vec<ExportedFile> images = std::exchange(m_images, Vec<ExportedFile>());
        for (ExportedFile &image : images)
          out.push_back(std::move(image));
      }

  private:
      auto color(StringView key, const iamath::vec3 &c) -> void
      {
        m_text.append(String::format("{} {} {} {}\n", key, c.x, c.y, c.z));
      }

      auto number(StringView key, f32 x) -> void
      {
        m_text.append(String::format("{} {}\n", key, x));
      }

      auto map(const SceneData &scene, StringView key, const TextureRef &ref) -> void
      {
        if (ref.texture == INVALID_INDEX || scene.textures[ref.texture].image == INVALID_INDEX)
          return;
        const Texture &texture = scene.textures[ref.texture];
        const String name = file_name(scene, texture.image);
        if (name.empty())
          return;
        m_text.append(key);
        if (texture.sampler.wrap_u == Wrap::ClampToEdge && texture.sampler.wrap_v == Wrap::ClampToEdge)
          m_text.append(" -clamp on");
        if (ref.scale != 1.0f)
          m_text.append(String::format(" -bm {}", ref.scale));
        const TextureTransform &t = ref.transform;
        if (t.scale.x != 1.0f || t.scale.y != 1.0f)
          m_text.append(String::format(" -s {} {} 1", t.scale.x, t.scale.y));
        // OBJ has v = 0 at the bottom.
        const f32 up = 1.0f - t.scale.y - t.offset.y;
        if (t.offset.x != 0.0f || up != 0.0f)
          m_text.append(String::format(" -o {} {} 0", t.offset.x, up));
        m_text.append(String::format(" {}\n", name));
      }

      /** @brief The path of an image. One that is in the scene becomes a file. */
      auto file_name(const SceneData &scene, u32 index) -> String
      {
        if (!m_names[index].empty())
          return m_names[index].clone();
        const ImageData &image = scene.images[index];
        String name;
        if (image.source == ImageSource::External)
          name = plain_name(image.uri, false);
        else if (ImageFile made = file_of(image); !made.bytes.empty())
        {
          ExportedFile file;
          file.name = String::format("{}_{}{}", m_stem, index, extension_of(made.encoding));
          name = file.name.clone();
          file.bytes = std::move(made.bytes);
          m_images.push_back(std::move(file));
        }
        m_names[index] = name.clone();
        return name;
      }

      String m_stem;
      String m_text{"# Written by Impaws\n"};
      Vec<String> m_names{};
      Vec<ExportedFile> m_images{};
    };

    /** @brief How many vertices, UVs and normals the file has so far. */
    struct Counts
    {
      u64 positions{1}; // OBJ counts from 1.
      u64 uvs{1};
      u64 normals{1};
    };

    auto put_corner(Vec<u8> &out, const Counts &first, u32 index, bool has_uvs, bool has_normals) -> void
    {
      put_text(out, String::format(" {}", first.positions + index));
      if (has_uvs)
        put_text(out, String::format("/{}", first.uvs + index));
      if (has_normals)
        put_text(out, String::format("{}{}", has_uvs ? "/" : "//", first.normals + index));
    }
  } // namespace

  auto export_obj(const SceneData &scene, StringView stem, Context &context) -> Result<Vec<ExportedFile>>
  {
    warn_about_losses(scene, "OBJ", context);
    const Vec<Drawn> drawn = AU_TRY(all_drawn(scene));
    bool loses_streams = false;
    for (const Drawn &one : drawn)
    {
      const Mesh &mesh = scene.meshes[one.mesh];
      loses_streams = loses_streams || mesh.uv_sets.size() > 1 || mesh.color_sets.size() > 1 ||
                      !mesh.tangents.empty() || !mesh.custom.empty();
    }
    if (loses_streams)
      context.warn(String(
          "export: OBJ has no tangents, custom attributes, or further UV sets and colours, so they are left out"));

    MtlWriter mtl(scene, stem);
    Names material_names;
    Vec<String> materials;
    for (const Material &material : scene.materials)
    {
      materials.push_back(
          material_names.unique(plain_name(material.name.empty() ? StringView("material") : material.name, true)));
      mtl.add(scene, material, materials[materials.size() - 1]);
    }

    ExportedFile file;
    file.name = String::format("{}.obj", stem);
    put_text(file.bytes, String::format("# Written by Impaws\nmtllib {}.mtl\n", stem));
    Names object_names;
    Counts first;
    u32 node = INVALID_INDEX;
    for (const Drawn &one : drawn)
    {
      const Mesh &mesh = scene.meshes[one.mesh];
      if (node != one.node)
      {
        node = one.node;
        const StringView name = scene.nodes[node].name.empty() ? mesh.name : scene.nodes[node].name;
        put_text(file.bytes,
                 String::format("o {}\n",
                                object_names.unique(plain_name(name.empty() ? StringView("object") : name, true))));
      }
      put_text(file.bytes, String::format("usemtl {}\n", materials[mesh.material]));

      const Placed at = placed(scene, one);
      const bool has_uvs = !mesh.uv_sets.empty();
      const bool has_normals = !at.normals.empty();
      for (usize v = 0; v < at.positions.size(); ++v)
      {
        const iamath::vec3 &p = at.positions[v];
        put_text(file.bytes, String::format("v {} {} {}", p.x, p.y, p.z));
        if (!mesh.color_sets.empty())
        {
          const iamath::vec4 &c = mesh.color_sets[0].rgba[v];
          put_text(file.bytes, String::format(" {} {} {}", c.x, c.y, c.z));
        }
        file.bytes.push_back('\n');
      }
      if (has_uvs)
        for (const iamath::vec2 &uv : mesh.uv_sets[0].uv)
          put_text(file.bytes, String::format("vt {} {}\n", uv.x, 1.0f - uv.y));
      for (const iamath::vec3 &n : at.normals)
        put_text(file.bytes, String::format("vn {} {} {}\n", n.x, n.y, n.z));

      if (mesh.primitive == Primitive::Points)
        for (u32 v = 0; v < mesh.vertex_count; ++v)
        {
          file.bytes.push_back('p');
          put_corner(file.bytes, first, v, false, false);
          file.bytes.push_back('\n');
        }
      const usize corners = mesh.primitive == Primitive::Triangles ? 3 : 2;
      for (usize i = 0; i + corners <= at.indices.size(); i += corners)
      {
        file.bytes.push_back(corners == 3 ? 'f' : 'l');
        for (usize k = 0; k < corners; ++k)
          put_corner(file.bytes, first, at.indices[i + k], has_uvs, has_normals && corners == 3);
        file.bytes.push_back('\n');
      }
      first.positions += at.positions.size();
      first.normals += at.normals.size();
      first.uvs += has_uvs ? at.positions.size() : 0;
    }
    Vec<ExportedFile> out;
    out.push_back(std::move(file));
    mtl.finish(out);
    return out;
  }
} // namespace impaws::internal::exporters

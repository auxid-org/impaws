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
#include <utility>

module impaws.exporters;

namespace impaws::internal::exporters
{
  namespace
  {
    /** @brief The normals of the corners if they are all the same, and else that of the triangle. */
    auto normal_of(const Placed &mesh, const std::array<u32, 3> &corners) -> iamath::vec3
    {
      if (!mesh.normals.empty())
      {
        const iamath::vec3 &a = mesh.normals[corners[0]];
        const iamath::vec3 &b = mesh.normals[corners[1]];
        const iamath::vec3 &c = mesh.normals[corners[2]];
        if (a.x == b.x && a.y == b.y && a.z == b.z && a.x == c.x && a.y == c.y && a.z == c.z)
          return a;
      }
      return face_normal(mesh.positions[corners[0]], mesh.positions[corners[1]], mesh.positions[corners[2]])
          .value_or(iamath::vec3{});
    }

    auto line_of(StringView word, const iamath::vec3 &v) -> String
    {
      return String::format("{} {} {} {}\n", word, v.x, v.y, v.z);
    }
  } // namespace

  auto export_stl(const SceneData &scene, StringView stem, const ExportOptions &options, Context &context)
      -> Result<Vec<ExportedFile>>
  {
    warn_about_losses(scene, "STL", context);
    const Vec<Drawn> drawn = AU_TRY(all_drawn(scene));
    const bool is_text = has_flag(options.flags, ExportFlags::Ascii);
    u64 count = 0;
    bool has_others = false;
    for (const Drawn &one : drawn)
      if (scene.meshes[one.mesh].primitive == Primitive::Triangles)
        count += scene.meshes[one.mesh].indices.count() / 3;
      else
        has_others = true;
    if (has_others)
      context.warn(String("export: STL has only triangles, so points and lines are left out"));

    ExportedFile file;
    file.name = String::format("{}.stl", stem);
    if (!is_text)
    {
      // Not "solid", which is how the text form starts.
      const StringView title = "binary STL by Impaws";
      put_text(file.bytes, title);
      file.bytes.resize(80, 0);
      put_u32(file.bytes, static_cast<u32>(count));
    }
    for (const Drawn &one : drawn)
    {
      const Mesh &mesh = scene.meshes[one.mesh];
      if (mesh.primitive != Primitive::Triangles || mesh.indices.count() == 0)
        continue;
      const Placed at = placed(scene, one);
      const String name = plain_name(mesh.name.empty() ? scene.nodes[one.node].name : mesh.name, false);
      if (is_text)
        put_text(file.bytes, String::format("solid {}\n", name));
      for (usize i = 0; i + 2 < at.indices.size(); i += 3)
      {
        const std::array<u32, 3> corners{at.indices[i], at.indices[i + 1], at.indices[i + 2]};
        const iamath::vec3 normal = normal_of(at, corners);
        if (is_text)
        {
          put_text(file.bytes, line_of("facet normal", normal));
          put_text(file.bytes, "outer loop\n");
          for (const u32 corner : corners)
            put_text(file.bytes, line_of("vertex", at.positions[corner]));
          put_text(file.bytes, "endloop\nendfacet\n");
          continue;
        }
        const auto put = [&file](const iamath::vec3 &v) -> void {
          put_f32(file.bytes, v.x);
          put_f32(file.bytes, v.y);
          put_f32(file.bytes, v.z);
        };
        put(normal);
        for (const u32 corner : corners)
          put(at.positions[corner]);
        put_u16(file.bytes, 0);
      }
      if (is_text)
        put_text(file.bytes, String::format("endsolid {}\n", name));
    }
    if (is_text && file.bytes.empty())
      put_text(file.bytes, "solid\nendsolid\n");
    Vec<ExportedFile> out;
    out.push_back(std::move(file));
    return out;
  }
} // namespace impaws::internal::exporters

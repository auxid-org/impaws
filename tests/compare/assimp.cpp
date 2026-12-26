// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// Imports models with Impaws and with assimp, and compares sums that don't depend on the order of vertices or meshes.
// Not part of the normal build: configure with -Dimpaws_COMPARE=ON, and run `CompareAssimp MODEL...`.

#include <auxid/macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

#include <assimp/cimport.h>
#include <assimp/config.h>
#include <assimp/material.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

import auxid;
import impaws;

using namespace au;

AU_PROFILE(trusted, "assimp is a C library, and this program is only for tests");

namespace
{
  using V3 = std::array<f64, 3>;

  auto minus(const V3 &a, const V3 &b) -> V3
  {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
  }

  auto cross(const V3 &a, const V3 &b) -> V3
  {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
  }

  struct Corner
  {
    V3 position{};
    std::array<f64, 2> uv{};
    std::array<f64, 4> color{1.0, 1.0, 1.0, 1.0};
  };

  /** @brief What is added up over all triangles, weighted by their area. */
  struct Sums
  {
    f64 triangles{0.0};
    f64 area{0.0};
    V3 low{1.0e30, 1.0e30, 1.0e30};
    V3 high{-1.0e30, -1.0e30, -1.0e30};
    V3 center{};
    V3 facing{}; // Which way they look, squared: otherwise a closed model is 0.
    f64 volume{0.0};
    std::array<f64, 2> uv{};
    std::array<f64, 4> color{};
    V3 base{};
    f64 metalness{0.0};
    f64 roughness{0.0};
    bool has_color{true};
    bool has_metalness{true};
    bool has_roughness{true};

    auto add(const std::array<Corner, 3> &corners, const std::array<f64, 5> &material) -> void
    {
      const V3 &a = corners[0].position;
      const V3 n = cross(minus(corners[1].position, a), minus(corners[2].position, a));
      const f64 twice = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
      triangles += 1.0;
      area += twice / 2.0;
      volume += (a[0] * n[0] + a[1] * n[1] + a[2] * n[2]) / 6.0;
      const f64 part = twice / 6.0;
      for (usize i = 0; i < 3; ++i)
        facing[i] += twice > 0.0 ? n[i] * n[i] / twice / 2.0 : 0.0;
      for (const Corner &corner : corners)
      {
        for (usize i = 0; i < 3; ++i)
        {
          low[i] = std::min(low[i], corner.position[i]);
          high[i] = std::max(high[i], corner.position[i]);
          center[i] += corner.position[i] * part;
        }
        for (usize i = 0; i < 2; ++i)
          uv[i] += corner.uv[i] * part;
        for (usize i = 0; i < 4; ++i)
          color[i] += corner.color[i] * part;
      }
      for (usize i = 0; i < 3; ++i)
        base[i] += material[i] * twice / 2.0;
      metalness += material[3] * twice / 2.0;
      roughness += material[4] * twice / 2.0;
    }
  };

  auto ours(StringView path) -> Option<Sums>
  {
    impaws::Report report;
    impaws::Host host;
    const auto file = impaws::Scene::load(path, {}, report, host);
    if (file.is_err())
    {
      std::printf("  Impaws: %s\n", report.entries().empty() ? "?" : report.entries()[0].message.c_str());
      return nullopt;
    }
    const impaws::SceneData &scene = file->data();
    Sums out;
    for (const impaws::Node &node : scene.nodes)
      for (const u32 index : node.meshes)
      {
        const impaws::Mesh &mesh = scene.meshes[index];
        if (mesh.primitive != impaws::Primitive::Triangles)
          continue;
        const std::array<float, 16> m = iamath::to_numbers(node.world_matrix);
        const impaws::Material &material = scene.materials[mesh.material];
        const std::array<f64, 5> values{material.base_color_factor.x, material.base_color_factor.y,
                                        material.base_color_factor.z, material.metallic_factor,
                                        material.roughness_factor};
        const usize count = mesh.indices.count() == 0 ? mesh.vertex_count : mesh.indices.count();
        for (usize i = 0; i + 2 < count; i += 3)
        {
          std::array<Corner, 3> corners;
          for (usize k = 0; k < 3; ++k)
          {
            const usize v = mesh.indices.count() == 0 ? i + k : usize{mesh.indices.at(i + k)};
            const iamath::vec3 p = mesh.positions[v];
            for (usize r = 0; r < 3; ++r)
              corners[k].position[r] = f64{m[r]} * p.x + f64{m[4 + r]} * p.y + f64{m[8 + r]} * p.z + m[12 + r];
            if (!mesh.uv_sets.empty())
              corners[k].uv = {mesh.uv_sets[0].uv[v].x, mesh.uv_sets[0].uv[v].y};
            if (!mesh.color_sets.empty())
            {
              const iamath::vec4 c = mesh.color_sets[0].rgba[v];
              corners[k].color = {c.x, c.y, c.z, c.w};
            }
          }
          out.add(corners, values);
        }
      }
    return out;
  }

  auto add_node(const aiScene &scene, const aiNode &node, const aiMatrix4x4 &parent, bool is_flipped, Sums &out) -> void
  {
    aiMatrix4x4 world = parent;
    aiMultiplyMatrix4(&world, &node.mTransformation);
    for (u32 n = 0; n < node.mNumMeshes; ++n)
    {
      const aiMesh &mesh = *scene.mMeshes[node.mMeshes[n]];
      const aiMaterial *material = scene.mMaterials[mesh.mMaterialIndex];
      aiColor4D base(1.0f, 1.0f, 1.0f, 1.0f);
      if (aiGetMaterialColor(material, AI_MATKEY_BASE_COLOR, &base) != aiReturn_SUCCESS)
        aiGetMaterialColor(material, AI_MATKEY_COLOR_DIFFUSE, &base);
      // What assimp makes up when there is no material is no reference.
      aiString name;
      aiGetMaterialString(material, AI_MATKEY_NAME, &name);
      if (StringView(name.C_Str()) == StringView(AI_DEFAULT_MATERIAL_NAME))
        out.has_color = false;
      ai_real metalness = 1.0f;
      ai_real roughness = 1.0f;
      if (aiGetMaterialFloatArray(material, AI_MATKEY_METALLIC_FACTOR, &metalness, nullptr) != aiReturn_SUCCESS)
        out.has_metalness = false;
      if (aiGetMaterialFloatArray(material, AI_MATKEY_ROUGHNESS_FACTOR, &roughness, nullptr) != aiReturn_SUCCESS)
        out.has_roughness = false;
      for (u32 f = 0; f < mesh.mNumFaces; ++f)
      {
        if (mesh.mFaces[f].mNumIndices != 3)
          continue;
        std::array<Corner, 3> corners;
        for (usize k = 0; k < 3; ++k)
        {
          const u32 v = mesh.mFaces[f].mIndices[k];
          aiVector3D p = mesh.mVertices[v];
          aiTransformVecByMatrix4(&p, &world);
          corners[k].position = {p.x, p.y, p.z};
          if (mesh.mTextureCoords[0] != nullptr)
          {
            const aiVector3D &t = mesh.mTextureCoords[0][v];
            corners[k].uv = {t.x, is_flipped ? 1.0f - t.y : t.y};
          }
          if (mesh.mColors[0] != nullptr)
          {
            const aiColor4D &c = mesh.mColors[0][v];
            corners[k].color = {c.r, c.g, c.b, c.a};
          }
        }
        out.add(corners, {base.r, base.g, base.b, metalness, roughness});
      }
    }
    for (u32 i = 0; i < node.mNumChildren; ++i)
      add_node(scene, *node.mChildren[i], world, is_flipped, out);
  }

  auto theirs(const char *path) -> Option<Sums>
  {
    const aiScene *scene = aiImportFile(path, aiProcess_Triangulate);
    if (scene == nullptr || scene->mRootNode == nullptr)
    {
      std::printf("  assimp: %s\n", aiGetErrorString());
      return nullopt;
    }
    Sums out;
    // assimp has the origin of a texture at the bottom.
    add_node(*scene, *scene->mRootNode, aiMatrix4x4(), true, out);
    aiReleaseImport(scene);
    return out;
  }

  auto differ(const char *what, f64 a, f64 b, f64 size) -> bool
  {
    if (std::fabs(a - b) <= 1.0e-4 * std::max(size, 1.0e-12) || (std::isnan(a) && std::isnan(b)))
      return false;
    std::printf("  %s: %.6g, assimp %.6g, off by %.4f\n", what, a, b, std::fabs(a - b) / std::max(size, 1.0e-12));
    return true;
  }
} // namespace

auto main(int argc, char *argv[]) -> int
{
  i32 same = 0;
  i32 other = 0;
  for (int i = 1; i < argc; ++i)
  {
    std::printf("%s\n", argv[i]);
    const auto a = ours(argv[i]);
    const auto b = theirs(argv[i]);
    if (!a || !b)
    {
      ++other;
      continue;
    }
    f64 size = 0.0;
    for (usize k = 0; k < 3; ++k)
      size = std::max(size, std::max(std::fabs(b->low[k]), std::fabs(b->high[k])));
    if (a->triangles == 0.0 && b->triangles == 0.0)
      size = 1.0e31;
    const f64 area = std::max(a->area, b->area);
    bool is_other = differ("triangles", a->triangles, b->triangles, 1.0);
    is_other |= differ("area", a->area, b->area, area);
    is_other |= differ("volume", a->volume, b->volume, area * size);
    for (usize k = 0; k < 3; ++k)
    {
      is_other |= differ("low", a->low[k], b->low[k], size);
      is_other |= differ("high", a->high[k], b->high[k], size);
      is_other |= differ("center", a->center[k], b->center[k], area * size);
      is_other |= differ("facing", a->facing[k], b->facing[k], area);
      if (b->has_color)
        is_other |= differ("base color", a->base[k], b->base[k], area);
    }
    const f64 far = std::max(std::fabs(b->uv[0]) + std::fabs(b->uv[1]), area);
    is_other |= differ("u", a->uv[0], b->uv[0], far) | differ("v", a->uv[1], b->uv[1], far);
    for (usize k = 0; k < 4; ++k)
      is_other |= differ("color", a->color[k], b->color[k], area);
    if (b->has_metalness)
      is_other |= differ("metalness", a->metalness, b->metalness, area);
    if (b->has_roughness)
      is_other |= differ("roughness", a->roughness, b->roughness, area);
    is_other ? ++other : ++same;
  }
  std::printf("%d the same, %d not\n", same, other);
  return 0;
}

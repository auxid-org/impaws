// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

#include "target.hpp"

#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

namespace
{
  // What Impaws always does: it gives triangles, and it checks a scene before it gives it out.
  constexpr unsigned int STEPS = aiProcess_Triangulate | aiProcess_ValidateDataStructure;

  // Reads what an index leads to, as a program that draws the model would.
  auto visit(const aiScene &scene) -> void
  {
    for (unsigned int m = 0; m < scene.mNumMeshes; ++m)
    {
      const aiMesh &mesh = *scene.mMeshes[m];
      for (unsigned int f = 0; f < mesh.mNumFaces; ++f)
        for (unsigned int i = 0; i < mesh.mFaces[f].mNumIndices; ++i)
        {
          const volatile float x = mesh.mVertices[mesh.mFaces[f].mIndices[i]].x;
          static_cast<void>(x);
        }
    }
  }
} // namespace

auto import_model(const std::uint8_t *data, std::size_t size, const char *format) -> bool
{
  Assimp::Importer importer;
  const aiScene *scene = importer.ReadFileFromMemory(data, size, STEPS, format);
  if (scene == nullptr)
    return false;
  visit(*scene);
  return true;
}

auto load_model(const char *path) -> bool
{
  Assimp::Importer importer;
  return importer.ReadFile(path, STEPS) != nullptr;
}

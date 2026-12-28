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

#include <cmath>
#include <utility>

module impaws.process;

namespace impaws::internal::process
{
  namespace
  {
    constexpr u32 ALL_STEPS = 0x1FFF;

    /** @brief What is wrong with the options, or an empty Option. */
    auto fault_of(const ProcessOptions &options) -> Option<String>
    {
      if ((static_cast<u32>(options.steps) & ~ALL_STEPS) != 0)
        return String("process: there is no such step");
      if (!(options.normal_smoothing_angle >= 0.0f) || !std::isfinite(options.normal_smoothing_angle))
        return String("process: the smoothing angle has to be 0 or more");
      if (!(options.weld_epsilon >= 0.0f) || !std::isfinite(options.weld_epsilon))
        return String("process: weld_epsilon has to be 0 or more");
      if (options.max_weights == 0)
        return String("process: a vertex needs at least one weight");
      if (!(options.bake_frame_rate > 0.0f) || !std::isfinite(options.bake_frame_rate))
        return String("process: the frame rate has to be more than 0");
      if (options.bake_layout != BakeLayout::LocalTrs && options.bake_layout != BakeLayout::SkinMatrices)
        return String("process: there is no such layout for baked clips");
      return nullopt;
    }
  } // namespace

  auto run(const Arena &AU_IN(arena) arena, const SceneData AU_IN(arena) & scene, const ProcessOptions &options,
           Context &context) -> Result<SceneData AU_IN(arena)>
  {
    if (const auto fault = fault_of(options))
      return fail(Error::with_status(Status::InvalidArgument, fault->clone()));
    const auto wants = [&options](ProcessSteps step) -> bool { return has_flag(options.steps, step); };
    AU_TRY(context.advance(0.0f));
    SceneData out = scene;

    // Meshes that nodes share are still one mesh here, so the work on them is done once.
    if (wants(ProcessSteps::OptimizeScene))
      out = AU_TRY(merge_duplicates(arena, out));
    AU_TRY(context.advance(0.1f));

    constexpr ProcessSteps FOR_MESHES = ProcessSteps::GenerateNormals | ProcessSteps::GenerateTangents |
                                        ProcessSteps::LimitWeights | ProcessSteps::WeldVertices |
                                        ProcessSteps::OptimizeVertexCache | ProcessSteps::OptimizeOverdraw |
                                        ProcessSteps::OptimizeVertexFetch;
    if ((options.steps & FOR_MESHES) != ProcessSteps::None)
    {
      Vec<Mesh> meshes;
      for (usize i = 0; i < out.meshes.size(); ++i)
      {
        MeshEdit mesh = edit_of(out.meshes[i]);
        if (wants(ProcessSteps::GenerateNormals))
          generate_normals(mesh, options.normal_smoothing_angle);
        if (wants(ProcessSteps::GenerateTangents))
          generate_tangents(mesh);
        if (wants(ProcessSteps::LimitWeights))
          limit_weights(mesh, options.max_weights);
        if (wants(ProcessSteps::WeldVertices))
          weld_vertices(mesh, options.weld_epsilon);
        optimize_order(mesh, wants(ProcessSteps::OptimizeVertexCache), wants(ProcessSteps::OptimizeOverdraw),
                       wants(ProcessSteps::OptimizeVertexFetch));
        meshes.push_back(AU_TRY(keep_mesh(arena, mesh)));
        AU_TRY(context.advance(0.1f + 0.5f * static_cast<f32>(i + 1) / static_cast<f32>(out.meshes.size())));
      }
      out.meshes = AU_TRY(arena.keep(meshes));
    }

    if (wants(ProcessSteps::FlattenHierarchy))
      out = AU_TRY(flatten(arena, out));
    AU_TRY(context.advance(0.7f));
    if (wants(ProcessSteps::ConvertToLeftHanded) || wants(ProcessSteps::FlipUvOrigin) ||
        wants(ProcessSteps::FlipWindingOrder))
      out = AU_TRY(convert(arena, out, options.steps));
    AU_TRY(context.advance(0.8f));
    // Last, so that the numbers are those of the new scene.
    if (wants(ProcessSteps::BakeAnimation))
      out = AU_TRY(bake(arena, out, options));
    AU_TRY(context.advance(0.9f));
    return out;
  }
} // namespace impaws::internal::process

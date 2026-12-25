// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// The rules are those of section 11 of the scene model.

module;

#include <auxid/macros.hpp>

#include <cmath>
#include <utility>

module impaws.importers;

namespace impw::internal
{
  namespace
  {
    constexpr f64 TOLERANCE = 1.0e-3; ///< For lengths of quaternions and sums of weights.

    /** @brief Keeps the first fault, so that the checks can be written one after the other. */
    class Faults
    {
  public:
      /** @brief Notes "<kind> <index>: <what>" if @p good is false. */
      auto check(bool good, StringView kind, usize index, StringView what) -> void
      {
        if (!good && !m_first)
          m_first = String::format("{} {}: {}", kind, u64{index}, what);
      }

      [[nodiscard]] auto any() const -> bool
      {
        return m_first.has_value();
      }

      [[nodiscard]] auto first() const -> Option<String>
      {
        if (!m_first)
          return nullopt;
        return m_first->clone();
      }

  private:
      Option<String> m_first{};
    };

    auto finite(f32 x) -> bool
    {
      return std::isfinite(x);
    }

    auto finite(const iamath::vec2 &v) -> bool
    {
      return finite(v.x) && finite(v.y);
    }

    auto finite(const iamath::vec3 &v) -> bool
    {
      return is_finite(v);
    }

    auto finite(const iamath::vec4 &v) -> bool
    {
      return finite(v.x) && finite(v.y) && finite(v.z) && finite(v.w);
    }

    template<typename T> auto all_finite(Span<const T> values) -> bool
    {
      for (const T &v : values)
        if (!finite(v))
          return false;
      return true;
    }

    /** @brief True for an index below @p count, or for none. */
    auto refers(u32 index, usize count) -> bool
    {
      return index == INVALID_INDEX || index < count;
    }

    auto in_range(const MetaRange &range, usize count) -> bool
    {
      return u64{range.begin} + range.count <= count;
    }

    auto size_of(EScalarType type) -> usize
    {
      switch (type)
      {
      case EScalarType::U8:
      case EScalarType::I8:
      case EScalarType::Unorm8:
      case EScalarType::Snorm8:
        return 1;
      case EScalarType::U16:
      case EScalarType::I16:
      case EScalarType::Unorm16:
      case EScalarType::Snorm16:
        return 2;
      case EScalarType::F32:
      case EScalarType::U32:
      case EScalarType::I32:
        return 4;
      }
      return 0;
    }

    auto check_nodes(const SceneData &scene, const Limits &limits, Faults &faults) -> void
    {
      const StringView kind = "node";
      Vec<u32> depth;
      Vec<u8> is_child;
      is_child.resize(scene.nodes.size(), 0);
      usize children = 0;
      for (usize i = 0; i < scene.nodes.size() && !faults.any(); ++i)
      {
        const Node &node = scene.nodes[i];
        const bool is_root = node.parent == INVALID_INDEX;
        faults.check(is_root || node.parent < i, kind, i, "its parent does not come before it");
        if (faults.any())
          return;
        depth.push_back(is_root ? 1 : depth[node.parent] + 1);
        faults.check(depth[i] <= limits.max_node_depth, kind, i, "it is deeper than the limit");
        for (const u32 child : node.children)
        {
          faults.check(child < scene.nodes.size() && child > i, kind, i, "a child does not come after it");
          if (faults.any())
            return;
          faults.check(scene.nodes[child].parent == i, kind, i, "a child has another parent");
          faults.check(is_child[child] == 0, kind, i, "a child is listed twice");
          is_child[child] = 1;
          ++children;
        }
        for (const u32 mesh : node.meshes)
          faults.check(mesh < scene.meshes.size(), kind, i, "it draws a mesh that does not exist");
        faults.check(refers(node.camera, scene.cameras.size()), kind, i, "its camera does not exist");
        faults.check(refers(node.light, scene.lights.size()), kind, i, "its light does not exist");
        faults.check(in_range(node.metadata, scene.metadata.size()), kind, i, "its metadata is out of range");
        faults.check(finite(node.translation) && finite(node.scale), kind, i, "its transform is not finite");
        for (const f32 x : iamath::to_numbers(node.local_matrix))
          faults.check(finite(x), kind, i, "its matrix is not finite");
        for (const f32 x : iamath::to_numbers(node.world_matrix))
          faults.check(finite(x), kind, i, "its place in the world is not finite");
        const iamath::quat &q = node.rotation;
        const f64 length = f64{q.x} * q.x + f64{q.y} * q.y + f64{q.z} * q.z + f64{q.w} * q.w;
        faults.check(std::fabs(length - 1.0) <= TOLERANCE, kind, i, "its rotation is not a unit quaternion");
      }
      Vec<u8> is_root;
      is_root.resize(scene.nodes.size(), 0);
      for (const u32 root : scene.root_nodes)
      {
        faults.check(root < scene.nodes.size(), "root", root, "it does not exist");
        if (faults.any())
          return;
        faults.check(scene.nodes[root].parent == INVALID_INDEX, "root", root, "it has a parent");
        faults.check(is_root[root] == 0, "root", root, "it is listed twice");
        is_root[root] = 1;
      }
      faults.check(children + scene.root_nodes.size() == scene.nodes.size(), "scene", 0,
                   "a node is neither a root nor listed by its parent");
    }

    auto check_mesh(const SceneData &scene, usize i, const Limits &limits, Faults &faults) -> void
    {
      const StringView kind = "mesh";
      const Mesh &mesh = scene.meshes[i];
      const usize count = mesh.vertex_count;
      const auto fits = [count](usize size) -> bool { return size == 0 || size == count; };

      faults.check(count <= limits.max_vertices, kind, i, "it has more vertices than the limit");
      faults.check(mesh.positions.size() == count, kind, i, "it does not have a position for each vertex");
      faults.check(fits(mesh.normals.size()), kind, i, "it does not have a normal for each vertex");
      faults.check(fits(mesh.tangents.size()), kind, i, "it does not have a tangent for each vertex");
      faults.check(all_finite(mesh.positions), kind, i, "a position is not finite");
      faults.check(all_finite(mesh.normals), kind, i, "a normal is not finite");
      faults.check(all_finite(mesh.tangents), kind, i, "a tangent is not finite");
      faults.check(finite(mesh.bounds.min) && finite(mesh.bounds.max), kind, i, "its bounds are not finite");
      faults.check(mesh.material < scene.materials.size(), kind, i, "its material does not exist");
      faults.check(refers(mesh.skeleton, scene.skeletons.size()), kind, i, "its skeleton does not exist");
      faults.check(in_range(mesh.metadata, scene.metadata.size()), kind, i, "its metadata is out of range");

      for (const UvSet &set : mesh.uv_sets)
        faults.check(set.uv.size() == count && all_finite(set.uv), kind, i, "a UV set is incomplete or not finite");
      for (const ColorSet &set : mesh.color_sets)
        faults.check(set.rgba.size() == count && all_finite(set.rgba), kind, i,
                     "a colour set is incomplete or not finite");
      for (const MorphTarget &target : mesh.morph_targets)
      {
        faults.check(fits(target.position_deltas.size()) && fits(target.normal_deltas.size()) &&
                         fits(target.tangent_deltas.size()),
                     kind, i, "a morph target is incomplete");
        faults.check(all_finite(target.position_deltas) && all_finite(target.normal_deltas) &&
                         all_finite(target.tangent_deltas),
                     kind, i, "a morph target is not finite");
      }
      faults.check(mesh.morph_default_weights.size() == mesh.morph_targets.size() &&
                       all_finite(mesh.morph_default_weights),
                   kind, i, "it does not have a finite weight for each morph target");
      for (const CustomAttribute &custom : mesh.custom)
        faults.check(custom.components >= 1 && custom.components <= 4 &&
                         custom.bytes.size() == count * custom.components * size_of(custom.type),
                     kind, i, "a custom attribute has the wrong size");

      const usize indices = mesh.indices.count();
      const usize corners = mesh.primitive == EPrimitive::Triangles ? 3 : mesh.primitive == EPrimitive::Lines ? 2 : 0;
      faults.check(indices <= limits.max_indices, kind, i, "it has more indices than the limit");
      faults.check(mesh.indices.narrow.empty() || mesh.indices.wide.empty(), kind, i, "it has two kinds of indices");
      faults.check(corners == 0 ? indices == 0 : indices != 0 && indices % corners == 0, kind, i,
                   "its number of indices does not fit its primitive");
      for (usize at = 0; at < indices && !faults.any(); ++at)
        faults.check(mesh.indices.at(at) < count, kind, i, "an index is out of range");
    }

    auto check_skin(const SceneData &scene, usize i, Faults &faults) -> void
    {
      const StringView kind = "mesh";
      const Mesh &mesh = scene.meshes[i];
      if (faults.any() || mesh.skin.empty())
        return;
      faults.check(mesh.skeleton < scene.skeletons.size(), kind, i, "it has weights but no skeleton");
      faults.check(mesh.skin.size() <= 2, kind, i, "it has more than 8 influences for a vertex");
      for (const SkinInfluences &set : mesh.skin)
        faults.check(set.joints.size() == mesh.vertex_count && set.weights.size() == mesh.vertex_count, kind, i,
                     "it does not have weights for each vertex");
      if (faults.any())
        return;
      const usize joints = scene.skeletons[mesh.skeleton].joint_nodes.size();
      for (usize v = 0; v < mesh.vertex_count && !faults.any(); ++v)
      {
        f64 sum = 0.0;
        for (const SkinInfluences &set : mesh.skin)
        {
          const iamath::u16vec4 &j = set.joints[v];
          const iamath::vec4 &w = set.weights[v];
          faults.check(j.x < joints && j.y < joints && j.z < joints && j.w < joints, kind, i, "a joint does not exist");
          faults.check(finite(w) && w.x >= 0.0f && w.y >= 0.0f && w.z >= 0.0f && w.w >= 0.0f, kind, i,
                       "a weight is negative or not finite");
          sum += f64{w.x} + w.y + w.z + w.w;
        }
        faults.check(std::fabs(sum - 1.0) <= TOLERANCE, kind, i, "the weights of a vertex do not add up to 1");
      }
    }

    auto check_skeletons(const SceneData &scene, Faults &faults) -> void
    {
      const StringView kind = "skeleton";
      for (usize i = 0; i < scene.skeletons.size(); ++i)
      {
        const Skeleton &skeleton = scene.skeletons[i];
        const usize joints = skeleton.joint_nodes.size();
        faults.check(skeleton.joint_parents.size() == joints && skeleton.inverse_bind.size() == joints, kind, i,
                     "its lists have different lengths");
        faults.check(refers(skeleton.root_node, scene.nodes.size()), kind, i, "its root does not exist");
        faults.check(in_range(skeleton.metadata, scene.metadata.size()), kind, i, "its metadata is out of range");
        for (const u32 node : skeleton.joint_nodes)
          faults.check(node < scene.nodes.size(), kind, i, "the node of a joint does not exist");
        for (usize j = 0; j < skeleton.joint_parents.size(); ++j)
          faults.check(skeleton.joint_parents[j] == INVALID_INDEX || skeleton.joint_parents[j] < j, kind, i,
                       "the parent of a joint does not come before it");
      }
    }

    auto check_clips(const SceneData &scene, Faults &faults) -> void
    {
      const StringView kind = "clip";
      for (usize i = 0; i < scene.clips.size(); ++i)
      {
        const AnimationClip &clip = scene.clips[i];
        faults.check(finite(clip.duration) && clip.duration >= 0.0f, kind, i, "its duration is not a length of time");
        faults.check(in_range(clip.metadata, scene.metadata.size()), kind, i, "its metadata is out of range");
        for (const Channel &channel : clip.channels)
        {
          faults.check(channel.node < scene.nodes.size(), kind, i, "a channel moves a node that does not exist");
          const usize values = channel.times.size() * channel.width;
          const usize tangents = channel.interpolation == EInterpolation::CubicSpline ? values : 0;
          faults.check(channel.values.size() == values && channel.in_tangents.size() == tangents &&
                           channel.out_tangents.size() == tangents,
                       kind, i, "a channel does not have values for each key");
          faults.check(all_finite(channel.values) && all_finite(channel.in_tangents) &&
                           all_finite(channel.out_tangents) && all_finite(channel.times),
                       kind, i, "a channel is not finite");
          for (usize k = 0; k < channel.times.size() && !faults.any(); ++k)
            faults.check(channel.times[k] <= clip.duration && (k == 0 || channel.times[k - 1] < channel.times[k]), kind,
                         i, "the times of a channel do not increase, or go past the end");
        }
      }
    }

    auto check_materials(const SceneData &scene, Faults &faults) -> void
    {
      faults.check(!scene.materials.empty(), "scene", 0, "it has no material");
      for (usize i = 0; i < scene.materials.size(); ++i)
      {
        const Material &m = scene.materials[i];
        for (const TextureRef &ref : {m.base_color_texture,
                                      m.metallic_roughness_texture,
                                      m.normal_texture,
                                      m.occlusion_texture,
                                      m.emissive_texture,
                                      m.specular.texture,
                                      m.specular.color_texture,
                                      m.clearcoat.texture,
                                      m.clearcoat.roughness_texture,
                                      m.clearcoat.normal_texture,
                                      m.sheen.color_texture,
                                      m.sheen.roughness_texture,
                                      m.transmission.texture,
                                      m.volume.thickness_texture,
                                      m.anisotropy.texture,
                                      m.iridescence.texture,
                                      m.iridescence.thickness_texture,
                                      m.legacy.diffuse_texture,
                                      m.legacy.specular_texture,
                                      m.legacy.ambient_texture,
                                      m.legacy.emissive_texture,
                                      m.legacy.shininess_texture,
                                      m.legacy.opacity_texture,
                                      m.legacy.bump_texture})
          faults.check(refers(ref.texture, scene.textures.size()), "material", i, "a texture does not exist");
        faults.check(finite(m.base_color_factor) && finite(m.emissive_factor) && finite(m.metallic_factor) &&
                         finite(m.roughness_factor) && finite(m.alpha_cutoff),
                     "material", i, "a factor is not finite");
        faults.check(in_range(m.metadata, scene.metadata.size()), "material", i, "its metadata is out of range");
      }
      for (usize i = 0; i < scene.textures.size(); ++i)
      {
        faults.check(refers(scene.textures[i].image, scene.images.size()), "texture", i, "its image does not exist");
        faults.check(in_range(scene.textures[i].metadata, scene.metadata.size()), "texture", i,
                     "its metadata is out of range");
      }
      for (usize i = 0; i < scene.images.size(); ++i)
        faults.check(in_range(scene.images[i].metadata, scene.metadata.size()), "image", i,
                     "its metadata is out of range");
    }
  } // namespace

  auto find_fault(const SceneData &scene, const Limits &limits) -> Option<String>
  {
    Faults faults;
    faults.check(in_range(scene.scene_metadata, scene.metadata.size()), "scene", 0, "its metadata is out of range");
    check_nodes(scene, limits, faults);
    check_materials(scene, faults);
    check_skeletons(scene, faults);
    for (usize i = 0; i < scene.meshes.size() && !faults.any(); ++i)
    {
      check_mesh(scene, i, limits, faults);
      check_skin(scene, i, faults);
    }
    check_clips(scene, faults);
    for (usize i = 0; i < scene.cameras.size(); ++i)
    {
      const Camera &c = scene.cameras[i];
      faults.check(finite(c.yfov) && finite(c.aspect_ratio) && finite(c.xmag) && finite(c.ymag) && finite(c.znear) &&
                       !std::isnan(c.zfar),
                   "camera", i, "a number of it is not finite");
      faults.check(in_range(c.metadata, scene.metadata.size()), "camera", i, "its metadata is out of range");
    }
    for (usize i = 0; i < scene.lights.size(); ++i)
    {
      const Light &l = scene.lights[i];
      faults.check(finite(l.color) && finite(l.intensity) && finite(l.range) && finite(l.inner_cone) &&
                       finite(l.outer_cone),
                   "light", i, "a number of it is not finite");
      faults.check(in_range(l.metadata, scene.metadata.size()), "light", i, "its metadata is out of range");
    }
    return faults.first();
  }
} // namespace impw::internal

// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

module;

#include <algorithm>
#include <cmath>
#include <utility>

#include <auxid/macros.hpp>
#include <auxid/validator.hpp>

module impaws.viewer;

import auxid;
import iamath;
import impaws;

namespace impaws::viewer
{
  using namespace iamath;

  // -----------------------------------------------------------------------------
  // Files
  // -----------------------------------------------------------------------------

  namespace
  {
    auto name_of(StringView path) -> StringView
    {
      const usize slash = path.find_last_of("/\\");
      return slash == StringView::npos ? path : path.substr(slash + 1);
    }

    auto format_of(StringView path) -> Format
    {
      const usize dot = path.find_last_of(".");
      return dot == StringView::npos ? Format::Unknown : format_from_extension(path.substr(dot + 1));
    }
  } // namespace

  auto FileSet::add(StringView path, Vec<u8> bytes) -> void
  {
    m_files.push_back({.path = String(path), .bytes = std::move(bytes)});
  }

  auto FileSet::add_empty(StringView path, usize size) -> Span<u8>
  {
    add(path, Vec<u8>(size));
    return m_files.back().bytes;
  }

  auto FileSet::clear() -> void
  {
    m_files.clear();
    m_directory.clear();
  }

  auto FileSet::find_model() const -> Option<usize>
  {
    Option<usize> second_choice;
    for (usize i = 0; i < m_files.size(); ++i)
    {
      const Format format = format_of(m_files[i].path);
      if (format == Format::Unknown)
        continue;
      if (format != Format::Stl && format != Format::Ply)
        return i;
      if (!second_choice.has_value())
        second_choice = i;
    }
    return second_choice;
  }

  auto FileSet::set_model(usize file) -> void
  {
    const StringView path = path_of(file);
    const usize slash = path.find_last_of("/");
    m_directory = slash == StringView::npos ? String() : String(path.substr(0, slash + 1));
  }

  auto FileSet::find(StringView path) const -> Option<usize>
  {
    const String full = String::format("{}{}", m_directory, path);
    for (usize i = 0; i < m_files.size(); ++i)
    {
      if (StringView(m_files[i].path) == StringView(full))
        return i;
    }
    for (usize i = 0; i < m_files.size(); ++i)
    {
      if (ascii::equal_ignore_case(name_of(m_files[i].path), name_of(path)))
        return i;
    }
    return nullopt;
  }

  auto FileSet::path_of(usize file) const -> StringView
  {
    return m_files[file].path;
  }

  auto FileSet::bytes_of(usize file) const -> Span<const u8>
  {
    return m_files[file].bytes;
  }

  auto FileSet::read_file(StringView path, u64 max_bytes) -> Result<Option<Vec<u8>>>
  {
    const Option<usize> file = find(path);
    if (!file.has_value())
      return fail(Error::with_status(Status::IoError, String("it was not opened together with the model")));
    const Span<const u8> bytes = m_files[*file].bytes;
    if (bytes.size() > max_bytes)
      return fail(Error::with_status(Status::LimitExceeded, String("it is too large")));
    Vec<u8> copy(bytes.size());
    for (usize i = 0; i < bytes.size(); ++i)
      copy[i] = bytes[i];
    return Option<Vec<u8>>(std::move(copy));
  }

  // -----------------------------------------------------------------------------
  // Geometry
  // -----------------------------------------------------------------------------

  namespace
  {
    auto smaller(const vec3 &a, const vec3 &b) -> vec3
    {
      return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)};
    }

    auto larger(const vec3 &a, const vec3 &b) -> vec3
    {
      return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)};
    }

    auto is_skinned(const Mesh &mesh) -> bool
    {
      return mesh.skeleton != INVALID_INDEX && !mesh.skin.empty();
    }

    /** @brief Moves the vertices by their joints. The records were validated, so the indices are good. */
    auto pose(const SceneData &scene, const Mesh &mesh, Vec<Vertex> &vertices) -> void
    {
      const Skeleton &skeleton = scene.skeletons[mesh.skeleton];
      Vec<mat4> joints;
      joints.reserve(skeleton.joint_nodes.size());
      for (usize i = 0; i < skeleton.joint_nodes.size(); ++i)
      {
        const mat4 &world = scene.nodes[skeleton.joint_nodes[i]].world_matrix;
        joints.push_back(i < skeleton.inverse_bind.size() ? world * skeleton.inverse_bind[i] : world);
      }

      for (usize v = 0; v < vertices.size(); ++v)
      {
        Vertex &vertex = vertices[v];
        vec3 position{};
        vec3 normal{};
        f32 total = 0.0f;
        const auto add = [&](u16 joint, f32 weight) {
          if (weight == 0.0f || joint >= joints.size())
            return;
          position = position + transform_point(joints[joint], vertex.position) * weight;
          normal = normal + transform_direction(joints[joint], vertex.normal) * weight;
          total += weight;
        };
        for (const SkinInfluences &set : mesh.skin)
        {
          const u16vec4 &joint = set.joints[v];
          const vec4 &weight = set.weights[v];
          add(joint.x, weight.x);
          add(joint.y, weight.y);
          add(joint.z, weight.z);
          add(joint.w, weight.w);
        }
        if (total <= 0.0f)
          continue;
        vertex.position = position * (1.0f / total);
        vertex.normal = normalize(normal).value_or(vertex.normal);
      }
    }

    /** @brief As in KHR_texture_transform. */
    auto transformed(const vec2 &uv, const TextureTransform &by) -> vec2
    {
      const f32 u = uv.x * by.scale.x;
      const f32 v = uv.y * by.scale.y;
      const f32 c = std::cos(by.rotation);
      const f32 s = std::sin(by.rotation);
      return {c * u + s * v + by.offset.x, c * v - s * u + by.offset.y};
    }

    /** @brief Gives each triangle its own three vertices, with the normal of the triangle. */
    auto make_flat(Geometry &geometry) -> void
    {
      Vec<Vertex> flat;
      flat.reserve(geometry.indices.size());
      for (usize i = 0; i + 2 < geometry.indices.size(); i += 3)
      {
        Vertex a = geometry.vertices[geometry.indices[i]];
        Vertex b = geometry.vertices[geometry.indices[i + 1]];
        Vertex c = geometry.vertices[geometry.indices[i + 2]];
        const vec3 normal =
            normalize(cross(b.position - a.position, c.position - a.position)).value_or(vec3(0.0f, 1.0f, 0.0f));
        a.normal = normal;
        b.normal = normal;
        c.normal = normal;
        flat.push_back(a);
        flat.push_back(b);
        flat.push_back(c);
      }
      for (usize i = 0; i < geometry.indices.size(); ++i)
        geometry.indices[i] = static_cast<u32>(i);
      geometry.vertices = std::move(flat);
    }
  } // namespace

  auto is_drawable(const Mesh &mesh) -> bool
  {
    return mesh.primitive == Primitive::Triangles && mesh.indices.count() >= 3 && !mesh.positions.empty();
  }

  auto make_geometry(const SceneData &scene, u32 mesh_index) -> Geometry
  {
    const Mesh &mesh = scene.meshes[mesh_index];
    Geometry out;
    if (!is_drawable(mesh))
      return out;

    const TextureRef &texture = scene.materials[mesh.material].base_color_texture;
    const bool has_uvs = texture.uv_set < mesh.uv_sets.size();
    out.vertices.resize(mesh.positions.size());
    for (usize i = 0; i < out.vertices.size(); ++i)
    {
      Vertex &vertex = out.vertices[i];
      vertex.position = mesh.positions[i];
      if (!mesh.normals.empty())
        vertex.normal = mesh.normals[i];
      if (has_uvs)
        vertex.uv = transformed(mesh.uv_sets[texture.uv_set].uv[i], texture.transform);
    }

    for (usize target = 0; target < std::min(mesh.morph_targets.size(), mesh.morph_default_weights.size()); ++target)
    {
      const f32 weight = mesh.morph_default_weights[target];
      if (weight == 0.0f)
        continue;
      const MorphTarget &deltas = mesh.morph_targets[target];
      for (usize i = 0; i < out.vertices.size(); ++i)
      {
        if (!deltas.position_deltas.empty())
          out.vertices[i].position = out.vertices[i].position + deltas.position_deltas[i] * weight;
        if (!deltas.normal_deltas.empty())
          out.vertices[i].normal = out.vertices[i].normal + deltas.normal_deltas[i] * weight;
      }
    }

    if (is_skinned(mesh))
      pose(scene, mesh, out.vertices);

    // Whole triangles only.
    const usize count = mesh.indices.count() / 3 * 3;
    out.indices.reserve(count);
    for (usize i = 0; i < count; ++i)
      out.indices.push_back(mesh.indices.at(i));
    if (mesh.normals.empty())
      make_flat(out);

    out.bounds = {.min = out.vertices[0].position, .max = out.vertices[0].position};
    for (const Vertex &vertex : out.vertices)
    {
      out.bounds.min = smaller(out.bounds.min, vertex.position);
      out.bounds.max = larger(out.bounds.max, vertex.position);
    }
    return out;
  }

  auto placement(const SceneData &scene, u32 node, u32 mesh) -> mat4
  {
    return is_skinned(scene.meshes[mesh]) ? mat4{} : scene.nodes[node].world_matrix;
  }

  auto moved(const Aabb &box, const mat4 &by) -> Aabb
  {
    const vec3 first = transform_point(by, box.min);
    Aabb out{.min = first, .max = first};
    for (u32 corner = 1; corner < 8; ++corner)
    {
      const vec3 point = transform_point(by, {(corner & 1) != 0 ? box.max.x : box.min.x,
                                              (corner & 2) != 0 ? box.max.y : box.min.y,
                                              (corner & 4) != 0 ? box.max.z : box.min.z});
      out.min = smaller(out.min, point);
      out.max = larger(out.max, point);
    }
    return out;
  }

  auto joined(const Aabb &a, const Aabb &b) -> Aabb
  {
    return {.min = smaller(a.min, b.min), .max = larger(a.max, b.max)};
  }

  auto fit_to_view(const Aabb &box) -> mat4
  {
    const f32 radius = length(box.max - box.min) * 0.5f;
    const vec3 middle = (box.min + box.max) * 0.5f;
    const f32 scale = radius > 0.0f && std::isfinite(radius) ? VIEW_RADIUS / radius : 1.0f;
    return scaling(filled(scale)) * translation(middle * -1.0f);
  }

  // -----------------------------------------------------------------------------
  // Materials
  // -----------------------------------------------------------------------------

  auto base_color_image(const SceneData &scene, u32 material) -> u32
  {
    const u32 texture = scene.materials[material].base_color_texture.texture;
    return texture == INVALID_INDEX ? INVALID_INDEX : scene.textures[texture].image;
  }

  auto media_type(ImageEncoding encoding) -> StringView
  {
    switch (encoding)
    {
    case ImageEncoding::Png:
      return "image/png";
    case ImageEncoding::Jpeg:
      return "image/jpeg";
    case ImageEncoding::Webp:
      return "image/webp";
        case ImageEncoding::Ktx2:
      return "image/ktx2";
    case ImageEncoding::Dds:
      return "image/vnd-ms.dds";
    case ImageEncoding::Rgba8Raw:
    case ImageEncoding::Unknown:
      break;
    }
    return "";
  }

  // -----------------------------------------------------------------------------
  // Description
  // -----------------------------------------------------------------------------

  auto format_name(Format format) -> StringView
  {
    switch (format)
    {
    case Format::Gltf:
      return "glTF";
    case Format::Glb:
      return "glTF (binary)";
    case Format::Fbx:
      return "FBX";
    case Format::Obj:
      return "OBJ";
    case Format::Stl:
      return "STL";
    case Format::Ply:
      return "PLY";
    case Format::Unknown:
      break;
    }
    return "unknown";
  }

  auto what_is_missing(const SceneData &scene) -> Vec<String>
  {
    usize other_primitives = 0;
    for (const Mesh &mesh : scene.meshes)
    {
      if (mesh.primitive != Primitive::Triangles)
        ++other_primitives;
    }
    usize transparent = 0;
    for (const Material &material : scene.materials)
    {
      if (material.alpha_mode != AlphaMode::Opaque)
        ++transparent;
    }
    Vec<String> out;
    if (other_primitives > 0)
      out.push_back(String::format("Meshes of points or lines are not drawn: {}", other_primitives));
    if (transparent > 0)
      out.push_back(String::format("Transparent materials are drawn opaque: {}", transparent));
    if (!scene.clips.empty())
      out.push_back(String::format("Animations are not played: {}", scene.clips.size()));
    return out;
  }

  // -----------------------------------------------------------------------------
  // Nodes
  // -----------------------------------------------------------------------------

  namespace
  {
    auto contains_ignoring_case(StringView text, StringView part) -> bool
    {
      for (usize i = 0; i + part.size() <= text.size(); ++i)
      {
        if (ascii::equal_ignore_case(text.substr(i, part.size()), part))
          return true;
      }
      return false;
    }

    // Trees that are not larger than this are open at first.
    constexpr usize SMALL_TREE = 40;
  } // namespace

  NodeTree::NodeTree(const SceneData &scene)
  {
    m_items.resize(scene.nodes.size());
    for (u32 i = 0; i < m_items.size(); ++i)
    {
      const u32 parent = scene.nodes[i].parent;
      const u32 depth = parent == INVALID_INDEX ? 0 : m_items[parent].depth + 1;
      m_items[i] = {.parent = parent, .depth = depth, .end = i + 1, .is_open = m_items.size() <= SMALL_TREE};
    }
    // From the end, so that each node is whole before its parent takes it.
    for (usize i = m_items.size(); i-- > 0;)
    {
      const u32 parent = m_items[i].parent;
      const u32 end = m_items[i].end;
      if (parent != INVALID_INDEX && m_items[parent].end < end)
        m_items[parent].end = end;
    }
    list_open();
  }

  auto NodeTree::list_open() -> void
  {
    m_rows.clear();
    for (u32 i = 0; i < m_items.size(); i = m_items[i].is_open ? i + 1 : m_items[i].end)
      m_rows.push_back(i);
  }

  auto NodeTree::rows() const -> Span<const u32>
  {
    return m_rows;
  }

  auto NodeTree::depth(u32 node) const -> u32
  {
    return m_has_filter ? 0 : m_items[node].depth;
  }

  auto NodeTree::has_children(u32 node) const -> bool
  {
    return !m_has_filter && m_items[node].end > node + 1;
  }

  auto NodeTree::is_open(u32 node) const -> bool
  {
    return m_items[node].is_open;
  }

  auto NodeTree::is_within(u32 node, u32 ancestor) const -> bool
  {
    return node >= ancestor && node < m_items[ancestor].end;
  }

  auto NodeTree::set_open(u32 node, bool is_open) -> void
  {
    m_items[node].is_open = is_open;
    if (!m_has_filter)
      list_open();
  }

  auto NodeTree::set_filter(const SceneData &scene, StringView text) -> void
  {
    m_has_filter = !text.empty();
    if (!m_has_filter)
      return list_open();
    m_rows.clear();
    for (u32 i = 0; i < m_items.size(); ++i)
    {
      if (contains_ignoring_case(scene.nodes[i].name, text))
        m_rows.push_back(i);
    }
  }

  auto NodeTree::set_hidden(u32 node, bool is_hidden) -> void
  {
    m_items[node].is_hidden = is_hidden;
    for (u32 i = node; i < m_items[node].end; ++i)
    {
      const u32 parent = m_items[i].parent;
      m_items[i].is_shown = !m_items[i].is_hidden && (parent == INVALID_INDEX || m_items[parent].is_shown);
    }
  }

  auto NodeTree::is_hidden(u32 node) const -> bool
  {
    return m_items[node].is_hidden;
  }

  auto NodeTree::is_shown(u32 node) const -> bool
  {
    return m_items[node].is_shown;
  }

  // -----------------------------------------------------------------------------
  // Camera
  // -----------------------------------------------------------------------------

  namespace
  {
    // The top and the bottom are left out, because there is no up there.
    constexpr f32 MAX_PITCH = 1.55f;
    constexpr f32 MIN_DISTANCE = VIEW_RADIUS * 0.002f;
    constexpr f32 MAX_DISTANCE = VIEW_RADIUS * 20.0f;
    constexpr f32 FIELD_OF_VIEW = 0.7f;
  } // namespace

  auto OrbitCamera::rotation() const -> quat
  {
    const quat pitch = rotation_around(vec3(1.0f, 0.0f, 0.0f), Angle::from_radians(-m_pitch)).value_or(quat{});
    const quat yaw = rotation_around(vec3(0.0f, 1.0f, 0.0f), Angle::from_radians(m_yaw)).value_or(quat{});
    return rotate_then(pitch, yaw);
  }

  auto OrbitCamera::orbit(f32 right, f32 down) -> void
  {
    constexpr f32 RADIANS = 3.5f;
    m_yaw = std::remainder(m_yaw - right * RADIANS, 6.2831853f);
    m_pitch = std::clamp(m_pitch + down * RADIANS, -MAX_PITCH, MAX_PITCH);
  }

  auto OrbitCamera::pan(f32 right, f32 down) -> void
  {
    // What is at the target then stays below the pointer.
    const f32 height = 2.0f * m_distance * std::tan(FIELD_OF_VIEW * 0.5f);
    m_target = m_target + rotate(rotation(), vec3(-right * height, down * height, 0.0f));
  }

  auto OrbitCamera::zoom(f32 factor) -> void
  {
    if (factor > 0.0f && std::isfinite(factor))
      m_distance = std::clamp(m_distance / factor, MIN_DISTANCE, MAX_DISTANCE);
  }

  auto OrbitCamera::frame(const Aabb &box) -> void
  {
    m_target = (box.min + box.max) * 0.5f;
    m_distance = std::clamp(length(box.max - box.min) * 0.5f * WHOLE_VIEW, MIN_DISTANCE, MAX_DISTANCE);
  }

  auto OrbitCamera::reset() -> void
  {
    *this = OrbitCamera{};
  }

  auto OrbitCamera::eye() const -> vec3
  {
    return m_target + rotate(rotation(), vec3(0.0f, 0.0f, m_distance));
  }

  auto OrbitCamera::view() const -> mat4
  {
    return look_at(eye(), m_target, vec3(0.0f, 1.0f, 0.0f)).value_or(mat4{});
  }

  auto OrbitCamera::projection(f32 aspect) const -> mat4
  {
    // The near plane goes with the distance, so that the depth buffer is precise from far away too.
    return perspective(Angle::from_radians(FIELD_OF_VIEW), aspect, m_distance * 0.02f,
                       m_distance + VIEW_RADIUS * 12.0f, DepthRange::ZeroToOne)
        .value_or(mat4{});
  }
} // namespace impaws::viewer

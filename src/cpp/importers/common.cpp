// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

module;

#include <impaws/math.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <system_error>
#include <utility>

module impaws.importers;

namespace impw::internal
{
  auto status_of_error(const Error &error) -> EStatus
  {
    if (error.domain != ErrorDomain::App || error.code < static_cast<i32>(EStatus::InvalidArgument) ||
        error.code > static_cast<i32>(EStatus::Internal))
      return EStatus::Internal;
    return static_cast<EStatus>(error.code);
  }

  auto Context::raise(const Error &error) -> Error
  {
    return raise(status_of_error(error), error.message.has_value() ? error.message->clone() : error.describe());
  }

  namespace
  {
    struct Parsed
    {
      f64 value{0.0};
      usize length{0}; ///< How much of the text is the number.
      bool out_of_range{false};
    };

    AU_TRUSTED("from_chars reads only between its two pointers, which are both ends of the text")

    auto parse_start(StringView text) -> Parsed
    {
      Parsed out;
      const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out.value);
      out.length = static_cast<usize>(end - text.data());
      out.out_of_range = error == std::errc::result_out_of_range;
      return out;
    }
  } // namespace

  auto parse_f64(StringView text) -> Option<f64>
  {
    AU_EXAMPLE(parse_f64("-1.5e3").value_or(0.0) == -1500.0);
    AU_EXAMPLE(parse_f64("+2").value_or(0.0) == 2.0);
    AU_EXAMPLE(!parse_f64("+-2").has_value());
    AU_EXAMPLE(!parse_f64("1.5x").has_value());
    AU_EXAMPLE(!parse_f64("").has_value());
    if (text.starts_with("+"))
    {
      text = text.substr(1);
      if (text.starts_with("-") || text.starts_with("+"))
        return nullopt;
    }
    if (text.empty())
      return nullopt;
    const Parsed parsed = parse_start(text);
    if (parsed.length != text.size())
      return nullopt;
    if (parsed.out_of_range)
    {
      // Too large or too small: only the exponent can say which one.
      const usize e = text.find_first_of("eE");
      const bool small = e != StringView::npos && text.substr(e + 1).starts_with("-");
      const f64 limit = small ? 0.0 : std::numeric_limits<f64>::infinity();
      return text.starts_with("-") ? -limit : limit;
    }
    return parsed.value;
  }

  auto parse_f32(StringView text) -> Option<f32>
  {
    AU_EXAMPLE(parse_f32("0.25").value_or(0.0f) == 0.25f);
    AU_EXAMPLE(!parse_f32("one").has_value());
    const auto value = parse_f64(text);
    if (!value)
      return nullopt;
    return static_cast<f32>(*value);
  }

  auto unit(const glm::vec3 &v) -> Option<glm::vec3>
  {
    const f64 x = v.x;
    const f64 y = v.y;
    const f64 z = v.z;
    // The squares of all f32 fit into an f64, so only a vector without a direction ends here.
    const f64 length = std::sqrt(x * x + y * y + z * z);
    if (!(length > 0.0) || !std::isfinite(length))
      return nullopt;
    return math::vec3(static_cast<f32>(x / length), static_cast<f32>(y / length), static_cast<f32>(z / length));
  }

  auto face_normal(const glm::vec3 &a, const glm::vec3 &b, const glm::vec3 &c) -> Option<glm::vec3>
  {
    const f64 ux = f64{b.x} - a.x, uy = f64{b.y} - a.y, uz = f64{b.z} - a.z;
    const f64 vx = f64{c.x} - a.x, vy = f64{c.y} - a.y, vz = f64{c.z} - a.z;
    const f64 x = uy * vz - uz * vy;
    const f64 y = uz * vx - ux * vz;
    const f64 z = ux * vy - uy * vx;
    // Scaled by the largest one first, so that tiny and huge triangles have a normal too.
    const f64 most = std::max(std::max(std::fabs(x), std::fabs(y)), std::fabs(z));
    if (!(most > 0.0) || !std::isfinite(most))
      return nullopt;
    return unit(math::vec3(static_cast<f32>(x / most), static_cast<f32>(y / most), static_cast<f32>(z / most)));
  }

  auto keep_indices(const Arena &AU_IN(arena) arena, const Vec<u32> &indices, usize vertex_count)
      -> Result<IndexStream AU_IN(arena)>
  {
    IndexStream stream{};
    if (vertex_count > 65535)
    {
      stream.wide = AU_TRY(arena.keep(indices));
      return stream;
    }
    Vec<u16> narrow;
    narrow.reserve(indices.size());
    for (const u32 i : indices)
      narrow.push_back(static_cast<u16>(i));
    stream.narrow = AU_TRY(arena.keep(narrow));
    return stream;
  }

  auto bounds_of(const Vec<glm::vec3> &positions) -> Aabb
  {
    Aabb box{};
    if (positions.empty())
      return box;
    box = Aabb{positions[0], positions[0]};
    for (const glm::vec3 &p : positions)
    {
      box.min.x = std::min(box.min.x, p.x);
      box.min.y = std::min(box.min.y, p.y);
      box.min.z = std::min(box.min.z, p.z);
      box.max.x = std::max(box.max.x, p.x);
      box.max.y = std::max(box.max.y, p.y);
      box.max.z = std::max(box.max.z, p.z);
    }
    return box;
  }

  auto flat_scene(const Arena &AU_IN(arena) arena, const Vec<Mesh AU_IN(arena)> &meshes, EFormat format)
      -> Result<SceneData AU_IN(arena)>
  {
    Vec<Node> nodes;
    Vec<u32> roots;
    for (usize i = 0; i < meshes.size(); ++i)
    {
      const u32 index = static_cast<u32>(i);
      Vec<u32> drawn;
      drawn.push_back(index);
      Node node{};
      node.name = meshes[i].name;
      node.meshes = AU_TRY(arena.keep(drawn));
      nodes.push_back(node);
      roots.push_back(index);
    }
    Vec<Material> materials;
    Material plain{};
    plain.name = "default";
    plain.metallic_factor = 0.0f;
    materials.push_back(plain);

    SceneData scene{};
    scene.info.source_format = format;
    scene.nodes = AU_TRY(arena.keep(nodes));
    scene.root_nodes = AU_TRY(arena.keep(roots));
    scene.meshes = AU_TRY(arena.keep(meshes));
    scene.materials = AU_TRY(arena.keep(materials));
    return scene;
  }
} // namespace impw::internal

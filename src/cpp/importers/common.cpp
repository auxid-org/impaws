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

// Apple's C++ library reads decimal numbers since macOS 26. Programs for older ones use the C library instead.
#if defined(__APPLE__) && (!defined(__ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__) ||                                  \
                           __ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__ < 260000)
#  define IMPAWS_OWN_FROM_CHARS 1
#  include <stdlib.h>
#  include <xlocale.h>
#else
#  define IMPAWS_OWN_FROM_CHARS 0
#endif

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

#if IMPAWS_OWN_FROM_CHARS
    /** @brief How many digits follow from @p at on. */
    auto count_digits(StringView text, usize at) -> usize
    {
      usize end = at;
      while (end < text.size() && text[end] >= '0' && text[end] <= '9')
        ++end;
      return end - at;
    }

    /** @brief How much of the text std::from_chars would read: no spaces, no plus in front and no hexadecimal. */
    auto length_of_number(StringView text) -> usize
    {
      AU_EXAMPLE(length_of_number("-1.5e3") == 6);
      AU_EXAMPLE(length_of_number("1e+") == 1);
      AU_EXAMPLE(length_of_number("0x10") == 1);
      AU_EXAMPLE(length_of_number(".") == 0);
      usize at = text.starts_with("-") ? 1 : 0;
      for (const StringView word : {StringView("infinity"), StringView("inf"), StringView("nan")})
      {
        usize same = 0;
        while (same < word.size() && at + same < text.size() && (text[at + same] | 0x20) == word[same])
          ++same;
        if (same == word.size())
          return at + same;
      }

      const usize whole = count_digits(text, at);
      at += whole;
      usize fraction = 0;
      if (at < text.size() && text[at] == '.')
      {
        fraction = count_digits(text, at + 1);
        if (whole + fraction == 0)
          return 0;
        at += 1 + fraction;
      }
      if (whole + fraction == 0)
        return 0;

      if (at < text.size() && (text[at] == 'e' || text[at] == 'E'))
      {
        const usize sign = at + 1 < text.size() && (text[at + 1] == '-' || text[at + 1] == '+') ? 1 : 0;
        const usize exponent = count_digits(text, at + 1 + sign);
        if (exponent != 0)
          at += 1 + sign + exponent;
      }
      return at;
    }

    AU_TRUSTED("strtod_l reads a text of our own that ends with a NUL, and null is the C locale")

    auto parse_start(StringView text) -> Parsed
    {
      Parsed out;
      out.length = length_of_number(text);
      if (out.length != 0)
      {
        const String number(text.substr(0, out.length));
        out.value = strtod_l(number.c_str(), nullptr, nullptr); // Infinity or zero where it does not fit.
      }
      return out;
    }
#else
    AU_TRUSTED("from_chars reads only between its two pointers, which are both ends of the text")

    auto parse_start(StringView text) -> Parsed
    {
      Parsed out;
      const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out.value);
      out.length = static_cast<usize>(end - text.data());
      out.out_of_range = error == std::errc::result_out_of_range;
      return out;
    }
#endif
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

  auto unit_quat(const glm::vec4 &q) -> glm::quat
  {
    const f64 length = std::sqrt(f64{q.x} * q.x + f64{q.y} * q.y + f64{q.z} * q.z + f64{q.w} * q.w);
    if (!(length > 0.0) || !std::isfinite(length))
      return math::NO_ROTATION;
    return math::quat(static_cast<f32>(q.x / length), static_cast<f32>(q.y / length), static_cast<f32>(q.z / length),
                      static_cast<f32>(q.w / length));
  }

  auto dot(const glm::vec3 &a, const glm::vec3 &b) -> f32
  {
    return a.x * b.x + a.y * b.y + a.z * b.z;
  }

  auto cross(const glm::vec3 &a, const glm::vec3 &b) -> glm::vec3
  {
    return math::vec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
  }

  auto length_of(const glm::vec3 &v) -> f32
  {
    return static_cast<f32>(std::sqrt(f64{v.x} * v.x + f64{v.y} * v.y + f64{v.z} * v.z));
  }

  auto linear_from_srgb(f32 x) -> f32
  {
    return x <= 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f);
  }

  auto Triangulator::flatten(const Vec<glm::vec3> &positions, const Vec<u32> &corners) -> void
  {
    // Newell's method: the normal of a polygon, also if it isn't quite flat.
    const glm::vec3 &origin = positions[corners[0]];
    f64 nx = 0.0, ny = 0.0, nz = 0.0;
    for (usize i = 0; i < corners.size(); ++i)
    {
      const glm::vec3 &a = positions[corners[i]];
      const glm::vec3 &b = positions[corners[(i + 1) % corners.size()]];
      const f64 ax = f64{a.x} - origin.x, ay = f64{a.y} - origin.y, az = f64{a.z} - origin.z;
      const f64 bx = f64{b.x} - origin.x, by = f64{b.y} - origin.y, bz = f64{b.z} - origin.z;
      nx += ay * bz - az * by;
      ny += az * bx - ax * bz;
      nz += ax * by - ay * bx;
    }
    // Seen along the longest axis of the normal, so that the polygon isn't a line, and from the side where it goes
    // counter-clockwise.
    m_points.clear();
    const f64 x = std::fabs(nx), y = std::fabs(ny), z = std::fabs(nz);
    for (const u32 corner : corners)
    {
      const glm::vec3 &p = positions[corner];
      Point flat{};
      if (z >= x && z >= y)
        flat = nz >= 0.0 ? Point{p.x, p.y} : Point{p.y, p.x};
      else if (x >= y)
        flat = nx >= 0.0 ? Point{p.y, p.z} : Point{p.z, p.y};
      else
        flat = ny >= 0.0 ? Point{p.z, p.x} : Point{p.x, p.z};
      m_points.push_back(flat);
    }
  }

  // True if the corner sticks out, and no other corner is in the triangle that it makes with its neighbours.
  auto Triangulator::is_ear(usize at) -> bool
  {
    const usize count = m_left.size();
    const Point a = m_points[m_left[(at + count - 1) % count]];
    const Point b = m_points[m_left[at]];
    const Point c = m_points[m_left[(at + 1) % count]];
    take_steps(1);
    if (!(area(a, b, c) > 0.0))
      return false;
    take_steps(count);
    for (usize i = 2; i + 1 < count; ++i)
    {
      const Point &p = m_points[m_left[(at + i) % count]];
      const bool is_corner = (p.x == a.x && p.y == a.y) || (p.x == b.x && p.y == b.y) || (p.x == c.x && p.y == c.y);
      if (!is_corner && area(a, b, p) >= 0.0 && area(b, c, p) >= 0.0 && area(c, a, p) >= 0.0)
        return false;
    }
    return true;
  }

  auto Triangulator::cut(const Vec<glm::vec3> &positions, const Vec<u32> &corners, Vec<u32> &out) -> void
  {
    const auto add = [&out](u32 a, u32 b, u32 c) -> void {
      out.push_back(a);
      out.push_back(b);
      out.push_back(c);
    };
    const u32 count = static_cast<u32>(corners.size());
    if (count == 3)
      return add(0, 1, 2);

    flatten(positions, corners);
    bool convex = true;
    for (usize i = 0; i < count; ++i)
      convex = convex && area(m_points[i], m_points[(i + 1) % count], m_points[(i + 2) % count]) >= 0.0;
    if (convex || m_steps == 0)
    {
      m_gave_up = m_gave_up || !convex;
      for (u32 i = 1; i + 1 < count; ++i)
        add(0, i, i + 1);
      return;
    }

    m_left.clear();
    for (u32 i = 0; i < count; ++i)
      m_left.push_back(i);
    usize at = 0;
    usize tried = 0;
    while (m_left.size() > 3 && m_steps != 0)
    {
      const usize left = m_left.size();
      at %= left;
      // If no corner is an ear, the polygon crosses itself. There is no right answer then, but there has to be an end.
      if (tried < left && !is_ear(at))
      {
        ++at;
        ++tried;
        continue;
      }
      add(m_left[(at + left - 1) % left], m_left[at], m_left[(at + 1) % left]);
      take_steps(left);
      for (usize i = at; i + 1 < left; ++i)
        m_left[i] = m_left[i + 1];
      m_left.pop_back();
      ++at; // Not the neighbour next, or the triangles become long and thin.
      tried = 0;
    }
    m_gave_up = m_gave_up || m_left.size() > 3;
    for (usize i = 1; i + 1 < m_left.size(); ++i)
      add(m_left[0], m_left[i], m_left[i + 1]);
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

  auto order_joints(const Vec<u32> &joints, const Vec<u32> &node_parents) -> JointOrder
  {
    struct Place
    {
      u32 node{0};
      u32 joint{0};
    };

    Vec<Place> places;
    for (usize i = 0; i < joints.size(); ++i)
      places.push_back(Place{joints[i], static_cast<u32>(i)});
    std::ranges::sort(places, [](const Place &a, const Place &b) -> bool {
      return a.node != b.node ? a.node < b.node : a.joint < b.joint;
    });

    JointOrder out;
    out.new_index.resize(joints.size(), 0);
    HashMap<u32, u32> joint_at; // By node.
    for (usize i = 0; i < places.size(); ++i)
    {
      const Place place = places[i];
      out.new_index[place.joint] = static_cast<u32>(i);
      out.nodes.push_back(place.node);

      u32 parent = INVALID_INDEX;
      u32 above = node_parents[place.node];
      while (above != INVALID_INDEX && parent == INVALID_INDEX)
      {
        if (const auto joint = joint_at.get(above))
          parent = joint->get();
        above = node_parents[above];
      }
      out.parents.push_back(parent);
      joint_at.insert_or_assign(place.node, static_cast<u32>(i));

      // The nearest node above both. Parents have smaller numbers, so the larger one has to go up.
      if (i == 0)
        out.root = place.node;
      u32 other = place.node;
      while (out.root != other && out.root != INVALID_INDEX && other != INVALID_INDEX)
      {
        if (out.root > other)
          out.root = node_parents[out.root];
        else
          other = node_parents[other];
      }
      if (other == INVALID_INDEX)
        out.root = INVALID_INDEX;
    }
    return out;
  }

  auto keep_influences(const Arena &AU_IN(arena) arena, const Vec<Vec<u32>> &joints, const Vec<Vec<f32>> &weights)
      -> Result<Span<const SkinInfluences AU_IN(arena)> AU_IN(arena)>
  {
    Vec<SkinInfluences> sets;
    for (usize set = 0; set < joints.size() && set < weights.size(); ++set)
    {
      const Vec<u32> &joint = joints[set];
      const Vec<f32> &weight = weights[set];
      Vec<glm::u16vec4> packed_joints;
      Vec<glm::vec4> packed_weights;
      for (usize i = 0; i + 3 < joint.size() && i + 3 < weight.size(); i += 4)
      {
        glm::u16vec4 four{};
        four.x = static_cast<u16>(joint[i]);
        four.y = static_cast<u16>(joint[i + 1]);
        four.z = static_cast<u16>(joint[i + 2]);
        four.w = static_cast<u16>(joint[i + 3]);
        packed_joints.push_back(four);
        packed_weights.push_back(math::vec4(weight[i], weight[i + 1], weight[i + 2], weight[i + 3]));
      }
      SkinInfluences influences{};
      influences.joints = AU_TRY(arena.keep(packed_joints));
      influences.weights = AU_TRY(arena.keep(packed_weights));
      sets.push_back(influences);
    }
    return arena.keep(sets);
  }

  auto bounds_of(Span<const glm::vec3> positions) -> Aabb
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

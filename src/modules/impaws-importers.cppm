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

#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <utility>

/**
 * @file impaws-importers.cppm
 * @brief Internal: the importers, what they share, and the validator that every scene goes through.
 * @module impaws.importers
 */

export module impaws.importers;

import auxid;
import impaws.definitions;
import impaws.scene;

export namespace impw::internal
{
  using namespace au;

  /** @brief A limit as a size of memory. On a 32-bit computer, one that is larger than all of its memory is the most.
   */
  [[nodiscard]] constexpr auto as_size(u64 bytes) -> usize
  {
    AU_EXAMPLE(as_size(5) == 5);
    constexpr u64 MOST = static_cast<usize>(-1);
    return static_cast<usize>(bytes < MOST ? bytes : MOST);
  }

  /** @brief What one operation reports to. */
  class AU_LIFETIME(call) Context
  {
public:
    Context(Report &AU_IN(call) report, Host &AU_IN(call) host) : m_report(report), m_host(host)
    {
    }

    /** @brief Lets the model refer to other files in this directory. "" is the current one. */
    auto allow_files_in(StringView directory) -> void
    {
      m_directory = String(directory);
    }

    /** @brief Records an error in the report, tells the host, and returns it. */
    [[nodiscard]] auto raise(EStatus status, String message, u64 byte_offset = 0, u32 line = 0) -> Error
    {
      add(ESeverity::Error, status, message.clone(), byte_offset, line);
      return make_error(status, std::move(message));
    }

    /** @brief Records an error that is already there. */
    [[nodiscard]] auto raise(const Error &error) -> Error;

    /** @brief Records a warning. */
    auto warn(String message, u64 byte_offset = 0, u32 line = 0) -> void
    {
      add(ESeverity::Warning, EStatus::Ok, std::move(message), byte_offset, line);
    }

    /**
     * @brief Reads a file that the model refers to: from the host, or else from the directory of the model.
     * @param path What resolve_reference() returned.
     * @return The contents. An empty Option, with a warning in the report, if it can't be read or isn't allowed.
     */
    [[nodiscard]] auto read_file(StringView path, const ImportOptions &options) -> Option<Vec<u8>>;

    /** @brief How many errors this context has reported. */
    [[nodiscard]] auto error_count() const -> u32
    {
      return m_errors;
    }

private:
    auto add(ESeverity severity, EStatus status, String message, u64 byte_offset, u32 line) -> void
    {
      ReportEntry entry{};
      entry.severity = severity;
      entry.status = status;
      entry.code = static_cast<i32>(status);
      entry.message = std::move(message);
      entry.location.byte_offset = byte_offset;
      entry.location.line = line;
      if (severity == ESeverity::Error)
        ++m_errors;
      m_host.log(entry);
      m_report.add(std::move(entry));
    }

    Report &AU_IN(call) m_report;
    Host &AU_IN(call) m_host;
    Option<String> m_directory{};
    u32 m_errors{0};
    u32 m_files{0};
  };

  /** @brief The status of an error, or Internal if it isn't one of Impaws'. */
  [[nodiscard]] auto status_of_error(const Error &error) -> EStatus;

  /**
   * @brief Where a path in a model file leads, relative to the main file.
   *
   * Models come from strangers, so a path may not leave the directory of the main file: nothing absolute, no drives or
   * URLs, and no ".." beyond the start.
   * @param from The file that has the path in it, also relative to the main file. "" is the main file itself.
   * @param path The path. Both kinds of slashes separate directories.
   * @return The path with single "/" between its parts, or an empty Option if it isn't allowed.
   */
  [[nodiscard]] auto resolve_reference(StringView from, StringView path) -> Option<String>;

  // -----------------------------------------------------------------------------
  // Bytes and numbers
  // -----------------------------------------------------------------------------

  /** @brief The bytes as text. Any byte can be in it. */
  AU_TRUSTED("char may alias any type, and the text refers to the same bytes")

  [[nodiscard]] inline auto text_of(Span<const u8> bytes) -> StringView
  {
    return StringView(reinterpret_cast<const char *>(bytes.data()), bytes.size());
  }

  /** @brief The little-endian u32 at @p at. The caller has checked that it is there. */
  [[nodiscard]] inline auto read_u32(Span<const u8> bytes, usize at) -> u32
  {
    AU_REQUIRES(bytes.size() >= 4 && at <= bytes.size() - 4);
    return u32{bytes[at]} | u32{bytes[at + 1]} << 8 | u32{bytes[at + 2]} << 16 | u32{bytes[at + 3]} << 24;
  }

  [[nodiscard]] inline auto read_f32(Span<const u8> bytes, usize at) -> f32
  {
    return std::bit_cast<f32>(read_u32(bytes, at));
  }

  /**
   * @brief Reads a decimal number such as "-1.5e3" or "+2", whatever the locale. The whole text has to be one.
   *
   * What is too large for an f32 is infinite, and what is too small is 0. "nan" and "inf" are numbers here too: the
   * validator refuses them, and says where they are.
   */
  [[nodiscard]] auto parse_f64(StringView text) -> Option<f64>;
  [[nodiscard]] auto parse_f32(StringView text) -> Option<f32>;

  /** @brief The text that a JSON string, without its quotes, stands for. What isn't right in it becomes U+FFFD. */
  [[nodiscard]] auto unescape_json(StringView text) -> String;

  /** @brief @p text with "%20" and the like as the bytes that they stand for. */
  [[nodiscard]] auto unescape_uri(StringView text) -> String;

  /** @brief The bytes that Base64 text stands for, or an empty Option if it isn't valid. "=" may be missing. */
  [[nodiscard]] auto decode_base64(StringView text) -> Option<Vec<u8>>;

  /** @brief The kind of an image, by the end of its file name. */
  [[nodiscard]] auto encoding_of(StringView path) -> EImageEncoding;

  /** @brief The kind of an image, by its first bytes. */
  [[nodiscard]] auto encoding_of(Span<const u8> bytes) -> EImageEncoding;

  /** @brief True if the three numbers are finite. */
  [[nodiscard]] inline auto is_finite(const glm::vec3 &v) -> bool
  {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
  }

  [[nodiscard]] auto dot(const glm::vec3 &a, const glm::vec3 &b) -> f32;
  [[nodiscard]] auto cross(const glm::vec3 &a, const glm::vec3 &b) -> glm::vec3;
  [[nodiscard]] auto length_of(const glm::vec3 &v) -> f32;

  /** @brief The rotation x, y, z, w with length 1, or no rotation if it has none. */
  [[nodiscard]] auto unit_quat(const glm::vec4 &q) -> glm::quat;

  /** @brief @p v with length 1, or an empty Option if it has no direction. */
  [[nodiscard]] auto unit(const glm::vec3 &v) -> Option<glm::vec3>;

  /** @brief The direction that a counter-clockwise triangle faces, or an empty Option if it has no area. */
  [[nodiscard]] auto face_normal(const glm::vec3 &a, const glm::vec3 &b, const glm::vec3 &c) -> Option<glm::vec3>;

  /** @brief The words of a text file, one after the other. */
  class AU_LIFETIME(text) Words
  {
public:
    explicit Words(StringView AU_IN(text) text) : m_text(text)
    {
    }

    /** @brief The next word, or an empty text at the end. */
    auto next() -> StringView AU_IN(text)
    {
      AU_EXAMPLE(Words(" \n a b").next() == "a");
      AU_EXAMPLE(Words(" \t").next().empty());
      skip_space();
      const usize start = m_at;
      while (m_at < m_text.size() && !is_space(m_text[m_at]))
        ++m_at;
      return m_text.substr(start, m_at - start);
    }

    /** @brief What is left of this line, without the space around it. */
    auto rest_of_line() -> StringView AU_IN(text)
    {
      AU_EXAMPLE(Words(" part one \r\nfacet").rest_of_line() == "part one");
      const usize start = m_at;
      while (m_at < m_text.size() && m_text[m_at] != '\n')
        ++m_at;
      return m_text.substr(start, m_at - start).trim();
    }

    [[nodiscard]] auto line() const -> u32
    {
      return m_line;
    }

private:
    static auto is_space(char c) -> bool
    {
      return c == ' ' || (c >= '\t' && c <= '\r');
    }

    auto skip_space() -> void
    {
      while (m_at < m_text.size() && is_space(m_text[m_at]))
      {
        if (m_text[m_at] == '\n' && m_line < INVALID_INDEX)
          ++m_line;
        ++m_at;
      }
    }

    StringView AU_IN(text) m_text;
    usize m_at{0};
    u32 m_line{1};
  };

  // -----------------------------------------------------------------------------
  // Building meshes
  // -----------------------------------------------------------------------------

  /** @brief Gives equal records of N numbers the same index, in the order in which they first come. */
  template<usize N> class Welder
  {
public:
    using Key = std::array<u32, N>;

    /** @return The index of @p key, and whether it is new. */
    auto add(const Key &key) -> std::pair<u32, bool>
    {
      if (m_keys.size() * 2 >= m_slots.size())
        grow();
      const usize slot = slot_of(key);
      if (m_slots[slot] != INVALID_INDEX)
        return {m_slots[slot], false};
      const u32 index = static_cast<u32>(m_keys.size());
      m_slots[slot] = index;
      m_keys.push_back(key);
      return {index, true};
    }

private:
    [[nodiscard]] auto slot_of(const Key &key) const -> usize
    {
      u64 hash = 0x9E37'79B9'7F4A'7C15u;
      for (const u32 word : key)
      {
        hash = (hash ^ word) * 0xFF51'AFD7'ED55'8CCDu;
        hash ^= hash >> 32;
      }
      // There is always a free slot, because at most half of them are in use.
      const usize mask = m_slots.size() - 1;
      usize slot = static_cast<usize>(hash) & mask;
      while (m_slots[slot] != INVALID_INDEX && m_keys[m_slots[slot]] != key)
        slot = (slot + 1) & mask;
      return slot;
    }

    auto grow() -> void
    {
      m_slots.assign(m_slots.empty() ? usize{64} : m_slots.size() * 2, INVALID_INDEX);
      for (usize i = 0; i < m_keys.size(); ++i)
        m_slots[slot_of(m_keys[i])] = static_cast<u32>(i);
    }

    Vec<Key> m_keys{};
    Vec<u32> m_slots{};
  };

  /** @brief The bits of @p x, with 0 and -0 the same. */
  [[nodiscard]] inline auto weld_bits(f32 x) -> u32
  {
    return x == 0.0f ? 0u : std::bit_cast<u32>(x);
  }

  /**
   * @brief Cuts polygons into triangles that face the same way.
   *
   * Convex ones become a fan. Others are cut ear by ear, which takes long for a polygon with very many corners. A file
   * could be made to take hours that way, so there is a limit for all polygons of a file together, and those after it
   * become fans too.
   */
  class Triangulator
  {
public:
    /**
     * @brief Adds the triangles of one polygon to @p out.
     * @param positions All positions.
     * @param corners Which position each corner has. All exist, and there are at least 3.
     * @param out Gets numbers of corners, from 0 to corners.size() - 1, three for each triangle.
     */
    auto cut(const Vec<glm::vec3> &positions, const Vec<u32> &corners, Vec<u32> &out) -> void;

    /** @brief True if a polygon that isn't convex became a fan, because the limit was reached. */
    [[nodiscard]] auto gave_up() const -> bool
    {
      return m_gave_up;
    }

private:
    struct Point
    {
      f64 x{0.0};
      f64 y{0.0};
    };

    static auto area(const Point &a, const Point &b, const Point &c) -> f64
    {
      return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    }

    auto flatten(const Vec<glm::vec3> &positions, const Vec<u32> &corners) -> void;
    [[nodiscard]] auto is_ear(usize at) -> bool;

    auto take_steps(u64 count) -> void
    {
      m_steps -= m_steps < count ? m_steps : count;
    }

    Vec<Point> m_points{}; ///< The corners in the plane of the polygon, counter-clockwise.
    Vec<u32> m_left{};     ///< The corners that are not cut off yet.
    u64 m_steps{400'000'000};
    bool m_gave_up{false};
  };

  /** @brief A colour channel from 0 to 1 as it is on screens (sRGB), made linear. */
  [[nodiscard]] auto linear_from_srgb(f32 x) -> f32;

  /** @brief Puts @p indices in the arena, as u16 if @p vertex_count allows it. */
  [[nodiscard]] auto keep_indices(const Arena &AU_IN(arena) arena, const Vec<u32> &indices, usize vertex_count)
      -> Result<IndexStream AU_IN(arena)>;

  /** @brief The joints of a skeleton in the order of their nodes, so that a parent always comes before its children. */
  struct JointOrder
  {
    Vec<u32> new_index{}; ///< For each joint as it was given.
    Vec<u32> nodes{};
    Vec<u32> parents{};      ///< Joints, or INVALID_INDEX.
    u32 root{INVALID_INDEX}; ///< The nearest node above all of them, if there is one.
  };

  /**
   * @param joints The node of each joint.
   * @param node_parents The parent of each node, which comes before it.
   */
  [[nodiscard]] auto order_joints(const Vec<u32> &joints, const Vec<u32> &node_parents) -> JointOrder;

  /** @brief Puts weights in the arena. Each set has four joints and weights for each vertex; joints fit into a u16. */
  [[nodiscard]] auto keep_influences(const Arena &AU_IN(arena) arena, const Vec<Vec<u32>> &joints,
                                     const Vec<Vec<f32>> &weights)
      -> Result<Span<const SkinInfluences AU_IN(arena)> AU_IN(arena)>;

  [[nodiscard]] auto bounds_of(Span<const glm::vec3> positions) -> Aabb;

  /** @brief A scene for a format that has no hierarchy: one node for each mesh, and the default material. */
  [[nodiscard]] auto flat_scene(const Arena &AU_IN(arena) arena, const Vec<Mesh AU_IN(arena)> &meshes, EFormat format)
      -> Result<SceneData AU_IN(arena)>;

  // -----------------------------------------------------------------------------
  // Importers. Each gets the whole file, and returns data that is all in the arena.
  // -----------------------------------------------------------------------------

  [[nodiscard]] auto import_stl(const Arena &AU_IN(arena) arena, Span<const u8> bytes, const ImportOptions &options,
                                Context &context) -> Result<SceneData AU_IN(arena)>;

  [[nodiscard]] auto import_ply(const Arena &AU_IN(arena) arena, Span<const u8> bytes, const ImportOptions &options,
                                Context &context) -> Result<SceneData AU_IN(arena)>;

  [[nodiscard]] auto import_obj(const Arena &AU_IN(arena) arena, Span<const u8> bytes, const ImportOptions &options,
                                Context &context) -> Result<SceneData AU_IN(arena)>;

  /** @brief Imports .gltf and .glb. */
  [[nodiscard]] auto import_gltf(const Arena &AU_IN(arena) arena, Span<const u8> bytes, const ImportOptions &options,
                                 Context &context) -> Result<SceneData AU_IN(arena)>;

  [[nodiscard]] auto import_fbx(const Arena &AU_IN(arena) arena, Span<const u8> bytes, const ImportOptions &options,
                                Context &context) -> Result<SceneData AU_IN(arena)>;

  // -----------------------------------------------------------------------------
  // Validator
  // -----------------------------------------------------------------------------

  /**
   * @brief Checks every rule of the scene model: indices in range, equal lengths, finite numbers, order of the nodes.
   *
   * Runs on every scene before it is returned. This is a security boundary, not an option.
   * @return What is wrong with the first thing that breaks a rule, or an empty Option.
   */
  [[nodiscard]] auto find_fault(const SceneData &scene, const Limits &limits) -> Option<String>;
} // namespace impw::internal

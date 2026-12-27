// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

#include <auxid/macros.hpp>

#include <array>
#include <bit>
#include <cmath>
#include <utility>

import auxid;
import auxid.test;
import impaws;

using namespace au;

namespace
{
  struct Outcome
  {
    Option<impaws::Scene> scene{};
    impaws::Status status{impaws::Status::Ok};
    String message{};
    u32 line{0};
    u32 warnings{0};
  };

  auto import_bytes(Span<const u8> bytes, const impaws::ImportOptions &options = {}) -> Outcome
  {
    impaws::Report report;
    impaws::Host host;
    Outcome out;
    auto result = impaws::Scene::parse(bytes, "ply", options, report, host);
    if (result.is_ok())
      out.scene = std::move(*result);
    else
      out.status = result.unwrap_err().status();
    for (const impaws::ReportEntry &entry : report.entries())
    {
      if (entry.severity == impaws::Severity::Warning)
      {
        ++out.warnings;
        continue;
      }
      out.message = entry.message.clone();
      out.line = entry.location.line;
    }
    return out;
  }

  auto import_text(StringView text, const impaws::ImportOptions &options = {}) -> Outcome
  {
    const String copy(text);
    return import_bytes(copy.as_bytes(), options);
  }

  // The bytes of a binary file.
  class Writer
  {
public:
    Writer(StringView header, bool big_endian) : m_big_endian(big_endian)
    {
      for (const char c : header)
        m_bytes.push_back(static_cast<u8>(c));
    }

    auto put(u64 bits, u32 size) -> void
    {
      for (u32 i = 0; i < size; ++i)
        m_bytes.push_back(static_cast<u8>((bits >> (8 * (m_big_endian ? size - 1 - i : i))) & 0xFF));
    }

    auto put_f32(f32 x) -> void
    {
      put(std::bit_cast<u32>(x), 4);
    }

    auto import() const -> Outcome
    {
      return import_bytes(m_bytes);
    }

private:
    Vec<u8> m_bytes{};
    bool m_big_endian;
  };

  auto near(f32 a, f32 b) -> bool
  {
    return std::fabs(a - b) < 1e-5f;
  }

  auto same(const iamath::vec3 &v, f32 x, f32 y, f32 z) -> bool
  {
    return near(v.x, x) && near(v.y, y) && near(v.z, z);
  }

  // A flat file with these corners, and one face that goes around them.
  auto polygon(const Vec<std::array<i32, 2>> &corners) -> Outcome
  {
    String text = String::format("ply\nformat ascii 1.0\nelement vertex {}\nproperty int x\nproperty int y\n"
                                 "property int z\nelement face 1\nproperty list uchar int vertex_indices\nend_header\n",
                                 u64{corners.size()});
    for (const auto &corner : corners)
      text.append(String::format("{} {} 0\n", corner[0], corner[1]));
    text.append(String::format("{}", u64{corners.size()}));
    for (usize i = 0; i < corners.size(); ++i)
      text.append(String::format(" {}", u64{i}));
    return import_text(text);
  }

  struct Areas
  {
    f64 sum{0.0};
    bool all_positive{true};
  };

  // If all triangles go counter-clockwise and their areas add up to that of the polygon, they cover it exactly once.
  auto areas_of(const impaws::Mesh &mesh) -> Areas
  {
    Areas out;
    for (usize i = 0; i + 2 < mesh.indices.count(); i += 3)
    {
      const iamath::vec3 &a = mesh.positions[mesh.indices.at(i)];
      const iamath::vec3 &b = mesh.positions[mesh.indices.at(i + 1)];
      const iamath::vec3 &c = mesh.positions[mesh.indices.at(i + 2)];
      const f64 area = 0.5 * ((f64{b.x} - a.x) * (f64{c.y} - a.y) - (f64{b.y} - a.y) * (f64{c.x} - a.x));
      out.sum += area;
      out.all_positive = out.all_positive && area >= 0.0;
    }
    return out;
  }

  constexpr StringView CLOUD = "ply\r\nformat ascii 1.0\r\ncomment made by hand\r\nelement vertex 2\r\n"
                               "property float x\r\nproperty float y\r\nproperty float z\r\n"
                               "property uchar red\r\nproperty uchar green\r\nproperty uchar blue\r\n"
                               "property float f_dc_0\r\nproperty short label\r\nend_header\r\n"
                               "1 2 3 255 0 0 0.5 -7\r\n-1 -2 -3 0 128 255 0.25 9\r\n";

  struct PlyBlock final : test::Block
  {
    [[nodiscard]] auto get_name() const -> const char * override
    {
      return "impaws::ply";
    }

    auto cloud() -> bool
    {
      const Outcome out = import_text(CLOUD);
      if (!check(out.scene.has_value(), "a cloud of points is read"))
        return false;
      const impaws::Mesh &mesh = out.scene->data().meshes[0];
      bool ok = check(mesh.primitive == impaws::Primitive::Points, "points");
      ok &= check_eq(mesh.indices.count(), usize{0}, "without indices");
      ok &= check(same(mesh.positions[1], -1.0f, -2.0f, -3.0f), "the position");
      if (!check(mesh.color_sets.size() == 1 && mesh.custom.size() == 2, "one colour set, two custom attributes"))
        return false;
      const iamath::vec4 &color = mesh.color_sets[0].rgba[1];
      // 128 / 255 in sRGB is 0.215861 in linear light.
      ok &= check(near(color.x, 0.0f) && near(color.y, 0.215861f) && near(color.z, 1.0f) && near(color.w, 1.0f),
                  "colours are linear, and opaque without alpha");
      ok &= check_eq(mesh.custom[0].name, StringView("f_dc_0"), "a splat parameter keeps its name");
      ok &= check(mesh.custom[1].type == impaws::ScalarType::I16 && mesh.custom[1].bytes.size() == 4, "a short");
      ok &= check(mesh.custom[1].bytes[0] == 0xF9 && mesh.custom[1].bytes[1] == 0xFF && mesh.custom[1].bytes[2] == 9,
                  "-7 and 9");
      return ok;
    }

    auto binary() -> bool
    {
      bool ok = true;
      for (const bool big_endian : {false, true})
      {
        String header("ply\nformat binary_");
        header.append(big_endian ? "big" : "little");
        header.append("_endian 1.0\nelement vertex 4\nproperty double x\nproperty float y\nproperty float z\n"
                      "property float nx\nproperty float ny\nproperty float nz\nproperty float s\nproperty float t\n"
                      "element face 1\nproperty uchar flags\nproperty list uchar uint vertex_index\nend_header\n");
        Writer file(header, big_endian);
        for (u32 i = 0; i < 4; ++i)
        {
          file.put(std::bit_cast<u64>(i == 1 || i == 2 ? 2.0 : 0.0), 8);
          file.put_f32(i >= 2 ? 1.0f : 0.0f);
          file.put_f32(0.0f);
          file.put_f32(0.0f);
          file.put_f32(0.0f);
          file.put_f32(3.0f);
          file.put_f32(0.25f);
          file.put_f32(0.0f);
        }
        file.put(1, 1);
        file.put(4, 1);
        for (u32 i = 0; i < 4; ++i)
          file.put(i, 4);
        const Outcome out = file.import();
        if (!check(out.scene.has_value(), big_endian ? "big endian" : "little endian"))
          return false;
        const impaws::Mesh &mesh = out.scene->data().meshes[0];
        ok &= check_eq(mesh.vertex_count, 4u, "four vertices");
        ok &= check_eq(mesh.indices.count(), usize{6}, "a square is two triangles");
        ok &= check(same(mesh.positions[2], 2.0f, 1.0f, 0.0f), "a double and a float");
        ok &= check(same(mesh.normals[0], 0.0f, 0.0f, 1.0f), "a normal has length 1");
        ok &= check(near(mesh.uv_sets[0].uv[0].x, 0.25f) && near(mesh.uv_sets[0].uv[0].y, 1.0f), "v goes down");
        const Areas areas = areas_of(mesh);
        ok &= check(areas.all_positive && std::fabs(areas.sum - 2.0) < 1e-9, "the triangles cover the square");
      }
      return ok;
    }

    auto concave() -> bool
    {
      // An L, an arrow, and a comb with 6 teeth. A fan from the first corner is wrong for all of them.
      const Vec<std::array<i32, 2>> ell{{0, 0}, {4, 0}, {4, 1}, {1, 1}, {1, 4}, {0, 4}};
      const Vec<std::array<i32, 2>> arrow{{2, 1}, {4, 0}, {2, 4}, {0, 0}};
      Vec<std::array<i32, 2>> comb{{0, 0}, {12, 0}};
      for (i32 x = 12; x > 0; x -= 2)
      {
        comb.push_back({x, 5});
        comb.push_back({x - 1, 1});
      }
      comb.push_back({0, 5});
      // By the shoelace formula: 4 + 3 = 7. The arrow is a triangle of 8 without one of 2. The comb is a rectangle of
      // 60 without 6 triangles of 2 * 4 / 2.
      bool ok = true;
      for (const auto &[corners, area] : {std::pair(ell, 7.0), std::pair(arrow, 6.0), std::pair(comb, 36.0)})
      {
        const Outcome out = polygon(corners);
        if (!check(out.scene.has_value(), "a polygon that is not convex"))
          return false;
        const impaws::Mesh &mesh = out.scene->data().meshes[0];
        const Areas areas = areas_of(mesh);
        ok &= check_eq(mesh.indices.count(), (corners.size() - 2) * 3, "two triangles fewer than corners");
        ok &= check(areas.all_positive, "all triangles face the same way");
        ok &= check(std::fabs(areas.sum - area) < 1e-6, "and cover the polygon exactly");
        ok &= check_eq(out.warnings, 0u, "nothing to warn about");
      }
      return ok;
    }

    auto crossing_itself() -> bool
    {
      const Outcome out = polygon({{0, 0}, {4, 4}, {4, 0}, {0, 4}, {2, 9}});
      return check(out.scene.has_value(), "a polygon that crosses itself still ends") &&
             check_eq(out.scene->data().meshes[0].indices.count(), usize{9}, "with as many triangles as any other");
    }

    auto takes_no_hours() -> bool
    {
      // A zigzag that crosses itself everywhere. Cutting it to the end would take 10,000,000,000 steps and more.
      Vec<std::array<i32, 2>> zigzag;
      const i32 count = 100'000;
      for (i32 i = 0; i < count; ++i)
        zigzag.push_back({i % 1000 * 7 % 1000, i % 2 == 0 ? i : count - i});
      String text = String::format("ply\nformat ascii 1.0\nelement vertex {}\nproperty int x\nproperty int y\n"
                                   "property int z\nelement face 1\nproperty list int int vertex_indices\nend_header\n",
                                   count);
      for (const auto &corner : zigzag)
        text.append(String::format("{} {} 0\n", corner[0], corner[1]));
      text.append(String::format("{}", count));
      for (i32 i = 0; i < count; ++i)
        text.append(String::format(" {}", i));
      const Outcome out = import_text(text);
      return check(out.scene.has_value(), "a huge polygon") &&
             check_eq(out.scene->data().meshes[0].indices.count(), static_cast<usize>(count - 2) * 3,
                      "all triangles") &&
             check_eq(out.warnings, 1u, "a warning that they may be wrong");
    }

    auto broken() -> bool
    {
      constexpr StringView TRIANGLE = "ply\nformat ascii 1.0\nelement vertex 3\nproperty float x\nproperty float y\n"
                                      "property float z\nelement face 1\nproperty list uchar int vertex_indices\n"
                                      "end_header\n0 0 0\n1 0 0\n0 1 0\n";
      const auto with_face = [&](StringView face) -> impaws::Status {
        String text(TRIANGLE);
        text.append(face);
        return import_text(text).status;
      };
      bool ok = check(with_face("3 0 1 2") == impaws::Status::Ok, "a good face");
      ok &= check(with_face("3 0 1 3") == impaws::Status::ParseError, "a corner that is not there");
      ok &= check(with_face("3 0 1 -1") == impaws::Status::ParseError, "a negative corner");
      ok &= check(with_face("3 0 1") == impaws::Status::ParseError, "a face that is cut off");
      ok &= check(with_face("4000000000 0 1") == impaws::Status::ParseError, "more corners than the file has bytes");
      for (const StringView count : {"1e999", "1e30", "-1", "nan", "300"})
      {
        const String text =
            String::format("ply\nformat ascii 1.0\nelement vertex 1\nproperty float x\nproperty float y\n"
                           "property float z\nproperty list uchar int other\nend_header\n0 0 0 {} 1 2\n",
                           count);
        ok &= check(import_text(text).status == impaws::Status::ParseError, "a list with an impossible length");
      }
      ok &= check(with_face("1e999 0 1") == impaws::Status::ParseError, "endless corners");
      ok &= check(with_face("-1") == impaws::Status::ParseError, "a negative number of corners");
      ok &= check(import_text("ply\nformat ascii 1.0\n").status == impaws::Status::ParseError, "no end of the header");
      ok &= check(import_text("ply\nend_header\n").status == impaws::Status::ParseError, "no format");
      ok &= check(import_text("ply\nformat ascii 1.0\nelement vertex 99999999999999999999\nend_header\n").status ==
                      impaws::Status::ParseError,
                  "a number of vertices that does not fit");
      ok &= check(import_text("ply\nformat ascii 1.0\nelement nothing 18446744073709551615\nend_header\n").status ==
                      impaws::Status::Ok,
                  "any number of nothing takes no time");
      const Outcome word = import_text("ply\nformat ascii 1.0\nelement vertex 1\nproperty float x\nproperty float y\n"
                                       "property float z\nend_header\n0 zero 0\n");
      ok &= check(word.status == impaws::Status::ParseError, "a word is not a number");
      ok &= check(import_text("ply\nformat ascii 1.0\nelement vertex 1\nproperty float x\nproperty float y\n"
                              "property float z\nend_header\n0 nan 0\n")
                          .status == impaws::Status::ValidationFailed,
                  "nan does not get out");
      return ok;
    }

    auto declare_tests() -> void override
    {
      add_test("cloud", [this]() -> bool { return cloud(); });
      add_test("binary", [this]() -> bool { return binary(); });
      add_test("concave", [this]() -> bool { return concave(); });
      add_test("crossing_itself", [this]() -> bool { return crossing_itself(); });
      add_test("takes_no_hours", [this]() -> bool { return takes_no_hours(); });
      add_test("broken", [this]() -> bool { return broken(); });
    }
  };

  // SAFETY: only adds to a list that is made when it is first used, so the order of globals does not matter.
  AU_UNSAFE const test::AutoRegister<PlyBlock> _registered;
} // namespace

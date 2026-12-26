// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

#include <auxid/macros.hpp>

#include <bit>
#include <cmath>
#include <limits>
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
    auto result = impaws::Scene::parse(bytes, "stl", options, report, host);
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

  auto put_u32(Vec<u8> &out, u32 x) -> void
  {
    for (u32 shift = 0; shift < 32; shift += 8)
      out.push_back(static_cast<u8>((x >> shift) & 0xFF));
  }

  auto put(Vec<u8> &out, f32 x, f32 y, f32 z) -> void
  {
    put_u32(out, std::bit_cast<u32>(x));
    put_u32(out, std::bit_cast<u32>(y));
    put_u32(out, std::bit_cast<u32>(z));
  }

  // The start of a binary file. `first` is the first word in it.
  auto binary(u32 count, StringView first = "") -> Vec<u8>
  {
    Vec<u8> out;
    for (const char c : first)
      out.push_back(static_cast<u8>(c));
    out.resize(80, 0);
    put_u32(out, count);
    return out;
  }

  // A triangle in the plane z, seen from above, with this normal.
  auto put_triangle(Vec<u8> &out, f32 z, f32 nx, f32 ny, f32 nz, u8 attribute = 0) -> void
  {
    put(out, nx, ny, nz);
    put(out, 0.0f, 0.0f, z);
    put(out, 1.0f, 0.0f, z);
    put(out, 0.0f, 1.0f, z);
    out.push_back(attribute);
    out.push_back(0);
  }

  constexpr StringView ONE = "solid part one\n"
                             "  facet normal 0 0 1\n"
                             "    outer loop\n"
                             "      vertex 0 0 0\n"
                             "      vertex 2 0 0\n"
                             "      vertex 0 3e0 -1.5\n"
                             "    endloop\n"
                             "  endfacet\n"
                             "endsolid part one\n";

  auto same(const iamath::vec3 &v, f32 x, f32 y, f32 z) -> bool
  {
    return std::fabs(v.x - x) < 1e-6f && std::fabs(v.y - y) < 1e-6f && std::fabs(v.z - z) < 1e-6f;
  }

  struct StlBlock final : test::Block
  {
    [[nodiscard]] auto get_name() const -> const char * override
    {
      return "impaws::stl";
    }

    auto text_file() -> bool
    {
      const Outcome out = import_text(ONE);
      if (!check(out.scene.has_value(), "a text file is read"))
        return false;
      const impaws::SceneData &scene = out.scene->data();
      bool ok = check_eq(scene.meshes.size(), usize{1}, "one mesh");
      ok &= check_eq(scene.nodes.size(), usize{1}, "one node");
      ok &= check_eq(scene.materials.size(), usize{1}, "the default material");
      ok &= check(scene.info.source_format == impaws::Format::Stl, "the format");
      if (!ok)
        return false;
      const impaws::Mesh &mesh = scene.meshes[0];
      ok &= check_eq(mesh.name, StringView("part one"), "the name is the rest of the line");
      ok &= check_eq(mesh.vertex_count, 3u, "three vertices");
      ok &= check_eq(mesh.indices.narrow.size(), usize{3}, "u16 indices");
      ok &= check(same(mesh.positions[2], 0.0f, 3.0f, -1.5f), "numbers with an exponent and a sign");
      ok &= check(same(mesh.bounds.min, 0.0f, 0.0f, -1.5f) && same(mesh.bounds.max, 2.0f, 3.0f, 0.0f), "the bounds");
      return ok;
    }

    auto binary_file() -> bool
    {
      // Two triangles of the same normal that share their corners, and one that looks the other way.
      Vec<u8> bytes = binary(3);
      put_triangle(bytes, 0.0f, 0.0f, 0.0f, 1.0f);
      put_triangle(bytes, 0.0f, 0.0f, 0.0f, 5.0f);
      put_triangle(bytes, 0.0f, 0.0f, 0.0f, -1.0f);
      const Outcome out = import_bytes(bytes);
      if (!check(out.scene.has_value(), "a binary file is read"))
        return false;
      const impaws::Mesh &mesh = out.scene->data().meshes[0];
      bool ok = check_eq(mesh.vertex_count, 6u, "corners with the same position and direction are one vertex");
      ok &= check_eq(mesh.indices.count(), usize{9}, "nine indices");
      ok &= check_eq(mesh.indices.at(3), 0u, "the second triangle uses the first one's corners");
      ok &= check(same(mesh.normals[0], 0.0f, 0.0f, 1.0f), "normals have length 1");
      ok &= check(same(mesh.normals[3], 0.0f, 0.0f, -1.0f), "the other side");
      ok &= check_eq(out.warnings, 0u, "nothing to warn about");
      return ok;
    }

    auto starts_with_solid() -> bool
    {
      Vec<u8> bytes = binary(1, "solid made by a CAD program");
      put_triangle(bytes, 2.0f, 0.0f, 0.0f, 1.0f);
      const Outcome out = import_bytes(bytes);
      return check(out.scene.has_value(), "a binary file may start with 'solid'") &&
             check_eq(out.scene->data().meshes.size(), usize{1}, "and is read as binary");
    }

    auto missing_normals() -> bool
    {
      Vec<u8> bytes = binary(1);
      put_triangle(bytes, 0.0f, 0.0f, 0.0f, 0.0f);
      const Outcome out = import_bytes(bytes);
      if (!check(out.scene.has_value(), "a normal of zero is allowed"))
        return false;
      return check(same(out.scene->data().meshes[0].normals[0], 0.0f, 0.0f, 1.0f),
                   "it is worked out from the order of the corners");
    }

    auto several_solids() -> bool
    {
      String text(ONE);
      text.append(
          "SOLID\nFACET NORMAL 1 0 0 OUTER LOOP VERTEX 0 0 0 VERTEX 0 1 0 VERTEX 0 0 1 ENDLOOP ENDFACET ENDSOLID\n");
      text.append("solid empty\nendsolid\n");
      const Outcome out = import_text(text);
      if (!check(out.scene.has_value(), "several solids, upper case and other line breaks"))
        return false;
      return check_eq(out.scene->data().meshes.size(), usize{2}, "one mesh for each solid that has triangles") &&
             check_eq(out.scene->data().nodes.size(), usize{2}, "and a node for each mesh");
    }

    auto broken_text() -> bool
    {
      const Outcome word = import_text("solid a\nfacet normal 0 0 1\nouter loop\nvertex 0 0 zero\n");
      bool ok = check(word.status == impaws::Status::ParseError, "a word is not a number");
      ok &= check_eq(word.line, 4u, "the line of the mistake");
      ok &= check(word.message.contains("'zero'"), "the message shows the word");
      ok &= check(import_text("solid a\nfacet normal 0 0 1\n").status == impaws::Status::ParseError, "cut off");
      ok &= check(import_text("solid a\n").status == impaws::Status::ParseError, "no endsolid");
      ok &= check(import_text("hello").status == impaws::Status::ParseError, "not STL at all");
      ok &= check(import_text("solid a\nfacet normal 0 0 1 outer loop vertex 1 1 nan vertex 0 0 0 vertex 0 1 0 endloop "
                              "endfacet endsolid")
                          .status == impaws::Status::ValidationFailed,
                  "a position that is not a number does not get out");
      ok &=
          check(import_text("solid a\nfacet normal 0 0 1 outer loop vertex 1 1 1e99 vertex 0 0 0 vertex 0 1 0 endloop "
                            "endfacet endsolid")
                        .status == impaws::Status::ValidationFailed,
                "nor one that is too large");
      return ok;
    }

    auto broken_binary() -> bool
    {
      Vec<u8> cut = binary(2);
      put_triangle(cut, 0.0f, 0.0f, 0.0f, 1.0f);
      bool ok = check(import_bytes(cut).status == impaws::Status::ParseError, "fewer triangles than it says");
      ok &= check(import_bytes(binary(0xFFFF'FFFF)).status == impaws::Status::ParseError, "a huge number of triangles");
      Vec<u8> infinite = binary(1);
      put_triangle(infinite, std::numeric_limits<f32>::infinity(), 0.0f, 0.0f, 1.0f);
      ok &= check(import_bytes(infinite).status == impaws::Status::ValidationFailed, "an infinite position");
      return ok;
    }

    auto empty_file() -> bool
    {
      const Outcome out = import_bytes(binary(0));
      return check(out.scene.has_value(), "no triangles is a scene without meshes") &&
             check(out.scene->data().meshes.empty() && out.scene->data().nodes.empty(), "and without nodes");
    }

    auto limits() -> bool
    {
      Vec<u8> bytes = binary(2);
      put_triangle(bytes, 0.0f, 0.0f, 0.0f, 1.0f);
      put_triangle(bytes, 1.0f, 0.0f, 0.0f, 1.0f, 7);
      impaws::ImportOptions few_indices;
      few_indices.limits.max_indices = 5;
      bool ok = check(import_bytes(bytes, few_indices).status == impaws::Status::LimitExceeded, "max_indices");
      few_indices.limits.max_indices = 6;
      ok &= check(import_bytes(bytes, few_indices).scene.has_value(), "exactly max_indices");
      impaws::ImportOptions small;
      small.limits.max_arena_bytes = 1000;
      ok &= check(import_bytes(bytes, small).status == impaws::Status::LimitExceeded, "max_arena_bytes");
      ok &= check(!import_bytes(bytes, small).message.empty(), "the report says so too");
      impaws::ImportOptions few_vertices;
      few_vertices.limits.max_vertices = 5;
      ok &= check(import_bytes(bytes, few_vertices).status == impaws::Status::ValidationFailed, "max_vertices");
      ok &= check_eq(import_bytes(bytes).warnings, 1u, "a warning about the attribute bytes");
      return ok;
    }

    auto many_vertices() -> bool
    {
      // 22,000 triangles without a common corner are 66,000 vertices, more than a u16 can count.
      const u32 count = 22'000;
      Vec<u8> bytes = binary(count);
      for (u32 i = 0; i < count; ++i)
        put_triangle(bytes, static_cast<f32>(i), 0.0f, 0.0f, 1.0f);
      const Outcome out = import_bytes(bytes);
      if (!check(out.scene.has_value(), "a larger file"))
        return false;
      const impaws::Mesh &mesh = out.scene->data().meshes[0];
      return check_eq(mesh.vertex_count, 66'000u, "every corner is a vertex") &&
             check(mesh.indices.narrow.empty() && mesh.indices.wide.size() == 66'000, "u32 indices") &&
             check_eq(mesh.indices.at(65'999), 65'999u, "the last index");
    }

    auto names_are_utf8() -> bool
    {
      const Outcome old = import_text("solid caf\xE9 1\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\nvertex 2 0 0\n"
                                      "vertex 0 3 0\nendloop\nendfacet\nendsolid\n");
      const Outcome good = import_text("solid caf\xC3\xA9 1\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\n"
                                       "vertex 2 0 0\nvertex 0 3 0\nendloop\nendfacet\nendsolid\n");
      bool ok = check(old.status == impaws::Status::Ok && good.status == impaws::Status::Ok, "both files");
      if (!ok)
        return false;
      ok &= check(old.scene->data().meshes[0].name == StringView("caf\xEF\xBF\xBD 1"), "Latin-1 is replaced");
      ok &= check(good.scene->data().meshes[0].name == StringView("caf\xC3\xA9 1"), "UTF-8 stays");
      return ok;
    }

    auto declare_tests() -> void override
    {
      add_test("text_file", [this]() -> bool { return text_file(); });
      add_test("binary_file", [this]() -> bool { return binary_file(); });
      add_test("starts_with_solid", [this]() -> bool { return starts_with_solid(); });
      add_test("missing_normals", [this]() -> bool { return missing_normals(); });
      add_test("several_solids", [this]() -> bool { return several_solids(); });
      add_test("broken_text", [this]() -> bool { return broken_text(); });
      add_test("broken_binary", [this]() -> bool { return broken_binary(); });
      add_test("empty_file", [this]() -> bool { return empty_file(); });
      add_test("names_are_utf8", [this]() -> bool { return names_are_utf8(); });
      add_test("limits", [this]() -> bool { return limits(); });
      add_test("many_vertices", [this]() -> bool { return many_vertices(); });
    }
  };

  // SAFETY: only adds to a list that is made when it is first used, so the order of globals does not matter.
  AU_UNSAFE const test::AutoRegister<StlBlock> _registered;
} // namespace

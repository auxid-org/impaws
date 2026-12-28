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
  /** @brief The bytes of a buffer, little-endian. */
  class Data
  {
public:
    auto f(f32 x) -> void
    {
      u(std::bit_cast<u32>(x), 4);
    }

    auto floats(const Vec<f32> &all) -> void
    {
      for (const f32 x : all)
        f(x);
    }

    auto u(u32 x, u32 size) -> void
    {
      for (u32 i = 0; i < size; ++i)
        m_bytes.push_back(static_cast<u8>(x >> (8 * i) & 0xFF));
    }

    [[nodiscard]] auto bytes() const -> const Vec<u8> &
    {
      return m_bytes;
    }

private:
    Vec<u8> m_bytes{};
  };

  auto base64(const Vec<u8> &bytes) -> String
  {
    AU_EXAMPLE(base64(Vec<u8>{77, 97, 110}) == "TWFu");
    AU_EXAMPLE(base64(Vec<u8>{77}) == "TQ==");
    const StringView digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    String out;
    for (usize i = 0; i < bytes.size(); i += 3)
    {
      const u32 b = i + 1 < bytes.size() ? bytes[i + 1] : 0u;
      const u32 c = i + 2 < bytes.size() ? bytes[i + 2] : 0u;
      const u32 all = u32{bytes[i]} << 16 | b << 8 | c;
      out.push_back(digits[all >> 18 & 63]);
      out.push_back(digits[all >> 12 & 63]);
      out.push_back(i + 1 < bytes.size() ? digits[all >> 6 & 63] : '=');
      out.push_back(i + 2 < bytes.size() ? digits[all & 63] : '=');
    }
    return out;
  }

  struct Outcome
  {
    Option<impaws::Scene> scene{};
    impaws::Status status{impaws::Status::Ok};
    usize warnings{0};
  };

  auto import_text(StringView text, const impaws::ImportOptions &options = {}) -> Outcome
  {
    const String copy(text);
    impaws::Report report;
    impaws::Host host;
    auto result = impaws::Scene::parse(copy.as_bytes(), "gltf", options, report, host);
    Outcome out;
    if (result.is_ok())
      out.scene = std::move(*result);
    else
      out.status = result.unwrap_err().status();
    for (const impaws::ReportEntry &entry : report.entries())
      out.warnings += entry.severity == impaws::Severity::Warning ? 1 : 0;
    return out;
  }

  /** @brief A file with one buffer, and @p rest after it. */
  auto file(const Data &data, StringView rest) -> String
  {
    return String::format("{{\"asset\":{{\"version\":\"2.0\"}},\"buffers\":[{{\"byteLength\":{},\"uri\":"
                          "\"data:application/octet-stream;base64,{}\"}}],{}}}",
                          u64{data.bytes().size()}, base64(data.bytes()), rest);
  }

  auto near(f32 a, f32 b) -> bool
  {
    return std::fabs(a - b) < 1e-5f;
  }

  auto near(const iamath::vec3 &v, f32 x, f32 y, f32 z) -> bool
  {
    return near(v.x, x) && near(v.y, y) && near(v.z, z);
  }

  /** @brief Where a matrix takes the point 0, 0, 0. */
  auto origin_of(const iamath::mat4 &m) -> iamath::vec3
  {
    const std::array<f32, 16> n = iamath::to_numbers(m);
    return iamath::vec3{n[12], n[13], n[14]};
  }

  // Four corners of a square (48 bytes), and the indices of a strip (8 bytes).
  auto square() -> Data
  {
    AU_EXAMPLE(square().bytes().size() == 56);
    Data data;
    data.floats({0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 1, 0});
    for (const u32 i : {0u, 1u, 2u, 3u})
      data.u(i, 2);
    return data;
  }

  constexpr StringView SQUARE_VIEWS =
      R"("bufferViews":[{"buffer":0,"byteLength":48},{"buffer":0,"byteOffset":48,"byteLength":8}],)"
      R"("accessors":[{"bufferView":0,"componentType":5126,"type":"VEC3","count":4},)"
      R"({"bufferView":1,"componentType":5123,"type":"SCALAR","count":4}])";

  // A grid of 5 x 5 points with z = x * y, made with the encoders of Draco 1.5.7 and meshoptimizer 1.3.
  constexpr StringView DRACO_SEQUENTIAL =
      "RFJBQ08CAgEAAAAgGQEAAQIAAgMBBAUBBQIEBgcEBwUGCAkGCQcDAgoDCgsCBQwCDAoFBw0FDQwHCQ4HDg0LCg8LDxAKDBEKEQ8M"
      "DRIMEhENDhMNExIQDxQQFBUPERYPFhQREhcRFxYSExgSGBcBAwAJAwAAAwkCAAEBCQMAAgICAwABAQEDgBCdE/////fc3P////eR"
      "ApEC////89y1AbUB////8yEF0QbxCwORAv///+/c/////9z/////////79wDRQQhXsXzM9EG/qegU9RW5A+9LIkO/co5elF0d54N"
      "CQKNbESAAAAAAP8HAAAAAQEBAYAImRn/////////82kG9QgVDgPZA//////////vIQURdHiDo1Vg0iKOHmZHYXhAkYAAAAAA/wMA"
      "AAADAQAJG5ECcT0DlMCRgH+G+b67e0VEdf48QHt+vT88Pv67ybyExbdBvYH9/Eg9BMS4QX3BPT0IvkODeUH9AD7/AAAAfwAAAAAA"
      "AAAAAAAAAAAAAAAAgD8LAAAAAAAAAAAAAIA/Cgg=";
  constexpr StringView DRACO_STANDARD =
      "RFJBQ08CAgEBAAAAGSACIAQACl/71FN9qlrVpwr/ARH/AsxC/wLMQgP/AAAAAAABAAABAAkDAAACAQMJAgABAgEBCQMAAgMBAQEB"
      "A4AQZSBpA0UE////67UBsQfVBgPc////89z////33P////fc3JEC////////////////////99waQx5o1L/j8Js5VLcxsae19kUz"
      "PhDov3iwj4cAAAAA/wcAAAAAAAAAAAAAAAAAAAAAgD8LAQEBAAsDhSvNDBeRAiEFBiJWzb/efwD+D6B//wFgoAACEAKIAAAAAP8D"
      "AAAAAAAAAAAAAAAAgD8KAAMBAAkLkQKRApECB1E4BbTDWKOA7UkQ9fkMDPYF9fr88wbpC+4VETBAxOM7AANkmC+Iz+cbpNfnC7zj"
      "48/L5ycs7I//AAAAfwAAAAg=";
  constexpr StringView DRACO_VALENCE =
      "RFJBQ08CAgEBAAAAGSACIAQACl/71FN9qlrVpwr/ARH/AsxC/wLMQgP/AAEAAAABAAABAAkDAAACAQMJAgABAgEBCQMAAgMBAQEB"
      "BoAQZSBpAyEF////67UB1QbVBgPc////89z////33P////fc3JEC////////////////////99waA3qPvkz8vmb4gIzssiHWXHiM"
      "dQvhW2t0z40AAAAA/wcAAAAAAAAAAAAAAAAAAAAAgD8LBQEBAAsDkQIHIQWRAu0RJRyRAgMhBQnBVh/PTlPDP5MA/g+gfwRpHlkG"
      "QJ/8Ip0CIAAC/g4MIEMjiA4CauwD4B0ZADA7VQHKABcAAAALA/mvgwAAAAD/AwAAAAAAAAAAAAAAAIA/CgYDAQAJA30UF4UrBYrR"
      "NLSZIOBfwE/Aj4A/9Af3BvkFBfucM9ATcC8g4J8fUOBPQT8E/gT9/wAAAH8AAAD/ArNBCA==";
  constexpr StringView PACKED_POSITIONS =
      "oAAABwD//4CA////gID///+AgP///8AA//+AgP///4CABTg+D4N8fXx9fH3g+AAAfH18AAAFADAMA///gADAAACAAQAwCAB8AAAF"
      "AA/8/P//gID//4CA///AAID/oGB///+AgAUADg8Lent8fcj4AAB8fXwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA==";
  constexpr StringView PACKED_POSITIONS_V1 =
      "oVoaWgA454CA/4CA/4CA/5wBgID/gIAFND0PQ31+fX59ftD0AAB9fn0AAICAEACAASAEfQEAAOeAgP+AgP+dAYCgYH+AgADAnHsB"
      "fHwBfXMAfAF+fQEAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQE=";
  constexpr StringView PACKED_POSITIONS_EXPONENTIAL =
      "oAAHAEAAIB8/QAAgHz8gICAfP///wAAgICAfPxAQEBAABTiyJAnGAwIAAAAABQAzPA9AHw8wH0ADwAAALxAABTiyJAnGAwIAAAAA"
      "BQAM//8QCAcPEBAQDx///8AAGBgYFy8QEBAQAAU4siQJxgMCAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACOAAAAjgAAAI4=";
  constexpr StringView PACKED_NORMALS_OCTAHEDRAL =
      "oAoAAA+GRPyIbzE3OcyG/qqAAAAANwcAMSEXEX4pHRcPcCMbExFm///AAB8XEw9cGxUTDQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
      "AAAAAAAAAAAAfwA=";
  constexpr StringView PACKED_UV =
      "oAAABwD//4CA////gID///+AgP///8AA//+AgP///4CABTg+D4N8fXx9fH3g+AAAfH18AAAFADAMA///gADAAACAAQAwCAB8AAAA"
      "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=";
  constexpr StringView PACKED_TRIANGLES =
      "4f4N/hP+Ev4S/g3+A/4C/gL/Df8D/wL/Av8N/wP/Av8CDwzzBPIC8gKPBI8EjwKPAo8HDI8HDI8JDI8JDI8HDI8HDI8JDI8JDAB2"
      "h1ZneKmGZYlomAFpAAA=";
  constexpr StringView PACKED_INDICES =
      "0QAEFBYYAg4EFBYYAg4EFBYYAg4EFBYYAgoEFBYYAg4EFBYYAg4EFBYYAg4EFBYYAgoEFBYYAg4EFBYYAg4EFBYYAg4EFBYYAgoE"
      "FBYYAg4EFBYYAg4EFBYYAg4EFBYYAgAAAAA=";

  auto base64_size(StringView text) -> u64
  {
    AU_EXAMPLE(base64_size("TWFu") == 3 && base64_size("TQ==") == 1);
    const u64 padding = text.ends_with("==") ? 2 : text.ends_with("=") ? 1 : 0;
    return u64{text.size()} / 4 * 3 - padding;
  }

  auto draco_file(StringView mesh) -> String
  {
    return String::format(
        R"({{"asset":{{"version":"2.0"}},"extensionsRequired":["KHR_draco_mesh_compression"],)"
        R"("buffers":[{{"byteLength":{0},"uri":"data:application/octet-stream;base64,{1}"}}],)"
        R"("bufferViews":[{{"buffer":0,"byteLength":{0}}}],"accessors":[)"
        R"({{"componentType":5126,"type":"VEC3","count":25}},{{"componentType":5126,"type":"VEC3","count":25}},)"
        R"({{"componentType":5126,"type":"VEC2","count":25}},{{"componentType":5123,"type":"SCALAR","count":96}}],)"
        R"("meshes":[{{"primitives":[{{"indices":3,"attributes":{{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2}},)"
        R"("extensions":{{"KHR_draco_mesh_compression":{{"bufferView":0,)"
        R"("attributes":{{"POSITION":0,"TEXCOORD_0":1,"NORMAL":2}}}}}}}}]}}],"nodes":[{{"mesh":0}}]}})",
        base64_size(mesh), mesh);
  }

  /** @brief One buffer and one view of a file that uses EXT_meshopt_compression. */
  struct AU_LIFETIME(text) PackedView
  {
    StringView AU_IN(text) data{};
    u32 stride{0};
    u32 count{25};
    StringView AU_IN(text) how{R"("mode":"ATTRIBUTES")"};
  };

  auto packed_file(const PackedView &positions, const PackedView &indices) -> String
  {
    const std::array<PackedView, 4> all{
        positions, PackedView{PACKED_NORMALS_OCTAHEDRAL, 4, 25, R"("mode":"ATTRIBUTES","filter":"OCTAHEDRAL")"},
        PackedView{PACKED_UV, 8}, indices};
    String buffers;
    String views;
    for (u32 i = 0; i < all.size(); ++i)
    {
      const PackedView &view = all[i];
      const u64 size = base64_size(view.data);
      const StringView comma = i == 0 ? "" : ",";
      buffers.append(String::format(R"({}{{"byteLength":{},"uri":"data:application/octet-stream;base64,{}"}})", comma,
                                    size, view.data));
      views.append(String::format(
          R"({}{{"buffer":4,"byteLength":{}{},"extensions":{{"EXT_meshopt_compression":{{"buffer":{},"byteLength":{},)"
          R"("byteStride":{},"count":{},{}}}}}}})",
          comma, u64{view.stride} * view.count, i == 3 ? String() : String::format(",\"byteStride\":{}", view.stride),
          i, size, view.stride, view.count, view.how));
    }
    return String::format(
        R"({{"asset":{{"version":"2.0"}},"extensionsRequired":["EXT_meshopt_compression"],"buffers":[{},)"
        R"({{"byteLength":2000,"extensions":{{"EXT_meshopt_compression":{{"fallback":true}}}}}}],"bufferViews":[{}],)"
        R"("accessors":[{{"bufferView":0,"componentType":5126,"type":"VEC3","count":25}},)"
        R"({{"bufferView":1,"componentType":5120,"normalized":true,"type":"VEC3","count":25}},)"
        R"({{"bufferView":2,"componentType":5126,"type":"VEC2","count":25}},)"
        R"({{"bufferView":3,"componentType":{},"type":"SCALAR","count":96}}],"meshes":[{{"primitives":[)"
        R"({{"indices":3,"attributes":{{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2}}}}]}}],"nodes":[{{"mesh":0}}]}})",
        buffers, views, indices.stride == 2 ? 5123 : 5125);
  }

  /** @brief Whether a file has the grid, but for the rounding of its compression. */
  auto is_grid(const Outcome &out) -> bool
  {
    if (!out.scene.has_value() || out.scene->data().meshes.size() != 1)
      return false;
    const impaws::Mesh &mesh = out.scene->data().meshes[0];
    if (mesh.vertex_count != 25 || mesh.indices.count() != 96 || mesh.normals.size() != 25 || mesh.uv_sets.empty())
      return false;
    const auto close = [](f32 a, f32 b, f32 error) -> bool { return std::fabs(a - b) < error; };
    f32 area = 0;
    for (usize i = 0; i < 96; i += 3)
    {
      const iamath::vec3 a = mesh.positions[mesh.indices.at(i)];
      const iamath::vec3 b = mesh.positions[mesh.indices.at(i + 1)];
      const iamath::vec3 c = mesh.positions[mesh.indices.at(i + 2)];
      const f32 part = ((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y)) / 2;
      if (!close(part, 1.0f / 32, 0.001f))
        return false;
      area += part;
    }
    for (u32 i = 0; i < 25; ++i)
    {
      const iamath::vec3 p = mesh.positions[i];
      const iamath::vec3 n = mesh.normals[i];
      const f32 length = std::sqrt(p.x * p.x + p.y * p.y + 1);
      if (!close(p.z, p.x * p.y, 0.002f) || !close(mesh.uv_sets[0].uv[i].x, p.x, 0.002f) ||
          !close(mesh.uv_sets[0].uv[i].y, p.y, 0.002f) || !close(n.x, -p.y / length, 0.03f) ||
          !close(n.y, -p.x / length, 0.03f) || !close(n.z, 1 / length, 0.03f))
        return false;
    }
    return close(area, 1, 0.002f);
  }

  /** @brief Reads @p text again and again, each time with one other letter in @p data, which is a part of it. */
  auto survives_damage(const String &text, StringView data) -> bool
  {
    const usize start = StringView(text).find(data);
    if (start == StringView::npos)
      return false;
    impaws::ImportOptions options;
    options.limits.max_arena_bytes = u64{64} << 20;
    usize read = 0;
    for (usize i = 0; i + 4 < data.size(); ++i)
      for (const char letter : {'A', '/', 'g'})
      {
        String damaged(StringView(text).substr(0, start + i));
        damaged.push_back(letter);
        damaged.append(StringView(text).substr(start + i + 1));
        read += import_text(damaged, options).scene.has_value() ? 1 : 0;
      }
    return read < data.size() * 3; // What matters is that this is reached.
  }

  struct GltfBlock final : test::Block
  {
    [[nodiscard]] auto get_name() const -> const char * override
    {
      return "impaws::gltf";
    }

    auto hierarchy() -> bool
    {
      String rest(SQUARE_VIEWS);
      rest.append(R"(,"meshes":[{"primitives":[{"mode":5,"indices":1,"attributes":{"POSITION":0}}]}],)"
                  R"("nodes":[{"name":"leaf","mesh":0,"translation":[1,0,0]},)"
                  R"({"name":"r\u00e9\"x","children":[2,0],"rotation":[0,0,0.70710678,0.70710678],"scale":[2,2,2],)"
                  R"("translation":[0,0,5],"extras":{"a":1}},{"mesh":0},{"name":"elsewhere"}],)"
                  R"("scenes":[{"nodes":[3]},{"nodes":[1]}],"scene":1)");
      const Outcome out = import_text(file(square(), rest));
      if (!check(out.scene.has_value(), "it is read"))
        return false;
      const impaws::SceneData &scene = out.scene->data();
      bool ok = check_eq(scene.nodes.size(), usize{3}, "only the nodes of the default scene");
      ok &= check_eq(scene.nodes[0].name, StringView("r\xC3\xA9\"x"), "escapes in a name");
      ok &= check(scene.nodes[2].parent == 0 && scene.nodes[2].name == "leaf", "parents come first");
      // Scaled by 2, turned by 90 degrees around z, and moved: (1, 0, 0) ends at (0, 2, 5).
      ok &= check(near(origin_of(scene.nodes[2].world_matrix), 0, 2, 5), "the place in the world");
      ok &= check_eq(scene.meshes.size(), usize{1}, "two nodes share a mesh");
      ok &= check_eq(scene.materials.size(), usize{1}, "the default material");
      const impaws::MetaRange meta = scene.nodes[0].metadata;
      ok &= check(meta.count == 1 && scene.metadata[meta.begin].string == "{\"a\":1}", "extras are kept");
      const impaws::IndexStream &indices = scene.meshes[0].indices;
      ok &= check(indices.count() == 6 && indices.at(3) == 1 && indices.at(4) == 3 && indices.at(5) == 2,
                  "a strip becomes triangles that face the same way");

      impaws::ImportOptions first;
      first.scene_index = 0;
      const Outcome other = import_text(file(square(), rest), first);
      ok &= check(other.scene.has_value() && other.scene->data().nodes[0].name == "elsewhere", "another scene");
      first.scene_index = 2;
      ok &= check(import_text(file(square(), rest), first).status == impaws::Status::InvalidArgument, "no such scene");
      return ok;
    }

    auto matrices() -> bool
    {
      const Outcome out = import_text(
          R"({"asset":{"version":"2.0"},"nodes":[{"matrix":[0,2,0,0,-3,0,0,0,0,0,4,0,7,8,9,1]},)"
          R"({"matrix":[-1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1]},{"matrix":[1,0,0,0,1,1,0,0,0,0,1,0,0,0,0,1]},)"
          R"({"matrix":[0,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1]},{"rotation":[0,0,0,0]},{"rotation":[0,0,0,2]}]})");
      if (!check(out.scene.has_value(), "without a scene, all nodes are roots"))
        return false;
      const impaws::SceneData &scene = out.scene->data();
      const impaws::Node &turned = scene.nodes[0];
      bool ok = check(near(turned.scale, 2, 3, 4) && near(turned.translation, 7, 8, 9), "scale and translation");
      ok &= check(near(turned.rotation.z, 0.70710678f) && near(turned.rotation.w, 0.70710678f), "90 degrees around z");
      ok &= check(near(scene.nodes[1].scale, -1, 1, 1) && near(std::fabs(scene.nodes[1].rotation.w), 1), "a mirror");
      ok &= check(scene.nodes[1].flags == impaws::NodeFlags::None, "which is not shear");
      ok &= check(scene.nodes[2].flags == impaws::NodeFlags::NonTrs, "shear");
      ok &= check(scene.nodes[3].flags == impaws::NodeFlags::NonTrs, "a flat matrix");
      ok &= check(near(scene.nodes[4].rotation.w, 1) && near(scene.nodes[5].rotation.w, 1), "rotations get length 1");
      return ok;
    }

    auto skins() -> bool
    {
      // The joints are listed as child, root. Both matrices move, by 1 and by 2.
      Data data;
      data.floats({0, 0, 0, 1, 0, 0, 0, 1, 0});
      for (const u32 joint : {0u, 1u, 0u, 0u, 1u, 0u, 0u, 9u, 0u, 0u, 0u, 0u})
        data.u(joint, 1);
      data.floats({3, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0});
      for (const f32 x : {1.0f, 2.0f})
        data.floats({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, 0, 0, 1});
      const String text = file(
          data, R"("bufferViews":[{"buffer":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":12},)"
                R"({"buffer":0,"byteOffset":48,"byteLength":48},{"buffer":0,"byteOffset":96,"byteLength":128}],)"
                R"("accessors":[{"bufferView":0,"componentType":5126,"type":"VEC3","count":3},)"
                R"({"bufferView":1,"componentType":5121,"type":"VEC4","count":3},)"
                R"({"bufferView":2,"componentType":5126,"type":"VEC4","count":3},)"
                R"({"bufferView":3,"componentType":5126,"type":"MAT4","count":2}],)"
                R"("meshes":[{"primitives":[{"attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2}}]}],)"
                R"("skins":[{"joints":[2,1],"inverseBindMatrices":3}],)"
                R"("nodes":[{"mesh":0,"skin":0},{"children":[3]},{},{"children":[2]}],"scenes":[{"nodes":[0,1]}])");
      const Outcome out = import_text(text);
      if (!check(out.scene.has_value(), "a skin"))
        return false;
      const impaws::SceneData &scene = out.scene->data();
      const impaws::Skeleton &skeleton = scene.skeletons[0];
      bool ok = check(skeleton.joint_nodes[0] == 1 && skeleton.joint_nodes[1] == 3, "the root comes first");
      ok &= check(skeleton.joint_parents[0] == impaws::INVALID_INDEX && skeleton.joint_parents[1] == 0,
                  "the parent is found through a node that is no joint");
      ok &= check_eq(skeleton.root_node, 1u, "the root");
      ok &= check(near(origin_of(skeleton.inverse_bind[0]).x, 2), "the matrices follow their joints");
      const impaws::SkinInfluences &skin = scene.meshes[0].skin[0];
      ok &= check(skin.joints[0].x == 1 && skin.joints[0].y == 0, "and so do the weights");
      ok &= check(near(skin.weights[0].x, 0.75f) && near(skin.weights[0].y, 0.25f), "which add up to 1");
      ok &= check(skin.joints[1].w == 0, "a joint without weight does not have to exist");
      ok &= check(near(skin.weights[2].x, 1) && out.warnings == 1, "a vertex without weights");
      return ok;
    }

    auto animations() -> bool
    {
      Data data;
      data.floats({0, 1, 1, 2});
      data.floats({0, 0, 0, 1, 0, 0, 0, -2, 0, 0, 1, 0, 0, 0, 0, 1});
      const String text =
          file(data, R"("bufferViews":[{"buffer":0,"byteLength":16},{"buffer":0,"byteOffset":16,"byteLength":64}],)"
                     R"("accessors":[{"bufferView":0,"componentType":5126,"type":"SCALAR","count":4},)"
                     R"({"bufferView":1,"componentType":5126,"type":"VEC4","count":4}],"nodes":[{},{}],)"
                     R"("scenes":[{"nodes":[1]}],"animations":[{"name":"spin","samplers":[{"input":0,"output":1}],)"
                     R"("channels":[{"sampler":0,"target":{"node":1,"path":"rotation"}},)"
                     R"({"sampler":0,"target":{"node":0,"path":"rotation"}}]}])");
      const Outcome out = import_text(text);
      if (!check(out.scene.has_value(), "an animation"))
        return false;
      const impaws::AnimationClip &clip = out.scene->data().clips[0];
      bool ok = check(clip.channels.size() == 1 && clip.channels[0].node == 0, "only of nodes in the scene");
      const impaws::Channel &channel = clip.channels[0];
      ok &= check(near(clip.duration, 2) && channel.times.size() == 3, "a second key at the same time is left out");
      ok &= check(near(channel.values[7], 1), "length 1, and the shorter way round");
      ok &= check(channel.interpolation == impaws::Interpolation::Linear && channel.width == 4, "its kind");
      return ok;
    }

    auto sparse() -> bool
    {
      Data data = square();
      data.u(2, 1);
      data.u(0, 3);
      data.floats({5, 6, 7});
      const auto with = [&data](StringView count) -> String {
        return file(data, String::format(
                              R"("bufferViews":[{{"buffer":0,"byteLength":48}},{{"buffer":0,"byteOffset":56,)"
                              R"("byteLength":1}},{{"buffer":0,"byteOffset":60,"byteLength":12}}],"accessors":)"
                              R"([{{"bufferView":0,"componentType":5126,"type":"VEC3","count":{},"sparse":{{"count":1,)"
                              R"("indices":{{"bufferView":1,"componentType":5121}},"values":{{"bufferView":2}}}}}}],)"
                              R"("meshes":[{{"primitives":[{{"mode":0,"attributes":{{"POSITION":0}}}}]}}],)"
                              R"("nodes":[{{"mesh":0}}])",
                              count));
      };
      const Outcome out = import_text(with("4"));
      bool ok =
          check(out.scene.has_value() && near(out.scene->data().meshes[0].positions[2], 5, 6, 7), "one is replaced");
      ok &=
          check(out.scene.has_value() && near(out.scene->data().meshes[0].positions[1], 1, 0, 0), "the others are not");
      ok &= check(import_text(with("2")).status == impaws::Status::ParseError, "an element that is not there");
      return ok;
    }

    auto materials() -> bool
    {
      const Outcome out = import_text(
          R"({"asset":{"version":"2.0"},"extensionsUsed":["KHR_materials_ior","ACME_magic"],)"
          R"("images":[{"uri":"my%20wood.png"},{"uri":"..%2Fsecret.png"},{"uri":"data:image/png;base64,iVBORw0KGgo="}],)"
          R"("samplers":[{"wrapS":33071,"wrapT":-7,"minFilter":9728,"magFilter":99999999}],"textures":[{"source":2,"sampler":0},{"source":0}],)"
          R"("materials":[{"name":"m","alphaMode":"MASK","alphaCutoff":0.25,"doubleSided":true,)"
          R"("pbrMetallicRoughness":{"baseColorFactor":[1,0.5,0,1],"metallicFactor":0,"baseColorTexture":{"index":1,)"
          R"("texCoord":1,"extensions":{"KHR_texture_transform":{"scale":[2,3]}}}},"normalTexture":{"index":0,)"
          R"("scale":0.5},"extensions":{"KHR_materials_ior":{"ior":1.33}}}]})");
      if (!check(out.scene.has_value(), "materials alone"))
        return false;
      const impaws::SceneData &scene = out.scene->data();
      const impaws::Material &m = scene.materials[0];
      bool ok = check(m.alpha_mode == impaws::AlphaMode::Mask && near(m.alpha_cutoff, 0.25f), "alpha");
      ok &= check(near(m.base_color_factor.y, 0.5f) && near(m.metallic_factor, 0) && near(m.roughness_factor, 1),
                  "factors, and what they are if the file has none");
      ok &= check(m.base_color_texture.texture == 1 && m.base_color_texture.uv_set == 1 &&
                      near(m.base_color_texture.transform.scale.y, 3),
                  "a texture");
      ok &= check(near(m.normal_texture.scale, 0.5f) && near(m.ior, 1.33f), "scale and ior");
      ok &= check(has_flag(m.extensions, impaws::MaterialExtensions::Ior) &&
                      has_flag(m.flags, impaws::MaterialFlags::DoubleSided),
                  "flags");
      ok &= check_eq(scene.images[0].uri, StringView("my wood.png"), "a path with a space");
      ok &= check(scene.images[1].uri.empty(), "a path that leads out is not in the scene");
      ok &= check(scene.images[2].encoding == impaws::ImageEncoding::Png && scene.images[2].bytes.size() == 8,
                  "an image in the file");
      const impaws::Sampler &sampler = scene.textures[0].sampler;
      ok &= check(sampler.wrap_u == impaws::Wrap::ClampToEdge && sampler.min_filter == impaws::Filter::Nearest &&
                      sampler.mipmap_mode == impaws::MipmapMode::None,
                  "a sampler");
      ok &= check(sampler.wrap_v == impaws::Wrap::Repeat && sampler.mag_filter == impaws::Filter::Linear,
                  "numbers that mean nothing are left out");
      ok &= check_eq(out.warnings, usize{2}, "the path, and the extension that is not known");
      return ok;
    }

    auto binary() -> bool
    {
      String json(R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":56}],)");
      json.append(SQUARE_VIEWS);
      json.append(R"(,"meshes":[{"primitives":[{"mode":3,"indices":1,"attributes":{"POSITION":0}}]}],)"
                  R"("nodes":[{"mesh":0}]})");
      while (json.size() % 4 != 0)
        json.push_back(' ');
      const Data data = square();
      Data glb;
      glb.u(0x46546C67, 4);
      glb.u(2, 4);
      glb.u(static_cast<u32>(28 + json.size() + data.bytes().size()), 4);
      glb.u(static_cast<u32>(json.size()), 4);
      glb.u(0x4E4F534A, 4);
      for (const char c : json)
        glb.u(static_cast<u8>(c), 1);
      glb.u(static_cast<u32>(data.bytes().size()), 4);
      glb.u(0x004E4942, 4);
      for (const u8 byte : data.bytes())
        glb.u(byte, 1);
      const auto scene = impaws::Scene::parse(glb.bytes(), "");
      if (!check(scene.is_ok(), "a .glb file, found by its first bytes"))
        return false;
      const impaws::Mesh &mesh = scene->data().meshes[0];
      bool ok = check(mesh.primitive == impaws::Primitive::Lines && mesh.indices.count() == 6, "three lines");
      ok &= check(scene->data().info.source_format == impaws::Format::Glb, "its format");

      // Every shorter file has to end with an error.
      Vec<u8> part;
      for (const u8 byte : glb.bytes())
      {
        if (!part.empty() && impaws::Scene::parse(part, "glb").is_ok())
          ok = check(false, "a file that is cut off was read");
        part.push_back(byte);
      }
      return ok;
    }

    auto hostile_numbers() -> bool
    {
      const auto with = [](StringView view, StringView accessor) -> impaws::Status {
        return import_text(
                   file(square(), String::format(R"("bufferViews":[{{"buffer":0,{}}}],"accessors":)"
                                                 R"([{{"bufferView":0,"componentType":5126,"type":"VEC3",{}}}],)"
                                                 R"("meshes":[{{"primitives":[{{"mode":0,"attributes":)"
                                                 R"({{"POSITION":0}}}}]}}],"nodes":[{{"mesh":0}}])",
                                                 view, accessor)))
            .status;
      };
      const impaws::Status parse = impaws::Status::ParseError;
      bool ok = check(with(R"("byteLength":48)", R"("count":4)") == impaws::Status::Ok, "the file without an attack");
      ok &= check(with(R"("byteLength":48)", R"("count":5)") == parse, "one element too many");
      ok &= check(with(R"("byteLength":57)", R"("count":4)") == parse, "a view that is too long");
      ok &= check(with(R"("byteLength":48,"byteOffset":16)", R"("count":2)") == parse, "a view that starts too late");
      ok &= check(with(R"("byteLength":48,"byteOffset":9223372036854775807)", R"("count":1)") == parse, "far too late");
      ok &= check(with(R"("byteLength":48)", R"("count":1,"byteOffset":9223372036854775807)") == parse,
                  "an accessor that starts far too late");
      // 4 * 2^62 is 0 in 64 bits, so a check that multiplies would let these through.
      ok &= check(with(R"("byteLength":48,"byteStride":4611686018427387904)", R"("count":5)") == parse,
                  "a stride that overflows");
      ok &= check(with(R"("byteLength":48,"byteStride":16)", R"("count":1152921504606846977)") ==
                      impaws::Status::LimitExceeded,
                  "a count that overflows");
      ok &= check(with(R"("byteLength":48)", R"("count":-1)") == impaws::Status::Ok, "a negative count is none");
      return ok;
    }

    auto broken() -> bool
    {
      const auto with = [](StringView rest) -> impaws::Status {
        return import_text(String::format(R"({{"asset":{{"version":"2.0"}},{}}})", rest)).status;
      };
      const impaws::Status parse = impaws::Status::ParseError;
      bool ok = check(with(R"("nodes":[{"children":[0]}],"scenes":[{"nodes":[0]}])") == parse, "its own child");
      ok &= check(with(R"("nodes":[{"children":[1]},{"children":[0]}])") == impaws::Status::Ok,
                  "a circle that no scene has is no part of it");
      ok &= check(with(R"("nodes":[{"children":[1]},{}],"scenes":[{"nodes":[0,0]}])") == parse, "the same root twice");
      ok &= check(with(R"("nodes":[{"mesh":0}])") == parse, "a mesh that is not there");
      ok &= check(with(R"("nodes":[{"translation":[1e39,0,0]}])") == impaws::Status::ValidationFailed, "infinity");
      ok &= check(with(R"("nodes":[{"scale":[1e30,1,1],"children":[1]},{"scale":[1e30,1,1]}])") ==
                      impaws::Status::ValidationFailed,
                  "infinity from two numbers that are finite");
      ok &= check(with(R"("extensionsRequired":["KHR_xmp_json_ld"])") == impaws::Status::Unsupported,
                  "an extension that the file can't do without");
      ok &= check(import_text(R"({"asset":{"version":"1.0"},"nodes":[]})").status == impaws::Status::Unsupported,
                  "glTF 1");
      ok &= check(import_text("{\"asset\":{\"version\":").status == parse, "half a file");
      String missing(R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":56,"uri":"a.bin"}],)");
      missing.append(SQUARE_VIEWS);
      ok &= check(import_text(String::format("{}}}", missing)).scene.has_value(), "a missing buffer that nothing uses");
      missing.append(R"(,"meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],"nodes":[{"mesh":0}]})");
      ok &= check(import_text(missing).status == impaws::Status::IoError, "a missing buffer");

      String deep(R"("nodes":[{})");
      for (u32 i = 0; i < 1100; ++i)
        deep.append(String::format(R"(,{{"children":[{}]}})", i));
      deep.append("]");
      ok &= check(with(deep) == impaws::Status::LimitExceeded, "nodes that are too deep");
      return ok;
    }

    auto draco() -> bool
    {
      bool ok = check(is_grid(import_text(draco_file(DRACO_SEQUENTIAL))), "one triangle after the other");
      ok &= check(is_grid(import_text(draco_file(DRACO_STANDARD))), "edgebreaker");
      ok &= check(is_grid(import_text(draco_file(DRACO_VALENCE))), "edgebreaker with the number of neighbours");
      ok &= check(import_text(draco_file("RFJBQ08CAgE=")).status == impaws::Status::ParseError, "half a mesh");
      ok &= check(import_text(draco_file("RFJBQ08BAgEBAAAA")).status == impaws::Status::Unsupported, "an old version");
      impaws::ImportOptions small;
      small.limits.max_arena_bytes = 1000;
      ok &= check(import_text(draco_file(DRACO_STANDARD), small).status == impaws::Status::LimitExceeded, "a limit");
      return ok;
    }

    auto meshopt() -> bool
    {
      const PackedView triangles{PACKED_TRIANGLES, 4, 96, R"("mode":"TRIANGLES")"};
      const PackedView positions{PACKED_POSITIONS, 12};
      bool ok = check(is_grid(import_text(packed_file(positions, triangles))), "triangles");
      ok &= check(is_grid(import_text(packed_file(PackedView{PACKED_POSITIONS_V1, 12}, triangles))), "version 1");
      ok &= check(is_grid(import_text(packed_file(
                      PackedView{PACKED_POSITIONS_EXPONENTIAL, 12, 25, R"("mode":"ATTRIBUTES","filter":"EXPONENTIAL")"},
                      PackedView{PACKED_INDICES, 2, 96, R"("mode":"INDICES")"}))),
                  "a filter, and indices of 2 bytes");
      const auto status = [&triangles](const PackedView &view) -> impaws::Status {
        return import_text(packed_file(view, triangles)).status;
      };
      const impaws::Status parse = impaws::Status::ParseError;
      ok &= check(status(PackedView{PACKED_POSITIONS, 13}) == parse, "a size that can't be");
      ok &= check(status(PackedView{PACKED_POSITIONS, 12, 24}) == parse, "too few elements");
      ok &= check(status(PackedView{PACKED_POSITIONS, 12, 4000000000u}) != impaws::Status::Ok, "too many of them");
      ok &= check(status(PackedView{PACKED_POSITIONS, 12, 25, R"("mode":"ATTRIBUTES","filter":"QUATERNION")"}) == parse,
                  "a filter for something else");
      ok &= check(status(PackedView{PACKED_POSITIONS, 12, 25, R"("mode":"OTHER")"}) == parse, "an unknown mode");
      return ok;
    }

    auto damaged_compression() -> bool
    {
      bool ok = check(survives_damage(draco_file(DRACO_SEQUENTIAL), DRACO_SEQUENTIAL), "sequential");
      ok &= check(survives_damage(draco_file(DRACO_STANDARD), DRACO_STANDARD), "edgebreaker");
      ok &= check(survives_damage(draco_file(DRACO_VALENCE), DRACO_VALENCE), "edgebreaker with neighbours");
      const PackedView positions{PACKED_POSITIONS, 12};
      const PackedView triangles{PACKED_TRIANGLES, 4, 96, R"("mode":"TRIANGLES")"};
      const String text = packed_file(positions, triangles);
      ok &= check(survives_damage(text, PACKED_POSITIONS), "meshopt attributes");
      ok &= check(survives_damage(text, PACKED_TRIANGLES), "meshopt triangles");
      return ok;
    }

    auto real_files() -> bool
    {
      const auto box = impaws::Scene::load(IMPAWS_MODELS "/Box.glb");
      bool ok = check(box.is_ok(), "Khronos' box");
      if (box.is_ok())
      {
        const impaws::Mesh &mesh = box->data().meshes[0];
        ok &= check(mesh.vertex_count == 24 && mesh.indices.count() == 36, "its size");
        ok &=
            check(near(mesh.bounds.min, -0.5f, -0.5f, -0.5f) && near(mesh.bounds.max, 0.5f, 0.5f, 0.5f), "its bounds");
      }
      // Only its .gltf file is there, so all that is missing has to give an error and not a crash.
      ok &= check(impaws::Scene::load(IMPAWS_MODELS "/WaterBottle.gltf").is_err(), "a model without its buffer");
      return ok;
    }

    auto declare_tests() -> void override
    {
      add_test("hierarchy", [this]() -> bool { return hierarchy(); });
      add_test("matrices", [this]() -> bool { return matrices(); });
      add_test("skins", [this]() -> bool { return skins(); });
      add_test("animations", [this]() -> bool { return animations(); });
      add_test("sparse", [this]() -> bool { return sparse(); });
      add_test("materials", [this]() -> bool { return materials(); });
      add_test("binary", [this]() -> bool { return binary(); });
      add_test("hostile_numbers", [this]() -> bool { return hostile_numbers(); });
      add_test("broken", [this]() -> bool { return broken(); });
      add_test("draco", [this]() -> bool { return draco(); });
      add_test("meshopt", [this]() -> bool { return meshopt(); });
      add_test("damaged_compression", [this]() -> bool { return damaged_compression(); });
      add_test("real_files", [this]() -> bool { return real_files(); });
    }
  };

  // SAFETY: only adds to a list that is made when it is first used, so the order of globals does not matter.
  AU_UNSAFE const test::AutoRegister<GltfBlock> _registered;
} // namespace

// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

#include <auxid/macros.hpp>

#include <cmath>
#include <filesystem>
#include <system_error>
#include <utility>

import auxid;
import auxid.test;
import impaws;

using namespace au;

namespace
{
  // Has files in memory, and remembers what it was asked for.
  class Files final : public impaws::Host
  {
public:
    auto add(StringView path, StringView text) -> void
    {
      m_files.insert_or_assign(String(path), String(text));
    }

    [[nodiscard]] auto read_file(StringView path, u64 max_bytes) -> Result<Option<Vec<u8>>> override
    {
      m_asked.push_back(String(path));
      const auto text = m_files.get(path);
      if (!text)
        return Option<Vec<u8>>();
      if (text->get().size() > max_bytes)
        return fail("too large");
      Vec<u8> bytes;
      for (const char c : text->get())
        bytes.push_back(static_cast<u8>(c));
      return Option<Vec<u8>>(std::move(bytes));
    }

    [[nodiscard]] auto asked() const -> const Vec<String> &
    {
      return m_asked;
    }

private:
    HashMap<String, String> m_files{};
    Vec<String> m_asked{};
  };

  struct Outcome
  {
    Option<impaws::Scene> scene{};
    impaws::Status status{impaws::Status::Ok};
    u32 line{0};
    Vec<String> warnings{};
  };

  auto outcome_of(Result<impaws::Scene> result, const impaws::Report &report) -> Outcome
  {
    Outcome out;
    if (result.is_ok())
      out.scene = std::move(*result);
    else
      out.status = result.unwrap_err().status();
    for (const impaws::ReportEntry &entry : report.entries())
    {
      if (entry.severity == impaws::Severity::Warning)
        out.warnings.push_back(entry.message.clone());
      else
        out.line = entry.location.line;
    }
    return out;
  }

  auto import_text(StringView text, Files &files, const impaws::ImportOptions &options = {}) -> Outcome
  {
    const String copy(text);
    impaws::Report report;
    auto result = impaws::Scene::parse(copy.as_bytes(), "obj", options, report, files);
    return outcome_of(std::move(result), report);
  }

  auto import_text(StringView text) -> Outcome
  {
    Files files;
    return import_text(text, files);
  }

  auto import_path(StringView path) -> Outcome
  {
    impaws::Report report;
    impaws::Host host;
    auto result = impaws::Scene::load(path, {}, report, host);
    return outcome_of(std::move(result), report);
  }

  auto near(f32 a, f32 b) -> bool
  {
    return std::fabs(a - b) < 1e-5f;
  }

  // An empty directory, which goes away with everything in it.
  AU_TRUSTED("std::filesystem's functions that take an error_code, on names that it makes itself")

  auto make_directory(StringView name) -> String
  {
    std::error_code error;
    const auto path = std::filesystem::temp_directory_path(error) / filesystem::make_path(name);
    std::filesystem::remove_all(path, error);
    std::filesystem::create_directories(path / "model", error);
    return String(path.string().c_str());
  }

  AU_TRUSTED("std::filesystem's functions that take an error_code")

  auto remove_directory(StringView path) -> void
  {
    std::error_code error;
    std::filesystem::remove_all(filesystem::make_path(path), error);
  }

  AU_TRUSTED("std::filesystem's functions that take an error_code")

  auto make_link(StringView from, StringView to) -> bool
  {
    std::error_code error;
    std::filesystem::create_symlink(filesystem::make_path(to), filesystem::make_path(from), error);
    return !error;
  }

  auto path_in(StringView directory, StringView name) -> String
  {
    return String::format("{}/{}", directory, name);
  }

  constexpr StringView CORNERS = "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\n";

  struct ObjBlock final : test::Block
  {
    [[nodiscard]] auto get_name() const -> const char * override
    {
      return "impaws::obj";
    }

    auto geometry() -> bool
    {
      String text("# a square\r\n");
      text.append(CORNERS);
      text.append("vt 0 0\nvt 1 0.25\nvn 0 0 2\no Square\nf 1/1/1 2/2/1 \\\n 3/1/1 -1/-1/-1\ns off\n");
      const Outcome out = import_text(text);
      if (!check(out.scene.has_value(), "a square is read"))
        return false;
      const impaws::SceneData &scene = out.scene->data();
      bool ok = check_eq(scene.nodes[0].name, StringView("Square"), "the name of the object");
      const impaws::Mesh &mesh = scene.meshes[0];
      ok &= check_eq(mesh.vertex_count, 4u, "corners of two triangles are shared");
      ok &= check_eq(mesh.indices.count(), usize{6}, "two triangles");
      ok &= check(near(mesh.normals[0].z, 1.0f), "normals have length 1");
      ok &= check(near(mesh.uv_sets[0].uv[0].y, 1.0f) && near(mesh.uv_sets[0].uv[1].y, 0.75f), "v goes down");
      ok &= check(out.warnings.empty(), "nothing to warn about");
      return ok;
    }

    auto seams() -> bool
    {
      // The same position with two texture coordinates has to be two vertices.
      String text(CORNERS);
      text.append("vt 0 0\nvt 1 1\nf 1/1 2/1 3/1\nf 1/2 3/2 4/2\n");
      const Outcome out = import_text(text);
      return check(out.scene.has_value(), "a seam") &&
             check_eq(out.scene->data().meshes[0].vertex_count, 6u, "two corners twice");
    }

    auto splits() -> bool
    {
      String text(CORNERS);
      text.append("o A\nusemtl red\nf 1 2 3\nusemtl blue\nf 1 3 4\no B\nusemtl red\nf 1 2 4\nl 1 2 3\no A\nf 2 3 4\n");
      const Outcome out = import_text(text);
      if (!check(out.scene.has_value(), "objects and materials"))
        return false;
      const impaws::SceneData &scene = out.scene->data();
      bool ok = check_eq(scene.nodes.size(), usize{2}, "one node for each object, also if it comes twice");
      ok &= check_eq(scene.meshes.size(), usize{4}, "a mesh for each material and kind");
      ok &= check_eq(scene.nodes[0].meshes.size(), usize{2}, "A is red and blue");
      ok &= check_eq(scene.meshes[0].indices.count(), usize{6}, "the last triangle goes to red again");
      ok &= check_eq(scene.materials.size(), usize{2}, "two materials");
      ok &= check_eq(scene.materials[1].name, StringView("blue"), "their names");
      ok &= check_eq(out.warnings.size(), usize{2}, "no file has these materials");
      const impaws::Mesh &lines = scene.meshes[3];
      ok &= check(lines.primitive == impaws::Primitive::Lines && lines.indices.count() == 4, "two lines");
      return ok;
    }

    auto points() -> bool
    {
      const Outcome out = import_text("v 0 0 0 1 0.5 0\nv 1 2 3\n");
      if (!check(out.scene.has_value(), "only vertices"))
        return false;
      const impaws::Mesh &mesh = out.scene->data().meshes[0];
      return check(mesh.primitive == impaws::Primitive::Points && mesh.vertex_count == 2, "are points") &&
             check(near(mesh.color_sets[0].rgba[0].y, 0.5f) && near(mesh.color_sets[0].rgba[1].y, 1.0f),
                   "a vertex without a colour is white");
    }

    auto materials() -> bool
    {
      Files files;
      files.add("lib/a.mtl",
                "Kd 1 1 1\nnewmtl paint\nKd 0.5 0.25 1\nKs 1 1 1\nNs 98\nd 0.5\nNi 1.4\n"
                "map_Kd -s 2 4 -o 0.5 0.25 1 -clamp on ..\\tex\\my wood.PNG\nnorm n.png\nmap_Ke my wood.png\n");
      String text("mtllib lib/a.mtl\nusemtl paint\n");
      text.append(CORNERS);
      text.append("f 1 2 3\n");
      const Outcome out = import_text(text, files);
      if (!check(out.scene.has_value(), "a material file"))
        return false;
      const impaws::SceneData &scene = out.scene->data();
      const impaws::Material &m = scene.materials[0];
      bool ok = check_eq(scene.materials.size(), usize{1}, "one material");
      ok &= check(near(m.base_color_factor.x, 0.5f) && near(m.base_color_factor.w, 0.5f), "Kd and d");
      // sqrt(2 / (98 + 2)) = 0.141421.
      ok &= check(near(m.roughness_factor, 0.141421f) && near(m.metallic_factor, 0.0f), "Ns becomes roughness");
      ok &= check(near(m.ior, 1.4f) && m.alpha_mode == impaws::AlphaMode::Blend, "Ni, and blending");
      ok &= check(impaws::has_flag(m.extensions, impaws::MaterialExtensions::Legacy) && near(m.legacy.shininess, 98.0f),
                  "the values of the file are kept");
      ok &= check_eq(scene.images.size(), usize{3}, "three images");
      ok &= check_eq(scene.images[0].uri, StringView("tex/my wood.PNG"), "a path relative to the model, with a space");
      ok &= check(scene.images[0].encoding == impaws::ImageEncoding::Png, "PNG");
      ok &= check(scene.textures[m.base_color_texture.texture].sampler.wrap_u == impaws::Wrap::ClampToEdge, "-clamp");
      // v = 0.3 from the bottom is 0.7 from the top. OBJ gives 0.3 * 4 + 0.25 = 1.45, so -0.45 from the top.
      const impaws::TextureTransform &t = m.base_color_texture.transform;
      ok &= check(near(0.7f * t.scale.y + t.offset.y, -0.45f) && near(t.offset.x, 0.5f), "-s and -o, turned over");
      ok &= check(near(m.emissive_factor.x, 1.0f), "a glowing texture without Ke is not black");
      ok &= check_eq(out.warnings.size(), usize{1}, "a line before the first material");
      return ok;
    }

    auto hostile_paths() -> bool
    {
      Files files;
      files.add("ok.mtl", "newmtl m\nmap_Kd ../../etc/passwd\nmap_Ks C:/x.png\nmap_Ka http://x/y.png\nmap_Kn "
                          "\\\\server\\x.png\n");
      String text("mtllib ../a.mtl\nmtllib /etc/passwd\nmtllib a/../../b.mtl\nmtllib ok.mtl\nusemtl m\n");
      text.append(CORNERS);
      text.append("f 1 2 3\n");
      const Outcome out = import_text(text, files);
      if (!check(out.scene.has_value(), "the rest of the model is still read"))
        return false;
      bool ok = check(files.asked().size() == 1 && files.asked()[0] == "ok.mtl", "the host is only asked for one file");
      ok &= check(out.scene->data().images.empty(), "no texture outside gets into the scene");
      ok &= check_eq(out.warnings.size(), usize{7}, "a warning for each");

      impaws::ImportOptions alone;
      alone.flags = impaws::ImportFlags::NoExternalFiles;
      Files unused;
      ok &= check(import_text(text, unused, alone).scene.has_value() && unused.asked().empty(), "NoExternalFiles");
      impaws::ImportOptions none;
      none.limits.max_external_files = 0;
      ok &= check(import_text(text, unused, none).scene.has_value() && unused.asked().empty(), "max_external_files");
      return ok;
    }

    auto files_on_disk() -> bool
    {
      const String root = make_directory("impaws-obj-tests");
      const auto write = [&root](StringView name, StringView text) -> bool {
        return filesystem::write_file(filesystem::make_path(path_in(root, name)), text).is_ok();
      };
      const StringView red = "newmtl m\nKd 1 0 0\n";
      String model("usemtl m\n");
      model.append(CORNERS);
      model.append("f 1 2 3\n");
      bool ok = check(write("secret.mtl", red) && write("model/near.mtl", red), "files for the test");
      ok &= check(write("model/good.obj", String::format("mtllib near.mtl\n{}", model)), "a model");
      ok &= check(write("model/bad.obj", String::format("mtllib link.mtl\n{}", model)), "another model");
      ok &= check(write("model/dir.obj", String::format("mtllib .\n{}", model)), "a third one");
      const String link = path_in(root, "model/link.mtl");
      const String secret = path_in(root, "secret.mtl");
      ok &= check(make_link(link, secret), "a link that leads out");

      const Outcome good = import_path(path_in(root, "model/good.obj"));
      ok &= check(good.scene.has_value() && near(good.scene->data().materials[0].base_color_factor.y, 0.0f) &&
                      good.warnings.empty(),
                  "a file next to the model is read");
      const Outcome bad = import_path(path_in(root, "model/bad.obj"));
      ok &= check(bad.scene.has_value() && near(bad.scene->data().materials[0].base_color_factor.y, 0.8f) &&
                      bad.warnings.size() == 2,
                  "a link does not lead out of the directory");
      ok &= check(import_path(path_in(root, "model/dir.obj")).scene.has_value(), "a directory is not a file");
      remove_directory(root);
      return ok;
    }

    auto broken() -> bool
    {
      const auto with = [](StringView line) -> Outcome {
        String text(CORNERS);
        text.append(line);
        return import_text(text);
      };
      bool ok = check(with("f 1 2 5\n").status == impaws::Status::ParseError, "a vertex that is not there");
      ok &= check_eq(with("f 1 2 5\n").line, 5u, "its line");
      ok &= check(with("f 0 1 2\n").status == impaws::Status::ParseError, "there is no vertex 0");
      ok &= check(with("f 1 2 -5\n").status == impaws::Status::ParseError, "too far back");
      ok &= check(with("f 1/1 2/1 3/1\n").status == impaws::Status::ParseError, "texture coordinates are not there");
      ok &= check(with("f 1 2 99999999999999999999\n").status == impaws::Status::ParseError, "a huge number");
      ok &= check(with("v 1 2\n").status == impaws::Status::ParseError, "two numbers");
      ok &= check(with("v 1 nan 2\nf 1 2 5\n").status == impaws::Status::ValidationFailed, "nan does not get out");
      const Outcome few = with("f 1 2\nf 1 2 3\ncurv 0 1\n");
      ok &= check(few.scene.has_value() && few.warnings.size() == 2, "a face of two, and a curve, are left out");
      const Outcome latin = with("usemtl caf\xE9\nf 1 2 3\n");
      ok &= check(latin.warnings.size() == 1 && StringView(latin.warnings[0]).contains("'caf\xEF\xBF\xBD'"),
                  "a message is UTF-8, whatever the file has");
      ok &= check(import_text("").status == impaws::Status::InvalidArgument, "an empty file");
      ok &= check(import_text("\\").scene.has_value(), "a line that goes on after the end");
      return ok;
    }

    auto declare_tests() -> void override
    {
      add_test("geometry", [this]() -> bool { return geometry(); });
      add_test("seams", [this]() -> bool { return seams(); });
      add_test("splits", [this]() -> bool { return splits(); });
      add_test("points", [this]() -> bool { return points(); });
      add_test("materials", [this]() -> bool { return materials(); });
      add_test("hostile_paths", [this]() -> bool { return hostile_paths(); });
      add_test("files_on_disk", [this]() -> bool { return files_on_disk(); });
      add_test("broken", [this]() -> bool { return broken(); });
    }
  };

  // SAFETY: only adds to a list that is made when it is first used, so the order of globals does not matter.
  AU_UNSAFE const test::AutoRegister<ObjBlock> _registered;
} // namespace

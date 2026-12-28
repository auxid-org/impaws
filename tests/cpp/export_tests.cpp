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
#include <cmath>
#include <filesystem>
#include <system_error>
#include <utility>

import auxid;
import auxid.test;
import iamath;
import impaws;

using namespace au;

namespace
{
  using impaws::ExportedFile;
  using impaws::ExportFlags;
  using impaws::ExportOptions;
  using impaws::Format;
  using impaws::Scene;

  // Everything that a node, a material and an animation can have. The data is made below.
  constexpr const char *RICH =
      R"({"asset":{"version":"2.0","copyright":"me \"and\" you"},"extras":{"a":[1,2]},"scene":0,"scenes":[{"nodes":[0,2]}],)"
      R"("extensionsUsed":["KHR_lights_punctual","KHR_materials_clearcoat","KHR_materials_unlit"],)"
      R"("extensions":{"KHR_lights_punctual":{"lights":[{"type":"spot","color":[1,0.5,0],"intensity":7,"range":3,)"
      R"("spot":{"innerConeAngle":0.25,"outerConeAngle":0.5}}]}},)"
      R"("nodes":[{"name":"root \u00e9\n","children":[1],"translation":[1,2,3],"extras":{"x":null}},)"
      R"({"mesh":0,"scale":[1,-1,2],"extensions":{"KHR_lights_punctual":{"light":0}}},)"
      R"({"camera":0,"matrix":[1,0,0,0,0.5,1,0,0,0,0,1,0,4,5,6,1]}],)"
      R"("cameras":[{"name":"c","type":"perspective","perspective":{"yfov":0.5,"znear":0.01}}],)"
      R"("materials":[{"name":"m","pbrMetallicRoughness":{"baseColorFactor":[0.1,0.2,0.3,0.4],"metallicFactor":0.7,)"
      R"("baseColorTexture":{"index":0}},"alphaMode":"MASK","alphaCutoff":0.3,"doubleSided":true,)"
      R"("extensions":{"KHR_materials_clearcoat":{"clearcoatFactor":0.6},"KHR_materials_unlit":{}}}],)"
      R"("textures":[{"source":0,"sampler":0}],"samplers":[{"magFilter":9728,"minFilter":9984,"wrapS":33071}],)"
      R"("images":[{"uri":"my%20images/a%23b.png"}],)"
      R"("meshes":[{"name":"mesh","weights":[0.5],"extras":{"targetNames":["smile"]},"primitives":[)"
      R"({"attributes":{"POSITION":0,"TEXCOORD_0":1},"material":0,"targets":[{"POSITION":0}]},)"
      R"({"attributes":{"POSITION":0},"mode":0,"targets":[{"POSITION":0}]}]}],)"
      R"("animations":[{"name":"clip","samplers":[{"input":2,"output":0},{"input":2,"output":2,"interpolation":"STEP"}],)"
      R"("channels":[{"sampler":0,"target":{"node":0,"path":"translation"}},{"sampler":1,"target":{"node":1,"path":"weights"}}]}],)"
      R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},)"
      R"({"bufferView":1,"componentType":5126,"count":3,"type":"VEC2"},)"
      R"({"bufferView":2,"componentType":5126,"count":3,"type":"SCALAR","min":[0],"max":[2]}],)"
      R"("bufferViews":[{"buffer":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":24},)"
      R"({"buffer":0,"byteOffset":60,"byteLength":12}],"buffers":[{"byteLength":72,"uri":"data:;base64,)"
      R"(AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAgD8AAABA"}]})";

  // Two joints that have nothing above them.
  constexpr const char *LOOSE_JOINTS =
      R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0,1,2]}],"nodes":[{"name":"a"},{"name":"b"},{"mesh":0,"skin":0}],)"
      R"("skins":[{"joints":[0,1]}],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2}}]}],)"
      R"("accessors":[{"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[0,0,0]},)"
      R"({"componentType":5121,"count":3,"type":"VEC4"},{"bufferView":0,"componentType":5126,"count":3,"type":"VEC4"}],)"
      R"("bufferViews":[{"buffer":0,"byteLength":48}],"buffers":[{"byteLength":48,"uri":"data:;base64,)"
      R"(AACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAA"}]})";

  // A square with colours, and a line.
  constexpr const char *SQUARE =
      "mtllib a.mtl\no my square\nusemtl red paint\nv 0 0 0 1 0 0\nv 2 0 0 0 1 0\nv 2 3 0 0 0 1\n"
      "v 0 3 0 1 1 1\nvt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nf 1/1 2/2 3/3 4/4\nusemtl other\nl 1 3\n";
  constexpr const char *PAINT = "newmtl red paint\nKd 1 0 0\nKs 0.5 0.5 0.5\nNs 20\nd 0.5\nNi 1.4\n"
                                "map_Kd -clamp on -s 2 3 -o 0.5 0.25 tex/red.png\nnorm -bm 0.5 n.png\n";

  /** @brief Gives a scene the files of a test. */
  class Files final : public impaws::Host
  {
public:
    auto add(StringView name, Vec<u8> bytes) -> void
    {
      m_files.insert_or_assign(String(name), std::move(bytes));
    }

    [[nodiscard]] auto read_file(StringView path, u64) -> Result<Option<Vec<u8>>> override
    {
      if (const auto known = m_files.get(String(path)))
        return Option<Vec<u8>>(Vec<u8>(known->get()));
      return Option<Vec<u8>>(nullopt);
    }

private:
    HashMap<String, Vec<u8>> m_files{};
  };

  auto bytes_of(StringView text) -> Vec<u8>
  {
    Vec<u8> out;
    for (const char c : text)
      out.push_back(static_cast<u8>(c));
    return out;
  }

  auto text_of(const Vec<u8> &bytes) -> String
  {
    String out;
    for (const u8 byte : bytes)
      out.push_back(static_cast<char>(byte));
    return out;
  }

  auto import_text(StringView text, StringView format, Files &files) -> Scene
  {
    impaws::Report report;
    auto scene = Scene::parse(bytes_of(text), format, {}, report, files);
    if (scene.is_err())
      panic("the model of a test cannot be imported");
    return std::move(scene).unwrap();
  }

  // Folders for the test, which go away with everything in them.
  AU_TRUSTED("std::filesystem's functions that take an error_code, on names that it makes itself")

  auto make_directories() -> String
  {
    std::error_code error;
    const auto root = std::filesystem::temp_directory_path(error) / filesystem::make_path("impaws-export-test");
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root / "from" / "my images", error);
    std::filesystem::create_directories(root / "to", error);
    return String(root.string().c_str());
  }

  AU_TRUSTED("std::filesystem's functions that take an error_code")

  auto remove_directories(StringView path) -> void
  {
    std::error_code error;
    std::filesystem::remove_all(filesystem::make_path(path), error);
  }

  auto path_in(StringView directory, StringView name) -> String
  {
    String out(directory);
    out.push_back('/');
    out.append(name);
    return out;
  }

  auto write(StringView directory, StringView name, StringView text) -> bool
  {
    return filesystem::write_file(path_in(directory, name), text).is_ok();
  }

  /** @brief A scene after it was written and read again. */
  struct Again
  {
    Scene scene;
    Vec<ExportedFile> files;
    usize warnings{0};
  };

  auto again(const Scene &scene, Format format, StringView extension, ExportFlags flags, Files &files) -> Again
  {
    ExportOptions options;
    options.flags = flags;
    impaws::Report report;
    auto exported = scene.export_memory(format, options, report, files);
    if (exported.is_err())
      panic("a test cannot export its scene");
    Vec<ExportedFile> made = std::move(exported).unwrap();
    for (const ExportedFile &file : made)
      files.add(file.name, Vec<u8>(file.bytes));
    impaws::Report ignored;
    auto read = Scene::parse(made[0].bytes, extension, {}, ignored, files);
    if (read.is_err())
      panic("a test cannot import what it has exported");
    return Again{std::move(read).unwrap(), std::move(made), report.entries().size()};
  }

  struct ExportBlock final : test::Block
  {
    [[nodiscard]] auto get_name() const -> const char * override
    {
      return "impaws::export";
    }

    auto declare_tests() -> void override
    {
      add_test("gltf_keeps_everything", [this] { return gltf_keeps_everything(); });
      add_test("gltf_nodes_that_need_more", [this] { return gltf_nodes_that_need_more(); });
      add_test("gltf_images", [this] { return gltf_images(); });
      add_test("obj", [this] { return obj(); });
      add_test("ply", [this] { return ply(); });
      add_test("stl", [this] { return stl(); });
      add_test("files", [this] { return files(); });
    }

    auto gltf_keeps_everything() -> bool
    {
      bool ok = true;
      Files files;
      const Scene from = import_text(RICH, "gltf", files);
      for (const bool is_binary : {false, true})
      {
        const Again to = is_binary ? again(from, Format::Glb, "glb", ExportFlags::None, files)
                                   : again(from, Format::Gltf, "gltf", ExportFlags::None, files);
        const auto &a = from.data();
        const auto &b = to.scene.data();
        ok &= check_eq(to.warnings, usize{0}, "nothing is lost");
        ok &= check_eq(to.files.size(), is_binary ? usize{1} : usize{2}, "files");
        ok &= check(b.info.copyright == "me \"and\" you", "copyright");
        ok &= check(b.nodes.size() == 3 && b.nodes[0].name == a.nodes[0].name && b.nodes[2].camera == 0, "nodes");
        ok &= check(b.metadata.size() == a.metadata.size() && b.metadata[0].string == a.metadata[0].string, "extras");
        for (usize i = 0; i < a.nodes.size(); ++i)
          ok &= check(iamath::to_numbers(a.nodes[i].world_matrix) == iamath::to_numbers(b.nodes[i].world_matrix) &&
                          a.nodes[i].flags == b.nodes[i].flags,
                      "the place of a node");
        ok &= check(b.lights.size() == 1 && b.lights[0].range == 3.0f && b.lights[0].inner_cone == 0.25f, "light");
        ok &= check(b.cameras.size() == 1 && b.cameras[0].yfov == 0.5f && std::isinf(b.cameras[0].zfar), "camera");
        const impaws::Material &m = b.materials[0];
        ok &= check(m.name == "m" && m.metallic_factor == 0.7f && m.alpha_cutoff == 0.3f &&
                        m.base_color_factor.w == 0.4f && m.clearcoat.factor == 0.6f &&
                        m.extensions == impaws::MaterialExtensions::Clearcoat && m.flags == a.materials[0].flags,
                    "material");
        ok &= check(b.textures[0].sampler.mag_filter == impaws::Filter::Nearest &&
                        b.textures[0].sampler.mipmap_mode == impaws::MipmapMode::Nearest &&
                        b.textures[0].sampler.wrap_u == impaws::Wrap::ClampToEdge &&
                        b.textures[0].sampler.wrap_v == impaws::Wrap::Repeat,
                    "sampler");
        ok &= check(b.images[0].uri == "my images/a#b.png", "the path of an image");
        ok &= check(b.meshes.size() == 2 && b.meshes[0].morph_targets[0].name == "smile" &&
                        b.meshes[0].morph_default_weights[0] == 0.5f &&
                        b.meshes[1].primitive == impaws::Primitive::Points && b.meshes[0].uv_sets.size() == 1,
                    "meshes");
        ok &= check(b.clips.size() == 1 && b.clips[0].channels.size() == 2 && b.clips[0].duration == 2.0f &&
                        b.clips[0].channels[1].path == impaws::ChannelPath::MorphWeights &&
                        b.clips[0].channels[1].interpolation == impaws::Interpolation::Step,
                    "clip");
      }
      return ok;
    }

    auto gltf_nodes_that_need_more() -> bool
    {
      bool ok = true;
      Files files;
      const Again joints =
          again(import_text(LOOSE_JOINTS, "gltf", files), Format::Glb, "glb", ExportFlags::None, files);
      ok &= check(joints.scene.data().root_nodes.size() == 1 && joints.scene.data().nodes.size() == 4 &&
                      joints.scene.data().skeletons[0].joint_nodes.size() == 2 &&
                      joints.scene.data().skeletons[0].root_node == 0,
                  "joints get a node above them");
      const Again same = again(joints.scene, Format::Glb, "glb", ExportFlags::None, files);
      ok &= check(same.scene.data().nodes.size() == 4, "and only once");
      return ok;
    }

    auto gltf_images() -> bool
    {
      bool ok = true;
      Files files;
      const Scene from = import_text(RICH, "gltf", files);
      const Again missing = again(from, Format::Glb, "glb", ExportFlags::EmbedImages, files);
      ok &= check(missing.scene.data().images[0].source == impaws::ImageSource::External && missing.warnings == 1,
                  "an image that is not there stays a path");
      const Vec<u8> image{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 1, 2, 3};
      files.add("my images/a#b.png", Vec<u8>(image));
      const Again inside = again(from, Format::Glb, "glb", ExportFlags::EmbedImages, files);
      ok &= check(inside.scene.data().images[0].source == impaws::ImageSource::Embedded &&
                      inside.scene.data().images[0].bytes.size() == image.size() && inside.warnings == 0,
                  "an image that moves in");
      return ok;
    }

    auto obj() -> bool
    {
      bool ok = true;
      Files files;
      files.add("a.mtl", bytes_of(PAINT));
      const Scene from = import_text(SQUARE, "obj", files);
      const Again to = again(from, Format::Obj, "obj", ExportFlags::None, files);
      ok &= check(to.files.size() == 2 && to.files[1].name == "scene.mtl", "files");
      ok &= check(to.scene.data().nodes[0].name == "my_square" && to.scene.data().meshes.size() == 2,
                  "names are one word");
      ok &= check(to.scene.data().meshes[0].indices.count() == 6 &&
                      to.scene.data().meshes[0].uv_sets[0].uv[2].y == 0.0f &&
                      to.scene.data().meshes[0].color_sets[0].rgba[1].y == 1.0f &&
                      to.scene.data().meshes[1].primitive == impaws::Primitive::Lines,
                  "shapes");
      const impaws::Material &a = from.data().materials[0];
      const impaws::Material &b = to.scene.data().materials[0];
      ok &= check(b.name == "red_paint" && b.base_color_factor.x == 1.0f && b.base_color_factor.w == 0.5f &&
                      b.roughness_factor == a.roughness_factor && b.ior == a.ior &&
                      b.legacy.shininess == a.legacy.shininess && b.legacy.specular.x == 0.5f,
                  "material");
      const impaws::TextureRef &map = b.base_color_texture;
      ok &= check(map.transform.scale.y == 3.0f && map.transform.offset.x == 0.5f && map.transform.offset.y == -2.25f &&
                      to.scene.data().textures[map.texture].sampler.wrap_u == impaws::Wrap::ClampToEdge &&
                      to.scene.data().images[to.scene.data().textures[map.texture].image].uri == "tex/red.png" &&
                      b.normal_texture.scale == 0.5f,
                  "textures");
      return ok;
    }

    auto ply() -> bool
    {
      bool ok = true;
      Files files;
      const Scene from = import_text("ply\nformat ascii 1.0\nelement vertex 2\nproperty float x\nproperty float y\n"
                                     "property float z\nproperty uchar red\nproperty uchar green\nproperty uchar blue\n"
                                     "property short warm\nproperty double cold\nend_header\n"
                                     "1 2 3 10 20 30 -5 0.25\n4 5 6 255 0 128 700 1e30\n",
                                     "ply", files);
      for (const ExportFlags flags : {ExportFlags::None, ExportFlags::Ascii})
      {
        const Again to = again(from, Format::Ply, "ply", flags, files);
        const impaws::Mesh &a = from.data().meshes[0];
        const impaws::Mesh &b = to.scene.data().meshes[0];
        ok &= check(to.warnings == 0 && b.vertex_count == 2 && b.positions[1].z == 6.0f, "points");
        ok &= check(b.color_sets[0].rgba[1].z == a.color_sets[0].rgba[1].z &&
                        text_of(to.files[0].bytes).contains("property uchar red"),
                    "colours");
        ok &= check(b.custom.size() == 2 && b.custom[0].name == "warm" && b.custom[0].type == impaws::ScalarType::I16 &&
                        b.custom[0].bytes[0] == a.custom[0].bytes[0] && b.custom[1].bytes[7] == a.custom[1].bytes[7],
                    "values of their own");
      }
      files.add("a.mtl", bytes_of(PAINT));
      const Again square = again(import_text(SQUARE, "obj", files), Format::Ply, "ply", ExportFlags::Ascii, files);
      ok &= check(square.scene.data().meshes[0].vertex_count == 6 &&
                      text_of(square.files[0].bytes).contains("element edge 1"),
                  "triangles and lines in one list");
      return ok;
    }

    auto stl() -> bool
    {
      bool ok = true;
      Files files;
      // Its node turns the mesh over, and moves it.
      const Scene from = import_text(RICH, "gltf", files);
      for (const ExportFlags flags : {ExportFlags::None, ExportFlags::Ascii})
      {
        const Again to = again(from, Format::Stl, "stl", flags, files);
        const impaws::Mesh &mesh = to.scene.data().meshes[0];
        ok &= check(to.scene.data().meshes.size() == 1 && mesh.indices.count() == 3, "only triangles");
        ok &= check(to.warnings != 0, "what is lost is told");
        ok &= check(mesh.bounds.min.y == 1.0f && mesh.bounds.max.x == 2.0f, "where the node is");
        ok &= check(mesh.normals[0].z == 1.0f, "a mirrored triangle still faces the same way");
      }
      return ok;
    }

    auto files() -> bool
    {
      bool ok = true;
      const String root = make_directories();
      ok &= check(write(root, "from/a.gltf", RICH) && write(root, "from/my images/a#b.png", "picture"),
                  "the model of the test");
      auto loaded = Scene::load(path_in(root, "from/a.gltf"));
      ok &= check(loaded.is_ok(), "load");
      if (!ok)
        return false;
      const Scene scene = std::move(loaded).unwrap();
      ok &= check(scene.export_file(path_in(root, "to/b.v1.GLTF")).is_ok(), "export");
      ok &= check(filesystem::read_file(path_in(root, "to/my images/a#b.png")).is_ok(), "its image comes along");
      auto back = Scene::load(path_in(root, "to/b.v1.GLTF"));
      ok &= check(back.is_ok() && std::move(back).unwrap().data().meshes.size() == 2, "with its data");
      ok &= check(write(root, "to/my images/a#b.png", "mine"), "a file that is there");
      ok &= check(scene.export_file(path_in(root, "to/c.glb")).is_ok(), "export again");
      const auto kept = filesystem::read_file(path_in(root, "to/my images/a#b.png"));
      ok &= check(kept.is_ok() && *kept == "mine", "a file that is there stays as it is");
      for (const StringView bad : {"to/none", "to/.glb", "to/a.xyz", "missing/a.glb", ""})
        ok &= check(scene.export_file(path_in(root, bad)).is_err(), "a path that cannot be written");
      remove_directories(root);
      return ok;
    }
  };

  // SAFETY: only adds to a list that is made when it is first used, so the order of globals does not matter.
  AU_UNSAFE const test::AutoRegister<ExportBlock> _registered;
} // namespace

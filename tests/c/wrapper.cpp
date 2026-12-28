// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// The C++17 wrapper, as a program without Auxid uses it. Every argument is a model with at least one triangle.

#include <impaws/impaws.hpp>

#include <cstdio>
#include <cstring>
#include <type_traits>

namespace
{
  int g_failures = 0;

  auto expect(bool ok, const char *what) -> void
  {
    if (ok)
      return;
    std::printf("FAILED: %s\n", what);
    ++g_failures;
  }

  static_assert(!std::is_default_constructible_v<impaws::Scene>, "only load() and parse() make one");
  static_assert(!std::is_copy_constructible_v<impaws::Scene> && std::is_nothrow_move_constructible_v<impaws::Scene>);

  const std::string SQUARE = "mtllib paint.mtl\n"
                             "v 0 0 0\nv 2 0 0\nv 2 3 0\nv 0 3 0\n"
                             "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\n"
                             "usemtl red\nf 1/1 2/2 3/3 4/4\n";

  /** @brief Has paint.mtl in memory, or something else to say about it. */
  class Files final : public impaws::Host
  {
public:
    enum class Answer
    {
      Contents,
      Failure,
      Default,
    };

    explicit Files(Answer answer) : m_answer(answer)
    {
    }

    auto read_file(const std::string &path) -> impaws::Result<std::optional<std::vector<std::uint8_t>>> override
    {
      asked = path;
      if (m_answer == Answer::Failure)
        return impaws::Error(impaws::Status::IoError, "no");
      if (m_answer == Answer::Default)
        return std::optional<std::vector<std::uint8_t>>();
      const std::string text = "newmtl red\nKd 1 0 0\n";
      return std::optional<std::vector<std::uint8_t>>(std::vector<std::uint8_t>(text.begin(), text.end()));
    }

    auto progress(float) -> bool override
    {
      return !is_cancelled;
    }

    auto log(const impaws::ReportEntry &entry) -> void override
    {
      logged.push_back(entry.message);
    }

    std::string asked;
    std::vector<std::string> logged;
    bool is_cancelled{false};

private:
    Answer m_answer;
  };

  auto parse(const std::string &text, impaws::Report &report, impaws::Host &host) -> impaws::Result<impaws::Scene>
  {
    return impaws::Scene::parse(text.data(), text.size(), "obj", {}, report, host);
  }

  auto test_square() -> void
  {
    impaws::Report report;
    Files files(Files::Answer::Contents);
    auto parsed = parse(SQUARE, report, files);
    expect(parsed.is_ok(), "the square is read");
    if (parsed.is_err())
      return;
    const impaws::Scene scene = std::move(parsed).unwrap();
    expect(files.asked == "paint.mtl" && report.entries().empty(), "with its material file");

    const impaws::SceneCounts counts = scene.get_counts();
    expect(counts.meshes == 1 && counts.materials == 1 && counts.nodes >= 1, "the counts");
    expect(scene.get_info().source_format == IMPAWS_FORMAT_OBJ, "the format");
    expect(scene.get_node(0).is_ok(), "a node");
    auto mesh = scene.get_mesh(0);
    expect(mesh.is_ok() && std::move(mesh).unwrap().indices.count == 6, "two triangles");
    auto uv = scene.get_uv_set(0, 0);
    expect(uv.is_ok() && std::move(uv).unwrap().uv.count == 4, "texture coordinates");
    auto material = scene.get_material(0);
    expect(material.is_ok() && std::move(material).unwrap().base_color_factor.y == 0.0f, "it is red");
  }

  auto test_wrong_indices() -> void
  {
    Files files(Files::Answer::Contents);
    impaws::Report report;
    auto parsed = parse(SQUARE, report, files);
    if (parsed.is_err())
      return;
    const impaws::Scene scene = std::move(parsed).unwrap();
    const auto refused = [](const auto &result) {
      return result.is_err() && result.unwrap_err().status() == impaws::Status::InvalidArgument;
    };
    expect(refused(scene.get_node(99)) && refused(scene.get_mesh(1)) && refused(scene.get_uv_set(0, 1)), "no mesh");
    expect(refused(scene.get_color_set(0, 0)) && refused(scene.get_skin_set(0, 0)), "no colors, no skin");
    expect(refused(scene.get_morph_target(0, 0)) && refused(scene.get_custom_attribute(0, 0)), "no targets");
    expect(refused(scene.get_material(1)) && refused(scene.get_texture(0)) && refused(scene.get_image(0)), "no image");
    expect(refused(scene.get_skeleton(0)) && refused(scene.get_clip(0)) && refused(scene.get_channel(0, 0)), "no clip");
    expect(refused(scene.get_baked_clip(0)) && refused(scene.get_camera(0)) && refused(scene.get_light(0)), "no light");
    expect(refused(scene.get_metadata(99)) && refused(scene.decode_image(0)), "no metadata");
    impaws::ProcessOptions steps;
    steps.steps = impaws::ProcessSteps::GenerateNormals | impaws::ProcessSteps::WeldVertices;
    auto processed = scene.process(steps);
    expect(processed.is_ok() && std::move(processed).unwrap().get_mesh(0).is_ok(), "process");
    steps.max_weights = 1000;
    steps.bake_frame_rate = -1.0f;
    expect(refused(scene.process(steps)), "process with a wrong option");
    auto exported = scene.export_memory(impaws::Format::Glb);
    expect(exported.is_ok(), "export");
    const auto written = std::move(exported).unwrap();
    expect(written.size() == 1 && written[0].name == "scene.glb" && !written[0].bytes.empty(), "the file of an export");
    const auto fbx = scene.export_memory(impaws::Format::Fbx);
    expect(fbx.is_err() && fbx.unwrap_err().status() == impaws::Status::Unsupported, "FBX is not written");
    expect(refused(scene.export_file("out")), "a file without an extension");
  }

  auto test_images() -> void
  {
    // One image of 2 x 1 pixels in it.
    const std::string text =
        R"({"asset": {"version": "2.0"}, "images": [{"uri": "data:image/vnd-ms.dds;base64,RERTIHwAAAA)"
        R"(AAAAAAQAAAAIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA)"
        R"(CAAAABBAAAAAAAAACAAAAD/AAAAAP8AAAAA/wAAAAD/AAAAAAAAAAAAAAAAAAAAAAAAAAAKFB4oMjxGUA=="}, {"u)"
        R"(ri": "there.dds"}]})";
    impaws::Report report;
    impaws::Host host;
    auto parsed = impaws::Scene::parse(text.data(), text.size(), "gltf", {}, report, host);
    expect(parsed.is_ok(), "a model with an image");
    if (parsed.is_err())
      return;
    auto decoded = std::move(parsed).unwrap().decode_image(0);
    expect(decoded.is_ok(), "decode_image");
    if (decoded.is_err())
      return;
    const impaws::DecodedImage image = std::move(decoded).unwrap();
    expect(image.width == 2 && image.height == 1, "2 x 1");
    expect(image.pixels == std::vector<std::uint8_t>{10, 20, 30, 40, 50, 60, 70, 80}, "the pixels");
  }

  auto test_hosts() -> void
  {
    impaws::Report failing;
    Files failure(Files::Answer::Failure);
    expect(parse(SQUARE, failing, failure).is_ok(), "a model without its material file is still a model");
    expect(failing.entries().size() == 2 && failure.logged.size() == 2, "and there are warnings");
    expect(!failing.has_errors(), "which are no errors");

    impaws::Report leaving;
    Files standard(Files::Answer::Default);
    expect(parse(SQUARE, leaving, standard).is_ok(), "a file that is left to Impaws");
    expect(standard.asked == "paint.mtl", "was asked for first");

    impaws::Report cancelled;
    Files impatient(Files::Answer::Contents);
    impatient.is_cancelled = true;
    const auto result = parse(SQUARE, cancelled, impatient);
    expect(result.is_err() && result.unwrap_err().status() == impaws::Status::Cancelled, "cancelled");
  }

  auto test_errors() -> void
  {
    impaws::Report report;
    impaws::Host host;
    const auto broken = parse("v 0 0 0\nv 1 0 zero\nf 1 2 3\n", report, host);
    expect(broken.is_err() && broken.unwrap_err().status() == impaws::Status::ParseError, "a broken file");
    expect(report.has_errors() && report.entries().back().location.line == 2, "and where");
    const std::string text = "nonsense";
    const auto unknown = impaws::Scene::parse(text.data(), text.size(), "");
    expect(unknown.is_err() && unknown.unwrap_err().describe() == "unsupported: import: unrecognised format",
           "the text of an error");
    expect(impaws::Scene::load("/nonexistent-impaws-dir/none.glb").is_err(), "no such file");
    impaws::ImportOptions small;
    small.limits.max_input_bytes = 4;
    const auto large = impaws::Scene::parse(text.data(), text.size(), "obj", small);
    expect(large.is_err() && large.unwrap_err().status() == impaws::Status::LimitExceeded, "a limit");
  }
} // namespace

auto main(int argc, char **argv) -> int
{
  test_square();
  test_wrong_indices();
  test_images();
  test_hosts();
  test_errors();
  for (int i = 1; i < argc; ++i)
  {
    auto loaded = impaws::Scene::load(argv[i]);
    if (loaded.is_err())
    {
      expect(false, loaded.unwrap_err().describe().c_str());
      continue;
    }
    const impaws::Scene scene = std::move(loaded).unwrap();
    auto mesh = scene.get_mesh(0);
    expect(mesh.is_ok() && std::move(mesh).unwrap().indices.count >= 3, argv[i]);
  }
  std::printf("%s\n", g_failures == 0 ? "ok" : "not ok");
  return g_failures != 0;
}

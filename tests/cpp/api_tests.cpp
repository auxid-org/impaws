// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

#include <auxid/macros.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <utility>

import auxid;
import auxid.test;
import impaws;
import impaws.arena;
import impaws.scene;

#include "impaws_c_handles.hpp"

AU_PROFILE(trusted, "tests of the C API call it as C does, with raw pointers to objects that live as long as the test");

using namespace au;

namespace
{
  auto bytes_of(const char *text) -> Span<const u8>
  {
    // SAFETY: u8 may alias char, and the text lives as long as the caller's literal.
    AU_UNSAFE return Span<const u8>(reinterpret_cast<const u8 *>(text), StringView(text).size());
  }

  auto text_of(const String &text) -> StringView
  {
    return StringView(text.data(), text.size());
  }

  auto contains(const String &text, const char *needle) -> bool
  {
    return text_of(text).find(needle) != StringView::npos;
  }

  auto view_equals(ImpawsText view, const char *text) -> bool
  {
    const StringView expected(text);
    return view.size == expected.size() && StringView(view.data, view.size) == expected;
  }

  /** @brief A host that does nothing. */
  auto silent() -> impaws::Host &
  {
    static impaws::Host host;
    return host;
  }

  template<typename T> auto keep(const impaws::internal::Arena &arena, std::initializer_list<T> values) -> Span<const T>
  {
    auto kept = arena.keep(Vec<T>(values));
    return kept.is_ok() ? *kept : Span<const T>();
  }

  /** @brief A small scene: 2 nodes, 1 triangle mesh, 1 material, 1 metadata entry. */
  auto fill_test_scene(const impaws::internal::Arena &arena) -> Result<impaws::SceneData>
  {
    impaws::UvSet uv_set;
    uv_set.name = "uv0";
    uv_set.uv = keep<iamath::vec2>(arena, {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}});

    impaws::Node root;
    root.name = "root";
    root.children = keep<u32>(arena, {1});
    root.translation = iamath::vec3(1.0f, 2.0f, 3.0f);
    root.world_matrix.w = iamath::vec4(1.0f, 2.0f, 3.0f, 1.0f);
    root.metadata = {0, 1};

    impaws::Node child;
    child.name = "child";
    child.parent = 0;
    child.meshes = keep<u32>(arena, {0});
    child.scale = iamath::filled(2.0f);
    child.flags = impaws::NodeFlags::NonTrs;

    impaws::Mesh mesh;
    mesh.name = "tri";
    mesh.primitive = impaws::Primitive::Triangles;
    mesh.vertex_count = 3;
    mesh.material = 0;
    mesh.bounds.max = iamath::vec3(1.0f, 1.0f, 0.0f);
    mesh.indices.narrow = keep<u16>(arena, {0, 1, 2});
    mesh.positions = keep<iamath::vec3>(arena, {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}});
    mesh.uv_sets = keep<impaws::UvSet>(arena, {uv_set});

    impaws::Material paint;
    paint.name = "paint";
    paint.alpha_mode = impaws::AlphaMode::Mask;
    paint.alpha_cutoff = 0.4f;
    paint.flags = impaws::MaterialFlags::DoubleSided;
    paint.extensions = impaws::MaterialExtensions::Ior;
    paint.base_color_factor = iamath::vec4(0.25f, 0.5f, 0.75f, 1.0f);
    paint.roughness_factor = 0.5f;
    paint.ior = 1.4f;

    impaws::MetadataEntry author;
    author.key = "author";
    author.type = impaws::MetaType::String;
    author.string = "ias";

    impaws::SceneData data;
    data.info.source_format = impaws::Format::Glb;
    data.info.generator = "tests";
    data.nodes = keep<impaws::Node>(arena, {root, child});
    data.root_nodes = keep<u32>(arena, {0});
    data.meshes = keep<impaws::Mesh>(arena, {mesh});
    data.materials = keep<impaws::Material>(arena, {paint});
    data.metadata = keep<impaws::MetadataEntry>(arena, {author});
    data.scene_metadata = {0, 1};
    return data;
  }

  auto make_test_scene() -> impaws::Scene
  {
    const auto arena = make_arc<impaws::internal::Arena>(u64{1} << 20);
    const auto data = fill_test_scene(*arena);
    if (data.is_err())
      panic("the test scene does not fit");
    return impaws::internal::make_scene(arena, *data);
  }

  struct LogCounter final : impaws::Host
  {
    i32 calls{0};
    impaws::Status last_status{impaws::Status::Ok};

    auto log(const impaws::ReportEntry &entry) -> void override
    {
      ++calls;
      last_status = entry.status;
    }
  };

  struct CLogCounter
  {
    i32 calls{0};
    ImpawsStatus last_status{IMPAWS_STATUS_OK};
    bool message_ok{false};
  };

  struct ApiBlock final : test::Block
  {
    [[nodiscard]] auto get_name() const -> const char * override
    {
      return "impaws::api";
    }

    auto declare_tests() -> void override
    {
      add_test("format_from_extension", [this] { return format_from_extension(); });
      add_test("detect_format", [this] { return detect_format(); });
      add_test("import_memory_empty_input", [this] { return import_memory_empty_input(); });
      add_test("import_memory_limit_exceeded", [this] { return import_memory_limit_exceeded(); });
      add_test("import_memory_unsupported", [this] { return import_memory_unsupported(); });
      add_test("import_memory_hint_and_log", [this] { return import_memory_hint_and_log(); });
      add_test("import_file_missing", [this] { return import_file_missing(); });
      add_test("scene_and_move", [this] { return scene_and_move(); });
      add_test("progress_and_cancel", [this] { return progress_and_cancel(); });
      add_test("refused_operations", [this] { return refused_operations(); });
      add_test("c_version_and_status", [this] { return c_version_and_status(); });
      add_test("c_null_handling", [this] { return c_null_handling(); });
      add_test("c_scene_getters", [this] { return c_scene_getters(); });
      add_test("c_getters_out_of_range", [this] { return c_getters_out_of_range(); });
      add_test("c_partial_view", [this] { return c_partial_view(); });
      add_test("c_import_options", [this] { return c_import_options(); });
      add_test("c_import_reports_and_log", [this] { return c_import_reports_and_log(); });
      add_test("c_refused_operations", [this] { return c_refused_operations(); });
    }

    auto eq(u64 actual, u64 expected, const char *description) -> bool
    {
      return check_eq(actual, expected, description);
    }

    auto format_from_extension() -> bool
    {
      bool ok = true;
      ok &= check(impaws::format_from_extension("gltf") == impaws::Format::Gltf, "gltf");
      ok &= check(impaws::format_from_extension("glb") == impaws::Format::Glb, "glb");
      ok &= check(impaws::format_from_extension("fbx") == impaws::Format::Fbx, "fbx");
      ok &= check(impaws::format_from_extension("obj") == impaws::Format::Obj, "obj");
      ok &= check(impaws::format_from_extension("stl") == impaws::Format::Stl, "stl");
      ok &= check(impaws::format_from_extension("ply") == impaws::Format::Ply, "ply");
      ok &= check(impaws::format_from_extension(".glb") == impaws::Format::Glb, "leading dot is optional");
      ok &= check(impaws::format_from_extension("GLTF") == impaws::Format::Gltf, "upper case");
      ok &= check(impaws::format_from_extension(".PlY") == impaws::Format::Ply, "mixed case with dot");
      ok &= check(impaws::format_from_extension("") == impaws::Format::Unknown, "empty");
      ok &= check(impaws::format_from_extension(".") == impaws::Format::Unknown, "only a dot");
      ok &= check(impaws::format_from_extension("glbx") == impaws::Format::Unknown, "longer than a known name");
      ok &= check(impaws::format_from_extension("gl") == impaws::Format::Unknown, "shorter than a known name");
      ok &= check(impaws::format_from_extension("..glb") == impaws::Format::Unknown, "two dots");
      ok &= check(impaws::format_from_extension("3ds") == impaws::Format::Unknown, "unknown extension");
      return ok;
    }

    auto detect_format() -> bool
    {
      bool ok = true;
      ok &= check(impaws::detect_format(bytes_of("glTF\x02\x00\x00\x00")) == impaws::Format::Glb, "glb magic");
      ok &= check(impaws::detect_format(bytes_of("Kaydara FBX Binary  \x00")) == impaws::Format::Fbx, "binary fbx");
      ok &= check(impaws::detect_format(bytes_of("ply\nformat ascii 1.0")) == impaws::Format::Ply, "ply with LF");
      ok &= check(impaws::detect_format(bytes_of("ply\r\nformat ascii 1.0")) == impaws::Format::Ply, "ply with CRLF");
      ok &= check(impaws::detect_format(bytes_of("plyx")) == impaws::Format::Unknown, "ply without a line break");
      ok &= check(impaws::detect_format(bytes_of("{\"asset\":{}}")) == impaws::Format::Gltf, "json");
      ok &= check(impaws::detect_format(bytes_of("  \r\n\t {\"asset\":{}}")) == impaws::Format::Gltf,
                  "json after white space");
      ok &= check(impaws::detect_format(bytes_of("\xEF\xBB\xBF{\"asset\":{}}")) == impaws::Format::Gltf,
                  "json after a byte order mark");
      ok &=
          check(impaws::detect_format(bytes_of("solid cube\nfacet normal 0 0 1")) == impaws::Format::Stl, "ascii stl");
      ok &= check(impaws::detect_format(bytes_of("# a comment\nv 0 0 0")) == impaws::Format::Unknown, "obj");
      ok &= check(impaws::detect_format(bytes_of("glT")) == impaws::Format::Unknown, "truncated glb magic");
      ok &= check(impaws::detect_format(bytes_of("   ")) == impaws::Format::Unknown, "only white space");
      ok &= check(impaws::detect_format(Span<const u8>()) == impaws::Format::Unknown, "no bytes");
      return ok;
    }

    auto import_memory_empty_input() -> bool
    {
      impaws::Report report;
      auto result = impaws::Scene::parse(Span<const u8>(), "glb", {}, report, silent());
      bool ok = check(result.is_err(), "an empty input fails");
      if (!ok)
        return false;
      ok &= check(result.unwrap_err().status() == impaws::Status::InvalidArgument, "InvalidArgument");
      ok &= eq(report.entries().size(), 1, "one report entry");
      ok &= check(report.has_errors(), "the report has errors");
      ok &= eq(report.entries().size(), 1, "one report entry");
      if (report.entries().size() == 1)
        ok &= check(report.entries()[0].status == impaws::Status::InvalidArgument, "entry status");

      auto without_report = impaws::Scene::parse(Span<const u8>(), "glb");
      ok &= check(without_report.is_err(), "a null report is fine");
      return ok;
    }

    auto import_memory_limit_exceeded() -> bool
    {
      impaws::ImportOptions options;
      options.limits.max_input_bytes = 4;
      impaws::Report report;
      auto result = impaws::Scene::parse(bytes_of("glTF-too-long"), "", options, report, silent());
      bool ok = check(result.is_err(), "an input over the limit fails");
      if (!ok)
        return false;
      ok &= check(result.unwrap_err().status() == impaws::Status::LimitExceeded, "LimitExceeded");
      ok &= eq(report.entries().size(), 1, "one report entry");
      if (report.entries().size() == 1)
      {
        ok &= check(report.entries()[0].severity == impaws::Severity::Error, "entry severity");
        ok &= check(report.entries()[0].status == impaws::Status::LimitExceeded, "entry status");
      }

      // Exactly at the limit is allowed (and then fails for another reason).
      auto at_limit = impaws::Scene::parse(bytes_of("glTF"), "", options);
      ok &= check(at_limit.is_err() && at_limit.unwrap_err().status() == impaws::Status::ParseError,
                  "an input at the limit is not a limit error");
      return ok;
    }

    auto import_memory_unsupported() -> bool
    {
      bool ok = true;
      {
        impaws::Report report;
        auto result = impaws::Scene::parse(bytes_of("some unknown bytes"), "", {}, report, silent());
        ok &= check(result.is_err(), "unknown bytes fail");
        if (result.is_err())
        {
          ok &= check(result.unwrap_err().status() == impaws::Status::Unsupported, "Unsupported");
        }
        ok &= eq(report.entries().size(), 1, "one report entry");
        if (report.entries().size() == 1)
        {
          const impaws::ReportEntry &entry = report.entries()[0];
          ok &= check(entry.severity == impaws::Severity::Error, "severity");
          ok &= check(entry.status == impaws::Status::Unsupported, "status");
          ok &= check(contains(entry.message, "unrecognised format"), "the message says why");
        }
      }
      {
        impaws::Report report;
        auto result = impaws::Scene::parse(bytes_of("not a model at all"), "", {}, report, silent());
        ok &= check(result.is_err() && result.unwrap_err().status() == impaws::Status::Unsupported,
                    "unrecognised bytes are Unsupported");
        ok &= eq(report.entries().size(), 1, "one report entry for unrecognised bytes");
        if (report.entries().size() == 1)
          ok &= check(contains(report.entries()[0].message, "unrecognised format"), "unrecognised message");
      }
      return ok;
    }

    auto import_memory_hint_and_log() -> bool
    {
      bool ok = true;
      LogCounter counter;

      // The hint wins over the bytes.
      impaws::Report report;
      auto hinted = impaws::Scene::parse(bytes_of("some bytes"), ".FBX", {}, report, counter);
      ok &= check(hinted.is_err(), "fails");
      ok &= eq(report.entries().size(), 1, "one entry");
      if (report.entries().size() == 1)
        ok &= check(contains(report.entries()[0].message, "FBX"), "the hint picks the format");
      ok &= eq(static_cast<u64>(counter.calls), 1, "the log callback ran once");
      ok &= check(counter.last_status == hinted.unwrap_err().status(), "the log callback saw the status");

      // A hint that isn't a known extension falls back to detecting the format.
      impaws::Report fallback_report;
      auto fallback = impaws::Scene::parse(bytes_of("some unknown bytes"), "tmp", {}, fallback_report, silent());
      ok &= check(fallback.is_err(), "fails with an unknown hint");
      ok &= eq(fallback_report.entries().size(), 2, "a warning and an error");
      if (fallback_report.entries().size() == 2)
      {
        ok &= check(fallback_report.entries()[0].severity == impaws::Severity::Warning, "the hint is warned about");
        ok &= check(contains(fallback_report.entries()[0].message, "tmp"), "the warning names the hint");
        ok &= check(contains(fallback_report.entries()[1].message, "unrecognised format"),
                    "unknown hint falls back to detection");
      }
      return ok;
    }

    auto import_file_missing() -> bool
    {
      bool ok = true;
      impaws::Report report;
      auto result = impaws::Scene::load("/nonexistent-impaws-dir/none.glb", {}, report, silent());
      ok &= check(result.is_err(), "a missing file fails");
      if (result.is_err())
        ok &= check(result.unwrap_err().status() == impaws::Status::IoError, "IoError");
      ok &= eq(report.entries().size(), 1, "one entry");
      if (report.entries().size() == 1)
      {
        ok &= check(report.entries()[0].status == impaws::Status::IoError, "entry status");
        ok &= check(contains(report.entries()[0].message, "none.glb"), "the message names the file");
      }

      auto empty_path = impaws::Scene::load("");
      ok &= check(empty_path.is_err() && empty_path.unwrap_err().status() == impaws::Status::InvalidArgument,
                  "an empty path is InvalidArgument");
      return ok;
    }

    struct Impatient final : impaws::Host
    {
      f32 stop_at{0.0f};
      Vec<f32> seen{};

      [[nodiscard]] auto progress(f32 fraction) -> bool override
      {
        seen.push_back(fraction);
        return fraction < stop_at;
      }
    };

    auto progress_and_cancel() -> bool
    {
      bool ok = true;
      constexpr char model[] = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
      Impatient patient;
      patient.stop_at = 2.0f;
      impaws::Report report;
      ok &= check(impaws::Scene::parse(bytes_of(model), "obj", {}, report, patient).is_ok(), "nobody stops it");
      ok &= check(patient.seen.size() >= 2 && patient.seen.front() == 0.0f && patient.seen.back() == 1.0f,
                  "progress goes from 0 to 1");
      for (const f32 stop_at : {0.0f, 0.5f, 1.0f})
      {
        Impatient host;
        host.stop_at = stop_at;
        impaws::Report cancelled;
        const auto result = impaws::Scene::parse(bytes_of(model), "obj", {}, cancelled, host);
        ok &= check(result.is_err() && result.unwrap_err().status() == impaws::Status::Cancelled, "cancelled");
        ok &= eq(cancelled.entries().size(), 1, "and the report says so");
      }
      return ok;
    }

    auto scene_and_move() -> bool
    {
      bool ok = true;
      impaws::Scene a = make_test_scene();
      ok &= eq(a->nodes.size(), 2, "operator-> reaches the data");
      ok &= eq((*a).meshes.size(), 1, "operator* reaches the data");
      ok &= check(a.data().info.source_format == impaws::Format::Glb, "data()");

      const impaws::Node *const nodes = a->nodes.data();
      impaws::Scene b(std::move(a));
      ok &= check(b->nodes.data() == nodes, "a move leaves the data where it is");

      impaws::Scene c = make_test_scene();
      c = std::move(b);
      ok &= check(c->nodes.data() == nodes, "so does a move over another scene");
      return ok;
    }

    auto refused_operations() -> bool
    {
      bool ok = true;
      const impaws::Scene scene = make_test_scene();

      {
        impaws::Report report;
        auto r = scene.export_memory(impaws::Format::Fbx, {}, report, silent());
        ok &= check(r.is_err() && r.unwrap_err().status() == impaws::Status::Unsupported, "export_memory to FBX");
        ok &= eq(report.entries().size(), 1, "export_memory report");
      }
      {
        impaws::Report report;
        auto r = scene.export_file("out", {}, report, silent());
        ok &= check(r.is_err() && r.unwrap_err().status() == impaws::Status::InvalidArgument,
                    "export_file without an extension");
        ok &= eq(report.entries().size(), 1, "export_file report");
      }
      {
        impaws::Report report;
        auto r = scene.decode_image(0, {}, report, silent());
        ok &= check(r.is_err() && r.unwrap_err().status() == impaws::Status::InvalidArgument,
                    "decode_image with an image index out of range");
        ok &= eq(report.entries().size(), 1, "decode_image report");
      }

      // The short forms do the same.
      ok &= check(scene.export_memory(impaws::Format::Fbx).is_err() && scene.export_file("out.fbx").is_err() &&
                      scene.decode_image(0).is_err(),
                  "the short forms");
      return ok;
    }

    // ---- C API ----

    auto c_version_and_status() -> bool
    {
      bool ok = true;
      ok &= eq(impaws_version(), IMPAWS_HEADER_VERSION, "impaws_version");
      ok &= eq(static_cast<u64>(impaws_check_version(IMPAWS_HEADER_VERSION)), IMPAWS_STATUS_OK, "own version");
      const auto status_of = [](u32 major, u32 minor, u32 patch) -> u64 {
        return static_cast<u64>(impaws_check_version(IMPAWS_MAKE_VERSION(major, minor, patch)));
      };
      constexpr u32 MAJOR = IMPAWS_VERSION_MAJOR;
      constexpr u32 MINOR = IMPAWS_VERSION_MINOR;
      ok &= eq(status_of(MAJOR, MINOR, IMPAWS_VERSION_PATCH + 9), IMPAWS_STATUS_OK, "another patch");
      ok &= eq(status_of(MAJOR, MINOR + 1, 0), IMPAWS_STATUS_UNSUPPORTED, "a newer minor");
      ok &= eq(status_of(MAJOR + 1, MINOR, 0), IMPAWS_STATUS_UNSUPPORTED, "another major");
      if (MAJOR == 0 && MINOR != 0)
        ok &= eq(status_of(0, MINOR - 1, 0), IMPAWS_STATUS_UNSUPPORTED, "an older minor before 1.0");
      ok &= check_eq(StringView(impaws_status_name(IMPAWS_STATUS_OK)), StringView("ok"), "status name ok");
      ok &= check_eq(StringView(impaws_status_name(IMPAWS_STATUS_UNSUPPORTED)), StringView("unsupported"),
                     "status name unsupported");
      ok &= check_eq(StringView(impaws_status_name(1234)), StringView("unknown"), "status name unknown");

      ImpawsLimits limits = impaws_limits_init();
      ok &= eq(static_cast<u64>(impaws_limits_get_defaults(&limits)), IMPAWS_STATUS_OK, "limits defaults");
      const impaws::Limits defaults;
      ok &= eq(limits.max_input_bytes, defaults.max_input_bytes, "max_input_bytes");
      ok &= eq(limits.max_arena_bytes, defaults.max_arena_bytes, "max_arena_bytes");
      ok &= eq(limits.max_vertices, defaults.max_vertices, "max_vertices");
      ok &= eq(limits.max_indices, defaults.max_indices, "max_indices");
      ok &= eq(limits.max_node_depth, defaults.max_node_depth, "max_node_depth");
      ok &= eq(limits.max_texture_dimension, defaults.max_texture_dimension, "max_texture_dimension");
      ok &= eq(limits.max_external_files, defaults.max_external_files, "max_external_files");
      ok &= eq(limits.struct_size, sizeof(ImpawsLimits), "struct_size kept");
      ok &= eq(static_cast<u64>(impaws_limits_get_defaults(nullptr)), IMPAWS_STATUS_INVALID_ARGUMENT, "NULL limits");
      return ok;
    }

    auto c_null_handling() -> bool
    {
      bool ok = true;
      impaws_scene_destroy(nullptr);
      impaws_report_destroy(nullptr);
      impaws_export_result_destroy(nullptr);
      impaws_decoded_image_destroy(nullptr);
      ok &= eq(impaws_report_get_entry_count(nullptr), 0, "NULL report count");
      ok &= eq(impaws_export_result_get_file_count(nullptr), 0, "NULL export result count");

      ImpawsSceneCounts counts = impaws_scene_counts_init();
      ok &=
          eq(static_cast<u64>(impaws_scene_get_counts(nullptr, &counts)), IMPAWS_STATUS_INVALID_ARGUMENT, "NULL scene");
      ImpawsScene handle{make_test_scene()};
      ok &= eq(static_cast<u64>(impaws_scene_get_counts(&handle, nullptr)), IMPAWS_STATUS_INVALID_ARGUMENT, "NULL out");

      ImpawsReportEntry entry = impaws_report_entry_init();
      ok &= eq(static_cast<u64>(impaws_report_get_entry(nullptr, 0, &entry)), IMPAWS_STATUS_INVALID_ARGUMENT,
               "NULL report entry");

      ImpawsScene *scene = nullptr;
      ok &= eq(static_cast<u64>(impaws_scene_parse("abc", 3, nullptr, nullptr, nullptr, nullptr)),
               IMPAWS_STATUS_INVALID_ARGUMENT, "NULL out_scene");
      ok &= eq(static_cast<u64>(impaws_scene_parse(nullptr, 3, nullptr, nullptr, &scene, nullptr)),
               IMPAWS_STATUS_INVALID_ARGUMENT, "NULL data");
      ok &= eq(static_cast<u64>(impaws_scene_load(nullptr, nullptr, &scene, nullptr)), IMPAWS_STATUS_INVALID_ARGUMENT,
               "NULL path");
      ok &= check(scene == nullptr, "out_scene stays NULL");
      return ok;
    }

    auto c_scene_getters() -> bool
    {
      bool ok = true;
      ImpawsScene handle{make_test_scene()};
      const impaws::SceneData &source = handle.scene.data();

      ImpawsSceneCounts counts = impaws_scene_counts_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_counts(&handle, &counts)), IMPAWS_STATUS_OK, "counts");
      ok &= eq(counts.nodes, 2, "nodes");
      ok &= eq(counts.root_nodes, 1, "root_nodes");
      ok &= eq(counts.meshes, 1, "meshes");
      ok &= eq(counts.materials, 1, "materials");
      ok &= eq(counts.textures, 0, "textures");
      ok &= eq(counts.images, 0, "images");
      ok &= eq(counts.skeletons, 0, "skeletons");
      ok &= eq(counts.clips, 0, "clips");
      ok &= eq(counts.baked_clips, 0, "baked_clips");
      ok &= eq(counts.cameras, 0, "cameras");
      ok &= eq(counts.lights, 0, "lights");
      ok &= eq(counts.metadata, 1, "metadata");
      ok &= eq(counts.struct_size, sizeof(ImpawsSceneCounts), "counts struct_size kept");

      ImpawsSceneInfo info = impaws_scene_info_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_info(&handle, &info)), IMPAWS_STATUS_OK, "info");
      ok &= eq(static_cast<u64>(info.source_format), IMPAWS_FORMAT_GLB, "source_format");
      ok &= check(view_equals(info.generator, "tests"), "generator");
      ok &= eq(info.root_nodes.count, 1, "root node count");
      ok &= check(info.root_nodes.data == source.root_nodes.data(), "root nodes are zero-copy");
      ok &= eq(info.metadata.begin, 0, "scene metadata begin");
      ok &= eq(info.metadata.count, 1, "scene metadata count");
      ok &= check(info.source_unit_to_metres == 1.0, "unit");

      ImpawsNode root = impaws_node_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_node(&handle, 0, &root)), IMPAWS_STATUS_OK, "node 0");
      ok &= check(view_equals(root.name, "root"), "node 0 name");
      ok &= eq(root.parent, IMPAWS_INVALID_INDEX, "node 0 parent");
      ok &= eq(root.children.count, 1, "node 0 children");
      ok &= check(root.children.data != nullptr && root.children.data[0] == 1, "node 0 child index");
      ok &= eq(root.meshes.count, 0, "node 0 meshes");
      ok &= eq(root.camera, IMPAWS_INVALID_INDEX, "node 0 camera");
      ok &= eq(root.light, IMPAWS_INVALID_INDEX, "node 0 light");
      ok &= check(root.translation.x == 1.0f && root.translation.y == 2.0f && root.translation.z == 3.0f,
                  "node 0 translation");
      ok &= check(root.rotation.x == 0.0f && root.rotation.y == 0.0f && root.rotation.z == 0.0f &&
                      root.rotation.w == 1.0f,
                  "node 0 rotation is x, y, z, w");
      ok &= check(root.world_matrix.m[12] == 1.0f && root.world_matrix.m[13] == 2.0f &&
                      root.world_matrix.m[14] == 3.0f && root.world_matrix.m[15] == 1.0f,
                  "node 0 world matrix is column-major");
      ok &= check(root.local_matrix.m[0] == 1.0f && root.local_matrix.m[5] == 1.0f, "node 0 local matrix");
      ok &= eq(root.metadata.count, 1, "node 0 metadata");

      ImpawsNode child = impaws_node_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_node(&handle, 1, &child)), IMPAWS_STATUS_OK, "node 1");
      ok &= check(view_equals(child.name, "child"), "node 1 name");
      ok &= eq(child.parent, 0, "node 1 parent");
      ok &= eq(child.meshes.count, 1, "node 1 meshes");
      ok &= check(child.meshes.data == source.nodes[1].meshes.data(), "node 1 mesh list is zero-copy");
      ok &= check(child.scale.x == 2.0f && child.scale.y == 2.0f && child.scale.z == 2.0f, "node 1 scale");
      ok &= eq(child.flags, IMPAWS_NODE_NON_TRS, "node 1 flags");

      ImpawsMesh mesh = impaws_mesh_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_mesh(&handle, 0, &mesh)), IMPAWS_STATUS_OK, "mesh");
      ok &= check(view_equals(mesh.name, "tri"), "mesh name");
      ok &= eq(static_cast<u64>(mesh.primitive), IMPAWS_PRIMITIVE_TRIANGLES, "mesh primitive");
      ok &= eq(mesh.vertex_count, 3, "mesh vertex_count");
      ok &= eq(mesh.material, 0, "mesh material");
      ok &= eq(mesh.skeleton, IMPAWS_INVALID_INDEX, "mesh skeleton");
      ok &= check(mesh.bounds.max.x == 1.0f && mesh.bounds.max.y == 1.0f && mesh.bounds.max.z == 0.0f, "bounds");
      ok &= eq(mesh.indices.count, 3, "index count");
      ok &= eq(mesh.indices.index_size, 2, "index size");
      ok &= check(mesh.indices.data == source.meshes[0].indices.narrow.data(), "indices are zero-copy");
      ok &= eq(mesh.positions.count, 3, "position count");
      ok &= check(static_cast<const void *>(mesh.positions.data) ==
                      static_cast<const void *>(source.meshes[0].positions.data()),
                  "positions are zero-copy");
      ok &= check(mesh.positions.data[1].x == 1.0f && mesh.positions.data[2].y == 1.0f, "position values");
      ok &= eq(mesh.normals.count, 0, "no normals");
      ok &= eq(mesh.tangents.count, 0, "no tangents");
      ok &= eq(mesh.uv_set_count, 1, "uv_set_count");
      ok &= eq(mesh.color_set_count, 0, "color_set_count");
      ok &= eq(mesh.skin_set_count, 0, "skin_set_count");
      ok &= eq(mesh.morph_target_count, 0, "morph_target_count");
      ok &= eq(mesh.custom_attribute_count, 0, "custom_attribute_count");

      ImpawsUvSet uv = impaws_uv_set_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_uv_set(&handle, 0, 0, &uv)), IMPAWS_STATUS_OK, "uv set");
      ok &= check(view_equals(uv.name, "uv0"), "uv set name");
      ok &= eq(uv.uv.count, 3, "uv count");
      ok &= check(uv.uv.data[1].x == 1.0f && uv.uv.data[2].y == 1.0f, "uv values");

      ImpawsMaterial material = impaws_material_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_material(&handle, 0, &material)), IMPAWS_STATUS_OK, "material");
      ok &= check(view_equals(material.name, "paint"), "material name");
      ok &= eq(static_cast<u64>(material.alpha_mode), IMPAWS_ALPHA_MODE_MASK, "alpha mode");
      ok &= check(material.alpha_cutoff == 0.4f, "alpha cutoff");
      ok &= eq(material.flags, IMPAWS_MATERIAL_DOUBLE_SIDED, "material flags");
      ok &= eq(material.extensions, IMPAWS_MATERIAL_EXT_IOR, "material extensions");
      ok &= check(material.base_color_factor.x == 0.25f && material.base_color_factor.y == 0.5f &&
                      material.base_color_factor.z == 0.75f && material.base_color_factor.w == 1.0f,
                  "base color factor");
      ok &= check(material.metallic_factor == 1.0f && material.roughness_factor == 0.5f, "metal-rough factors");
      ok &= check(material.ior == 1.4f, "ior");
      ok &= eq(material.base_color_texture.texture, IMPAWS_INVALID_INDEX, "no base color texture");
      ok &= check(material.base_color_texture.scale == 1.0f && material.base_color_texture.transform.scale.x == 1.0f,
                  "texture ref defaults");
      ok &= check(material.emissive_strength == 1.0f, "emissive strength default");

      ImpawsMetadataEntry meta = impaws_metadata_entry_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_metadata(&handle, 0, &meta)), IMPAWS_STATUS_OK, "metadata");
      ok &= check(view_equals(meta.key, "author"), "metadata key");
      ok &= eq(static_cast<u64>(meta.type), IMPAWS_META_STRING, "metadata type");
      ok &= check(view_equals(meta.string, "ias"), "metadata string");
      ok &= eq(static_cast<u64>(meta.b), 0, "metadata bool");
      return ok;
    }

    auto c_getters_out_of_range() -> bool
    {
      bool ok = true;
      ImpawsScene handle{make_test_scene()};
      const u64 bad = IMPAWS_STATUS_INVALID_ARGUMENT;

      ImpawsNode node = impaws_node_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_node(&handle, 2, &node)), bad, "node 2");
      ok &= eq(static_cast<u64>(impaws_scene_get_node(&handle, IMPAWS_INVALID_INDEX, &node)), bad, "node -1");
      ImpawsMesh mesh = impaws_mesh_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_mesh(&handle, 1, &mesh)), bad, "mesh 1");
      ImpawsMaterial material = impaws_material_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_material(&handle, 1, &material)), bad, "material 1");
      ImpawsMetadataEntry meta = impaws_metadata_entry_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_metadata(&handle, 1, &meta)), bad, "metadata 1");
      ImpawsUvSet uv = impaws_uv_set_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_uv_set(&handle, 0, 1, &uv)), bad, "uv set 1");
      ok &= eq(static_cast<u64>(impaws_scene_get_uv_set(&handle, 1, 0, &uv)), bad, "uv set of mesh 1");
      ImpawsColorSet colors = impaws_color_set_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_color_set(&handle, 0, 0, &colors)), bad, "color set 0");
      ImpawsSkinSet skin = impaws_skin_set_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_skin_set(&handle, 0, 0, &skin)), bad, "skin set 0");
      ImpawsMorphTarget morph = impaws_morph_target_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_morph_target(&handle, 0, 0, &morph)), bad, "morph target 0");
      ImpawsCustomAttribute custom = impaws_custom_attribute_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_custom_attribute(&handle, 0, 0, &custom)), bad, "custom 0");
      ImpawsTexture texture = impaws_texture_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_texture(&handle, 0, &texture)), bad, "texture 0");
      ImpawsImage image = impaws_image_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_image(&handle, 0, &image)), bad, "image 0");
      ImpawsSkeleton skeleton = impaws_skeleton_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_skeleton(&handle, 0, &skeleton)), bad, "skeleton 0");
      ImpawsAnimationClip clip = impaws_animation_clip_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_clip(&handle, 0, &clip)), bad, "clip 0");
      ImpawsChannel channel = impaws_channel_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_channel(&handle, 0, 0, &channel)), bad, "channel of clip 0");
      ImpawsBakedClip baked = impaws_baked_clip_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_baked_clip(&handle, 0, &baked)), bad, "baked clip 0");
      ImpawsCamera camera = impaws_camera_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_camera(&handle, 0, &camera)), bad, "camera 0");
      ImpawsLight light = impaws_light_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_light(&handle, 0, &light)), bad, "light 0");
      ImpawsReportEntry entry = impaws_report_entry_init();
      ok &= eq(static_cast<u64>(impaws_scene_get_node(&handle, 0, nullptr)), bad, "NULL out node");
      ok &= eq(static_cast<u64>(impaws_report_get_entry(nullptr, 0, &entry)), bad, "NULL report");
      ok &= eq(static_cast<u64>(impaws_export_result_get_file(nullptr, 0, nullptr)), bad, "NULL export result");
      ok &= eq(static_cast<u64>(impaws_decoded_image_get_view(nullptr, nullptr)), bad, "NULL decoded image");

      // A failed getter clears the view.
      ok &= eq(static_cast<u64>(impaws_scene_get_node(&handle, 1, &node)), IMPAWS_STATUS_OK, "node 1");
      ok &= check(node.scale.x == 2.0f, "node 1 is there");
      ok &= eq(static_cast<u64>(impaws_scene_get_node(&handle, 2, &node)), bad, "node 2 again");
      ok &= check(node.scale.x == 0.0f && node.name.data == nullptr, "a failed getter leaves nothing old");
      ok &= eq(node.struct_size, sizeof(ImpawsNode), "failed getter keeps struct_size");
      ok &= eq(node.parent, 0, "failed getter clears");
      return ok;
    }

    auto c_partial_view() -> bool
    {
      bool ok = true;
      ImpawsScene handle{make_test_scene()};

      // A view whose struct_size ends right after vertex_count: only what is inside it is written.
      const size_t partial_size = offsetof(ImpawsMesh, vertex_count) + sizeof(uint32_t);
      ImpawsMesh mesh;
      std::memset(&mesh, 0xAB, sizeof(mesh));
      mesh.struct_size = static_cast<uint32_t>(partial_size);
      ok &= eq(static_cast<u64>(impaws_scene_get_mesh(&handle, 0, &mesh)), IMPAWS_STATUS_OK, "partial mesh");
      ok &= eq(mesh.struct_size, partial_size, "struct_size stays as the caller set it");
      ok &= check(view_equals(mesh.name, "tri"), "the name is inside struct_size");
      ok &= eq(mesh.vertex_count, 3, "vertex_count is inside struct_size");

      bool untouched = true;
      // SAFETY: mesh is a plain C struct of sizeof(ImpawsMesh) bytes.
      AU_UNSAFE const auto *raw = reinterpret_cast<const unsigned char *>(&mesh);
      for (size_t i = partial_size; i < sizeof(ImpawsMesh); ++i)
      {
        if (raw[i] != 0xAB)
          untouched = false;
      }
      ok &= check(untouched, "bytes after struct_size are untouched");

      // A view from a newer header (larger struct_size) is filled as far as this library knows it.
      struct Bigger
      {
        ImpawsMesh mesh;
        unsigned char extra[16];
      } bigger;

      std::memset(&bigger, 0xCD, sizeof(bigger));
      bigger.mesh.struct_size = sizeof(Bigger);
      ok &= eq(static_cast<u64>(impaws_scene_get_mesh(&handle, 0, &bigger.mesh)), IMPAWS_STATUS_OK, "larger view");
      ok &= eq(bigger.mesh.struct_size, sizeof(Bigger), "larger struct_size kept");
      ok &= eq(bigger.mesh.vertex_count, 3, "larger view is filled");
      bool extra_untouched = true;
      for (unsigned char byte : bigger.extra)
      {
        if (byte != 0xCD)
          extra_untouched = false;
      }
      ok &= check(extra_untouched, "the bytes of a newer header are untouched");

      // A struct_size that can't hold itself is a mistake.
      ImpawsMesh broken;
      std::memset(&broken, 0, sizeof(broken));
      broken.struct_size = 2;
      ok &= eq(static_cast<u64>(impaws_scene_get_mesh(&handle, 0, &broken)), IMPAWS_STATUS_INVALID_ARGUMENT,
               "struct_size too small");
      broken.struct_size = 0;
      ok &= eq(static_cast<u64>(impaws_scene_get_mesh(&handle, 0, &broken)), IMPAWS_STATUS_INVALID_ARGUMENT,
               "struct_size zero");
      ok &= eq(broken.vertex_count, 0, "nothing written for a bad struct_size");
      return ok;
    }

    auto c_import_options() -> bool
    {
      bool ok = true;
      const char data[] = "some unknown bytes";
      ImpawsScene *scene = nullptr;
      ImpawsReport *report = nullptr;

      // Defaults: NULL options and zeroed options work, and reach the unsupported importer.
      ok &= eq(static_cast<u64>(impaws_scene_parse(data, 18, nullptr, nullptr, &scene, &report)),
               IMPAWS_STATUS_UNSUPPORTED, "NULL options");
      impaws_report_destroy(report);
      ImpawsImportOptions options = impaws_import_options_init();
      ok &= eq(static_cast<u64>(impaws_scene_parse(data, 18, "", &options, &scene, nullptr)), IMPAWS_STATUS_UNSUPPORTED,
               "zeroed options");

      // A zero limit means the default; a set one is applied.
      ImpawsLimits limits = impaws_limits_init();
      limits.max_input_bytes = 4;
      options.limits = &limits;
      ok &= eq(static_cast<u64>(impaws_scene_parse(data, 18, nullptr, &options, &scene, nullptr)),
               IMPAWS_STATUS_LIMIT_EXCEEDED, "max_input_bytes");

      // Fields beyond struct_size are not read, even when they are set.
      options.struct_size = static_cast<uint32_t>(offsetof(ImpawsImportOptions, limits));
      ok &= eq(static_cast<u64>(impaws_scene_parse(data, 18, nullptr, &options, &scene, nullptr)),
               IMPAWS_STATUS_UNSUPPORTED, "limits beyond struct_size are ignored");

      // A larger struct_size (a newer header) only has sizeof read.
      struct Bigger
      {
        ImpawsImportOptions options;
        unsigned char extra[32];
      } bigger;

      std::memset(&bigger, 0, sizeof(bigger));
      bigger.options.struct_size = sizeof(Bigger);
      bigger.options.limits = &limits;
      ok &= eq(static_cast<u64>(impaws_scene_parse(data, 18, nullptr, &bigger.options, &scene, nullptr)),
               IMPAWS_STATUS_LIMIT_EXCEEDED, "larger struct_size");

      // A struct_size that can't hold itself is an invalid argument, and the report says so.
      options.struct_size = 2;
      ok &= eq(static_cast<u64>(impaws_scene_parse(data, 18, nullptr, &options, &scene, &report)),
               IMPAWS_STATUS_INVALID_ARGUMENT, "struct_size too small");
      ok &= eq(impaws_report_get_entry_count(report), 1, "report for a bad struct_size");
      impaws_report_destroy(report);
      options.struct_size = 0;
      ok &= eq(static_cast<u64>(impaws_scene_parse(data, 18, nullptr, &options, &scene, nullptr)),
               IMPAWS_STATUS_INVALID_ARGUMENT, "struct_size zero");

      // scene_index and curve_tolerance conversions are not observable yet, but must be accepted.
      options = impaws_import_options_init();
      options.scene_index = 3;
      options.curve_tolerance = 0.01f;
      options.flags = IMPAWS_IMPORT_NO_EXTERNAL_FILES;
      ok &= eq(static_cast<u64>(impaws_scene_parse(data, 18, nullptr, &options, &scene, nullptr)),
               IMPAWS_STATUS_UNSUPPORTED, "scene_index and curve_tolerance");
      ok &= check(scene == nullptr, "no scene on failure");
      return ok;
    }

    static auto c_log(void *user_data, const ImpawsReportEntry *entry) -> void
    {
      auto *counter = static_cast<CLogCounter *>(user_data);
      counter->calls++;
      counter->last_status = entry->status;
      counter->message_ok = entry->struct_size == sizeof(ImpawsReportEntry) && entry->message.size > 0 &&
                            entry->message.data[entry->message.size] == '\0';
    }

    auto c_import_reports_and_log() -> bool
    {
      bool ok = true;
      const char data[] = "some unknown bytes";
      ImpawsScene *scene = nullptr;
      ImpawsReport *report = nullptr;
      CLogCounter counter;

      ImpawsImportOptions options = impaws_import_options_init();
      options.log = &ApiBlock::c_log;
      options.log_user_data = &counter;
      ok &= eq(static_cast<u64>(impaws_scene_parse(data, 18, nullptr, &options, &scene, &report)),
               IMPAWS_STATUS_UNSUPPORTED, "import");
      ok &= eq(static_cast<u64>(counter.calls), 1, "the C log callback ran once");
      ok &= eq(static_cast<u64>(counter.last_status), IMPAWS_STATUS_UNSUPPORTED, "log status");
      ok &= check(counter.message_ok, "the log entry is complete");

      ok &= check(report != nullptr, "a report is produced");
      ok &= eq(impaws_report_get_entry_count(report), 1, "one entry");
      ImpawsReportEntry entry = impaws_report_entry_init();
      ok &= eq(static_cast<u64>(impaws_report_get_entry(report, 0, &entry)), IMPAWS_STATUS_OK, "get entry");
      ok &= eq(static_cast<u64>(entry.severity), IMPAWS_SEVERITY_ERROR, "severity");
      ok &= eq(static_cast<u64>(entry.status), IMPAWS_STATUS_UNSUPPORTED, "status");
      ok &= check(entry.message.size > 0 && entry.message.data != nullptr, "message");
      ok &= check(view_equals(entry.message, "import: unrecognised format"), "message text");
      ok &= eq(entry.source_file.size, 0, "no source file");
      ok &= eq(entry.line, 0, "no line");
      ok &= eq(static_cast<u64>(impaws_report_get_entry(report, 1, &entry)), IMPAWS_STATUS_INVALID_ARGUMENT,
               "entry out of range");
      impaws_report_destroy(report);

      // A C-level argument error also lands in the report.
      report = nullptr;
      ok &= eq(static_cast<u64>(impaws_scene_load(nullptr, nullptr, &scene, &report)), IMPAWS_STATUS_INVALID_ARGUMENT,
               "NULL path");
      ok &= eq(impaws_report_get_entry_count(report), 1, "argument error report");
      impaws_report_destroy(report);

      // A missing file.
      report = nullptr;
      ok &= eq(static_cast<u64>(impaws_scene_load("/nonexistent-impaws-dir/none.glb", nullptr, &scene, &report)),
               IMPAWS_STATUS_IO_ERROR, "missing file");
      ok &= eq(impaws_report_get_entry_count(report), 1, "missing file report");
      impaws_report_destroy(report);
      return ok;
    }

    auto c_refused_operations() -> bool
    {
      bool ok = true;
      ImpawsScene handle{make_test_scene()};
      ImpawsReport *report = nullptr;
      ImpawsScene *out_scene = nullptr;

      ImpawsProcessOptions process_options = impaws_process_options_init();
      ok &= eq(static_cast<u64>(impaws_scene_process(&handle, &process_options, &out_scene, &report)), IMPAWS_STATUS_OK,
               "process");
      ok &= eq(impaws_report_get_entry_count(report), 0, "process report");
      impaws_report_destroy(report);
      impaws_scene_destroy(out_scene);
      process_options.steps = 0x80000000u;
      out_scene = nullptr;
      ok &= eq(static_cast<u64>(impaws_scene_process(&handle, &process_options, &out_scene, nullptr)),
               IMPAWS_STATUS_INVALID_ARGUMENT, "process with a step that does not exist");
      ok &= check(out_scene == nullptr, "no scene on failure");
      ok &= eq(static_cast<u64>(impaws_scene_process(nullptr, nullptr, &out_scene, nullptr)),
               IMPAWS_STATUS_INVALID_ARGUMENT, "process NULL scene");

      ImpawsExportResult *result = nullptr;
      report = nullptr;
      ok &= eq(static_cast<u64>(impaws_scene_export_memory(&handle, IMPAWS_FORMAT_FBX, nullptr, &result, &report)),
               IMPAWS_STATUS_UNSUPPORTED, "export_memory");
      ok &= check(result == nullptr, "no export result on failure");
      ok &= eq(impaws_report_get_entry_count(report), 1, "export report");
      impaws_report_destroy(report);
      ok &= eq(static_cast<u64>(impaws_scene_export_file(&handle, "out.fbx", nullptr, nullptr)),
               IMPAWS_STATUS_UNSUPPORTED, "export_file");

      ok &= eq(static_cast<u64>(impaws_scene_export_memory(&handle, IMPAWS_FORMAT_GLTF, nullptr, &result, nullptr)),
               IMPAWS_STATUS_OK, "export_memory to glTF");
      ok &= eq(impaws_export_result_get_file_count(result), 2, "a file and its data");
      ImpawsExportedFile file = impaws_exported_file_init();
      ok &= check(impaws_export_result_get_file(result, 1, &file) == IMPAWS_STATUS_OK && file.bytes.size != 0 &&
                      StringView(file.name.data, file.name.size) == "scene.bin",
                  "the second file");
      impaws_export_result_destroy(result);

      ImpawsDecodedImage *image = nullptr;
      ok &= eq(static_cast<u64>(impaws_scene_decode_image(&handle, 0, nullptr, &image, nullptr)),
               IMPAWS_STATUS_INVALID_ARGUMENT, "decode with no images");
      ok &= check(image == nullptr, "no decoded image on failure");
      return ok;
    }
  };

  test::AutoRegister<ApiBlock> g_api_block;
} // namespace

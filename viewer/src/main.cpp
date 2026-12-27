// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// The viewer itself: it draws the model and the panels. The page only gives it files and decoded images.

#include <auxid/macros.hpp>
#include <auxid/validator.hpp>

#include <cfloat>
#include <cmath>
#include <utility>

#include <emscripten.h>
#include <imgui.h>

#if !defined(VIEWER_USES_WEBGL2)
#  include <webgpu/webgpu.h>
#endif

import auxid;
import iamath;
import iavis;
import iavis.gui;
import impaws;
import impaws.viewer;

using namespace au;
using namespace iamath;
namespace viewer = impaws::viewer;

AU_PROFILE(trusted, "it calls Dear ImGui, the page calls it with pointers, and one thread runs everything");

namespace
{
  struct Part
  {
    u32 node{0};
    u32 mesh{0};
    iavis::Geometry geometry{};
    iavis::Material material{};
    viewer::Geometry moving{}; ///< The vertices, if they move on their own.
    impaws::Aabb shape{};      ///< The bounds of the geometry.
    mat4 transform{};
    impaws::Aabb bounds{}; ///< In the view.
    iavis::Entity entity{};
  };

  /// A model with what is drawn of it.
  struct Model
  {
    impaws::Scene data;
    iavis::Scene scene;
    impaws::Report report{};
    String path{};
    Vec<String> missing{};
    viewer::NodeTree tree{};
    u32 selected{impaws::INVALID_INDEX};
    u64 triangle_count{0};
    u64 vertex_count{0};
    // One for each image that a base color uses.
    Vec<iavis::Texture> textures{};
    iavis::Texture white{};
    Vec<Part> parts{};
    mat4 fit{}; ///< From the world of the file to the view.
    f32 floor_height{0.0f};
    iavis::Material floor_material{};
    iavis::Entity floor{};
    // The animation that is shown, or none for the model at rest.
    Option<u32> clip{};
    viewer::Playback playback{};
    bool is_moved{false}; ///< What is drawn is from another time.
  };

  enum class Stage : i32
  {
    Failed = -1,
    Starting = 0,
    Ready = 1,
  };

  struct App
  {
    Stage stage{Stage::Starting};
    String error{};
    u32 width{1280};
    u32 height{720};
    f32 scale{1.0f};
    bool is_mac{false};
    // The scenes go before the context.
    Option<iavis::Context> context{};
    viewer::FileSet files{};
    // The next one is made while the last one is still seen.
    Option<Model> next{};
    Option<Model> model{};
    // For the GUI while there is no model.
    Option<iavis::Scene> nothing{};
    Option<iavis::Gui> gui{};
    viewer::OrbitCamera camera{};
    // Why the last model could not be opened, and what the importer said.
    String failure{};
    impaws::Report failure_report{};
    String busy{};
    char filter[128]{};
    bool has_floor{true};
    bool has_shadows{true};
    bool has_panel{true};
    f32 panel_width{0.0f};
    f64 last_time{0.0};
    bool is_time_held{false};
    bool is_old{true};
  };

  App g_app;

  // Only what a 32-bit program can hold.
  constexpr u64 MAX_ARENA_BYTES = u64{3} << 29;

#if defined(VIEWER_USES_WEBGL2)
  // With WebGL 2, the surface is the selector itself.
  auto create_canvas_surface(void *, void *user_data) -> void *
  {
    return user_data;
  }
#else
  auto create_canvas_surface(void *instance, void *user_data) -> void *
  {
    WGPUEmscriptenSurfaceSourceCanvasHTMLSelector source = WGPU_EMSCRIPTEN_SURFACE_SOURCE_CANVAS_HTML_SELECTOR_INIT;
    source.selector = WGPUStringView{static_cast<const char *>(user_data), WGPU_STRLEN};
    WGPUSurfaceDescriptor description = WGPU_SURFACE_DESCRIPTOR_INIT;
    description.nextInChain = &source.chain;
    return wgpuInstanceCreateSurface(static_cast<WGPUInstance>(instance), &description);
  }
#endif

  auto stop(const Error &error) -> void
  {
    g_app.error = error.describe();
    g_app.stage = Stage::Failed;
    auxid::get_thread_logger().error("{}", g_app.error);
  }

  auto set_up(iavis::Context context) -> Result<void>
  {
    AU_TRY_DISCARD(context.resize(g_app.width, g_app.height));
    context.set_background_color({0.045f, 0.055f, 0.075f});
    context.set_has_shadows(true);
    const iavis::Light lights[] = {
        // The first one casts the shadows.
        {.position = vec3(7.0f, 14.0f, 9.0f),
         .ambient = filled(0.16f),
         .diffuse = vec3(0.95f, 0.93f, 0.88f),
         .specular = filled(0.18f)},
        {.position = vec3(-12.0f, 5.0f, -6.0f), .diffuse = vec3(0.22f, 0.27f, 0.36f), .specular = vec3{}},
    };
    AU_TRY_DISCARD(context.set_lights(lights));
    g_app.nothing = AU_TRY(context.create_scene());
    g_app.gui = AU_TRY(iavis::Gui::create(context, {.scale = g_app.scale, .is_mac = g_app.is_mac}));
    g_app.gui->connect_to_page();
    // The page keeps no settings for it.
    ImGui::GetIO().IniFilename = nullptr;
    g_app.context = std::move(context);
    return {};
  }

  auto show_part(Model &model, Part &part) -> Result<void>
  {
    const bool is_shown = model.tree.is_shown(part.node);
    if (is_shown && part.entity.is_none())
      part.entity = AU_TRY(model.scene.create_entity(part.geometry, part.material, part.transform));
    if (!is_shown && !part.entity.is_none())
    {
      model.scene.destroy_entity(part.entity);
      part.entity = {};
    }
    return {};
  }

  auto to_vertices(const viewer::Geometry &geometry) -> Vec<iavis::GeometryVertex>
  {
    Vec<iavis::GeometryVertex> vertices;
    vertices.reserve(geometry.vertices.size());
    for (const viewer::Vertex &v : geometry.vertices)
      vertices.push_back({.position = v.position, .u = v.uv.x, .normal = v.normal, .v = v.uv.y});
    return vertices;
  }

  /// Puts everything that is shown where it is at the time of the animation.
  auto move_parts(Model &model) -> Result<void>
  {
    const impaws::SceneData &data = model.data.data();
    const viewer::Pose pose =
        model.clip.has_value() ? viewer::pose_at(data, *model.clip, model.playback.time()) : viewer::rest_pose(data);
    for (Part &part : model.parts)
    {
      if (part.entity.is_none())
        continue;
      if (viewer::is_deformed(data.meshes[part.mesh]))
      {
        viewer::move_geometry(data, pose, part.node, part.mesh, part.moving);
        part.shape = part.moving.bounds;
        AU_TRY_DISCARD(model.scene.update_geometry(part.geometry, to_vertices(part.moving)));
      }
      part.transform = model.fit * viewer::placement(data, pose, part.node, part.mesh);
      part.bounds = viewer::moved(part.shape, part.transform);
      AU_TRY_DISCARD(model.scene.set_entity_transform(part.entity, part.transform));
    }
    model.is_moved = false;
    return {};
  }

  auto show_floor(Model &model) -> Result<void>
  {
    if (g_app.has_floor && model.floor.is_none())
    {
      constexpr f32 THICKNESS = 0.1f;
      const vec3 middle(0.0f, model.floor_height - THICKNESS * 0.5f - 0.005f, 0.0f);
      const vec3 size(viewer::VIEW_RADIUS * 6.0f, THICKNESS, viewer::VIEW_RADIUS * 6.0f);
      model.floor = AU_TRY(
          model.scene.create_entity(model.scene.cube_geometry(), model.floor_material, compose(middle, quat{}, size)));
    }
    if (!g_app.has_floor && !model.floor.is_none())
    {
      model.scene.destroy_entity(model.floor);
      model.floor = {};
    }
    return {};
  }

  /// None is the model at rest.
  auto choose_clip(Model &model, Option<u32> clip) -> void
  {
    model.clip = clip;
    model.playback.start(clip.has_value() ? model.data->clips[*clip].duration : 0.0f);
    model.is_moved = true;
  }

  auto play_or_pause(Model &model) -> void
  {
    if (!model.clip.has_value())
      choose_clip(model, 0);
    else if (model.playback.is_playing())
      model.playback.pause();
    else
      model.playback.play();
    model.is_moved = true;
  }

  /// The images are still missing after it. The page decodes them.
  auto open_model(impaws::Report &report) -> Result<void>
  {
    const auto file = g_app.files.find_model();
    if (!file.has_value())
      return fail(Status::NotFound, "there is no glTF, FBX, OBJ, STL or PLY file among the opened files");
    g_app.files.set_model(*file);
    const StringView path = g_app.files.path_of(*file);
    const usize dot = path.find_last_of(".");
    impaws::ImportOptions options{.flags = impaws::ImportFlags::RebaseLargeCoordinates};
    options.limits.max_arena_bytes = MAX_ARENA_BYTES;
    auto data =
        AU_TRY(impaws::Scene::parse(g_app.files.bytes_of(*file), path.substr(dot + 1), options, report, g_app.files));

    auto scene = AU_TRY(g_app.context->create_scene());
    const u8 white[] = {255, 255, 255, 255};
    const auto white_texture =
        AU_TRY(scene.create_texture({.width = 1, .height = 1, .texels = white, .has_mip_maps = false}));
    Model model{.data = std::move(data), .scene = std::move(scene), .path = String(path), .white = white_texture};
    model.missing = viewer::what_is_missing(model.data.data());
    model.tree = viewer::NodeTree(model.data.data());
    model.textures.resize(model.data->images.size());
    for (usize i = 0; i < model.textures.size(); ++i)
    {
      const impaws::ImageData &image = model.data->images[i];
      if (image.encoding != impaws::ImageEncoding::Rgba8Raw || image.bytes.empty() ||
          image.bytes.size() != usize{image.width} * image.height * 4)
        continue;
      model.textures[i] =
          AU_TRY(model.scene.create_texture({.width = image.width, .height = image.height, .texels = image.bytes}));
    }
    g_app.next = std::move(model);
    return {};
  }

  auto show_model() -> Result<void>
  {
    if (!g_app.next.has_value())
      return fail(Status::InvalidArgument, "no model is open");
    Model &model = *g_app.next;
    const impaws::SceneData &data = model.data.data();

    Vec<iavis::Material> materials;
    for (u32 i = 0; i < data.materials.size(); ++i)
    {
      const u32 image = viewer::base_color_image(data, i);
      const bool has_image = image != impaws::INVALID_INDEX && !model.textures[image].is_none();
      const vec4 &color = data.materials[i].base_color_factor;
      materials.push_back(AU_TRY(model.scene.create_material({
          .texture = has_image ? model.textures[image] : model.white,
          .color = {color.x, color.y, color.z},
      })));
    }

    struct Shape
    {
      iavis::Geometry geometry{};
      impaws::Aabb bounds{};
    };

    Vec<Shape> shapes;
    shapes.resize(data.meshes.size());
    const viewer::Pose rest = viewer::rest_pose(data);
    Option<impaws::Aabb> bounds;
    for (u32 node = 0; node < data.nodes.size(); ++node)
    {
      for (const u32 mesh : data.nodes[node].meshes)
      {
        if (!viewer::is_drawable(data.meshes[mesh]))
          continue;
        Part part{.node = node, .mesh = mesh, .material = materials[data.meshes[mesh].material]};
        // Nodes can share a mesh, but not one that each of them can bend in its own way.
        const bool is_deformed = !data.clips.empty() && viewer::is_deformed(data.meshes[mesh]);
        Shape shape = is_deformed ? Shape{} : shapes[mesh];
        if (shape.geometry.is_none())
        {
          viewer::Geometry geometry = viewer::make_geometry(data, rest, node, mesh);
          shape = {.geometry = AU_TRY(model.scene.create_geometry(to_vertices(geometry), geometry.indices)),
                   .bounds = geometry.bounds};
          if (is_deformed)
            part.moving = std::move(geometry);
          else
            shapes[mesh] = shape;
        }
        model.triangle_count += data.meshes[mesh].indices.count() / 3;
        model.vertex_count += data.meshes[mesh].vertex_count;
        part.geometry = shape.geometry;
        part.shape = shape.bounds;
        part.transform = viewer::placement(data, rest, node, mesh);
        part.bounds = viewer::moved(part.shape, part.transform);
        bounds = bounds.has_value() ? viewer::joined(*bounds, part.bounds) : part.bounds;
        model.parts.push_back(std::move(part));
      }
    }

    model.fit = viewer::fit_to_view(bounds.value_or(impaws::Aabb{}));
    for (Part &part : model.parts)
    {
      part.transform = model.fit * part.transform;
      part.bounds = viewer::moved(part.bounds, model.fit);
      AU_TRY_DISCARD(show_part(model, part));
    }
    model.floor_height = viewer::moved(bounds.value_or(impaws::Aabb{}), model.fit).min.y;
    model.floor_material =
        AU_TRY(model.scene.create_material({.texture = model.white, .color = {0.16f, 0.17f, 0.19f}}));
    AU_TRY_DISCARD(show_floor(model));
    if (!data.clips.empty())
      choose_clip(model, 0);

    g_app.model = std::move(*g_app.next);
    g_app.next.reset();
    g_app.camera.reset();
    g_app.is_old = true;
    return {};
  }

  // -----------------------------------------------------------------------------
  // What the user can do
  // -----------------------------------------------------------------------------

  /// The page asks for them, and opens what the user takes.
  auto choose_files(bool wants_folder) -> void
  {
    EM_ASM({ Module['chooseFiles']($0); }, wants_folder ? 1 : 0);
  }

  auto open_example() -> void
  {
    EM_ASM({ Module['openExample'](); });
  }

  auto close_model() -> void
  {
    g_app.model.reset();
    g_app.files.clear();
    g_app.filter[0] = '\0';
    EM_ASM({ document.title = 'Impaws viewer'; });
  }

  auto set_hidden(Model &model, u32 node, bool is_hidden) -> Result<void>
  {
    model.tree.set_hidden(node, is_hidden);
    for (Part &part : model.parts)
    {
      if (model.tree.is_within(part.node, node))
        AU_TRY_DISCARD(show_part(model, part));
    }
    // What was hidden has not moved in the meantime.
    model.is_moved = model.clip.has_value();
    return {};
  }

  /// Of a node and what is below it, in the view.
  auto bounds_of(const Model &model, u32 node) -> Option<impaws::Aabb>
  {
    Option<impaws::Aabb> bounds;
    for (const Part &part : model.parts)
    {
      if (model.tree.is_within(part.node, node))
        bounds = bounds.has_value() ? viewer::joined(*bounds, part.bounds) : part.bounds;
    }
    return bounds;
  }

  auto look_at_selected() -> void
  {
    if (!g_app.model.has_value() || g_app.model->selected == impaws::INVALID_INDEX)
      return g_app.camera.reset();
    if (const auto bounds = bounds_of(*g_app.model, g_app.model->selected); bounds.has_value())
      g_app.camera.frame(*bounds);
  }

  auto use_pointer_and_keys() -> void
  {
    const ImGuiIO &io = ImGui::GetIO();
    if (!io.WantTextInput)
    {
      if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_O))
        choose_files(false);
      if (ImGui::IsKeyPressed(ImGuiKey_F, false))
        look_at_selected();
      if (ImGui::IsKeyPressed(ImGuiKey_Home, false))
        g_app.camera.reset();
    }
    if (io.WantCaptureMouse || !g_app.model.has_value())
      return;
    const f32 right = io.MouseDelta.x / io.DisplaySize.y;
    const f32 down = io.MouseDelta.y / io.DisplaySize.y;
    const bool is_left = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsMouseDown(ImGuiMouseButton_Middle) ||
        (is_left && io.KeyShift))
      g_app.camera.pan(right, down);
    else if (is_left)
      g_app.camera.orbit(right, down);
    if (io.MouseWheel != 0.0f)
      g_app.camera.zoom(std::exp(io.MouseWheel * 0.12f));
    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
      g_app.camera.reset();
  }

  // -----------------------------------------------------------------------------
  // Panels
  // -----------------------------------------------------------------------------

  auto show_text(StringView text) -> void
  {
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    ImGui::PopTextWrapPos();
  }

  auto show_name(StringView name, StringView kind, u32 index) -> void
  {
    if (name.empty())
      show_text(String::format("{} {}", kind, index));
    else
      show_text(name);
  }

  /// A row of a table with two columns. Nothing, if there is nothing to tell.
  auto show_fact(StringView name, StringView value) -> void
  {
    if (value.empty())
      return;
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextUnformatted(name.data(), name.data() + name.size());
    ImGui::PopStyleColor();
    ImGui::TableNextColumn();
    show_text(value);
  }

  auto show_count(StringView name, u64 value) -> void
  {
    if (value > 0)
      show_fact(name, String::format("{}", value));
  }

  auto show_vector(StringView name, const vec3 &v) -> void
  {
    show_fact(name, String::format("{:.4g}, {:.4g}, {:.4g}", v.x, v.y, v.z));
  }

  auto begin_facts(const char *id) -> bool
  {
    if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp))
      return false;
    ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthFixed, 100.0f);
    ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
    return true;
  }

  auto show_messages(const impaws::Report &report) -> void
  {
    for (const impaws::ReportEntry &entry : report.entries())
    {
      const bool is_error = entry.severity == impaws::Severity::Error;
      const bool is_warning = entry.severity == impaws::Severity::Warning;
      ImGui::PushStyleColor(ImGuiCol_Text, is_error     ? ImVec4(0.97f, 0.44f, 0.44f, 1.0f)
                                           : is_warning ? ImVec4(0.98f, 0.75f, 0.30f, 1.0f)
                                                        : ImGui::GetStyleColorVec4(ImGuiCol_Text));
      show_text(String::format("{}: {}", is_error ? "Error" : is_warning ? "Warning" : "Note", entry.message));
      ImGui::PopStyleColor();
      ImGui::Spacing();
    }
  }

  auto show_node_row(Model &model, u32 node) -> Result<void>
  {
    const impaws::Node &data = model.data->nodes[node];
    ImGui::PushID(static_cast<int>(node));
    bool is_visible = !model.tree.is_hidden(node);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {0.0f, 0.0f});
    const bool was_changed = ImGui::Checkbox("##visible", &is_visible);
    ImGui::PopStyleVar();
    if (was_changed)
      AU_TRY_DISCARD(set_hidden(model, node, !is_visible));
    ImGui::SetItemTooltip("Visible");
    ImGui::SameLine(0.0f, 6.0f + static_cast<f32>(model.tree.depth(node)) * 14.0f);

    if (!model.tree.is_shown(node))
      ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    else
      ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_Text));
    const bool has_children = model.tree.has_children(node);
    ImGui::SetNextItemOpen(model.tree.is_open(node));
    // The rows are a flat list, so the tree of Dear ImGui is not used for what is below a node.
    const ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_OpenOnArrow |
                                     ImGuiTreeNodeFlags_SpanAvailWidth |
                                     (has_children ? ImGuiTreeNodeFlags_None : ImGuiTreeNodeFlags_Leaf) |
                                     (model.selected == node ? ImGuiTreeNodeFlags_Selected : ImGuiTreeNodeFlags_None);
    const String name = data.name.empty() ? String::format("Node {}", node) : String(data.name);
    const bool is_open = ImGui::TreeNodeEx("##node", flags, "%s", name.c_str());
    ImGui::PopStyleColor();
    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
      model.selected = node;
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
      look_at_selected();
    if (has_children && is_open != model.tree.is_open(node))
      model.tree.set_open(node, is_open);
    ImGui::PopID();
    return {};
  }

  auto show_nodes(Model &model) -> Result<void>
  {
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::InputTextWithHint("##filter", "Find a node", g_app.filter, sizeof(g_app.filter)))
      model.tree.set_filter(model.data.data(), g_app.filter);

    const f32 below = model.selected == impaws::INVALID_INDEX ? 0.0f : ImGui::GetContentRegionAvail().y * 0.42f;
    if (ImGui::BeginChild("nodes", {0.0f, -below}, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar))
    {
      // Copied, because a click can change the list.
      const Span<const u32> rows = model.tree.rows();
      const Vec<u32> nodes(rows.begin(), rows.end());
      ImGuiListClipper clipper;
      clipper.Begin(static_cast<int>(nodes.size()));
      while (clipper.Step())
      {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
          AU_TRY_DISCARD(show_node_row(model, nodes[static_cast<usize>(i)]));
      }
      if (nodes.empty())
        ImGui::TextDisabled("No node has this name");
    }
    ImGui::EndChild();
    if (model.selected == impaws::INVALID_INDEX)
      return {};

    const impaws::SceneData &data = model.data.data();
    const impaws::Node &node = data.nodes[model.selected];
    ImGui::Separator();
    if (ImGui::BeginChild("node"))
    {
      show_name(node.name, "Node", model.selected);
      if (ImGui::Button("Look at it"))
        look_at_selected();
      ImGui::SameLine();
      if (ImGui::Button("Deselect"))
        model.selected = impaws::INVALID_INDEX;
      if (begin_facts("node facts"))
      {
        show_vector("Position", node.translation);
        show_vector("Scale", node.scale);
        show_count("Children", node.children.size());
        for (const u32 index : node.meshes)
        {
          const impaws::Mesh &mesh = data.meshes[index];
          show_fact("Mesh", mesh.name.empty() ? String::format("Mesh {}", index) : String(mesh.name));
          show_count("Vertices", mesh.vertex_count);
          if (mesh.primitive == impaws::Primitive::Triangles)
            show_count("Triangles", mesh.indices.count() / 3);
          const StringView material = data.materials[mesh.material].name;
          show_fact("Material", material.empty() ? String::format("Material {}", mesh.material) : String(material));
          if (mesh.skeleton != impaws::INVALID_INDEX)
            show_count("Joints", data.skeletons[mesh.skeleton].joint_nodes.size());
          show_count("Morph targets", mesh.morph_targets.size());
        }
        ImGui::EndTable();
      }
    }
    ImGui::EndChild();
    return {};
  }

  auto show_materials(const Model &model) -> void
  {
    const impaws::SceneData &data = model.data.data();
    for (u32 i = 0; i < data.materials.size(); ++i)
    {
      const impaws::Material &material = data.materials[i];
      const vec4 &color = material.base_color_factor;
      ImGui::PushID(static_cast<int>(i));
      ImGui::ColorButton("##color", {color.x, color.y, color.z, 1.0f}, ImGuiColorEditFlags_None, {18.0f, 18.0f});
      ImGui::SameLine();
      const String name = material.name.empty() ? String::format("Material {}", i) : String(material.name);
      if (ImGui::TreeNode("##material", "%s", name.c_str()))
      {
        if (begin_facts("material facts"))
        {
          show_fact("Metallic", String::format("{:.3g}", material.metallic_factor));
          show_fact("Roughness", String::format("{:.3g}", material.roughness_factor));
          show_fact("Transparency", material.alpha_mode == impaws::AlphaMode::Opaque ? "None"
                                    : material.alpha_mode == impaws::AlphaMode::Mask ? "Cut out"
                                                                                     : "Blended");
          if (const u32 image = viewer::base_color_image(data, i); image != impaws::INVALID_INDEX)
          {
            const impaws::ImageData &source = data.images[image];
            const StringView image_name = source.name.empty() ? source.uri : source.name;
            show_fact("Image", image_name.empty() ? String::format("Image {}", image) : String(image_name));
            if (model.textures[image].is_none())
              show_fact("", "This image could not be shown");
          }
          ImGui::EndTable();
        }
        ImGui::TreePop();
      }
      ImGui::PopID();
    }
  }

  auto show_file(const Model &model) -> void
  {
    const impaws::SceneData &data = model.data.data();
    if (begin_facts("file facts"))
    {
      show_fact("File", model.path);
      show_fact("Format", viewer::format_name(data.info.source_format));
      show_fact("Version", data.info.format_version);
      show_fact("Made with", data.info.generator);
      show_fact("Copyright", data.info.copyright);
      show_count("Triangles", model.triangle_count);
      show_count("Vertices", model.vertex_count);
      show_count("Nodes", data.nodes.size());
      show_count("Meshes", data.meshes.size());
      show_count("Materials", data.materials.size());
      show_count("Images", data.images.size());
      show_count("Skeletons", data.skeletons.size());
      show_count("Animations", data.clips.size());
      show_count("Cameras", data.cameras.size());
      show_count("Lights", data.lights.size());
      ImGui::EndTable();
    }
    if (!model.missing.empty())
    {
      ImGui::SeparatorText("Not shown yet");
      for (const String &text : model.missing)
        show_text(text);
    }
    if (!model.report.entries().empty())
    {
      ImGui::SeparatorText("Messages of the importer");
      show_messages(model.report);
    }
  }

  auto show_menu() -> Result<void>
  {
    if (!ImGui::BeginMainMenuBar())
      return {};
    const bool has_model = g_app.model.has_value();
    if (ImGui::BeginMenu("File"))
    {
      if (ImGui::MenuItem("Open files...", g_app.is_mac ? "Cmd+O" : "Ctrl+O"))
        choose_files(false);
      if (ImGui::MenuItem("Open a folder..."))
        choose_files(true);
      if (ImGui::MenuItem("Open an example"))
        open_example();
      if (ImGui::MenuItem("Close", nullptr, false, has_model))
        close_model();
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View"))
    {
      if (ImGui::MenuItem("Everything", "Home", false, has_model))
        g_app.camera.reset();
      if (ImGui::MenuItem("Selected node", "F", false, has_model))
        look_at_selected();
      ImGui::Separator();
      ImGui::MenuItem("Panel", nullptr, &g_app.has_panel);
      if (ImGui::MenuItem("Shadows", nullptr, &g_app.has_shadows))
        g_app.context->set_has_shadows(g_app.has_shadows);
      if (ImGui::MenuItem("Floor", nullptr, &g_app.has_floor) && g_app.model.has_value())
        AU_TRY_DISCARD(show_floor(*g_app.model));
      ImGui::EndMenu();
    }
    if (g_app.model.has_value())
      ImGui::TextDisabled("%s", g_app.model->path.c_str());
    ImGui::EndMainMenuBar();
    return {};
  }

  auto show_panel(Model &model) -> Result<void>
  {
    const ImGuiViewport *view = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(view->WorkPos);
    ImGui::SetNextWindowSize({std::fmin(320.0f, view->WorkSize.x * 0.5f), view->WorkSize.y}, ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints({180.0f, view->WorkSize.y},
                                        {std::fmax(180.0f, view->WorkSize.x * 0.7f), view->WorkSize.y});
    if (ImGui::Begin("Model", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                         ImGuiWindowFlags_NoDocking))
    {
      g_app.panel_width = ImGui::GetWindowWidth();
      if (ImGui::BeginTabBar("tabs"))
      {
        if (ImGui::BeginTabItem("Nodes"))
        {
          AU_TRY_DISCARD(show_nodes(model));
          ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Materials"))
        {
          if (ImGui::BeginChild("materials"))
            show_materials(model);
          ImGui::EndChild();
          ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("File"))
        {
          if (ImGui::BeginChild("file"))
            show_file(model);
          ImGui::EndChild();
          ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
      }
    }
    ImGui::End();
    return {};
  }

  auto clip_name(const Model &model, u32 clip) -> String
  {
    const StringView name = model.data->clips[clip].name;
    return name.empty() ? String::format("Animation {}", clip) : String(name);
  }

  /// The controls of the animation, below the picture.
  auto show_playback(Model &model) -> void
  {
    if (model.data->clips.empty())
      return;
    const ImGuiViewport *view = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos({view->WorkPos.x + g_app.panel_width, view->WorkPos.y + view->WorkSize.y}, ImGuiCond_Always,
                            {0.0f, 1.0f});
    ImGui::SetNextWindowSize({view->WorkSize.x - g_app.panel_width, 0.0f});
    if (ImGui::Begin("Animation", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoScrollbar))
    {
      viewer::Playback &playback = model.playback;
      // The button takes the key from whatever has the focus, except from a text.
      ImGui::SetNextItemShortcut(ImGuiKey_Space, ImGuiInputFlags_RouteGlobal);
      // As wide as the longer text, so that nothing moves.
      if (ImGui::Button(playback.is_playing() ? "Pause##play" : "Play##play", {52.0f, 0.0f}))
        play_or_pause(model);
      ImGui::SetItemTooltip("Space");

      ImGui::SameLine();
      ImGui::SetNextItemWidth(std::fmin(180.0f, ImGui::GetContentRegionAvail().x * 0.3f));
      if (ImGui::BeginCombo("##clip", model.clip.has_value() ? clip_name(model, *model.clip).c_str() : "At rest"))
      {
        if (ImGui::Selectable("At rest", !model.clip.has_value()))
          choose_clip(model, nullopt);
        for (u32 i = 0; i < model.data->clips.size(); ++i)
        {
          ImGui::PushID(static_cast<int>(i));
          if (ImGui::Selectable(clip_name(model, i).c_str(), model.clip.has_value() && *model.clip == i))
            choose_clip(model, i);
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }

      ImGui::BeginDisabled(playback.duration() <= 0.0f);
      ImGui::SameLine();
      constexpr f32 RIGHT = 150.0f;
      ImGui::SetNextItemWidth(std::fmax(60.0f, ImGui::GetContentRegionAvail().x - RIGHT));
      f32 time = playback.time();
      const String text = String::format("{:.2f} / {:.2f} s", time, playback.duration());
      if (ImGui::SliderFloat("##time", &time, 0.0f, std::fmax(playback.duration(), 1.0e-3f), text.c_str(),
                             ImGuiSliderFlags_NoInput))
      {
        playback.seek(time);
        model.is_moved = true;
      }
      // While the user holds it, it stays there.
      g_app.is_time_held = ImGui::IsItemActive();

      ImGui::SameLine();
      ImGui::SetNextItemWidth(68.0f);
      if (ImGui::BeginCombo("##speed", String::format("{:g}x", playback.speed()).c_str()))
      {
        for (const f32 speed : {0.1f, 0.25f, 0.5f, 1.0f, 2.0f})
        {
          if (ImGui::Selectable(String::format("{:g}x", speed).c_str(), speed == playback.speed()))
            playback.set_speed(speed);
        }
        ImGui::EndCombo();
      }
      ImGui::SetItemTooltip("Speed");
      ImGui::SameLine();
      bool is_looping = playback.is_looping();
      if (ImGui::Checkbox("Loop", &is_looping))
        playback.set_looping(is_looping);
      ImGui::EndDisabled();
    }
    ImGui::End();
  }

  constexpr ImGuiWindowFlags IN_THE_MIDDLE = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                             ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize |
                                             ImGuiWindowFlags_NoDocking;

  auto show_middle() -> void
  {
    const ImGuiViewport *view = ImGui::GetMainViewport();
    const ImVec2 middle = view->GetWorkCenter();
    if (!g_app.busy.empty() || !g_app.model.has_value())
    {
      ImGui::SetNextWindowPos(middle, ImGuiCond_Always, {0.5f, 0.5f});
      if (ImGui::Begin("Start", nullptr, IN_THE_MIDDLE))
      {
        if (!g_app.busy.empty())
          show_text(g_app.busy);
        else
        {
          ImGui::TextUnformatted("Drop a model here: glTF, FBX, OBJ, PLY or STL.");
          ImGui::TextDisabled("With its other files, or as a folder. Nothing leaves this computer.");
          ImGui::Spacing();
          if (ImGui::Button("Open files..."))
            choose_files(false);
          ImGui::SameLine();
          if (ImGui::Button("Open a folder..."))
            choose_files(true);
          ImGui::SameLine();
          if (ImGui::Button("Open an example"))
            open_example();
        }
      }
      ImGui::End();
    }

    constexpr const char *FAILURE = "It could not be opened";
    if (!g_app.failure.empty() && !ImGui::IsPopupOpen(FAILURE))
      ImGui::OpenPopup(FAILURE);
    ImGui::SetNextWindowPos(middle, ImGuiCond_Always, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({std::fmin(460.0f, view->WorkSize.x * 0.9f), 0.0f});
    if (ImGui::BeginPopupModal(FAILURE, nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove))
    {
      show_text(g_app.failure);
      if (!g_app.failure_report.entries().empty())
      {
        ImGui::SeparatorText("Messages of the importer");
        if (ImGui::BeginChild("messages", {0.0f, 160.0f}))
          show_messages(g_app.failure_report);
        ImGui::EndChild();
      }
      if (ImGui::Button("OK") || ImGui::IsKeyPressed(ImGuiKey_Escape, false))
      {
        g_app.failure.clear();
        g_app.failure_report.clear();
        ImGui::CloseCurrentPopup();
      }
      ImGui::EndPopup();
    }
  }

  /// A box around the selected node, behind the panels.
  auto show_selection(const Model &model, const mat4 &to_clip) -> void
  {
    if (model.selected == impaws::INVALID_INDEX)
      return;
    const auto bounds = bounds_of(model, model.selected);
    if (!bounds.has_value())
      return;
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    ImVec2 points[8];
    bool is_in_front[8];
    for (u32 i = 0; i < 8; ++i)
    {
      const vec4 clip =
          to_clip * vec4((i & 1) != 0 ? bounds->max.x : bounds->min.x, (i & 2) != 0 ? bounds->max.y : bounds->min.y,
                         (i & 4) != 0 ? bounds->max.z : bounds->min.z, 1.0f);
      is_in_front[i] = clip.w > 1.0e-3f;
      if (is_in_front[i])
        points[i] = {(clip.x / clip.w * 0.5f + 0.5f) * screen.x, (0.5f - clip.y / clip.w * 0.5f) * screen.y};
    }
    ImDrawList *lines = ImGui::GetBackgroundDrawList();
    for (u32 i = 0; i < 8; ++i)
    {
      for (const u32 step : {1u, 2u, 4u})
      {
        if ((i & step) == 0 && is_in_front[i] && is_in_front[i | step])
          lines->AddLine(points[i], points[i | step], IM_COL32(56, 189, 248, 220), 1.5f);
      }
    }
  }

  auto draw_frame() -> Result<void>
  {
    // A new window needs a second picture before it is seen, and the GUI asks for enough of them.
    if (g_app.is_old || (g_app.model.has_value() && g_app.model->playback.is_playing()))
      g_app.gui->request_picture();
    if (!g_app.gui->needs_picture())
      return {};
    const f64 now = emscripten_get_now() * 0.001;
    // After a rest, too much time would have gone by.
    const f32 passed = static_cast<f32>(std::fmin(now - std::exchange(g_app.last_time, now), 0.1));
    if (g_app.model.has_value() && g_app.model->playback.is_playing() && !g_app.is_time_held)
    {
      g_app.model->playback.advance(passed);
      g_app.model->is_moved = true;
    }
    g_app.gui->begin(passed);

    use_pointer_and_keys();
    AU_TRY_DISCARD(show_menu());
    g_app.panel_width = 0.0f;
    if (g_app.model.has_value() && g_app.has_panel)
      AU_TRY_DISCARD(show_panel(*g_app.model));
    if (g_app.model.has_value())
      show_playback(*g_app.model);
    show_middle();
    if (g_app.model.has_value() && g_app.model->is_moved)
      AU_TRY_DISCARD(move_parts(*g_app.model));

    const f32 aspect = static_cast<f32>(g_app.width) / static_cast<f32>(g_app.height);
    const mat4 view = g_app.camera.view();
    // The middle is that of what the panel leaves free.
    const vec3 aside(g_app.panel_width / ImGui::GetIO().DisplaySize.x, 0.0f, 0.0f);
    const mat4 projection = translation(aside) * g_app.camera.projection(aspect);
    g_app.context->set_view(view);
    g_app.context->set_projection(projection);
    if (g_app.model.has_value())
      show_selection(*g_app.model, projection * view);
    // It is not drawn if the canvas is not ready, and then it stays old.
    g_app.is_old = !AU_TRY(g_app.gui->draw(g_app.model.has_value() ? g_app.model->scene : *g_app.nothing));
    return {};
  }

  auto fail_to_open(const Error &error, impaws::Report report) -> void
  {
    g_app.next.reset();
    g_app.failure = error.describe();
    g_app.failure_report = std::move(report);
    g_app.is_old = true;
  }
} // namespace

extern "C"
{
  /// 0 while it starts, 1 when it is ready, -1 if it failed: see viewer_error().
  EMSCRIPTEN_KEEPALIVE auto viewer_status() -> i32
  {
    return static_cast<i32>(g_app.stage);
  }

  EMSCRIPTEN_KEEPALIVE auto viewer_error() -> const char *
  {
    return g_app.error.c_str();
  }

  // Opening a model: viewer_clear_files(), viewer_add_file() for each file, viewer_open(), viewer_set_image() for the
  // images that materials name, and viewer_show().

  EMSCRIPTEN_KEEPALIVE auto viewer_clear_files() -> void
  {
    g_app.files.clear();
    g_app.next.reset();
  }

  /// The page puts the bytes there before it calls anything else.
  EMSCRIPTEN_KEEPALIVE auto viewer_add_file(const char *path, u32 size) -> u8 *
  {
    return g_app.files.add_empty(path, size).data();
  }

  /// What it is busy with, or an empty text.
  EMSCRIPTEN_KEEPALIVE auto viewer_set_busy(const char *text) -> void
  {
    g_app.busy = String(text);
    g_app.is_old = true;
  }

  /// 1, or 0 if it failed. The viewer then tells why.
  EMSCRIPTEN_KEEPALIVE auto viewer_open() -> i32
  {
    impaws::Report report;
    if (const auto opened = open_model(report); opened.is_err())
    {
      fail_to_open(opened.unwrap_err(), std::move(report));
      return 0;
    }
    g_app.next->report = std::move(report);
    return 1;
  }

  EMSCRIPTEN_KEEPALIVE auto viewer_image_count() -> u32
  {
    return g_app.next.has_value() ? static_cast<u32>(g_app.next->textures.size()) : 0;
  }

  /// The media type, or an empty text if the image is not needed or cannot be decoded.
  EMSCRIPTEN_KEEPALIVE auto viewer_image_type(u32 image) -> const char *
  {
    const impaws::SceneData &data = g_app.next->data.data();
    bool is_needed = false;
    for (u32 i = 0; i < data.materials.size() && !is_needed; ++i)
      is_needed = viewer::base_color_image(data, i) == image;
    if (!is_needed || !g_app.next->textures[image].is_none())
      return "";
    const impaws::ImageEncoding encoding = data.images[image].encoding;
    if (encoding == impaws::ImageEncoding::Rgba8Raw)
      return "";
    // The browser finds out itself what an unknown one is.
    const StringView type = viewer::media_type(encoding);
    return type.empty() ? "application/octet-stream" : type.data();
  }

  /// The encoded image, or null if its file was not opened.
  EMSCRIPTEN_KEEPALIVE auto viewer_image_bytes(u32 image, u32 *size) -> const u8 *
  {
    const impaws::ImageData &data = g_app.next->data->images[image];
    Span<const u8> bytes = data.bytes;
    if (data.source == impaws::ImageSource::External)
    {
      const auto file = g_app.files.find(data.uri);
      if (!file.has_value())
        return nullptr;
      bytes = g_app.files.bytes_of(*file);
    }
    *size = static_cast<u32>(bytes.size());
    return bytes.data();
  }

  /// `texels` has 4 bytes for each texel: red, green, blue and alpha. Without them, the image could not be decoded.
  EMSCRIPTEN_KEEPALIVE auto viewer_set_image(u32 image, u32 width, u32 height, const u8 *texels) -> void
  {
    Model &model = *g_app.next;
    const impaws::ImageData &source = model.data->images[image];
    const StringView name = source.name.empty() ? source.uri : source.name;
    const auto warn = [&](StringView why) {
      model.report.add({.severity = impaws::Severity::Warning,
                        .status = impaws::Status::IoError,
                        .message = String::format("image {} \"{}\": {}", image, name, why)});
    };
    if (texels == nullptr)
      return warn(width == 0 ? "its file was not opened together with the model" : "the browser cannot decode it");
    const auto texture = model.scene.create_texture(
        {.width = width, .height = height, .texels = Span<const u8>(texels, usize{width} * height * 4)});
    if (texture.is_err())
      return warn(texture.unwrap_err().describe());
    model.textures[image] = texture.unwrap();
  }

  /// Shows the model that was opened. 1, or 0 if it failed.
  EMSCRIPTEN_KEEPALIVE auto viewer_show() -> i32
  {
    if (const auto shown = show_model(); shown.is_err())
    {
      fail_to_open(shown.unwrap_err(), {});
      return 0;
    }
    g_app.filter[0] = '\0';
    return 1;
  }

  EMSCRIPTEN_KEEPALIVE auto viewer_resize(u32 width, u32 height, f32 scale) -> void
  {
    if (width == 0 || height == 0)
      return;
    g_app.width = width;
    g_app.height = height;
    g_app.scale = scale;
    g_app.is_old = true;
    if (g_app.stage != Stage::Ready)
      return;
    g_app.gui->set_scale(scale);
    if (const auto resized = g_app.context->resize(width, height); resized.is_err())
      stop(resized.unwrap_err());
  }

  // For the tests.

  EMSCRIPTEN_KEEPALIVE auto viewer_shown_parts() -> u32
  {
    u32 count = 0;
    if (g_app.model.has_value())
    {
      for (const Part &part : g_app.model->parts)
        count += part.entity.is_none() ? 0 : 1;
    }
    return count;
  }

  EMSCRIPTEN_KEEPALIVE auto viewer_animation_time() -> f32
  {
    return g_app.model.has_value() ? g_app.model->playback.time() : 0.0f;
  }

  EMSCRIPTEN_KEEPALIVE auto viewer_is_playing() -> i32
  {
    return g_app.model.has_value() && g_app.model->playback.is_playing() ? 1 : 0;
  }

  EMSCRIPTEN_KEEPALIVE auto viewer_failure() -> const char *
  {
    return g_app.failure.c_str();
  }

  /// If anything has changed.
  EMSCRIPTEN_KEEPALIVE auto viewer_draw() -> void
  {
    if (g_app.stage != Stage::Ready)
      return;
    if (const auto drawn = draw_frame(); drawn.is_err())
    {
      stop(drawn.unwrap_err());
      emscripten_cancel_main_loop();
    }
  }

  /// After the first resize.
  EMSCRIPTEN_KEEPALIVE auto viewer_start(i32 is_mac) -> void
  {
    g_app.is_mac = is_mac != 0;
    const iavis::ContextOptions options{
        .app_name = "Impaws viewer",
        .width = g_app.width,
        .height = g_app.height,
        .surface = {.create = create_canvas_surface, .user_data = const_cast<char *>("#canvas")},
        .max_texture_count = 4096,
        .max_material_count = 16384,
    };
    iavis::Context::create_async(options, [](Result<iavis::Context> context) {
      if (context.is_err())
        return stop(context.unwrap_err());
      if (const auto done = set_up(std::move(context.unwrap())); done.is_err())
        return stop(done.unwrap_err());
      g_app.last_time = emscripten_get_now() * 0.001;
      g_app.stage = Stage::Ready;
      emscripten_set_main_loop(viewer_draw, 0, false);
    });
  }
}

auto main() -> int
{
  auxid::initialize_main_thread();
  return 0;
}

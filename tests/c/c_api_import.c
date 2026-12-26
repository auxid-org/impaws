/*
 * Impaws: Modern Asset Importer Library
 *
 * Copyright (C) 2026 I-A-S (ias@iasoft.dev)
 * Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
 *
 * This source code is licensed under the Apache License, Version 2.0.
 * A copy of this license is included in the LICENSE file at the root of this project,
 * and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.
 */

/* Imports a model through the C API. Valid as C99 and as C++, so that every compiler can build it. */

#include <impaws/impaws.h>

#include <stdio.h>
#include <string.h>

static int g_failures = 0;

#define CHECK(condition)                                                                                               \
  do                                                                                                                   \
  {                                                                                                                    \
    if (!(condition))                                                                                                  \
    {                                                                                                                  \
      printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);                                                    \
      ++g_failures;                                                                                                    \
    }                                                                                                                  \
  } while (0)

static int g_logged = 0;

static void count_log(void *user_data, const ImpawsReportEntry *entry)
{
  CHECK(entry->message.size > 0);
  ++*(int *) user_data;
}

static void import_square(void)
{
  static const char text[] = "o square\n"
                             "v 0 0 0\nv 2 0 0\nv 2 3 0\nv 0 3 0\n"
                             "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\n"
                             "f 1/1 2/2 3/3 4/4\n";
  ImpawsScene *scene = NULL;
  ImpawsReport *report = NULL;
  ImpawsSceneCounts counts = impaws_scene_counts_init();
  ImpawsMesh mesh = impaws_mesh_init();
  ImpawsUvSet uv = impaws_uv_set_init();
  uint32_t i;
  float width = 0;
  float height = 0;

  CHECK(impaws_scene_parse(text, sizeof(text) - 1, "obj", NULL, &scene, &report) == IMPAWS_STATUS_OK);
  CHECK(scene != NULL);
  impaws_report_destroy(report);
  if (scene == NULL)
    return;
  CHECK(impaws_scene_get_counts(scene, &counts) == IMPAWS_STATUS_OK && counts.meshes == 1);
  CHECK(impaws_scene_get_mesh(scene, 0, &mesh) == IMPAWS_STATUS_OK);
  CHECK(mesh.indices.count == 6);
  CHECK(mesh.positions.count == 4);
  for (i = 0; i < mesh.positions.count; ++i)
  {
    width = mesh.positions.data[i].x > width ? mesh.positions.data[i].x : width;
    height = mesh.positions.data[i].y > height ? mesh.positions.data[i].y : height;
  }
  CHECK(width == 2.0f && height == 3.0f);
  CHECK(impaws_scene_get_uv_set(scene, 0, 0, &uv) == IMPAWS_STATUS_OK && uv.uv.count == mesh.positions.count);
  CHECK(impaws_scene_get_mesh(scene, 1, &mesh) == IMPAWS_STATUS_INVALID_ARGUMENT);
  impaws_scene_destroy(scene);
}

static void import_broken(void)
{
  static const char text[] = "v 0 0 0\nv 1 0 zero\nf 1 2 3\n";
  ImpawsScene *scene = NULL;
  ImpawsReport *report = NULL;
  ImpawsReportEntry entry = impaws_report_entry_init();
  ImpawsImportOptions options = impaws_import_options_init();
  options.log = count_log;
  options.log_user_data = &g_logged;

  CHECK(impaws_scene_parse(text, sizeof(text) - 1, "obj", &options, &scene, &report) == IMPAWS_STATUS_PARSE_ERROR);
  CHECK(scene == NULL);
  CHECK(impaws_report_get_entry_count(report) >= 1);
  CHECK(impaws_report_get_entry(report, 0, &entry) == IMPAWS_STATUS_OK);
  CHECK(entry.status == IMPAWS_STATUS_PARSE_ERROR && entry.message.data[entry.message.size] == '\0');
  impaws_report_destroy(report);
}

/* Every function refuses NULL, and leaves nothing in what it would have given out. */
#define CHECK_REFUSED(call) CHECK((call) == IMPAWS_STATUS_INVALID_ARGUMENT)

static void refuse_null(void)
{
  ImpawsScene *scene = NULL;
  ImpawsExportResult *files = NULL;
  ImpawsDecodedImage *pixels = NULL;
  ImpawsExportedFile file = impaws_exported_file_init();
  ImpawsDecodedImageView view = impaws_decoded_image_view_init();
  ImpawsReportEntry entry = impaws_report_entry_init();
  ImpawsSceneCounts counts = impaws_scene_counts_init();
  ImpawsSceneInfo info = impaws_scene_info_init();
  ImpawsNode node = impaws_node_init();
  ImpawsMesh mesh = impaws_mesh_init();
  ImpawsUvSet uv_set = impaws_uv_set_init();
  ImpawsColorSet color_set = impaws_color_set_init();
  ImpawsSkinSet skin_set = impaws_skin_set_init();
  ImpawsMorphTarget morph_target = impaws_morph_target_init();
  ImpawsCustomAttribute custom_attribute = impaws_custom_attribute_init();
  ImpawsMaterial material = impaws_material_init();
  ImpawsTexture texture = impaws_texture_init();
  ImpawsImage image = impaws_image_init();
  ImpawsSkeleton skeleton = impaws_skeleton_init();
  ImpawsAnimationClip clip = impaws_animation_clip_init();
  ImpawsChannel channel = impaws_channel_init();
  ImpawsBakedClip baked_clip = impaws_baked_clip_init();
  ImpawsCamera camera = impaws_camera_init();
  ImpawsLight light = impaws_light_init();
  ImpawsMetadataEntry metadata = impaws_metadata_entry_init();

  CHECK_REFUSED(impaws_scene_parse(NULL, 3, NULL, NULL, &scene, NULL));
  CHECK_REFUSED(impaws_scene_parse("abc", 3, NULL, NULL, NULL, NULL));
  CHECK_REFUSED(impaws_scene_load(NULL, NULL, &scene, NULL));
  CHECK_REFUSED(impaws_scene_load("a.obj", NULL, NULL, NULL));
  CHECK_REFUSED(impaws_scene_process(NULL, NULL, &scene, NULL));
  CHECK_REFUSED(impaws_scene_export_memory(NULL, IMPAWS_FORMAT_GLB, NULL, &files, NULL));
  CHECK_REFUSED(impaws_scene_export_file(NULL, "a.glb", NULL, NULL));
  CHECK_REFUSED(impaws_scene_decode_image(NULL, 0, NULL, &pixels, NULL));
  CHECK(scene == NULL && files == NULL && pixels == NULL);
  CHECK_REFUSED(impaws_limits_get_defaults(NULL));

  CHECK_REFUSED(impaws_scene_get_counts(NULL, &counts));
  CHECK_REFUSED(impaws_scene_get_counts(NULL, NULL));
  CHECK_REFUSED(impaws_scene_get_info(NULL, &info));
  CHECK_REFUSED(impaws_scene_get_info(NULL, NULL));
  CHECK_REFUSED(impaws_scene_get_node(NULL, 0, &node));
  CHECK_REFUSED(impaws_scene_get_node(NULL, 0, NULL));
  CHECK_REFUSED(impaws_scene_get_mesh(NULL, 0, &mesh));
  CHECK_REFUSED(impaws_scene_get_mesh(NULL, 0, NULL));
  CHECK_REFUSED(impaws_scene_get_uv_set(NULL, 0, 0, &uv_set));
  CHECK_REFUSED(impaws_scene_get_uv_set(NULL, 0, 0, NULL));
  CHECK_REFUSED(impaws_scene_get_color_set(NULL, 0, 0, &color_set));
  CHECK_REFUSED(impaws_scene_get_color_set(NULL, 0, 0, NULL));
  CHECK_REFUSED(impaws_scene_get_skin_set(NULL, 0, 0, &skin_set));
  CHECK_REFUSED(impaws_scene_get_skin_set(NULL, 0, 0, NULL));
  CHECK_REFUSED(impaws_scene_get_morph_target(NULL, 0, 0, &morph_target));
  CHECK_REFUSED(impaws_scene_get_morph_target(NULL, 0, 0, NULL));
  CHECK_REFUSED(impaws_scene_get_custom_attribute(NULL, 0, 0, &custom_attribute));
  CHECK_REFUSED(impaws_scene_get_custom_attribute(NULL, 0, 0, NULL));
  CHECK_REFUSED(impaws_scene_get_material(NULL, 0, &material));
  CHECK_REFUSED(impaws_scene_get_material(NULL, 0, NULL));
  CHECK_REFUSED(impaws_scene_get_texture(NULL, 0, &texture));
  CHECK_REFUSED(impaws_scene_get_texture(NULL, 0, NULL));
  CHECK_REFUSED(impaws_scene_get_image(NULL, 0, &image));
  CHECK_REFUSED(impaws_scene_get_image(NULL, 0, NULL));
  CHECK_REFUSED(impaws_scene_get_skeleton(NULL, 0, &skeleton));
  CHECK_REFUSED(impaws_scene_get_skeleton(NULL, 0, NULL));
  CHECK_REFUSED(impaws_scene_get_clip(NULL, 0, &clip));
  CHECK_REFUSED(impaws_scene_get_clip(NULL, 0, NULL));
  CHECK_REFUSED(impaws_scene_get_channel(NULL, 0, 0, &channel));
  CHECK_REFUSED(impaws_scene_get_channel(NULL, 0, 0, NULL));
  CHECK_REFUSED(impaws_scene_get_baked_clip(NULL, 0, &baked_clip));
  CHECK_REFUSED(impaws_scene_get_baked_clip(NULL, 0, NULL));
  CHECK_REFUSED(impaws_scene_get_camera(NULL, 0, &camera));
  CHECK_REFUSED(impaws_scene_get_camera(NULL, 0, NULL));
  CHECK_REFUSED(impaws_scene_get_light(NULL, 0, &light));
  CHECK_REFUSED(impaws_scene_get_light(NULL, 0, NULL));
  CHECK_REFUSED(impaws_scene_get_metadata(NULL, 0, &metadata));
  CHECK_REFUSED(impaws_scene_get_metadata(NULL, 0, NULL));

  entry.line = 7;
  CHECK_REFUSED(impaws_report_get_entry(NULL, 0, &entry));
  CHECK(entry.line == 0 && entry.struct_size == sizeof(entry));
  CHECK(impaws_report_get_entry_count(NULL) == 0);
  CHECK_REFUSED(impaws_export_result_get_file(NULL, 0, &file));
  CHECK(impaws_export_result_get_file_count(NULL) == 0);
  CHECK_REFUSED(impaws_decoded_image_get_view(NULL, &view));
  impaws_scene_destroy(NULL);
  impaws_report_destroy(NULL);
  impaws_export_result_destroy(NULL);
  impaws_decoded_image_destroy(NULL);
  impaws_set_panic_hook(NULL);
  CHECK(impaws_version() == IMPAWS_HEADER_VERSION);
}

/* Models from files: every argument is one, and has to give at least one triangle. */
static void import_files(int count, char **paths)
{
  int i;
  for (i = 0; i < count; ++i)
  {
    ImpawsScene *scene = NULL;
    ImpawsMesh mesh = impaws_mesh_init();
    const ImpawsStatus status = impaws_scene_load(paths[i], NULL, &scene, NULL);
    if (status != IMPAWS_STATUS_OK)
      printf("%s: %s\n", paths[i], impaws_status_name(status));
    CHECK(status == IMPAWS_STATUS_OK);
    CHECK(impaws_scene_get_mesh(scene, 0, &mesh) == IMPAWS_STATUS_OK && mesh.indices.count >= 3);
    impaws_scene_destroy(scene);
  }
}

int main(int argc, char **argv)
{
  CHECK(impaws_check_version(IMPAWS_HEADER_VERSION) == IMPAWS_STATUS_OK);
  import_square();
  import_broken();
  refuse_null();
  import_files(argc - 1, argv + 1);
  if (g_failures == 0)
    printf("impaws C API import test: ok\n");
  return g_failures == 0 ? 0 : 1;
}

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

/* A plain C99 program: the header compiles as C, the C API links, and its basic contracts hold. */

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

int main(void)
{
  /* Every *_init function must compile cleanly under -Wall -Wextra -pedantic, and set struct_size. */
  ImpawsReportEntry report_entry = impaws_report_entry_init();
  ImpawsLimits limits = impaws_limits_init();
  ImpawsImportOptions import_options = impaws_import_options_init();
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
  ImpawsMetadataEntry metadata_entry = impaws_metadata_entry_init();
  ImpawsProcessOptions process_options = impaws_process_options_init();
  ImpawsExportOptions export_options = impaws_export_options_init();
  ImpawsExportedFile exported_file = impaws_exported_file_init();
  ImpawsDecodeOptions decode_options = impaws_decode_options_init();
  ImpawsDecodedImageView decoded_view = impaws_decoded_image_view_init();
  ImpawsReportEntry entry = impaws_report_entry_init();

  const unsigned char bytes[] = {'n', 'o', 'n', 's', 'e', 'n', 's', 'e'};
  ImpawsScene *scene = NULL;
  ImpawsReport *report = NULL;
  ImpawsStatus status;

  CHECK(report_entry.struct_size == sizeof(ImpawsReportEntry));
  CHECK(limits.struct_size == sizeof(ImpawsLimits));
  CHECK(import_options.struct_size == sizeof(ImpawsImportOptions));
  CHECK(counts.struct_size == sizeof(ImpawsSceneCounts));
  CHECK(info.struct_size == sizeof(ImpawsSceneInfo));
  CHECK(node.struct_size == sizeof(ImpawsNode));
  CHECK(mesh.struct_size == sizeof(ImpawsMesh));
  CHECK(uv_set.struct_size == sizeof(ImpawsUvSet));
  CHECK(color_set.struct_size == sizeof(ImpawsColorSet));
  CHECK(skin_set.struct_size == sizeof(ImpawsSkinSet));
  CHECK(morph_target.struct_size == sizeof(ImpawsMorphTarget));
  CHECK(custom_attribute.struct_size == sizeof(ImpawsCustomAttribute));
  CHECK(material.struct_size == sizeof(ImpawsMaterial));
  CHECK(texture.struct_size == sizeof(ImpawsTexture));
  CHECK(image.struct_size == sizeof(ImpawsImage));
  CHECK(skeleton.struct_size == sizeof(ImpawsSkeleton));
  CHECK(clip.struct_size == sizeof(ImpawsAnimationClip));
  CHECK(channel.struct_size == sizeof(ImpawsChannel));
  CHECK(baked_clip.struct_size == sizeof(ImpawsBakedClip));
  CHECK(camera.struct_size == sizeof(ImpawsCamera));
  CHECK(light.struct_size == sizeof(ImpawsLight));
  CHECK(metadata_entry.struct_size == sizeof(ImpawsMetadataEntry));
  CHECK(process_options.struct_size == sizeof(ImpawsProcessOptions));
  CHECK(export_options.struct_size == sizeof(ImpawsExportOptions));
  CHECK(exported_file.struct_size == sizeof(ImpawsExportedFile));
  CHECK(decode_options.struct_size == sizeof(ImpawsDecodeOptions));
  CHECK(decoded_view.struct_size == sizeof(ImpawsDecodedImageView));

  /* Version and status names. */
  CHECK(impaws_version() == IMPAWS_HEADER_VERSION);
  CHECK(impaws_check_version(IMPAWS_HEADER_VERSION) == IMPAWS_STATUS_OK);
  CHECK(strcmp(impaws_status_name(IMPAWS_STATUS_OK), "ok") == 0);
  CHECK(strcmp(impaws_status_name(IMPAWS_STATUS_UNSUPPORTED), "unsupported") == 0);
  CHECK(strcmp(impaws_status_name(IMPAWS_STATUS_INTERNAL), "internal") == 0);
  CHECK(strcmp(impaws_status_name(-5), "unknown") == 0);

  /* Defaults. */
  CHECK(impaws_limits_get_defaults(&limits) == IMPAWS_STATUS_OK);
  CHECK(limits.max_input_bytes != 0 && limits.max_vertices != 0);

  /* NULL handling. */
  impaws_scene_destroy(NULL);
  impaws_report_destroy(NULL);
  CHECK(impaws_report_get_entry_count(NULL) == 0);
  CHECK(impaws_scene_get_counts(NULL, &counts) == IMPAWS_STATUS_INVALID_ARGUMENT);

  /* A file that isn't a model fails cleanly, with a report. */
  status = impaws_scene_parse(bytes, sizeof(bytes), NULL, NULL, &scene, &report);
  CHECK(status == IMPAWS_STATUS_UNSUPPORTED);
  CHECK(scene == NULL);
  CHECK(report != NULL);
  CHECK(impaws_report_get_entry_count(report) >= 1);
  status = impaws_report_get_entry(report, 0, &entry);
  CHECK(status == IMPAWS_STATUS_OK);
  CHECK(entry.severity == IMPAWS_SEVERITY_ERROR);
  CHECK(entry.status == IMPAWS_STATUS_UNSUPPORTED);
  CHECK(entry.message.data != NULL && entry.message.size > 0);
  CHECK(entry.struct_size == sizeof(ImpawsReportEntry));
  impaws_report_destroy(report);
  impaws_scene_destroy(scene);

  /* Without a report. */
  scene = NULL;
  CHECK(impaws_scene_parse(bytes, sizeof(bytes), "xyz", &import_options, &scene, NULL) == IMPAWS_STATUS_UNSUPPORTED);

  if (g_failures != 0)
  {
    printf("%d check(s) failed\n", g_failures);
    return 1;
  }
  printf("impaws C API smoke test: ok\n");
  return 0;
}

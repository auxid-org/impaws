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
  ImpawsSceneCounts counts = IMPAWS_SCENE_COUNTS_INIT;
  ImpawsMesh mesh = IMPAWS_MESH_INIT;
  ImpawsUvSet uv = IMPAWS_UV_SET_INIT;
  uint32_t i;
  float width = 0;
  float height = 0;

  CHECK(impaws_import_memory(text, sizeof(text) - 1, "obj", NULL, &scene, &report) == IMPAWS_STATUS_OK);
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
  CHECK(impaws_mesh_get_uv_set(scene, 0, 0, &uv) == IMPAWS_STATUS_OK && uv.uv.count == mesh.positions.count);
  CHECK(impaws_scene_get_mesh(scene, 1, &mesh) == IMPAWS_STATUS_INVALID_ARGUMENT);
  impaws_scene_destroy(scene);
}

static void import_broken(void)
{
  static const char text[] = "v 0 0 0\nv 1 0 zero\nf 1 2 3\n";
  ImpawsScene *scene = NULL;
  ImpawsReport *report = NULL;
  ImpawsReportEntry entry = IMPAWS_REPORT_ENTRY_INIT;
  ImpawsImportOptions options = IMPAWS_IMPORT_OPTIONS_INIT;
  options.log = count_log;
  options.log_user_data = &g_logged;

  CHECK(impaws_import_memory(text, sizeof(text) - 1, "obj", &options, &scene, &report) == IMPAWS_STATUS_PARSE_ERROR);
  CHECK(scene == NULL);
  CHECK(impaws_report_entry_count(report) >= 1);
  CHECK(impaws_report_get_entry(report, 0, &entry) == IMPAWS_STATUS_OK);
  CHECK(entry.status == IMPAWS_STATUS_PARSE_ERROR && entry.message.data[entry.message.size] == '\0');
  impaws_report_destroy(report);
}

/* Models from files: every argument is one, and has to give at least one triangle. */
static void import_files(int count, char **paths)
{
  int i;
  for (i = 0; i < count; ++i)
  {
    ImpawsScene *scene = NULL;
    ImpawsMesh mesh = IMPAWS_MESH_INIT;
    const ImpawsStatus status = impaws_import_file(paths[i], NULL, &scene, NULL);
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
  import_files(argc - 1, argv + 1);
  if (g_failures == 0)
    printf("impaws C API import test: ok\n");
  return g_failures == 0 ? 0 : 1;
}

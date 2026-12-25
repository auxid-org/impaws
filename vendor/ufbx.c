/* The one place that compiles ufbx, without the parts that Impaws doesn't use. See src/cpp/importers/fbx_parse.cpp. */

#define UFBX_NO_STDIO
#define UFBX_NO_FORMAT_OBJ
#define UFBX_NO_GEOMETRY_CACHE
#define UFBX_NO_INDEX_GENERATION
#define UFBX_NO_SKINNING_EVALUATION
#define UFBX_NO_SUBDIVISION
#define UFBX_NO_TESSELLATION
#define UFBX_NO_TRIANGULATION

#include "ufbx/ufbx.c"

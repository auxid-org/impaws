/* The one place that compiles ufbx, without the parts that Impaws doesn't use. See src/cpp/importers/fbx_parse.cpp. */

#define UFBX_NO_STDIO
#define UFBX_NO_FORMAT_OBJ
#define UFBX_NO_INDEX_GENERATION
#define UFBX_NO_SKINNING_EVALUATION
#define UFBX_NO_TRIANGULATION

/* The build makes it out of ufbx/ufbx.c, see CMakeLists.txt. */
#include "ufbx_corrected.c"

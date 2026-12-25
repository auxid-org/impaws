/* The one place that compiles cgltf. Impaws only uses it to parse the JSON, see src/cpp/importers/gltf_parse.cpp. */

/* atof depends on the locale: where numbers are written "1,5", it would read "1.5" as 1. */
double impaws_parse_double(const char *text);
#define CGLTF_ATOF(text) impaws_parse_double(text)

#define CGLTF_IMPLEMENTATION
#include "cgltf/cgltf.h"

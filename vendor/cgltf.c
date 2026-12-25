/* The one place that compiles cgltf. Impaws only uses it to parse the JSON, see src/cpp/importers/gltf_parse.cpp. */

/* atof depends on the locale: where numbers are written "1,5", it would read "1.5" as 1. */
double number_for_cgltf_double(const char *text);
#define CGLTF_ATOF(text) number_for_cgltf_double(text)

/* The result becomes a size_t, which would only keep a part of a large number on a 32-bit computer. */
#include <stdint.h>
#include <stdlib.h>
static long long number_for_cgltf_size(const char *text)
{
  const long long size = atoll(text);
  return size > 0 && (unsigned long long) size > SIZE_MAX ? (long long) SIZE_MAX : size;
}
#define CGLTF_ATOLL(text) number_for_cgltf_size(text)

#define CGLTF_IMPLEMENTATION
#include "cgltf/cgltf.h"

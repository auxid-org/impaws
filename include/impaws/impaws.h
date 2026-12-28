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

/**
 * @file impaws.h
 * @brief The Impaws C API (C99).
 *
 * Conventions:
 * - Functions that can fail return an ImpawsStatus; 0 (IMPAWS_STATUS_OK) is success.
 * - Operations take an optional `ImpawsReport **out_report`. A report is produced on success and on
 *   failure; free it with impaws_report_destroy(). Pass NULL to ignore it.
 * - Every options and view struct starts with `uint32_t struct_size`. Get one from its function, such as
 *   impaws_mesh_init(), which sets it. Impaws reads or fills only the fields inside struct_size, and a zero field
 *   means the default.
 * - If a function fails, everything that it would have given out is NULL or 0.
 * - Records in a scene refer to each other by uint32_t index; IMPAWS_INVALID_INDEX means "none".
 * - Pointers handed out by the getters point into the scene and stay valid until
 *   impaws_scene_destroy(). The same call always returns the same pointers.
 * - Enums are int32_t and may gain values in minor releases: treat them as non-exhaustive.
 * - Strings are UTF-8 and also NUL-terminated.
 * - Every function is reentrant and may be called from any thread. A scene may be read from many
 *   threads at once.
 */

#ifndef IMPAWS_IMPAWS_H
#define IMPAWS_IMPAWS_H

#include <stddef.h>
#include <stdint.h>

/* -------------------------------------------------------------------------- */
/* Export macro                                                               */
/* -------------------------------------------------------------------------- */

#if defined(IMPAWS_SHARED_BUILD)
#  if defined(_WIN32) || defined(__CYGWIN__)
#    if defined(IMPAWS_BUILDING_LIBRARY)
#      define IMPAWS_API __declspec(dllexport)
#    else
#      define IMPAWS_API __declspec(dllimport)
#    endif
#  elif defined(IMPAWS_BUILDING_LIBRARY)
#    define IMPAWS_API __attribute__((visibility("default")))
#  else
#    define IMPAWS_API
#  endif
#else
#  define IMPAWS_API
#endif

/* Defines a function that returns a struct with its struct_size set, and with zeros in everything else. */
#if defined(__cplusplus)
#  define IMPAWS_ZEROS {}
#else
#  define IMPAWS_ZEROS {0}
#endif
#define IMPAWS_DEFINE_INIT(type, name)           \
  static inline type name(void)                  \
  {                                              \
    type value = IMPAWS_ZEROS;                   \
    value.struct_size = (uint32_t) sizeof(type); \
    return value;                                \
  }

#ifdef __cplusplus
extern "C" {
#endif

/* -------------------------------------------------------------------------- */
/* Version                                                                    */
/* -------------------------------------------------------------------------- */

#define IMPAWS_VERSION_MAJOR 0
#define IMPAWS_VERSION_MINOR 10
#define IMPAWS_VERSION_PATCH 0

/** @brief Packs a version as (major << 22) | (minor << 12) | patch. */
#define IMPAWS_MAKE_VERSION(major, minor, patch) \
  ((((uint32_t)(major)) << 22) | (((uint32_t)(minor)) << 12) | ((uint32_t)(patch)))

/** @brief The version of this header. */
#define IMPAWS_HEADER_VERSION IMPAWS_MAKE_VERSION(IMPAWS_VERSION_MAJOR, IMPAWS_VERSION_MINOR, IMPAWS_VERSION_PATCH)

/** @brief Index value meaning "none". */
#define IMPAWS_INVALID_INDEX 0xFFFFFFFFu

/** @brief The version of the linked library, packed like IMPAWS_MAKE_VERSION. */
IMPAWS_API uint32_t impaws_version(void);

/**
 * @brief Checks that the linked library can be used with a header version.
 * @param header_version Pass IMPAWS_HEADER_VERSION.
 * @return IMPAWS_STATUS_OK if compatible, IMPAWS_STATUS_UNSUPPORTED if not.
 */
IMPAWS_API int32_t impaws_check_version(uint32_t header_version);

/** @brief Gets the message of a bug in Impaws, and the file and line it was found at. */
typedef void (*ImpawsPanicHook)(const char *message, const char *file, uint32_t line);

/**
 * @brief Sets what is called before a bug that Impaws finds in itself ends the program, for example to log it.
 *
 * The program ends in any case. NULL removes the hook. Files with mistakes never lead here: they give a status.
 */
IMPAWS_API void impaws_set_panic_hook(ImpawsPanicHook hook);

/* -------------------------------------------------------------------------- */
/* Status                                                                     */
/* -------------------------------------------------------------------------- */

/** @brief Numbers that mean the same in all libraries of auxid-org. New ones may come. */
typedef int32_t ImpawsStatus;
#define IMPAWS_STATUS_OK 0
#define IMPAWS_STATUS_INVALID_ARGUMENT 1  /**< The caller passed something invalid. */
#define IMPAWS_STATUS_OUT_OF_MEMORY 2     /**< An allocation failed, or the arena limit was reached. */
#define IMPAWS_STATUS_IO_ERROR 3          /**< Reading or writing a file (or a file system callback) failed. */
#define IMPAWS_STATUS_UNSUPPORTED 4       /**< Unknown format, or a feature Impaws doesn't support. */
#define IMPAWS_STATUS_PARSE_ERROR 5       /**< The input is malformed. */
#define IMPAWS_STATUS_LIMIT_EXCEEDED 6    /**< A value in ImpawsLimits was exceeded. */
#define IMPAWS_STATUS_VALIDATION_FAILED 7 /**< The validator rejected the scene. */
#define IMPAWS_STATUS_CANCELLED 8         /**< The progress callback asked to stop. */
#define IMPAWS_STATUS_INTERNAL 9          /**< A bug in Impaws. */
#define IMPAWS_STATUS_NOT_FOUND 10        /**< Something that was asked for is not there. */
#define IMPAWS_STATUS_TIMEOUT 11          /**< The time was over. */
#define IMPAWS_STATUS_CLOSED 12           /**< The other side has closed. */
#define IMPAWS_STATUS_PERMISSION_DENIED 13 /**< This program may not do that. */
#define IMPAWS_STATUS_ALREADY_EXISTS 14   /**< It is there already. */
#define IMPAWS_STATUS_INVALID_STATE 15    /**< Not possible now. */
#define IMPAWS_STATUS_FAILED 16           /**< Something else. The text says what. */

/** @brief A stable name for a status, such as "parse_error"; "unknown" for other values. */
IMPAWS_API const char *impaws_status_name(ImpawsStatus status);

/* -------------------------------------------------------------------------- */
/* Basic types                                                                */
/* -------------------------------------------------------------------------- */

typedef struct ImpawsText { const char *data; uint32_t size; } ImpawsText;
/** @brief A byte buffer. Byte sizes are 64-bit. */
typedef struct ImpawsBytes { const uint8_t *data; uint64_t size; } ImpawsBytes;

typedef struct ImpawsVec2 { float x, y; } ImpawsVec2;
typedef struct ImpawsVec3 { float x, y, z; } ImpawsVec3;
typedef struct ImpawsVec4 { float x, y, z, w; } ImpawsVec4;
typedef struct ImpawsDVec3 { double x, y, z; } ImpawsDVec3;
typedef struct ImpawsQuat { float x, y, z, w; } ImpawsQuat;
typedef struct ImpawsU16Vec4 { uint16_t x, y, z, w; } ImpawsU16Vec4;
/** @brief A 4x4 matrix, column-major: m[column * 4 + row]. */
typedef struct ImpawsMat4 { float m[16]; } ImpawsMat4;
typedef struct ImpawsAabb { ImpawsVec3 min, max; } ImpawsAabb;

typedef struct ImpawsU32Span { const uint32_t *data; uint32_t count; } ImpawsU32Span;
typedef struct ImpawsF32Span { const float *data; uint32_t count; } ImpawsF32Span;
typedef struct ImpawsVec2Span { const ImpawsVec2 *data; uint32_t count; } ImpawsVec2Span;
typedef struct ImpawsVec3Span { const ImpawsVec3 *data; uint32_t count; } ImpawsVec3Span;
typedef struct ImpawsVec4Span { const ImpawsVec4 *data; uint32_t count; } ImpawsVec4Span;
typedef struct ImpawsU16Vec4Span { const ImpawsU16Vec4 *data; uint32_t count; } ImpawsU16Vec4Span;
typedef struct ImpawsMat4Span { const ImpawsMat4 *data; uint32_t count; } ImpawsMat4Span;

/** @brief A range of entries in the scene's metadata table (see impaws_scene_get_metadata). */
typedef struct ImpawsMetaRange { uint32_t begin, count; } ImpawsMetaRange;

/* -------------------------------------------------------------------------- */
/* Handles                                                                    */
/* -------------------------------------------------------------------------- */

typedef struct ImpawsScene ImpawsScene;               /**< An imported scene. */
typedef struct ImpawsReport ImpawsReport;             /**< Errors and warnings of one operation. */
typedef struct ImpawsExportResult ImpawsExportResult; /**< The files written by an export. */
typedef struct ImpawsDecodedImage ImpawsDecodedImage; /**< Pixels from impaws_scene_decode_image. */

/* -------------------------------------------------------------------------- */
/* Enums                                                                      */
/* -------------------------------------------------------------------------- */

typedef int32_t ImpawsFormat;
#define IMPAWS_FORMAT_UNKNOWN 0
#define IMPAWS_FORMAT_GLTF 1
#define IMPAWS_FORMAT_GLB 2
#define IMPAWS_FORMAT_FBX 3
#define IMPAWS_FORMAT_OBJ 4
#define IMPAWS_FORMAT_STL 5
#define IMPAWS_FORMAT_PLY 6

typedef int32_t ImpawsUpAxis;
#define IMPAWS_UP_AXIS_UNKNOWN 0
#define IMPAWS_UP_AXIS_POSITIVE_X 1
#define IMPAWS_UP_AXIS_NEGATIVE_X 2
#define IMPAWS_UP_AXIS_POSITIVE_Y 3
#define IMPAWS_UP_AXIS_NEGATIVE_Y 4
#define IMPAWS_UP_AXIS_POSITIVE_Z 5
#define IMPAWS_UP_AXIS_NEGATIVE_Z 6

typedef int32_t ImpawsHandedness;
#define IMPAWS_HANDEDNESS_UNKNOWN 0
#define IMPAWS_HANDEDNESS_RIGHT 1
#define IMPAWS_HANDEDNESS_LEFT 2

typedef int32_t ImpawsSeverity;
#define IMPAWS_SEVERITY_INFO 0
#define IMPAWS_SEVERITY_WARNING 1
#define IMPAWS_SEVERITY_ERROR 2

typedef int32_t ImpawsPrimitive;
#define IMPAWS_PRIMITIVE_POINTS 0
#define IMPAWS_PRIMITIVE_LINES 1
#define IMPAWS_PRIMITIVE_TRIANGLES 2

typedef int32_t ImpawsScalarType;
#define IMPAWS_SCALAR_F32 0
#define IMPAWS_SCALAR_U8 1
#define IMPAWS_SCALAR_U16 2
#define IMPAWS_SCALAR_U32 3
#define IMPAWS_SCALAR_I8 4
#define IMPAWS_SCALAR_I16 5
#define IMPAWS_SCALAR_I32 6
#define IMPAWS_SCALAR_UNORM8 7
#define IMPAWS_SCALAR_UNORM16 8
#define IMPAWS_SCALAR_SNORM8 9
#define IMPAWS_SCALAR_SNORM16 10

typedef int32_t ImpawsAlphaMode;
#define IMPAWS_ALPHA_MODE_OPAQUE 0
#define IMPAWS_ALPHA_MODE_MASK 1
#define IMPAWS_ALPHA_MODE_BLEND 2

typedef int32_t ImpawsLegacyShading;
#define IMPAWS_LEGACY_SHADING_UNKNOWN 0
#define IMPAWS_LEGACY_SHADING_LAMBERT 1
#define IMPAWS_LEGACY_SHADING_PHONG 2
#define IMPAWS_LEGACY_SHADING_BLINN 3

typedef int32_t ImpawsFilter;
#define IMPAWS_FILTER_LINEAR 0
#define IMPAWS_FILTER_NEAREST 1

typedef int32_t ImpawsMipmapMode;
#define IMPAWS_MIPMAP_MODE_NONE 0
#define IMPAWS_MIPMAP_MODE_NEAREST 1
#define IMPAWS_MIPMAP_MODE_LINEAR 2

typedef int32_t ImpawsWrap;
#define IMPAWS_WRAP_REPEAT 0
#define IMPAWS_WRAP_CLAMP_TO_EDGE 1
#define IMPAWS_WRAP_MIRRORED_REPEAT 2

typedef int32_t ImpawsImageSource;
#define IMPAWS_IMAGE_SOURCE_EMBEDDED 0
#define IMPAWS_IMAGE_SOURCE_EXTERNAL 1

typedef int32_t ImpawsImageEncoding;
#define IMPAWS_IMAGE_ENCODING_UNKNOWN 0
#define IMPAWS_IMAGE_ENCODING_PNG 1
#define IMPAWS_IMAGE_ENCODING_JPEG 2
#define IMPAWS_IMAGE_ENCODING_KTX2 3
#define IMPAWS_IMAGE_ENCODING_DDS 4
#define IMPAWS_IMAGE_ENCODING_WEBP 5
#define IMPAWS_IMAGE_ENCODING_RGBA8_RAW 6

typedef int32_t ImpawsExtrapolation;
#define IMPAWS_EXTRAPOLATION_CONSTANT 0
#define IMPAWS_EXTRAPOLATION_REPEAT 1
#define IMPAWS_EXTRAPOLATION_MIRROR 2

typedef int32_t ImpawsChannelPath;
#define IMPAWS_CHANNEL_PATH_TRANSLATION 0
#define IMPAWS_CHANNEL_PATH_ROTATION 1
#define IMPAWS_CHANNEL_PATH_SCALE 2
#define IMPAWS_CHANNEL_PATH_MORPH_WEIGHTS 3

typedef int32_t ImpawsInterpolation;
#define IMPAWS_INTERPOLATION_STEP 0
#define IMPAWS_INTERPOLATION_LINEAR 1
#define IMPAWS_INTERPOLATION_CUBIC_SPLINE 2

typedef int32_t ImpawsBakeLayout;
#define IMPAWS_BAKE_LAYOUT_LOCAL_TRS 0
#define IMPAWS_BAKE_LAYOUT_SKIN_MATRICES 1

typedef int32_t ImpawsCameraType;
#define IMPAWS_CAMERA_PERSPECTIVE 0
#define IMPAWS_CAMERA_ORTHOGRAPHIC 1

typedef int32_t ImpawsLightType;
#define IMPAWS_LIGHT_DIRECTIONAL 0
#define IMPAWS_LIGHT_POINT 1
#define IMPAWS_LIGHT_SPOT 2

typedef int32_t ImpawsMetaType;
#define IMPAWS_META_BOOL 0
#define IMPAWS_META_I64 1
#define IMPAWS_META_F64 2
#define IMPAWS_META_STRING 3
#define IMPAWS_META_VEC3 4
#define IMPAWS_META_BYTES 5

typedef int32_t ImpawsPixelFormat;
#define IMPAWS_PIXEL_FORMAT_RGBA8 0
#define IMPAWS_PIXEL_FORMAT_RGBA16 1
#define IMPAWS_PIXEL_FORMAT_RGBA32F 2

/* -------------------------------------------------------------------------- */
/* Flags                                                                      */
/* -------------------------------------------------------------------------- */

#define IMPAWS_NODE_NON_TRS 0x1u

#define IMPAWS_MATERIAL_DOUBLE_SIDED 0x1u
#define IMPAWS_MATERIAL_UNLIT 0x2u

#define IMPAWS_MATERIAL_EXT_IOR 0x1u
#define IMPAWS_MATERIAL_EXT_SPECULAR 0x2u
#define IMPAWS_MATERIAL_EXT_CLEARCOAT 0x4u
#define IMPAWS_MATERIAL_EXT_SHEEN 0x8u
#define IMPAWS_MATERIAL_EXT_TRANSMISSION 0x10u
#define IMPAWS_MATERIAL_EXT_VOLUME 0x20u
#define IMPAWS_MATERIAL_EXT_ANISOTROPY 0x40u
#define IMPAWS_MATERIAL_EXT_IRIDESCENCE 0x80u
#define IMPAWS_MATERIAL_EXT_EMISSIVE_STRENGTH 0x100u
#define IMPAWS_MATERIAL_EXT_LEGACY 0x200u

#define IMPAWS_IMPORT_NO_EXTERNAL_FILES 0x1u
#define IMPAWS_IMPORT_REBASE_LARGE_COORDINATES 0x2u
#define IMPAWS_IMPORT_NO_SUBDIVISION 0x4u

#define IMPAWS_PROCESS_GENERATE_NORMALS 0x1u
#define IMPAWS_PROCESS_GENERATE_TANGENTS 0x2u
#define IMPAWS_PROCESS_WELD_VERTICES 0x4u
#define IMPAWS_PROCESS_LIMIT_WEIGHTS 0x8u
#define IMPAWS_PROCESS_OPTIMIZE_VERTEX_CACHE 0x10u
#define IMPAWS_PROCESS_OPTIMIZE_OVERDRAW 0x20u
#define IMPAWS_PROCESS_OPTIMIZE_VERTEX_FETCH 0x40u
#define IMPAWS_PROCESS_FLATTEN_HIERARCHY 0x80u
#define IMPAWS_PROCESS_OPTIMIZE_SCENE 0x100u
#define IMPAWS_PROCESS_BAKE_ANIMATION 0x200u
#define IMPAWS_PROCESS_CONVERT_TO_LEFT_HANDED 0x400u
#define IMPAWS_PROCESS_FLIP_UV_ORIGIN 0x800u
#define IMPAWS_PROCESS_FLIP_WINDING_ORDER 0x1000u

#define IMPAWS_EXPORT_ASCII 0x1u
#define IMPAWS_EXPORT_EMBED_IMAGES 0x2u

/* -------------------------------------------------------------------------- */
/* Reports                                                                    */
/* -------------------------------------------------------------------------- */

/**
 * @brief One error, warning or note.
 * @param message The full message, including the error's context chain.
 * @param source_file, byte_offset, line Where in the source it points; empty or 0 if unknown.
 */
typedef struct ImpawsReportEntry
{
  uint32_t struct_size;
  ImpawsSeverity severity;
  ImpawsStatus status;
  ImpawsText message;
  ImpawsText source_file;
  uint64_t byte_offset;
  uint32_t line;
} ImpawsReportEntry;

IMPAWS_DEFINE_INIT(ImpawsReportEntry, impaws_report_entry_init)

/** @brief Number of entries in a report. 0 for NULL. */
IMPAWS_API uint32_t impaws_report_get_entry_count(const ImpawsReport *report);

/** @brief Reads entry @p index. Strings stay valid until the report is destroyed. */
IMPAWS_API ImpawsStatus impaws_report_get_entry(const ImpawsReport *report, uint32_t index, ImpawsReportEntry *out_entry);

/** @brief Frees a report. NULL is allowed. */
IMPAWS_API void impaws_report_destroy(ImpawsReport *report);

/* -------------------------------------------------------------------------- */
/* Callbacks, file system, limits                                             */
/* -------------------------------------------------------------------------- */

/**
 * @brief Progress in [0, 1]. Return 0 to cancel (the operation fails with IMPAWS_STATUS_CANCELLED).
 *
 * For now it is only called between the steps of an operation, so a large file is read to its end first.
 */
typedef int32_t (*ImpawsProgressCallback)(void *user_data, float fraction);

/** @brief Called for every report entry as soon as it is produced. The entry is only valid during the call. */
typedef void (*ImpawsLogCallback)(void *user_data, const ImpawsReportEntry *entry);

/**
 * @brief Callbacks for reading the files a model refers to. Paths are relative to the main file
 * and already checked against the sandbox. Every callback returns 0 on success. If open succeeds but leaves *out_file
 * NULL, Impaws reads that file itself, as it does without callbacks.
 */
typedef struct ImpawsFileSystem
{
  uint32_t struct_size;
  void *user_data;
  int32_t (*open)(void *user_data, const char *path, void **out_file);
  int32_t (*size)(void *user_data, void *file, uint64_t *out_size);
  int32_t (*read)(void *user_data, void *file, uint64_t offset, void *buffer, uint64_t size, uint64_t *out_read);
  void (*close)(void *user_data, void *file);
} ImpawsFileSystem;

IMPAWS_DEFINE_INIT(ImpawsFileSystem, impaws_file_system_init)

/**
 * @brief Safety limits, passed to an operation by pointer (NULL: the defaults). A zero field means the
 * default; impaws_limits_get_defaults() reads them.
 */
typedef struct ImpawsLimits
{
  uint32_t struct_size;
  uint64_t max_input_bytes;
  uint64_t max_arena_bytes;
  uint32_t max_vertices;
  uint32_t max_indices;
  uint32_t max_node_depth;
  uint32_t max_texture_dimension;
  uint32_t max_external_files;
} ImpawsLimits;

IMPAWS_DEFINE_INIT(ImpawsLimits, impaws_limits_init)

/** @brief Fills @p out_limits with the default limits. */
IMPAWS_API ImpawsStatus impaws_limits_get_defaults(ImpawsLimits *out_limits);

/* -------------------------------------------------------------------------- */
/* Import                                                                     */
/* -------------------------------------------------------------------------- */

/**
 * @brief Import options. Zero means the default for every field but scene_index.
 * @param scene_index glTF: which scene to import. IMPAWS_INVALID_INDEX, which impaws_import_options_init() sets, is the
 * file's default.
 * @param curve_tolerance Allowed error when converting Euler and per-axis curves; 0 = 1e-4.
 * @param file_system NULL: the sandboxed default.
 */
typedef struct ImpawsImportOptions
{
  uint32_t struct_size;
  uint32_t flags;
  uint32_t scene_index;
  float curve_tolerance;
  const ImpawsLimits *limits; /**< NULL: the defaults */
  const ImpawsFileSystem *file_system;
  ImpawsProgressCallback progress;
  void *progress_user_data;
  ImpawsLogCallback log;
  void *log_user_data;
} ImpawsImportOptions;

static inline ImpawsImportOptions impaws_import_options_init(void)
{
  ImpawsImportOptions value = IMPAWS_ZEROS;
  value.struct_size = (uint32_t) sizeof(value);
  value.scene_index = IMPAWS_INVALID_INDEX;
  return value;
}

/**
 * @brief Imports a scene from memory.
 * @param data, size The file's contents. Only read during the call.
 * @param format_hint A file extension such as "glb"; NULL or "" to detect the format from the bytes.
 * @param options NULL for the defaults.
 * @param out_scene Receives the scene on success, NULL on failure.
 * @param out_report Optional (may be NULL).
 */
IMPAWS_API ImpawsStatus impaws_scene_parse(const void *data, uint64_t size, const char *format_hint,
                                             const ImpawsImportOptions *options, ImpawsScene **out_scene,
                                             ImpawsReport **out_report);

/** @brief Imports a scene from a file (UTF-8 path). Otherwise like impaws_scene_parse. */
IMPAWS_API ImpawsStatus impaws_scene_load(const char *path, const ImpawsImportOptions *options,
                                           ImpawsScene **out_scene, ImpawsReport **out_report);

/** @brief Frees a scene and everything in it. NULL is allowed. */
IMPAWS_API void impaws_scene_destroy(ImpawsScene *scene);

/* -------------------------------------------------------------------------- */
/* Scene                                                                      */
/* -------------------------------------------------------------------------- */

/** @brief The size of every table in a scene. */
typedef struct ImpawsSceneCounts
{
  uint32_t struct_size;
  uint32_t nodes;
  uint32_t root_nodes;
  uint32_t meshes;
  uint32_t materials;
  uint32_t textures;
  uint32_t images;
  uint32_t skeletons;
  uint32_t clips;
  uint32_t baked_clips;
  uint32_t cameras;
  uint32_t lights;
  uint32_t metadata;
} ImpawsSceneCounts;

IMPAWS_DEFINE_INIT(ImpawsSceneCounts, impaws_scene_counts_init)

IMPAWS_API ImpawsStatus impaws_scene_get_counts(const ImpawsScene *scene, ImpawsSceneCounts *out_counts);

/** @brief Information about the source file, and the offset removed by rebasing. */
typedef struct ImpawsSceneInfo
{
  uint32_t struct_size;
  ImpawsFormat source_format;
  ImpawsText format_version;
  ImpawsText generator;
  ImpawsText copyright;
  ImpawsUpAxis source_up_axis;
  ImpawsHandedness source_handedness;
  double source_unit_to_metres;
  ImpawsDVec3 origin;
  ImpawsU32Span root_nodes;
  ImpawsMetaRange metadata;
} ImpawsSceneInfo;

IMPAWS_DEFINE_INIT(ImpawsSceneInfo, impaws_scene_info_init)

IMPAWS_API ImpawsStatus impaws_scene_get_info(const ImpawsScene *scene, ImpawsSceneInfo *out_info);

/* ---- Nodes ---- */

typedef struct ImpawsNode
{
  uint32_t struct_size;
  ImpawsText name;
  uint32_t parent;
  ImpawsU32Span children;
  ImpawsU32Span meshes;
  uint32_t camera;
  uint32_t light;
  ImpawsVec3 translation;
  ImpawsQuat rotation;
  ImpawsVec3 scale;
  ImpawsMat4 local_matrix;
  ImpawsMat4 world_matrix;
  uint32_t flags; /**< IMPAWS_NODE_* */
  ImpawsMetaRange metadata;
} ImpawsNode;

IMPAWS_DEFINE_INIT(ImpawsNode, impaws_node_init)

IMPAWS_API ImpawsStatus impaws_scene_get_node(const ImpawsScene *scene, uint32_t index, ImpawsNode *out_node);

/* ---- Meshes ---- */

/** @brief The index buffer: index_size is 2 or 4 bytes. Empty (data NULL) for points. */
typedef struct ImpawsIndexSpan { const void *data; uint32_t count; uint32_t index_size; } ImpawsIndexSpan;

typedef struct ImpawsMesh
{
  uint32_t struct_size;
  ImpawsText name;
  ImpawsPrimitive primitive;
  uint32_t vertex_count;
  uint32_t material;
  uint32_t skeleton;
  ImpawsAabb bounds;
  ImpawsIndexSpan indices;
  ImpawsVec3Span positions;
  ImpawsVec3Span normals;
  ImpawsVec4Span tangents;
  uint32_t uv_set_count;       /**< impaws_scene_get_uv_set */
  uint32_t color_set_count;    /**< impaws_scene_get_color_set */
  uint32_t skin_set_count;     /**< impaws_scene_get_skin_set */
  uint32_t morph_target_count; /**< impaws_scene_get_morph_target */
  ImpawsF32Span morph_default_weights;
  uint32_t custom_attribute_count; /**< impaws_scene_get_custom_attribute */
  ImpawsMetaRange metadata;
} ImpawsMesh;

IMPAWS_DEFINE_INIT(ImpawsMesh, impaws_mesh_init)

IMPAWS_API ImpawsStatus impaws_scene_get_mesh(const ImpawsScene *scene, uint32_t index, ImpawsMesh *out_mesh);

typedef struct ImpawsUvSet
{
  uint32_t struct_size;
  ImpawsText name;
  ImpawsVec2Span uv;
} ImpawsUvSet;

IMPAWS_DEFINE_INIT(ImpawsUvSet, impaws_uv_set_init)

IMPAWS_API ImpawsStatus impaws_scene_get_uv_set(const ImpawsScene *scene, uint32_t mesh, uint32_t set, ImpawsUvSet *out_set);

typedef struct ImpawsColorSet
{
  uint32_t struct_size;
  ImpawsText name;
  ImpawsVec4Span rgba; /**< Linear. */
} ImpawsColorSet;

IMPAWS_DEFINE_INIT(ImpawsColorSet, impaws_color_set_init)

IMPAWS_API ImpawsStatus impaws_scene_get_color_set(const ImpawsScene *scene, uint32_t mesh, uint32_t set, ImpawsColorSet *out_set);

/** @brief Influences 4k to 4k + 3 of every vertex. joints are indices into the mesh's skeleton. */
typedef struct ImpawsSkinSet
{
  uint32_t struct_size;
  ImpawsU16Vec4Span joints;
  ImpawsVec4Span weights;
} ImpawsSkinSet;

IMPAWS_DEFINE_INIT(ImpawsSkinSet, impaws_skin_set_init)

IMPAWS_API ImpawsStatus impaws_scene_get_skin_set(const ImpawsScene *scene, uint32_t mesh, uint32_t set, ImpawsSkinSet *out_set);

typedef struct ImpawsMorphTarget
{
  uint32_t struct_size;
  ImpawsText name;
  ImpawsVec3Span position_deltas;
  ImpawsVec3Span normal_deltas;
  ImpawsVec3Span tangent_deltas;
} ImpawsMorphTarget;

IMPAWS_DEFINE_INIT(ImpawsMorphTarget, impaws_morph_target_init)

IMPAWS_API ImpawsStatus impaws_scene_get_morph_target(const ImpawsScene *scene, uint32_t mesh, uint32_t target,
                                                     ImpawsMorphTarget *out_target);

/** @brief data holds vertex_count * components values of type @p type, tightly packed. */
typedef struct ImpawsCustomAttribute
{
  uint32_t struct_size;
  ImpawsText name;
  ImpawsScalarType type;
  uint32_t components;
  const void *data;
  uint32_t vertex_count;
} ImpawsCustomAttribute;

IMPAWS_DEFINE_INIT(ImpawsCustomAttribute, impaws_custom_attribute_init)

IMPAWS_API ImpawsStatus impaws_scene_get_custom_attribute(const ImpawsScene *scene, uint32_t mesh, uint32_t attribute,
                                                         ImpawsCustomAttribute *out_attribute);

/* ---- Materials ---- */
/* The blocks below are frozen once released: new fields go into new blocks appended to ImpawsMaterial. */

typedef struct ImpawsTextureTransform { ImpawsVec2 offset; float rotation; ImpawsVec2 scale; } ImpawsTextureTransform;

/** @brief texture is IMPAWS_INVALID_INDEX for no texture. */
typedef struct ImpawsTextureRef
{
  uint32_t texture;
  uint32_t uv_set;
  float scale;
  ImpawsTextureTransform transform;
} ImpawsTextureRef;

typedef struct ImpawsSpecularParams
{
  float factor;
  ImpawsTextureRef texture;
  ImpawsVec3 color_factor;
  ImpawsTextureRef color_texture;
} ImpawsSpecularParams;

typedef struct ImpawsClearcoatParams
{
  float factor;
  ImpawsTextureRef texture;
  float roughness_factor;
  ImpawsTextureRef roughness_texture;
  ImpawsTextureRef normal_texture;
} ImpawsClearcoatParams;

typedef struct ImpawsSheenParams
{
  ImpawsVec3 color_factor;
  ImpawsTextureRef color_texture;
  float roughness_factor;
  ImpawsTextureRef roughness_texture;
} ImpawsSheenParams;

typedef struct ImpawsTransmissionParams
{
  float factor;
  ImpawsTextureRef texture;
} ImpawsTransmissionParams;

typedef struct ImpawsVolumeParams
{
  float thickness_factor;
  ImpawsTextureRef thickness_texture;
  float attenuation_distance; /**< 0 = infinite */
  ImpawsVec3 attenuation_color;
} ImpawsVolumeParams;

typedef struct ImpawsAnisotropyParams
{
  float strength;
  float rotation;
  ImpawsTextureRef texture;
} ImpawsAnisotropyParams;

typedef struct ImpawsIridescenceParams
{
  float factor;
  ImpawsTextureRef texture;
  float ior;
  float thickness_min;
  float thickness_max;
  ImpawsTextureRef thickness_texture;
} ImpawsIridescenceParams;

typedef struct ImpawsLegacyParams
{
  ImpawsLegacyShading shading;
  ImpawsVec3 diffuse;
  ImpawsVec3 specular;
  ImpawsVec3 ambient;
  ImpawsVec3 emissive;
  float shininess;
  float opacity;
  ImpawsTextureRef diffuse_texture;
  ImpawsTextureRef specular_texture;
  ImpawsTextureRef ambient_texture;
  ImpawsTextureRef emissive_texture;
  ImpawsTextureRef shininess_texture;
  ImpawsTextureRef opacity_texture;
  ImpawsTextureRef bump_texture;
} ImpawsLegacyParams;

/** @brief A block is only meaningful when its IMPAWS_MATERIAL_EXT_* bit is set in extensions. */
typedef struct ImpawsMaterial
{
  uint32_t struct_size;
  ImpawsText name;
  ImpawsAlphaMode alpha_mode;
  float alpha_cutoff;
  uint32_t flags;      /**< IMPAWS_MATERIAL_* */
  uint32_t extensions; /**< IMPAWS_MATERIAL_EXT_* */

  ImpawsVec4 base_color_factor;
  ImpawsTextureRef base_color_texture;
  float metallic_factor;
  float roughness_factor;
  ImpawsTextureRef metallic_roughness_texture; /**< G = roughness, B = metallic */
  ImpawsTextureRef normal_texture;
  ImpawsTextureRef occlusion_texture;
  ImpawsVec3 emissive_factor;
  float emissive_strength;
  ImpawsTextureRef emissive_texture;

  float ior;
  ImpawsSpecularParams specular;
  ImpawsClearcoatParams clearcoat;
  ImpawsSheenParams sheen;
  ImpawsTransmissionParams transmission;
  ImpawsVolumeParams volume;
  ImpawsAnisotropyParams anisotropy;
  ImpawsIridescenceParams iridescence;
  ImpawsLegacyParams legacy;

  ImpawsMetaRange metadata;
} ImpawsMaterial;

IMPAWS_DEFINE_INIT(ImpawsMaterial, impaws_material_init)

IMPAWS_API ImpawsStatus impaws_scene_get_material(const ImpawsScene *scene, uint32_t index, ImpawsMaterial *out_material);

/* ---- Textures and images ---- */

typedef struct ImpawsSampler
{
  ImpawsFilter mag_filter;
  ImpawsFilter min_filter;
  ImpawsMipmapMode mipmap_mode;
  ImpawsWrap wrap_u;
  ImpawsWrap wrap_v;
} ImpawsSampler;

typedef struct ImpawsTexture
{
  uint32_t struct_size;
  ImpawsText name;
  uint32_t image;
  ImpawsSampler sampler;
  ImpawsMetaRange metadata;
} ImpawsTexture;

IMPAWS_DEFINE_INIT(ImpawsTexture, impaws_texture_init)

IMPAWS_API ImpawsStatus impaws_scene_get_texture(const ImpawsScene *scene, uint32_t index, ImpawsTexture *out_texture);

/** @brief An image as stored in the source; never decoded pixels. External images are never loaded by the import. */
typedef struct ImpawsImage
{
  uint32_t struct_size;
  ImpawsText name;
  ImpawsImageSource source;
  ImpawsImageEncoding encoding;
  uint32_t width;  /**< 0 if unknown without decoding */
  uint32_t height;
  ImpawsBytes bytes;  /**< Embedded: the encoded file */
  ImpawsText uri; /**< External: relative path */
  ImpawsMetaRange metadata;
} ImpawsImage;

IMPAWS_DEFINE_INIT(ImpawsImage, impaws_image_init)

IMPAWS_API ImpawsStatus impaws_scene_get_image(const ImpawsScene *scene, uint32_t index, ImpawsImage *out_image);

/* ---- Skeletons ---- */

typedef struct ImpawsSkeleton
{
  uint32_t struct_size;
  ImpawsText name;
  uint32_t root_node;
  ImpawsU32Span joint_nodes;   /**< joint -> node */
  ImpawsU32Span joint_parents; /**< parent joint, IMPAWS_INVALID_INDEX for roots; parent < joint */
  ImpawsMat4Span inverse_bind;
  ImpawsMetaRange metadata;
} ImpawsSkeleton;

IMPAWS_DEFINE_INIT(ImpawsSkeleton, impaws_skeleton_init)

IMPAWS_API ImpawsStatus impaws_scene_get_skeleton(const ImpawsScene *scene, uint32_t index, ImpawsSkeleton *out_skeleton);

/* ---- Animation ---- */

typedef struct ImpawsAnimationClip
{
  uint32_t struct_size;
  ImpawsText name;
  float duration; /**< seconds */
  ImpawsExtrapolation pre;
  ImpawsExtrapolation post;
  uint32_t channel_count; /**< impaws_scene_get_channel */
  ImpawsMetaRange metadata;
} ImpawsAnimationClip;

IMPAWS_DEFINE_INIT(ImpawsAnimationClip, impaws_animation_clip_init)

IMPAWS_API ImpawsStatus impaws_scene_get_clip(const ImpawsScene *scene, uint32_t index, ImpawsAnimationClip *out_clip);

/** @brief values (and the tangents, for cubic splines) hold times.count * width floats. */
typedef struct ImpawsChannel
{
  uint32_t struct_size;
  uint32_t node;
  ImpawsChannelPath path;
  ImpawsInterpolation interpolation;
  uint32_t width;
  ImpawsF32Span times; /**< seconds, strictly increasing */
  ImpawsF32Span values;
  ImpawsF32Span in_tangents;
  ImpawsF32Span out_tangents;
} ImpawsChannel;

IMPAWS_DEFINE_INIT(ImpawsChannel, impaws_channel_init)

IMPAWS_API ImpawsStatus impaws_scene_get_channel(const ImpawsScene *scene, uint32_t clip, uint32_t channel, ImpawsChannel *out_channel);

/** @brief data holds frame_count * joint_count * 12 floats. */
typedef struct ImpawsBakedClip
{
  uint32_t struct_size;
  uint32_t clip;
  uint32_t skeleton;
  float frame_rate;
  uint32_t frame_count;
  uint32_t joint_count;
  ImpawsBakeLayout layout;
  ImpawsF32Span data;
} ImpawsBakedClip;

IMPAWS_DEFINE_INIT(ImpawsBakedClip, impaws_baked_clip_init)

IMPAWS_API ImpawsStatus impaws_scene_get_baked_clip(const ImpawsScene *scene, uint32_t index, ImpawsBakedClip *out_clip);

/* ---- Cameras and lights ---- */

typedef struct ImpawsCamera
{
  uint32_t struct_size;
  ImpawsText name;
  ImpawsCameraType type;
  float yfov;
  float aspect_ratio;
  float xmag;
  float ymag;
  float znear;
  float zfar;
  ImpawsMetaRange metadata;
} ImpawsCamera;

IMPAWS_DEFINE_INIT(ImpawsCamera, impaws_camera_init)

IMPAWS_API ImpawsStatus impaws_scene_get_camera(const ImpawsScene *scene, uint32_t index, ImpawsCamera *out_camera);

typedef struct ImpawsLight
{
  uint32_t struct_size;
  ImpawsText name;
  ImpawsLightType type;
  ImpawsVec3 color;
  float intensity;
  float range; /**< 0 = infinite */
  float inner_cone;
  float outer_cone;
  ImpawsMetaRange metadata;
} ImpawsLight;

IMPAWS_DEFINE_INIT(ImpawsLight, impaws_light_init)

IMPAWS_API ImpawsStatus impaws_scene_get_light(const ImpawsScene *scene, uint32_t index, ImpawsLight *out_light);

/* ---- Metadata ---- */

typedef struct ImpawsMetadataEntry
{
  uint32_t struct_size;
  ImpawsText key;
  ImpawsMetaType type;
  int32_t b;
  int64_t i;
  double f;
  ImpawsVec3 v;
  ImpawsText string;
  ImpawsBytes bytes;
} ImpawsMetadataEntry;

IMPAWS_DEFINE_INIT(ImpawsMetadataEntry, impaws_metadata_entry_init)

/** @brief Reads entry @p index of the scene's metadata table; ImpawsMetaRange fields point into it. */
IMPAWS_API ImpawsStatus impaws_scene_get_metadata(const ImpawsScene *scene, uint32_t index, ImpawsMetadataEntry *out_entry);

/* -------------------------------------------------------------------------- */
/* Process                                                                    */
/* -------------------------------------------------------------------------- */

/** @brief Process options. Zero means the default for every field. */
typedef struct ImpawsProcessOptions
{
  uint32_t struct_size;
  uint32_t steps;                 /**< IMPAWS_PROCESS_* */
  float normal_smoothing_angle;   /**< sharper edges stay sharp, in radians; 0 = 60 degrees */
  float weld_epsilon;             /**< 0 = exact */
  uint32_t max_weights;           /**< 0 = 4 */
  float bake_frame_rate;          /**< 0 = 30 */
  ImpawsBakeLayout bake_layout;   /**< 0 = local TRS */
  const ImpawsLimits *limits; /**< NULL: the defaults */
  ImpawsProgressCallback progress;
  void *progress_user_data;
  ImpawsLogCallback log;
  void *log_user_data;
} ImpawsProcessOptions;

IMPAWS_DEFINE_INIT(ImpawsProcessOptions, impaws_process_options_init)

/** @brief Runs processing steps and returns a new scene. The input stays valid and unchanged. */
IMPAWS_API ImpawsStatus impaws_scene_process(const ImpawsScene *scene, const ImpawsProcessOptions *options,
                                       ImpawsScene **out_scene, ImpawsReport **out_report);

/* -------------------------------------------------------------------------- */
/* Export                                                                     */
/* -------------------------------------------------------------------------- */

typedef struct ImpawsExportOptions
{
  uint32_t struct_size;
  uint32_t flags; /**< IMPAWS_EXPORT_* */
  ImpawsLogCallback log;
  void *log_user_data;
  const ImpawsFileSystem *file_system; /**< For external images. NULL: the sandboxed default. */
  ImpawsProgressCallback progress;
  void *progress_user_data;
} ImpawsExportOptions;

IMPAWS_DEFINE_INIT(ImpawsExportOptions, impaws_export_options_init)

/**
 * @brief Exports to memory: glTF, GLB, OBJ, STL or PLY. The result holds one or more files, main file first.
 *
 * glTF keeps everything but baked clips. OBJ, STL and PLY have no nodes, so every mesh is written where its node draws
 * it. The report has a warning for what a format cannot keep.
 */
IMPAWS_API ImpawsStatus impaws_scene_export_memory(const ImpawsScene *scene, ImpawsFormat format, const ImpawsExportOptions *options,
                                             ImpawsExportResult **out_result, ImpawsReport **out_report);

/** @brief Exports to a file (UTF-8 path; its extension picks the format). Extra files are written next to it,
 * and so are external images, unless a file with their name is there already. */
IMPAWS_API ImpawsStatus impaws_scene_export_file(const ImpawsScene *scene, const char *path, const ImpawsExportOptions *options,
                                           ImpawsReport **out_report);

typedef struct ImpawsExportedFile
{
  uint32_t struct_size;
  ImpawsText name;
  ImpawsBytes bytes;
} ImpawsExportedFile;

IMPAWS_DEFINE_INIT(ImpawsExportedFile, impaws_exported_file_init)

IMPAWS_API uint32_t impaws_export_result_get_file_count(const ImpawsExportResult *result);
IMPAWS_API ImpawsStatus impaws_export_result_get_file(const ImpawsExportResult *result, uint32_t index, ImpawsExportedFile *out_file);
IMPAWS_API void impaws_export_result_destroy(ImpawsExportResult *result);

/* -------------------------------------------------------------------------- */
/* Images                                                                     */
/* -------------------------------------------------------------------------- */

typedef struct ImpawsDecodeOptions
{
  uint32_t struct_size;
  ImpawsPixelFormat format; /**< 0 = RGBA8 */
  uint32_t resize_width;    /**< 0 = keep */
  uint32_t resize_height;   /**< 0 = keep */
  const ImpawsLimits *limits; /**< NULL: the defaults */
  const ImpawsFileSystem *file_system; /**< For external images. NULL: the sandboxed default. */
} ImpawsDecodeOptions;

IMPAWS_DEFINE_INIT(ImpawsDecodeOptions, impaws_decode_options_init)

/** @brief Decodes image @p image of a scene. The scene isn't changed. */
IMPAWS_API ImpawsStatus impaws_scene_decode_image(const ImpawsScene *scene, uint32_t image, const ImpawsDecodeOptions *options,
                                            ImpawsDecodedImage **out_image, ImpawsReport **out_report);

/** @brief pixels holds width * height pixels, rows top to bottom, tightly packed. */
typedef struct ImpawsDecodedImageView
{
  uint32_t struct_size;
  uint32_t width;
  uint32_t height;
  ImpawsPixelFormat format;
  ImpawsBytes pixels;
} ImpawsDecodedImageView;

IMPAWS_DEFINE_INIT(ImpawsDecodedImageView, impaws_decoded_image_view_init)

IMPAWS_API ImpawsStatus impaws_decoded_image_get_view(const ImpawsDecodedImage *image, ImpawsDecodedImageView *out_view);
IMPAWS_API void impaws_decoded_image_destroy(ImpawsDecodedImage *image);

#ifdef __cplusplus
}
#endif

#endif /* IMPAWS_IMPAWS_H */

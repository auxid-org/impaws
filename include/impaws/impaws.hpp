// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

/**
 * @file impaws.hpp
 * @brief The C++ wrapper of impaws.h, for compilers that cannot `import impaws;`. Header-only, C++17.
 *
 * It has the names and the shape of the C++ API, and adds nothing. The one difference: the data of a scene is read
 * through functions such as get_mesh(), which give out the structs of impaws.h. Their numbers are the constants of
 * impaws.h, and what they point to belongs to the scene.
 *
 * One file must use either this header or the module.
 */

#pragma once

#include <impaws/impaws.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace impaws
{
  constexpr std::uint32_t INVALID_INDEX = IMPAWS_INVALID_INDEX;

  /** @brief Numbers that mean the same in all libraries of auxid-org. New ones may come. */
  enum class Status : std::int32_t
  {
    Ok = IMPAWS_STATUS_OK,
    InvalidArgument = IMPAWS_STATUS_INVALID_ARGUMENT,
    OutOfMemory = IMPAWS_STATUS_OUT_OF_MEMORY,
    IoError = IMPAWS_STATUS_IO_ERROR,
    Unsupported = IMPAWS_STATUS_UNSUPPORTED,
    ParseError = IMPAWS_STATUS_PARSE_ERROR,
    LimitExceeded = IMPAWS_STATUS_LIMIT_EXCEEDED,
    ValidationFailed = IMPAWS_STATUS_VALIDATION_FAILED,
    Cancelled = IMPAWS_STATUS_CANCELLED,
    Internal = IMPAWS_STATUS_INTERNAL,
    NotFound = IMPAWS_STATUS_NOT_FOUND,
    Timeout = IMPAWS_STATUS_TIMEOUT,
    Closed = IMPAWS_STATUS_CLOSED,
    PermissionDenied = IMPAWS_STATUS_PERMISSION_DENIED,
    AlreadyExists = IMPAWS_STATUS_ALREADY_EXISTS,
    InvalidState = IMPAWS_STATUS_INVALID_STATE,
    Failed = IMPAWS_STATUS_FAILED,
  };

  /** @brief What went wrong. */
  class Error
  {
public:
    Error(Status status, std::string message) : m_status(status), m_message(std::move(message))
    {
    }

    [[nodiscard]] auto status() const noexcept -> Status
    {
      return m_status;
    }

    /** @brief Such as "unsupported: import: unrecognised format". */
    [[nodiscard]] auto describe() const -> std::string
    {
      return std::string(impaws_status_name(static_cast<ImpawsStatus>(m_status))) + ": " + m_message;
    }

    /** @brief The text without the name of the status. */
    [[nodiscard]] auto message() const noexcept -> const std::string &
    {
      return m_message;
    }

private:
    Status m_status;
    std::string m_message;
  };

  /** @brief A value or an error, with the names of au::Result. Taking what is not there ends the program. */
  template<typename T> class [[nodiscard]] Result
  {
    using Value = std::conditional_t<std::is_void_v<T>, std::monostate, T>;

public:
    Result(Value value) : m_state(std::in_place_index<0>, std::move(value))
    {
    }

    Result(Error error) : m_state(std::in_place_index<1>, std::move(error))
    {
    }

    [[nodiscard]] auto is_ok() const noexcept -> bool
    {
      return m_state.index() == 0;
    }

    [[nodiscard]] auto is_err() const noexcept -> bool
    {
      return m_state.index() != 0;
    }

    explicit operator bool() const noexcept
    {
      return is_ok();
    }

    /** @brief Moves the value out. */
    auto unwrap() && -> Value
    {
      if (is_err())
        stop("unwrap() of an error");
      return std::move(*std::get_if<0>(&m_state));
    }

    [[nodiscard]] auto unwrap_err() const & -> const Error &
    {
      if (is_ok())
        stop("unwrap_err() of a value");
      return *std::get_if<1>(&m_state);
    }

private:
    [[noreturn]] static auto stop(const char *why) -> void
    {
      std::fprintf(stderr, "impaws: %s\n", why);
      std::abort();
    }

    std::variant<Value, Error> m_state;
  };

  // ---- Reports

  enum class Severity : std::int32_t
  {
    Info = IMPAWS_SEVERITY_INFO,
    Warning = IMPAWS_SEVERITY_WARNING,
    Error = IMPAWS_SEVERITY_ERROR,
  };

  /** @brief Where in the source an entry points. Empty and 0 if unknown. */
  struct SourceLocation
  {
    std::string file;
    std::uint64_t byte_offset{0};
    std::uint32_t line{0};
  };

  struct ReportEntry
  {
    Severity severity{Severity::Info};
    Status status{Status::Ok};
    std::string message;
    SourceLocation location;
  };

  /** @brief Errors and warnings of the operations that got it. */
  class Report
  {
public:
    [[nodiscard]] auto entries() const noexcept -> const std::vector<ReportEntry> &
    {
      return m_entries;
    }

    [[nodiscard]] auto has_errors() const noexcept -> bool
    {
      for (const ReportEntry &entry : m_entries)
        if (entry.severity == Severity::Error)
          return true;
      return false;
    }

    auto add(ReportEntry entry) -> void
    {
      m_entries.push_back(std::move(entry));
    }

    auto clear() noexcept -> void
    {
      m_entries.clear();
    }

private:
    std::vector<ReportEntry> m_entries;
  };

  /** @brief What an operation asks of the program. Its functions must not throw. */
  class Host
  {
public:
    Host() = default;
    virtual ~Host() = default;
    Host(const Host &) = delete;
    auto operator=(const Host &) -> Host & = delete;

    /**
     * @brief Reads a file that the model refers to (.mtl, .bin, textures).
     * @param path Relative to the main file, and already checked: it doesn't leave its directory.
     * @return The contents or an error. An empty optional leaves the file to Impaws.
     */
    [[nodiscard]] virtual auto read_file(const std::string &path) -> Result<std::optional<std::vector<std::uint8_t>>>
    {
      (void) path;
      return std::optional<std::vector<std::uint8_t>>();
    }

    /** @brief Progress in [0, 1]. Return false to cancel: the operation then fails with Status::Cancelled. */
    [[nodiscard]] virtual auto progress(float fraction) -> bool
    {
      (void) fraction;
      return true;
    }

    /** @brief Called for every report entry as soon as it is produced. */
    virtual auto log(const ReportEntry &entry) -> void
    {
      (void) entry;
    }
  };

  // ---- Options

  enum class Format : std::int32_t
  {
    Unknown = IMPAWS_FORMAT_UNKNOWN,
    Gltf = IMPAWS_FORMAT_GLTF,
    Glb = IMPAWS_FORMAT_GLB,
    Fbx = IMPAWS_FORMAT_FBX,
    Obj = IMPAWS_FORMAT_OBJ,
    Stl = IMPAWS_FORMAT_STL,
    Ply = IMPAWS_FORMAT_PLY,
  };

  enum class ImportFlags : std::uint32_t
  {
    None = 0,
    NoExternalFiles = IMPAWS_IMPORT_NO_EXTERNAL_FILES,
    RebaseLargeCoordinates = IMPAWS_IMPORT_REBASE_LARGE_COORDINATES,
    NoSubdivision = IMPAWS_IMPORT_NO_SUBDIVISION,
  };

  enum class ProcessSteps : std::uint32_t
  {
    None = 0,
    GenerateNormals = IMPAWS_PROCESS_GENERATE_NORMALS,
    GenerateTangents = IMPAWS_PROCESS_GENERATE_TANGENTS,
    WeldVertices = IMPAWS_PROCESS_WELD_VERTICES,
    LimitWeights = IMPAWS_PROCESS_LIMIT_WEIGHTS,
    OptimizeVertexCache = IMPAWS_PROCESS_OPTIMIZE_VERTEX_CACHE,
    OptimizeOverdraw = IMPAWS_PROCESS_OPTIMIZE_OVERDRAW,
    OptimizeVertexFetch = IMPAWS_PROCESS_OPTIMIZE_VERTEX_FETCH,
    FlattenHierarchy = IMPAWS_PROCESS_FLATTEN_HIERARCHY,
    OptimizeScene = IMPAWS_PROCESS_OPTIMIZE_SCENE,
    BakeAnimation = IMPAWS_PROCESS_BAKE_ANIMATION,
    ConvertToLeftHanded = IMPAWS_PROCESS_CONVERT_TO_LEFT_HANDED,
    FlipUvOrigin = IMPAWS_PROCESS_FLIP_UV_ORIGIN,
    FlipWindingOrder = IMPAWS_PROCESS_FLIP_WINDING_ORDER,
  };

  enum class ExportFlags : std::uint32_t
  {
    None = 0,
    Ascii = IMPAWS_EXPORT_ASCII,
    EmbedImages = IMPAWS_EXPORT_EMBED_IMAGES,
  };

  [[nodiscard]] constexpr auto operator|(ImportFlags a, ImportFlags b) noexcept -> ImportFlags
  {
    return static_cast<ImportFlags>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
  }

  [[nodiscard]] constexpr auto operator|(ProcessSteps a, ProcessSteps b) noexcept -> ProcessSteps
  {
    return static_cast<ProcessSteps>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
  }

  [[nodiscard]] constexpr auto operator|(ExportFlags a, ExportFlags b) noexcept -> ExportFlags
  {
    return static_cast<ExportFlags>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
  }

  enum class BakeLayout : std::int32_t
  {
    LocalTrs = IMPAWS_BAKE_LAYOUT_LOCAL_TRS,
    SkinMatrices = IMPAWS_BAKE_LAYOUT_SKIN_MATRICES,
  };

  enum class PixelFormat : std::int32_t
  {
    Rgba8 = IMPAWS_PIXEL_FORMAT_RGBA8,
    Rgba16 = IMPAWS_PIXEL_FORMAT_RGBA16,
    Rgba32F = IMPAWS_PIXEL_FORMAT_RGBA32F,
  };

  /** @brief Safety limits for one operation. 0 means the default, which impaws_limits_get_defaults() reads. */
  struct Limits
  {
    std::uint64_t max_input_bytes{0};
    std::uint64_t max_arena_bytes{0};
    std::uint32_t max_vertices{0};
    std::uint32_t max_indices{0};
    std::uint32_t max_node_depth{0};
    std::uint32_t max_texture_dimension{0};
    std::uint32_t max_external_files{0};
  };

  struct ImportOptions
  {
    ImportFlags flags{ImportFlags::None};
    std::uint32_t scene_index{INVALID_INDEX}; ///< glTF: which scene to import; INVALID_INDEX = the file's default.
    float curve_tolerance{1.0e-4f};
    Limits limits{};
  };

  struct ProcessOptions
  {
    ProcessSteps steps{ProcessSteps::None};
    float normal_smoothing_angle{1.0472f}; ///< Radians.
    float weld_epsilon{0.0f};              ///< 0 = exact.
    std::uint32_t max_weights{4};
    float bake_frame_rate{30.0f};
    BakeLayout bake_layout{BakeLayout::LocalTrs};
    Limits limits{};
  };

  struct ExportOptions
  {
    ExportFlags flags{ExportFlags::None};
  };

  struct DecodeOptions
  {
    PixelFormat format{PixelFormat::Rgba8};
    std::uint32_t resize_width{0};  ///< 0: keep the image's width.
    std::uint32_t resize_height{0}; ///< 0: keep the image's height.
    Limits limits{};
  };

  // ---- Results

  struct ExportedFile
  {
    std::string name;
    std::vector<std::uint8_t> bytes;
  };

  struct DecodedImage
  {
    std::uint32_t width{0};
    std::uint32_t height{0};
    PixelFormat format{PixelFormat::Rgba8};
    std::vector<std::uint8_t> pixels;
  };

  using SceneCounts = ImpawsSceneCounts;
  using SceneInfo = ImpawsSceneInfo;
  using Node = ImpawsNode;
  using Mesh = ImpawsMesh;
  using UvSet = ImpawsUvSet;
  using ColorSet = ImpawsColorSet;
  using SkinSet = ImpawsSkinSet;
  using MorphTarget = ImpawsMorphTarget;
  using CustomAttribute = ImpawsCustomAttribute;
  using Material = ImpawsMaterial;
  using Texture = ImpawsTexture;
  using Image = ImpawsImage;
  using Skeleton = ImpawsSkeleton;
  using AnimationClip = ImpawsAnimationClip;
  using Channel = ImpawsChannel;
  using BakedClip = ImpawsBakedClip;
  using Camera = ImpawsCamera;
  using Light = ImpawsLight;
  using MetadataEntry = ImpawsMetadataEntry;

  namespace detail
  {
    template<auto Free> struct Destroy
    {
      template<typename T> auto operator()(T *handle) const noexcept -> void
      {
        Free(handle);
      }
    };

    template<typename T, auto Free> using Handle = std::unique_ptr<T, Destroy<Free>>;

    inline auto to_string(ImpawsText text) -> std::string
    {
      return text.data == nullptr ? std::string() : std::string(text.data, static_cast<std::size_t>(text.size));
    }

    inline auto to_vector(ImpawsBytes bytes) -> std::vector<std::uint8_t>
    {
      return bytes.data == nullptr ? std::vector<std::uint8_t>()
                                   : std::vector<std::uint8_t>(bytes.data, bytes.data + bytes.size);
    }

    inline auto to_entry(const ImpawsReportEntry &from) -> ReportEntry
    {
      ReportEntry entry;
      entry.severity = static_cast<Severity>(from.severity);
      entry.status = static_cast<Status>(from.status);
      entry.message = to_string(from.message);
      entry.location.file = to_string(from.source_file);
      entry.location.byte_offset = from.byte_offset;
      entry.location.line = from.line;
      return entry;
    }

    /** @brief Adds what an operation reported to @p report, and returns the error if there was one. */
    inline auto finish(ImpawsStatus status, ImpawsReport *made, Report &report) -> std::optional<Error>
    {
      const Handle<ImpawsReport, impaws_report_destroy> owner(made);
      std::string message;
      const std::uint32_t count = impaws_report_get_entry_count(made);
      for (std::uint32_t i = 0; i < count; ++i)
      {
        ImpawsReportEntry view = impaws_report_entry_init();
        if (impaws_report_get_entry(made, i, &view) != IMPAWS_STATUS_OK)
          continue;
        ReportEntry entry = to_entry(view);
        if (entry.severity == Severity::Error)
          message = entry.message;
        report.add(std::move(entry));
      }
      if (status == IMPAWS_STATUS_OK)
        return std::nullopt;
      return Error(static_cast<Status>(status), std::move(message));
    }

    inline auto to_c(const Limits &from) -> ImpawsLimits
    {
      ImpawsLimits limits = impaws_limits_init();
      limits.max_input_bytes = from.max_input_bytes;
      limits.max_arena_bytes = from.max_arena_bytes;
      limits.max_vertices = from.max_vertices;
      limits.max_indices = from.max_indices;
      limits.max_node_depth = from.max_node_depth;
      limits.max_texture_dimension = from.max_texture_dimension;
      limits.max_external_files = from.max_external_files;
      return limits;
    }

    // The callbacks of impaws.h. user_data is the Host, and a file is a vector with its contents.

    using File = std::vector<std::uint8_t>;

    inline auto open_file(void *host, const char *path, void **out_file) noexcept -> std::int32_t
    {
      auto contents = static_cast<Host *>(host)->read_file(path);
      if (contents.is_err())
        return -1;
      std::optional<File> bytes = std::move(contents).unwrap();
      *out_file = bytes.has_value() ? new File(std::move(*bytes)) : nullptr;
      return 0;
    }

    inline auto file_size(void *, void *file, std::uint64_t *out_size) noexcept -> std::int32_t
    {
      *out_size = static_cast<File *>(file)->size();
      return 0;
    }

    inline auto read_file(void *, void *file, std::uint64_t offset, void *buffer, std::uint64_t size,
                          std::uint64_t *out_read) noexcept -> std::int32_t
    {
      const File &bytes = *static_cast<File *>(file);
      if (offset > bytes.size())
        return -1;
      const std::uint64_t left = bytes.size() - offset;
      *out_read = size < left ? size : left;
      auto *out = static_cast<std::uint8_t *>(buffer);
      for (std::uint64_t i = 0; i < *out_read; ++i)
        out[i] = bytes[static_cast<std::size_t>(offset + i)];
      return 0;
    }

    inline auto close_file(void *, void *file) noexcept -> void
    {
      delete static_cast<File *>(file);
    }

    inline auto progress(void *host, float fraction) noexcept -> std::int32_t
    {
      return static_cast<Host *>(host)->progress(fraction) ? 1 : 0;
    }

    inline auto log(void *host, const ImpawsReportEntry *entry) noexcept -> void
    {
      static_cast<Host *>(host)->log(to_entry(*entry));
    }

    inline auto files_of(Host &host) -> ImpawsFileSystem
    {
      ImpawsFileSystem files = impaws_file_system_init();
      files.user_data = &host;
      files.open = open_file;
      files.size = file_size;
      files.read = read_file;
      files.close = close_file;
      return files;
    }

    /** @brief Options of C, with what they point to. Stays where it is while a call uses it. */
    struct Import
    {
      ImpawsLimits limits;
      ImpawsFileSystem files;
      ImpawsImportOptions options;

      Import(const ImportOptions &from, Host &host)
          : limits(to_c(from.limits)), files(files_of(host)), options(impaws_import_options_init())
      {
        options.flags = static_cast<std::uint32_t>(from.flags);
        options.scene_index = from.scene_index;
        options.curve_tolerance = from.curve_tolerance;
        options.limits = &limits;
        options.file_system = &files;
        options.progress = progress;
        options.progress_user_data = &host;
        options.log = log;
        options.log_user_data = &host;
      }

      Import(const Import &) = delete;
      auto operator=(const Import &) -> Import & = delete;
    };
  } // namespace detail

  /**
   * @brief An imported scene. It owns all of its data, and can't be changed. Any number of threads can read one at
   * once.
   *
   * Every operation has a short form, and one that also takes a Report, which receives the errors and warnings, and a
   * Host.
   */
  class Scene
  {
public:
    /** @brief Imports a scene from a file. The path is UTF-8. */
    [[nodiscard]] static auto load(const std::string &path, const ImportOptions &options, Report &report, Host &host)
        -> Result<Scene>
    {
      const detail::Import request(options, host);
      ImpawsScene *made = nullptr;
      ImpawsReport *entries = nullptr;
      const ImpawsStatus status = impaws_scene_load(path.c_str(), &request.options, &made, &entries);
      return finish(status, made, entries, report);
    }

    [[nodiscard]] static auto load(const std::string &path, const ImportOptions &options = {}) -> Result<Scene>
    {
      Report report;
      Host host;
      return load(path, options, report, host);
    }

    /** @brief Imports a scene from memory. @p format_hint is an extension such as "glb", or empty. */
    [[nodiscard]] static auto parse(const void *data, std::size_t size, const std::string &format_hint,
                                    const ImportOptions &options, Report &report, Host &host) -> Result<Scene>
    {
      const detail::Import request(options, host);
      ImpawsScene *made = nullptr;
      ImpawsReport *entries = nullptr;
      const ImpawsStatus status =
          impaws_scene_parse(data, size, format_hint.c_str(), &request.options, &made, &entries);
      return finish(status, made, entries, report);
    }

    [[nodiscard]] static auto parse(const void *data, std::size_t size, const std::string &format_hint,
                                    const ImportOptions &options = {}) -> Result<Scene>
    {
      Report report;
      Host host;
      return parse(data, size, format_hint, options, report, host);
    }

    /** @brief Runs processing steps and returns a new scene. This one stays as it is. */
    [[nodiscard]] auto process(const ProcessOptions &options, Report &report, Host &host) const -> Result<Scene>
    {
      const ImpawsLimits limits = detail::to_c(options.limits);
      ImpawsProcessOptions c_options = impaws_process_options_init();
      c_options.steps = static_cast<std::uint32_t>(options.steps);
      c_options.normal_smoothing_angle = options.normal_smoothing_angle;
      c_options.weld_epsilon = options.weld_epsilon;
      c_options.max_weights = options.max_weights;
      c_options.bake_frame_rate = options.bake_frame_rate;
      c_options.bake_layout = static_cast<ImpawsBakeLayout>(options.bake_layout);
      c_options.limits = &limits;
      c_options.progress = detail::progress;
      c_options.progress_user_data = &host;
      c_options.log = detail::log;
      c_options.log_user_data = &host;
      ImpawsScene *made = nullptr;
      ImpawsReport *entries = nullptr;
      const ImpawsStatus status = impaws_scene_process(m_handle.get(), &c_options, &made, &entries);
      return finish(status, made, entries, report);
    }

    [[nodiscard]] auto process(const ProcessOptions &options) const -> Result<Scene>
    {
      Report report;
      Host host;
      return process(options, report, host);
    }

    /** @brief The files of an export, main file first. */
    [[nodiscard]] auto export_memory(Format format, const ExportOptions &options, Report &report, Host &host) const
        -> Result<std::vector<ExportedFile>>
    {
      const ImpawsFileSystem files_of_host = detail::files_of(host);
      const ImpawsExportOptions c_options = to_c(options, host, files_of_host);
      ImpawsExportResult *made = nullptr;
      ImpawsReport *entries = nullptr;
      const ImpawsStatus status =
          impaws_scene_export_memory(m_handle.get(), static_cast<ImpawsFormat>(format), &c_options, &made, &entries);
      const detail::Handle<ImpawsExportResult, impaws_export_result_destroy> result(made);
      if (auto error = detail::finish(status, entries, report))
        return std::move(*error);
      std::vector<ExportedFile> files;
      const std::uint32_t count = impaws_export_result_get_file_count(made);
      for (std::uint32_t i = 0; i < count; ++i)
      {
        ImpawsExportedFile file = impaws_exported_file_init();
        if (impaws_export_result_get_file(made, i, &file) == IMPAWS_STATUS_OK)
          files.push_back(ExportedFile{detail::to_string(file.name), detail::to_vector(file.bytes)});
      }
      return files;
    }

    [[nodiscard]] auto export_memory(Format format, const ExportOptions &options = {}) const
        -> Result<std::vector<ExportedFile>>
    {
      Report report;
      Host host;
      return export_memory(format, options, report, host);
    }

    /** @brief Exports to a file. Its extension picks the format, and extra files are written next to it. */
    [[nodiscard]] auto export_file(const std::string &path, const ExportOptions &options, Report &report,
                                   Host &host) const -> Result<void>
    {
      const ImpawsFileSystem files_of_host = detail::files_of(host);
      const ImpawsExportOptions c_options = to_c(options, host, files_of_host);
      ImpawsReport *entries = nullptr;
      const ImpawsStatus status = impaws_scene_export_file(m_handle.get(), path.c_str(), &c_options, &entries);
      if (auto error = detail::finish(status, entries, report))
        return std::move(*error);
      return std::monostate{};
    }

    [[nodiscard]] auto export_file(const std::string &path, const ExportOptions &options = {}) const -> Result<void>
    {
      Report report;
      Host host;
      return export_file(path, options, report, host);
    }

    /** @brief Decodes one of the scene's images to pixels. */
    [[nodiscard]] auto decode_image(std::uint32_t image, const DecodeOptions &options, Report &report, Host &host) const
        -> Result<DecodedImage>
    {
      const ImpawsLimits limits = detail::to_c(options.limits);
      const ImpawsFileSystem files = detail::files_of(host);
      ImpawsDecodeOptions c_options = impaws_decode_options_init();
      c_options.format = static_cast<ImpawsPixelFormat>(options.format);
      c_options.resize_width = options.resize_width;
      c_options.resize_height = options.resize_height;
      c_options.limits = &limits;
      c_options.file_system = &files;
      ImpawsDecodedImage *made = nullptr;
      ImpawsReport *entries = nullptr;
      const ImpawsStatus status = impaws_scene_decode_image(m_handle.get(), image, &c_options, &made, &entries);
      const detail::Handle<ImpawsDecodedImage, impaws_decoded_image_destroy> decoded(made);
      if (auto error = detail::finish(status, entries, report))
        return std::move(*error);
      ImpawsDecodedImageView view = impaws_decoded_image_view_init();
      if (const ImpawsStatus got = impaws_decoded_image_get_view(made, &view); got != IMPAWS_STATUS_OK)
        return Error(static_cast<Status>(got), "the pixels cannot be read");
      return DecodedImage{view.width, view.height, static_cast<PixelFormat>(view.format),
                          detail::to_vector(view.pixels)};
    }

    [[nodiscard]] auto decode_image(std::uint32_t image, const DecodeOptions &options = {}) const
        -> Result<DecodedImage>
    {
      Report report;
      Host host;
      return decode_image(image, options, report, host);
    }

    // ---- The data. An index that is too large gives Status::InvalidArgument.

    [[nodiscard]] auto get_counts() const -> SceneCounts
    {
      SceneCounts counts = impaws_scene_counts_init();
      (void) impaws_scene_get_counts(m_handle.get(), &counts);
      return counts;
    }

    [[nodiscard]] auto get_info() const -> SceneInfo
    {
      SceneInfo info = impaws_scene_info_init();
      (void) impaws_scene_get_info(m_handle.get(), &info);
      return info;
    }

    [[nodiscard]] auto get_node(std::uint32_t index) const -> Result<Node>
    {
      return get(impaws_scene_get_node, impaws_node_init(), index);
    }

    [[nodiscard]] auto get_mesh(std::uint32_t index) const -> Result<Mesh>
    {
      return get(impaws_scene_get_mesh, impaws_mesh_init(), index);
    }

    [[nodiscard]] auto get_uv_set(std::uint32_t mesh, std::uint32_t set) const -> Result<UvSet>
    {
      return get(impaws_scene_get_uv_set, impaws_uv_set_init(), mesh, set);
    }

    [[nodiscard]] auto get_color_set(std::uint32_t mesh, std::uint32_t set) const -> Result<ColorSet>
    {
      return get(impaws_scene_get_color_set, impaws_color_set_init(), mesh, set);
    }

    [[nodiscard]] auto get_skin_set(std::uint32_t mesh, std::uint32_t set) const -> Result<SkinSet>
    {
      return get(impaws_scene_get_skin_set, impaws_skin_set_init(), mesh, set);
    }

    [[nodiscard]] auto get_morph_target(std::uint32_t mesh, std::uint32_t target) const -> Result<MorphTarget>
    {
      return get(impaws_scene_get_morph_target, impaws_morph_target_init(), mesh, target);
    }

    [[nodiscard]] auto get_custom_attribute(std::uint32_t mesh, std::uint32_t attribute) const
        -> Result<CustomAttribute>
    {
      return get(impaws_scene_get_custom_attribute, impaws_custom_attribute_init(), mesh, attribute);
    }

    [[nodiscard]] auto get_material(std::uint32_t index) const -> Result<Material>
    {
      return get(impaws_scene_get_material, impaws_material_init(), index);
    }

    [[nodiscard]] auto get_texture(std::uint32_t index) const -> Result<Texture>
    {
      return get(impaws_scene_get_texture, impaws_texture_init(), index);
    }

    [[nodiscard]] auto get_image(std::uint32_t index) const -> Result<Image>
    {
      return get(impaws_scene_get_image, impaws_image_init(), index);
    }

    [[nodiscard]] auto get_skeleton(std::uint32_t index) const -> Result<Skeleton>
    {
      return get(impaws_scene_get_skeleton, impaws_skeleton_init(), index);
    }

    [[nodiscard]] auto get_clip(std::uint32_t index) const -> Result<AnimationClip>
    {
      return get(impaws_scene_get_clip, impaws_animation_clip_init(), index);
    }

    [[nodiscard]] auto get_channel(std::uint32_t clip, std::uint32_t channel) const -> Result<Channel>
    {
      return get(impaws_scene_get_channel, impaws_channel_init(), clip, channel);
    }

    [[nodiscard]] auto get_baked_clip(std::uint32_t index) const -> Result<BakedClip>
    {
      return get(impaws_scene_get_baked_clip, impaws_baked_clip_init(), index);
    }

    [[nodiscard]] auto get_camera(std::uint32_t index) const -> Result<Camera>
    {
      return get(impaws_scene_get_camera, impaws_camera_init(), index);
    }

    [[nodiscard]] auto get_light(std::uint32_t index) const -> Result<Light>
    {
      return get(impaws_scene_get_light, impaws_light_init(), index);
    }

    [[nodiscard]] auto get_metadata(std::uint32_t index) const -> Result<MetadataEntry>
    {
      return get(impaws_scene_get_metadata, impaws_metadata_entry_init(), index);
    }

private:
    explicit Scene(ImpawsScene *handle) : m_handle(handle)
    {
    }

    static auto finish(ImpawsStatus status, ImpawsScene *made, ImpawsReport *entries, Report &report) -> Result<Scene>
    {
      Scene scene(made);
      if (auto error = detail::finish(status, entries, report))
        return std::move(*error);
      return scene;
    }

    static auto to_c(const ExportOptions &from, Host &host, const ImpawsFileSystem &files) -> ImpawsExportOptions
    {
      ImpawsExportOptions options = impaws_export_options_init();
      options.flags = static_cast<std::uint32_t>(from.flags);
      options.file_system = &files;
      options.progress = detail::progress;
      options.progress_user_data = &host;
      options.log = detail::log;
      options.log_user_data = &host;
      return options;
    }

    template<typename Getter, typename View, typename... Indices>
    [[nodiscard]] auto get(Getter getter, View view, Indices... indices) const -> Result<View>
    {
      if (const ImpawsStatus status = getter(m_handle.get(), indices..., &view); status != IMPAWS_STATUS_OK)
        return Error(static_cast<Status>(status), "the scene has nothing with this index");
      return view;
    }

    detail::Handle<ImpawsScene, impaws_scene_destroy> m_handle;
  };
} // namespace impaws

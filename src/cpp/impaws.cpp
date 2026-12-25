// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

module;

#include <impaws/math.hpp>

#include <utility>

module impaws;

import impaws.importers;

namespace impw
{
  using namespace au;
  using internal::Context;

  static_assert(has_flag(EProcessSteps::GenerateNormals | EProcessSteps::WeldVertices, EProcessSteps::WeldVertices));
  static_assert(!has_flag(EProcessSteps::GenerateNormals, EProcessSteps::WeldVertices));
  static_assert((EMaterialFlags::DoubleSided & EMaterialFlags::Unlit) == EMaterialFlags::None);

  namespace
  {
    constexpr auto to_lower(char c) -> char
    {
      return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    }

    auto equals_ignore_case(StringView text, StringView expected) -> bool
    {
      AU_EXAMPLE(equals_ignore_case("GlTF", "gltf"));
      AU_EXAMPLE(!equals_ignore_case("glt", "gltf"));
      if (text.size() != expected.size())
        return false;
      for (usize i = 0; i < text.size(); ++i)
      {
        if (to_lower(text[i]) != expected[i])
          return false;
      }
      return true;
    }

    auto format_name(EFormat format) -> StringView
    {
      switch (format)
      {
      case EFormat::Gltf:
        return "gltf";
      case EFormat::Glb:
        return "glb";
      case EFormat::Fbx:
        return "fbx";
      case EFormat::Obj:
        return "obj";
      case EFormat::Stl:
        return "stl";
      case EFormat::Ply:
        return "ply";
      case EFormat::Unknown:
        break;
      }
      return "unknown";
    }

    auto starts_with_bytes(Span<const u8> bytes, usize offset, StringView expected) -> bool
    {
      if (bytes.size() < offset || bytes.size() - offset < expected.size())
        return false;
      for (usize i = 0; i < expected.size(); ++i)
      {
        if (bytes[offset + i] != static_cast<u8>(expected[i]))
          return false;
      }
      return true;
    }

    constexpr auto is_space(u8 c) -> bool
    {
      return c == ' ' || c == '\t' || c == '\r' || c == '\n';
    }

    /** @brief Everything after the last '.' of a path's file name; empty if there is none. */
    auto extension_of(StringView path) -> StringView
    {
      AU_EXAMPLE(extension_of("a.b/model.tar.GLB") == "GLB");
      AU_EXAMPLE(extension_of("a.b/model").empty());
      AU_EXAMPLE(extension_of("a\\b.stl") == "stl");
      AU_EXAMPLE(extension_of("model.").empty());
      usize name_start = 0;
      for (usize i = 0; i < path.size(); ++i)
      {
        if (path[i] == '/' || path[i] == '\\')
          name_start = i + 1;
      }
      for (usize i = path.size(); i > name_start; --i)
      {
        if (path[i - 1] == '.')
          return path.substr(i);
      }
      return StringView();
    }

    /** @brief Everything up to the last slash of a path; empty if there is none. */
    auto directory_of(StringView path) -> StringView
    {
      AU_EXAMPLE(directory_of("a/b.obj") == "a/");
      AU_EXAMPLE(directory_of("/b.obj") == "/");
      AU_EXAMPLE(directory_of("b.obj").empty());
#if defined(_WIN32)
      const usize slash = path.find_last_of("/\\");
#else
      const usize slash = path.find_last_of("/");
#endif
      return slash == StringView::npos ? StringView() : path.substr(0, slash + 1);
    }

    /** @brief The answer of every operation that isn't built yet. */
    auto raise_not_implemented(Context &context, const Scene &scene, StringView what) -> Error
    {
      if (!scene.is_valid())
        return context.raise(EStatus::InvalidArgument, String::format("{}: the scene is empty", what));
      return context.raise(EStatus::Unsupported, String::format("{}: not implemented yet", what));
    }

    /** @brief Reads a file as a whole, unless it is larger than @p max_bytes. */
    auto read_whole(StringView path, u64 max_bytes, Context &context) -> Result<String>
    {
      const filesystem::Path file = filesystem::make_path(path);
      const auto size = filesystem::file_size(file);
      if (size.is_err())
        return fail(context.raise(EStatus::IoError,
                                  String::format("cannot read '{}': {}", path, size.unwrap_err().describe())));
      // Refused before reading, so that a huge file is never loaded just to be rejected.
      if (*size > max_bytes)
        return fail(context.raise(EStatus::LimitExceeded,
                                  String::format("'{}' is {} bytes, the limit is {}", path, u64{*size}, max_bytes)));
      auto text = filesystem::read_file(file, static_cast<usize>(max_bytes));
      if (text.is_err())
        return fail(context.raise(EStatus::IoError,
                                  String::format("cannot read '{}': {}", path, text.unwrap_err().describe())));
      return text;
    }

    auto import_bytes(Span<const u8> bytes, StringView format_hint, const ImportOptions &options, Context &context)
        -> Result<Scene>
    {
      if (bytes.empty())
        return fail(context.raise(EStatus::InvalidArgument, String("import: the input is empty")));
      if (u64{bytes.size()} > options.limits.max_input_bytes)
        return fail(
            context.raise(EStatus::LimitExceeded, String::format("import: the input is {} bytes, the limit is {}",
                                                                 u64{bytes.size()}, options.limits.max_input_bytes)));

      // A hint that Impaws doesn't recognise (a temporary file's ".tmp", say) falls back to detection.
      EFormat format = format_from_extension(format_hint);
      if (format == EFormat::Unknown)
      {
        if (!format_hint.empty())
          context.warn(
              String::format("import: unrecognised format hint \"{}\"; detecting the format instead", format_hint));
        format = detect_format(bytes);
      }
      if (format == EFormat::Unknown)
        return fail(context.raise(EStatus::Unsupported, String("import: unrecognised format")));
      if (format == EFormat::Fbx)
        return fail(context.raise(EStatus::Unsupported, String::format("no importer for {} yet", format_name(format))));

      const auto arena = make_arc<Arena>(options.limits.max_arena_bytes);
      const u32 errors = context.error_count();
      const auto data = format == EFormat::Stl   ? internal::import_stl(*arena, bytes, options, context)
                        : format == EFormat::Ply ? internal::import_ply(*arena, bytes, options, context)
                        : format == EFormat::Obj ? internal::import_obj(*arena, bytes, options, context)
                                                 : internal::import_gltf(*arena, bytes, options, context);
      if (data.is_err())
      {
        // The importer has reported its own errors, but not those of the arena.
        if (context.error_count() == errors)
          return fail(context.raise(data.unwrap_err()));
        return fail(data.unwrap_err());
      }
      if (const auto fault = internal::find_fault(*data, options.limits))
        return fail(context.raise(EStatus::ValidationFailed, fault->clone()));
      return make_scene(arena, *data);
    }
  } // namespace

  // -----------------------------------------------------------------------------
  // Formats
  // -----------------------------------------------------------------------------

  auto format_from_extension(StringView extension) -> EFormat
  {
    AU_EXAMPLE(format_from_extension(".STL") == EFormat::Stl);
    AU_EXAMPLE(format_from_extension("ply") == EFormat::Ply);
    AU_EXAMPLE(format_from_extension("") == EFormat::Unknown);
    if (!extension.empty() && extension[0] == '.')
      extension = extension.substr(1);

    if (equals_ignore_case(extension, "gltf"))
      return EFormat::Gltf;
    if (equals_ignore_case(extension, "glb"))
      return EFormat::Glb;
    if (equals_ignore_case(extension, "fbx"))
      return EFormat::Fbx;
    if (equals_ignore_case(extension, "obj"))
      return EFormat::Obj;
    if (equals_ignore_case(extension, "stl"))
      return EFormat::Stl;
    if (equals_ignore_case(extension, "ply"))
      return EFormat::Ply;
    return EFormat::Unknown;
  }

  auto detect_format(Span<const u8> bytes) -> EFormat
  {
    if (starts_with_bytes(bytes, 0, "glTF"))
      return EFormat::Glb;
    if (starts_with_bytes(bytes, 0, "Kaydara FBX Binary"))
      return EFormat::Fbx;
    if (starts_with_bytes(bytes, 0, "ply\n") || starts_with_bytes(bytes, 0, "ply\r\n"))
      return EFormat::Ply;

    // Text formats may start with a UTF-8 byte order mark and white space.
    usize start = starts_with_bytes(bytes, 0, "\xEF\xBB\xBF") ? 3 : 0;
    while (start < bytes.size() && is_space(bytes[start]))
      ++start;
    if (start >= bytes.size())
      return EFormat::Unknown;

    if (bytes[start] == static_cast<u8>('{'))
      return EFormat::Gltf;
    if (starts_with_bytes(bytes, start, "solid"))
      return EFormat::Stl;
    return EFormat::Unknown;
  }

  // -----------------------------------------------------------------------------
  // Import
  // -----------------------------------------------------------------------------

  auto import_memory(Span<const u8> bytes, StringView format_hint, const ImportOptions &options, Report &report,
                     Host &host) -> Result<Scene>
  {
    Context context(report, host);
    return import_bytes(bytes, format_hint, options, context);
  }

  auto import_memory(Span<const u8> bytes, StringView format_hint, const ImportOptions &options) -> Result<Scene>
  {
    Report report;
    Host host;
    return import_memory(bytes, format_hint, options, report, host);
  }

  auto import_file(StringView path, const ImportOptions &options, Report &report, Host &host) -> Result<Scene>
  {
    Context context(report, host);
    if (path.empty())
      return fail(context.raise(EStatus::InvalidArgument, String("import_file: the path is empty")));
    const String text = AU_TRY(read_whole(path, options.limits.max_input_bytes, context));
    context.allow_files_in(directory_of(path));
    return import_bytes(text.as_bytes(), extension_of(path), options, context);
  }

  auto import_file(StringView path, const ImportOptions &options) -> Result<Scene>
  {
    Report report;
    Host host;
    return import_file(path, options, report, host);
  }

  // -----------------------------------------------------------------------------
  // Process and export
  // -----------------------------------------------------------------------------

  auto process(const Scene &scene, const ProcessOptions &options, Report &report, Host &host) -> Result<Scene>
  {
    AU_UNUSED(options);
    Context context(report, host);
    return fail(raise_not_implemented(context, scene, "process"));
  }

  auto process(const Scene &scene, const ProcessOptions &options) -> Result<Scene>
  {
    Report report;
    Host host;
    return process(scene, options, report, host);
  }

  auto export_memory(const Scene &scene, EFormat format, const ExportOptions &options, Report &report, Host &host)
      -> Result<Vec<ExportedFile>>
  {
    AU_UNUSED(format);
    AU_UNUSED(options);
    Context context(report, host);
    return fail(raise_not_implemented(context, scene, "export_memory"));
  }

  auto export_memory(const Scene &scene, EFormat format, const ExportOptions &options) -> Result<Vec<ExportedFile>>
  {
    Report report;
    Host host;
    return export_memory(scene, format, options, report, host);
  }

  auto export_file(const Scene &scene, StringView path, const ExportOptions &options, Report &report, Host &host)
      -> Result<void>
  {
    AU_UNUSED(path);
    AU_UNUSED(options);
    Context context(report, host);
    return fail(raise_not_implemented(context, scene, "export_file"));
  }

  auto export_file(const Scene &scene, StringView path, const ExportOptions &options) -> Result<void>
  {
    Report report;
    Host host;
    return export_file(scene, path, options, report, host);
  }

  // -----------------------------------------------------------------------------
  // Images
  // -----------------------------------------------------------------------------

  auto decode_image(const Scene &scene, u32 image, const DecodeOptions &options, Report &report, Host &host)
      -> Result<DecodedImage>
  {
    AU_UNUSED(options);
    Context context(report, host);
    if (scene.is_valid() && image >= scene.data().images.size())
      return fail(context.raise(EStatus::InvalidArgument,
                                String::format("decode_image: image {} is out of range, the scene has {}", image,
                                               u64{scene.data().images.size()})));
    return fail(raise_not_implemented(context, scene, "decode_image"));
  }

  auto decode_image(const Scene &scene, u32 image, const DecodeOptions &options) -> Result<DecodedImage>
  {
    Report report;
    Host host;
    return decode_image(scene, image, options, report, host);
  }

  // -----------------------------------------------------------------------------
  // Errors
  // -----------------------------------------------------------------------------

  auto status_of(const Error &error) -> EStatus
  {
    return internal::status_of_error(error);
  }

  auto status_name(EStatus status) -> StringView
  {
    AU_EXAMPLE(status_name(EStatus::Ok) == "ok");
    AU_EXAMPLE(status_name(EStatus::ParseError) == "parse_error");
    switch (status)
    {
    case EStatus::Ok:
      return "ok";
    case EStatus::InvalidArgument:
      return "invalid_argument";
    case EStatus::OutOfMemory:
      return "out_of_memory";
    case EStatus::IoError:
      return "io_error";
    case EStatus::Unsupported:
      return "unsupported";
    case EStatus::ParseError:
      return "parse_error";
    case EStatus::LimitExceeded:
      return "limit_exceeded";
    case EStatus::ValidationFailed:
      return "validation_failed";
    case EStatus::Cancelled:
      return "cancelled";
    case EStatus::Internal:
      return "internal";
    }
    return "unknown";
  }
} // namespace impw

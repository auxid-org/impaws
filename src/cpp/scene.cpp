// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

module;

#include <auxid/macros.hpp>

#include <utility>

module impaws.scene;

import impaws;
import impaws.images;
import impaws.importers;
import impaws.process;

namespace impaws
{
  using namespace au;
  using internal::Context;

  namespace
  {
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
    auto raise_not_implemented(Context &context, StringView what) -> Error
    {
      return context.raise(Status::Unsupported, String::format("{}: not implemented yet", what));
    }

    /** @brief Reads a file as a whole, unless it is larger than @p max_bytes. */
    auto read_whole(StringView path, u64 max_bytes, Context &context) -> Result<String>
    {
      const filesystem::Path file = filesystem::make_path(path);
      const auto size = filesystem::file_size(file);
      if (size.is_err())
        return fail(
            context.raise(Status::IoError, String::format("cannot read '{}': {}", path, size.unwrap_err().describe())));
      // Refused before reading, so that a huge file is never loaded just to be rejected.
      if (*size > max_bytes)
        return fail(context.raise(Status::LimitExceeded,
                                  String::format("'{}' is {} bytes, the limit is {}", path, u64{*size}, max_bytes)));
      auto text = filesystem::read_file(file, internal::as_size(max_bytes));
      if (text.is_err())
        return fail(
            context.raise(Status::IoError, String::format("cannot read '{}': {}", path, text.unwrap_err().describe())));
      return text;
    }

    auto import_bytes(Span<const u8> bytes, StringView format_hint, const ImportOptions &options, Context &context)
        -> Result<Scene>
    {
      if (bytes.empty())
        return fail(context.raise(Status::InvalidArgument, String("import: the input is empty")));
      if (u64{bytes.size()} > options.limits.max_input_bytes)
        return fail(
            context.raise(Status::LimitExceeded, String::format("import: the input is {} bytes, the limit is {}",
                                                                u64{bytes.size()}, options.limits.max_input_bytes)));

      // A hint that Impaws doesn't recognise (a temporary file's ".tmp", say) falls back to detection.
      Format format = format_from_extension(format_hint);
      if (format == Format::Unknown)
      {
        if (!format_hint.empty())
          context.warn(
              String::format("import: unrecognised format hint \"{}\"; detecting the format instead", format_hint));
        format = detect_format(bytes);
      }
      if (format == Format::Unknown)
        return fail(context.raise(Status::Unsupported, String("import: unrecognised format")));

      AU_TRY(context.advance(0.0f));
      const auto arena = make_arc<internal::Arena>(options.limits.max_arena_bytes);
      const u32 errors = context.error_count();
      const auto data = format == Format::Stl   ? internal::import_stl(*arena, bytes, options, context)
                        : format == Format::Ply ? internal::import_ply(*arena, bytes, options, context)
                        : format == Format::Obj ? internal::import_obj(*arena, bytes, options, context)
                        : format == Format::Fbx ? internal::import_fbx(*arena, bytes, options, context)
                                                : internal::import_gltf(*arena, bytes, options, context);
      if (data.is_err())
      {
        // The importer has reported its own errors, but not those of the arena.
        if (context.error_count() == errors)
          return fail(context.raise(data.unwrap_err()));
        return fail(data.unwrap_err());
      }
      AU_TRY(context.advance(0.9f));
      if (const auto fault = internal::find_fault(*data, options.limits))
        return fail(context.raise(Status::ValidationFailed, fault->clone()));
      AU_TRY(context.advance(1.0f));
      return internal::make_scene(arena, *data);
    }

    /** @brief Decodes an image of a scene, and gives it the size that the caller wants. */
    auto pixels_of(const ImageData &image, const DecodeOptions &options, Context &context)
        -> Result<internal::images::Pixels>
    {
      const internal::images::Room room{options.limits.max_texture_dimension, options.limits.max_arena_bytes};
      const bool is_known = options.format == PixelFormat::Rgba8 || options.format == PixelFormat::Rgba16 ||
                            options.format == PixelFormat::Rgba32F;
      if (!is_known)
        return fail(Error::with_status(Status::InvalidArgument, String("decode_image: unknown pixel format")));

      Option<Vec<u8>> file;
      if (image.source == ImageSource::External)
      {
        ImportOptions reading;
        reading.limits = options.limits;
        file = context.read_file(image.uri, reading);
        if (!file)
          return fail(Error::with_status(Status::IoError, String::format("the image '{}' cannot be read", image.uri)));
      }
      Span<const u8> bytes = image.bytes;
      if (file)
        bytes = *file;
      internal::images::Pixels pixels;
      if (image.source == ImageSource::Embedded && image.encoding == ImageEncoding::Rgba8Raw)
      {
        AU_TRY(internal::images::check_size(image.width, image.height, 4, room));
        if (u64{image.width} * image.height * 4 != bytes.size())
          return fail(Error::with_status(Status::ParseError, String("the image does not have all of its pixels")));
        pixels.width = image.width;
        pixels.height = image.height;
        for (const u8 byte : bytes)
          pixels.bytes.push_back(byte);
      }
      else
        // What the bytes are counts, because names are often wrong.
        pixels = AU_TRY(internal::images::decode(bytes, options.format != PixelFormat::Rgba8, room));

      const u32 width = options.resize_width != 0 ? options.resize_width : pixels.width;
      const u32 height = options.resize_height != 0 ? options.resize_height : pixels.height;
      if (width == pixels.width && height == pixels.height)
        return pixels;
      AU_TRY(internal::images::check_size(width, height, 16, room));
      return internal::images::resize(pixels, width, height);
    }
  } // namespace

  auto internal::make_scene(const Arc<Arena> &AU_IN(arena) arena, const SceneData AU_IN(arena) & data) -> Scene
  {
    return Scene(arena, make_box<SceneData>(data));
  }

  // -----------------------------------------------------------------------------
  // Import
  // -----------------------------------------------------------------------------

  auto Scene::parse(Span<const u8> bytes, StringView format_hint, const ImportOptions &options, Report &report,
                    Host &host) -> Result<Scene>
  {
    Context context(report, host);
    return import_bytes(bytes, format_hint, options, context);
  }

  auto Scene::parse(Span<const u8> bytes, StringView format_hint, const ImportOptions &options) -> Result<Scene>
  {
    Report report;
    Host host;
    return parse(bytes, format_hint, options, report, host);
  }

  auto Scene::load(StringView path, const ImportOptions &options, Report &report, Host &host) -> Result<Scene>
  {
    Context context(report, host);
    if (path.empty())
      return fail(context.raise(Status::InvalidArgument, String("load: the path is empty")));
    const String text = AU_TRY(read_whole(path, options.limits.max_input_bytes, context));
    context.allow_files_in(directory_of(path));
    Scene scene = AU_TRY(import_bytes(text.as_bytes(), extension_of(path), options, context));
    scene.m_directory = String(directory_of(path));
    return scene;
  }

  auto Scene::load(StringView path, const ImportOptions &options) -> Result<Scene>
  {
    Report report;
    Host host;
    return load(path, options, report, host);
  }

  // -----------------------------------------------------------------------------
  // Process and export
  // -----------------------------------------------------------------------------

  auto Scene::process(const ProcessOptions &options, Report &report, Host &host) const -> Result<Scene>
  {
    Context context(report, host);
    const auto arena = make_arc<internal::Arena>(options.limits.max_arena_bytes, m_arena);
    const u32 errors = context.error_count();
    const auto processed = internal::process::run(*arena, arena->shared(data()), options, context);
    if (processed.is_err())
    {
      if (context.error_count() == errors)
        return fail(context.raise(processed.unwrap_err()));
      return fail(processed.unwrap_err());
    }
    // The steps calculate with numbers from files, so their results are checked like those of an import.
    if (const auto fault = internal::find_fault(*processed, options.limits))
      return fail(context.raise(Status::ValidationFailed, fault->clone()));
    AU_TRY(context.advance(1.0f));
    Scene scene = internal::make_scene(arena, *processed);
    if (m_directory)
      scene.m_directory = m_directory->clone();
    return scene;
  }

  auto Scene::process(const ProcessOptions &options) const -> Result<Scene>
  {
    Report report;
    Host host;
    return process(options, report, host);
  }

  auto Scene::export_memory(Format format, const ExportOptions &options, Report &report, Host &host) const
      -> Result<Vec<ExportedFile>>
  {
    AU_UNUSED(format);
    AU_UNUSED(options);
    Context context(report, host);
    return fail(raise_not_implemented(context, "export_memory"));
  }

  auto Scene::export_memory(Format format, const ExportOptions &options) const -> Result<Vec<ExportedFile>>
  {
    Report report;
    Host host;
    return export_memory(format, options, report, host);
  }

  auto Scene::export_file(StringView path, const ExportOptions &options, Report &report, Host &host) const
      -> Result<void>
  {
    AU_UNUSED(path);
    AU_UNUSED(options);
    Context context(report, host);
    return fail(raise_not_implemented(context, "export_file"));
  }

  auto Scene::export_file(StringView path, const ExportOptions &options) const -> Result<void>
  {
    Report report;
    Host host;
    return export_file(path, options, report, host);
  }

  // -----------------------------------------------------------------------------
  // Images
  // -----------------------------------------------------------------------------

  auto Scene::decode_image(u32 image, const DecodeOptions &options, Report &report, Host &host) const
      -> Result<DecodedImage>
  {
    Context context(report, host);
    if (image >= data().images.size())
      return fail(context.raise(Status::InvalidArgument,
                                String::format("decode_image: image {} is out of range, the scene has {}", image,
                                               u64{data().images.size()})));
    if (m_directory)
      context.allow_files_in(*m_directory);
    auto pixels = pixels_of(data().images[image], options, context);
    if (pixels.is_err())
      return fail(context.raise(pixels.unwrap_err()));
    DecodedImage out;
    out.width = pixels->width;
    out.height = pixels->height;
    out.format = options.format;
    out.pixels = internal::images::packed(*pixels, options.format);
    return out;
  }

  auto Scene::decode_image(u32 image, const DecodeOptions &options) const -> Result<DecodedImage>
  {
    Report report;
    Host host;
    return decode_image(image, options, report, host);
  }
} // namespace impaws

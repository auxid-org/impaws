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
import impaws.exporters;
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

    auto in_format(const SceneData &scene, Format format, StringView stem, const ExportOptions &options,
                   Context &context) -> Result<Vec<ExportedFile>>
    {
      switch (format)
      {
      case Format::Gltf:
      case Format::Glb:
        return internal::exporters::export_gltf(scene, format == Format::Glb, stem, options, context);
      case Format::Obj:
        return internal::exporters::export_obj(scene, stem, context);
      case Format::Stl:
        return internal::exporters::export_stl(scene, stem, options, context);
      case Format::Ply:
        return internal::exporters::export_ply(scene, stem, options, context);
      case Format::Fbx:
      case Format::Unknown:
        break;
      }
      return fail(
          Error::with_status(Status::Unsupported, String("export: only glTF, GLB, OBJ, STL and PLY can be written")));
    }

    /** @brief Writes a scene in one of the formats. @p stem is the name of the main file without its extension. */
    auto exported(const SceneData &scene, Format format, StringView stem, const ExportOptions &options,
                  Context &context) -> Result<Vec<ExportedFile>>
    {
      const u32 errors = context.error_count();
      AU_TRY(context.advance(0.0f));
      auto files = in_format(scene, format, stem, options, context);
      if (files.is_err())
      {
        if (context.error_count() == errors)
          return fail(context.raise(files.unwrap_err()));
        return fail(files.unwrap_err());
      }
      AU_TRY(context.advance(1.0f));
      return files;
    }

    /**
     * @brief Copies the images that the exported files refer to, unless they are there already.
     *
     * An image that cannot be read is only worth a warning, because all else is there.
     */
    auto copy_images(const SceneData &scene, StringView directory, Context &context) -> void
    {
      for (const ImageData &image : scene.images)
      {
        if (image.source != ImageSource::External)
          continue;
        // The importers have checked this already, but here it is where something gets written.
        const auto uri = internal::resolve_reference("", image.uri);
        if (!uri)
          continue;
        const String path = String::format("{}{}", directory, *uri);
        const auto is_there = filesystem::exists(filesystem::make_path(path));
        if (is_there.is_err() || *is_there)
          continue;
        const auto bytes = context.read_file(*uri, ImportOptions{});
        if (!bytes)
          continue;
        const StringView parent = directory_of(path);
        if (!parent.empty())
          AU_UNUSED(filesystem::create_directories(filesystem::make_path(parent)));
        if (filesystem::write_file(path, internal::text_of(*bytes)).is_err())
          context.warn(String::format("export: the image '{}' cannot be written", path));
      }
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
    Context context(report, host);
    if (m_directory)
      context.allow_files_in(*m_directory);
    return exported(data(), format, "scene", options, context);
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
    Context context(report, host);
    if (m_directory)
      context.allow_files_in(*m_directory);
    const StringView directory = directory_of(path);
    const StringView name = path.substr(directory.size());
    const StringView extension = extension_of(name);
    if (extension.empty() || name.size() == extension.size() + 1)
      return fail(context.raise(Status::InvalidArgument,
                                String("export_file: the path needs a name and an extension, such as 'model.glb'")));
    const Format format = format_from_extension(extension);
    Vec<ExportedFile> files =
        AU_TRY(exported(data(), format, name.substr(0, name.size() - extension.size() - 1), options, context));
    // The caller may have written ".GLTF".
    files[0].name = String(name);
    for (const ExportedFile &file : files)
      if (const auto written =
              filesystem::write_file(String::format("{}{}", directory, file.name), internal::text_of(file.bytes));
          written.is_err())
        return fail(context.raise(Status::IoError, String::format("export_file: '{}' cannot be written: {}", file.name,
                                                                  written.unwrap_err().describe())));
    const bool is_gltf = format == Format::Gltf || format == Format::Glb;
    if (format == Format::Obj || (is_gltf && !has_flag(options.flags, ExportFlags::EmbedImages)))
      copy_images(data(), directory, context);
    return {};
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

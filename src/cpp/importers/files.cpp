// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// Files that a model refers to. The model comes from a stranger, so it must not get to choose any file.

module;

#include <auxid/macros.hpp>

#include <filesystem>
#include <iterator>
#include <system_error>
#include <utility>

module impaws.importers;

namespace impaws::internal
{
  namespace
  {
    /** @brief Reads a file, unless a symbolic link leads it out of @p directory, or it isn't a normal file. */
    AU_TRUSTED("std::filesystem's functions that take an error_code, on paths that live until the end")

    auto read_inside(StringView directory, StringView path, u64 max_bytes) -> Result<Vec<u8>>
    {
      std::error_code error;
      const auto root = std::filesystem::canonical(directory.empty() ? "." : filesystem::make_path(directory), error);
      if (error)
        return fail(Error::with_status(Status::IoError, String("its directory cannot be found")));
      const auto file = std::filesystem::canonical(root / filesystem::make_path(path), error);
      if (error)
        return fail(Error::with_status(Status::IoError, String("it does not exist")));
      auto part = file.begin();
      for (const auto &expected : root)
      {
        // A root such as "/a/b/" ends with an empty part.
        if (expected.empty())
          continue;
        if (part == file.end() || *part != expected)
          return fail(Error::with_status(Status::IoError, String("it is outside the directory of the model")));
        ++part;
      }
      if (!std::filesystem::is_regular_file(file, error) || error)
        return fail(Error::with_status(Status::IoError, String("it is not a file")));
      const auto size = std::filesystem::file_size(file, error);
      if (error || size > max_bytes)
        return fail(Error::with_status(Status::LimitExceeded, String("it is too large")));
      const String text = AU_TRY(filesystem::read_file(file, as_size(max_bytes)));
      const auto bytes = text.as_bytes();
      return Vec<u8>(bytes.begin(), bytes.end());
    }
  } // namespace

  auto resolve_reference(StringView from, StringView path) -> Option<String>
  {
    AU_EXAMPLE(resolve_reference("", "a.mtl").value_or(String()) == "a.mtl");
    AU_EXAMPLE(resolve_reference("mats/a.mtl", "tex\\.\\b.png").value_or(String()) == "mats/tex/b.png");
    AU_EXAMPLE(resolve_reference("mats/a.mtl", "../b.png").value_or(String()) == "b.png");
    AU_EXAMPLE(!resolve_reference("mats/a.mtl", "../../b.png").has_value());
    AU_EXAMPLE(!resolve_reference("", "/etc/passwd").has_value());
    AU_EXAMPLE(!resolve_reference("", "\\\\server\\b.png").has_value());
    AU_EXAMPLE(!resolve_reference("", "C:b.png").has_value());
    AU_EXAMPLE(!resolve_reference("", "a/..").has_value());
    if (path.empty() || path.contains(':') || path.contains('\0') || path[0] == '/' || path[0] == '\\')
      return nullopt;
    Vec<StringView> parts;
    for (const StringView part : from.split("/"))
      parts.push_back(part);
    if (!parts.empty())
      parts.pop_back(); // The name of the file itself.
    for (const StringView part : path.split_at_any_of("/\\"))
    {
      if (part.empty() || part == ".")
        continue;
      if (part != "..")
        parts.push_back(part);
      else if (parts.empty())
        return nullopt;
      else
        parts.pop_back();
    }
    String out;
    for (const StringView part : parts)
    {
      if (!out.empty())
        out.push_back('/');
      out.append(part);
    }
    if (out.empty())
      return nullopt;
    return out;
  }

  auto Context::read_file(StringView path, const ImportOptions &options) -> Option<Vec<u8>>
  {
    if (has_flag(options.flags, ImportFlags::NoExternalFiles))
      return nullopt; // As the caller wanted, so there is nothing to warn about.
    if (m_files >= options.limits.max_external_files)
    {
      warn(String::format("'{}' is not read, because the limit is {} files", path, options.limits.max_external_files));
      return nullopt;
    }
    ++m_files;
    auto from_host = m_host.read_file(path, options.limits.max_input_bytes);
    if (from_host.is_err())
    {
      warn(String::format("'{}' cannot be read: {}", path, from_host.unwrap_err().describe()));
      return nullopt;
    }
    if (from_host->has_value())
      return std::move(**from_host);
    if (!m_directory)
    {
      warn(String::format("'{}' is not read, because the model is not a file, and the host does not have it", path));
      return nullopt;
    }
    auto from_disk = read_inside(*m_directory, path, options.limits.max_input_bytes);
    if (from_disk.is_err())
    {
      warn(String::format("'{}' cannot be read: {}", path, from_disk.unwrap_err().describe()));
      return nullopt;
    }
    return std::move(*from_disk);
  }
} // namespace impaws::internal

// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// What both libraries are asked for, so that the comparison is the same for both.

#pragma once

#include <cstddef>
#include <cstdint>

/// Imports a model from memory and reads all of its triangles. `format` is a file extension.
/// Returns whether the library accepted the file.
auto import_model(const std::uint8_t *data, std::size_t size, const char *format) -> bool;

/// Imports a model file, and what it refers to. Returns whether the library accepted it.
auto load_model(const char *path) -> bool;

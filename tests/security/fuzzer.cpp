// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// The same for libFuzzer, which looks for its own files. FORMAT in the environment is the file extension.

#include "target.hpp"

#include <cstdlib>

extern "C" auto LLVMFuzzerTestOneInput(const std::uint8_t *data, std::size_t size) -> int
{
  static const char *format = std::getenv("FORMAT");
  import_model(data, size, format == nullptr ? "gltf" : format);
  return 0;
}

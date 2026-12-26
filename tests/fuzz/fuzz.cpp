// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// Gives made-up files to all importers. The first byte picks the format, and the rest is the file. Not part of the
// normal build: configure with -Dimpaws_FUZZ=ON, and run `Fuzz -max_total_time=60 corpus/`.

#include <auxid/macros.hpp>

import auxid;
import impaws;

using namespace au;

AU_FUZZ_TARGET(input)
{
  if (input.empty())
    return;
  const u8 pick = input[0] % 5;
  impaws::ImportOptions options;
  // Small enough that a slow file is a mistake, and not just a large one.
  options.limits.max_arena_bytes = u64{64} << 20;
  AU_UNUSED(impaws::Scene::parse(input.subspan(1),
                                pick == 0   ? "stl"
                                : pick == 1 ? "ply"
                                : pick == 2 ? "obj"
                                : pick == 3 ? "gltf"
                                            : "fbx",
                                options));
}

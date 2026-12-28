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

/**
 * @file impaws-draco.cppm
 * @brief Internal: reads meshes that are compressed with Draco.
 * @module impaws.draco
 */

export module impaws.draco;

import auxid;

export namespace impaws::internal::draco
{
  using namespace au;

  enum class DataType : u8
  {
    I8 = 1,
    U8 = 2,
    I16 = 3,
    U16 = 4,
    I32 = 5,
    U32 = 6,
    F32 = 9,
    Bool = 11,
  };

  /** @brief One attribute, with a value for each point. */
  struct Attribute
  {
    u32 id{0}; ///< What a glTF file calls it by.
    DataType type{DataType::F32};
    u32 components{0};
    Vec<u8> bytes{}; ///< Little-endian, with nothing between the values.
  };

  struct Mesh
  {
    u32 points{0};
    Vec<u32> indices{}; ///< Three for each triangle. All of them are below points.
    Vec<Attribute> attributes{};
  };

  /** @brief How many bytes a number of this type has. */
  [[nodiscard]] constexpr auto size_of(DataType type) -> usize
  {
    AU_EXAMPLE(size_of(DataType::U16) == 2);
    AU_EXAMPLE(size_of(DataType::F32) == 4);
    switch (type)
    {
    case DataType::I8:
    case DataType::U8:
    case DataType::Bool:
      return 1;
    case DataType::I16:
    case DataType::U16:
      return 2;
    case DataType::I32:
    case DataType::U32:
    case DataType::F32:
      return 4;
    }
    return 4;
  }

  /**
   * @brief Reads a compressed mesh. Only version 2.2 of the format, which is the one that glTF files have.
   * @param bytes The mesh. It can come from anywhere: whatever is in it, nothing outside of it is read.
   * @param max_memory Fails instead of taking more than about this many bytes.
   */
  [[nodiscard]] auto decode(Span<const u8> bytes, u64 max_memory) -> Result<Mesh>;
} // namespace impaws::internal::draco

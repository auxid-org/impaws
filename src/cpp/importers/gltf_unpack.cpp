// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// The border to meshoptimizer, which reads the buffer views that it has compressed.

module;

#include <auxid/macros.hpp>

#include "meshoptimizer.h"

module impaws.gltf;

AU_PROFILE(trusted, "meshoptimizer is a C library: its decoders check the data, but the caller has to check that the "
                    "sizes are ones they support, and that there is room for the result");

namespace impaws::internal::gltf
{
  namespace
  {
    /** @brief Whether meshoptimizer supports these sizes. It has only assertions for them. */
    auto is_valid(const Compression &how) -> bool
    {
      if (how.codec != Codec::Attributes)
        return (how.stride == 2 || how.stride == 4) && how.filter == ViewFilter::None &&
               (how.codec != Codec::Triangles || how.count % 3 == 0);
      switch (how.filter)
      {
      case ViewFilter::Octahedral:
      case ViewFilter::Color:
        return how.stride == 4 || how.stride == 8;
      case ViewFilter::Quaternion:
        return how.stride == 8;
      case ViewFilter::None:
      case ViewFilter::Exponential:
        return how.stride != 0 && how.stride <= 256 && how.stride % 4 == 0;
      }
      return false;
    }

    /** @brief Whether so much can be in so few bytes. Without this, a small file could take a lot of memory. */
    auto can_fit(const Compression &how, u64 size) -> bool
    {
      switch (how.codec)
      {
      case Codec::Attributes:
        return how.count / 1024 * how.stride <= size;
      case Codec::Triangles:
        return how.count / 3 <= size;
      case Codec::Indices:
        return how.count <= size;
      }
      return false;
    }
  } // namespace

  auto unpack(Span<const u8> bytes, const Compression &how) -> Result<Vec<u8>>
  {
    if (!is_valid(how) || !can_fit(how, bytes.size()))
      return fail(Error::with_status(Status::ParseError, String("glTF: a compressed buffer view has no valid size")));
    const usize count = static_cast<usize>(how.count);
    const usize stride = static_cast<usize>(how.stride);
    // The filters work on numbers of up to 4 bytes, so the memory has to be aligned for them. Every Vec is.
    Vec<u8> out;
    out.resize(count * stride, 0);
    if (count == 0)
      return out;
    int failed = 1;
    switch (how.codec)
    {
    case Codec::Attributes:
      failed = meshopt_decodeVertexBuffer(out.data(), count, stride, bytes.data(), bytes.size());
      break;
    case Codec::Triangles:
      failed = meshopt_decodeIndexBuffer(out.data(), count, stride, bytes.data(), bytes.size());
      break;
    case Codec::Indices:
      failed = meshopt_decodeIndexSequence(out.data(), count, stride, bytes.data(), bytes.size());
      break;
    }
    if (failed != 0)
      return fail(Error::with_status(Status::ParseError, String("glTF: a compressed buffer view is not valid")));
    switch (how.filter)
    {
    case ViewFilter::None:
      break;
    case ViewFilter::Octahedral:
      meshopt_decodeFilterOct(out.data(), count, stride);
      break;
    case ViewFilter::Quaternion:
      meshopt_decodeFilterQuat(out.data(), count, stride);
      break;
    case ViewFilter::Exponential:
      meshopt_decodeFilterExp(out.data(), count, stride);
      break;
    case ViewFilter::Color:
      meshopt_decodeFilterColor(out.data(), count, stride);
      break;
    }
    return out;
  }
} // namespace impaws::internal::gltf

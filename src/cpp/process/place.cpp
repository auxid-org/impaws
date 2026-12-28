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

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

module impaws.process;

namespace impaws::internal::process
{
  using iamath::vec3;

  auto place_of(const iamath::mat4 &matrix) -> Place
  {
    const std::array<f32, 16> n = iamath::to_numbers(matrix);
    Place out;
    f32 largest = 0.0f;
    for (usize i = 0; i < 3; ++i)
    {
      out.axes[i] = vec3{n[i * 4], n[i * 4 + 1], n[i * 4 + 2]};
      for (usize k = 0; k < 3; ++k)
        largest = std::max(largest, std::fabs(n[i * 4 + k]));
    }
    out.move = vec3{n[12], n[13], n[14]};
    // Very small scales would vanish in the products.
    const f32 scale = largest > 0.0f ? 1.0f / largest : 0.0f;
    const vec3 x = out.axes[0] * scale;
    const vec3 y = out.axes[1] * scale;
    const vec3 z = out.axes[2] * scale;
    out.is_mirrored = iamath::dot(iamath::cross(x, y), z) < 0.0f;
    const f32 sign = out.is_mirrored ? -1.0f : 1.0f;
    out.normal_axes = {iamath::cross(y, z) * sign, iamath::cross(z, x) * sign, iamath::cross(x, y) * sign};
    return out;
  }

  auto along(const std::array<vec3, 3> &axes, const vec3 &v) -> vec3
  {
    return axes[0] * v.x + axes[1] * v.y + axes[2] * v.z;
  }
} // namespace impaws::internal::process

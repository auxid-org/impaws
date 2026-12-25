// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// The only place that includes GLM. Checks that its types have the layout that the scene model and the C API need,
// and has the GLM functions that Impaws' own code uses. GLM isn't checked by auxid-validator, so each is a wrapper
// that says why it is right.

#pragma once

#include <auxid/macros.hpp>

#if defined(GLM_FORCE_DEFAULT_ALIGNED_GENTYPES)
#  error "Impaws needs tightly packed vectors: don't define GLM_FORCE_DEFAULT_ALIGNED_GENTYPES"
#endif
#if defined(GLM_FORCE_QUAT_DATA_WXYZ)
#  error "Impaws needs glm::quat stored as x, y, z, w: don't define GLM_FORCE_QUAT_DATA_WXYZ"
#endif
#if !defined(GLM_FORCE_XYZW_ONLY)
#  error "Define GLM_FORCE_XYZW_ONLY, as Impaws' CMake target does: every file must see the same vector types"
#endif

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_precision.hpp>

static_assert(sizeof(glm::vec2) == 2 * sizeof(float));
static_assert(sizeof(glm::vec3) == 3 * sizeof(float));
static_assert(sizeof(glm::vec4) == 4 * sizeof(float));
static_assert(sizeof(glm::quat) == 4 * sizeof(float));
static_assert(sizeof(glm::mat4) == 16 * sizeof(float));
static_assert(sizeof(glm::u16vec4) == 4 * sizeof(unsigned short));

namespace impw::math
{
  inline constexpr glm::vec2 ONE2{1.0f};
  inline constexpr glm::vec3 ONE3{1.0f};
  inline constexpr glm::vec4 ONE4{1.0f};
  inline constexpr glm::quat NO_ROTATION{1.0f, 0.0f, 0.0f, 0.0f}; ///< The constructor takes w first.
  inline constexpr glm::mat4 IDENTITY{1.0f};

  AU_TRUSTED("GLM only stores the numbers")

  [[nodiscard]] inline auto vec2(float x, float y) -> glm::vec2
  {
    return {x, y};
  }

  AU_TRUSTED("GLM only stores the numbers")

  [[nodiscard]] inline auto vec3(float x, float y, float z) -> glm::vec3
  {
    return {x, y, z};
  }

  AU_TRUSTED("GLM only stores the numbers")

  [[nodiscard]] inline auto vec4(float x, float y, float z, float w) -> glm::vec4
  {
    return {x, y, z, w};
  }
} // namespace impw::math

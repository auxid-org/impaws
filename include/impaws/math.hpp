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

#include <array>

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

  /** @brief The rotation with these x, y, z and w. */
  AU_TRUSTED("GLM only stores the numbers")

  [[nodiscard]] inline auto quat(float x, float y, float z, float w) -> glm::quat
  {
    return {w, x, y, z}; // The constructor takes w first.
  }

  /** @brief A matrix from its 16 numbers, column by column. */
  AU_TRUSTED("4 columns of 4 numbers")

  [[nodiscard]] inline auto mat4(const std::array<float, 16> &m) -> glm::mat4
  {
    return {m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11], m[12], m[13], m[14], m[15]};
  }

  /** @brief The 16 numbers of a matrix, column by column. */
  AU_TRUSTED("4 columns of 4 numbers")

  [[nodiscard]] inline auto numbers(const glm::mat4 &m) -> std::array<float, 16>
  {
    return {m[0].x, m[0].y, m[0].z, m[0].w, m[1].x, m[1].y, m[1].z, m[1].w,
            m[2].x, m[2].y, m[2].z, m[2].w, m[3].x, m[3].y, m[3].z, m[3].w};
  }

  /** @brief a * b: what applies b first, and then a. */
  AU_TRUSTED("only arithmetic")

  [[nodiscard]] inline auto multiply(const glm::mat4 &a, const glm::mat4 &b) -> glm::mat4
  {
    return a * b;
  }

  /** @brief The matrix that scales first, then rotates, and then moves. @p rotation has length 1. */
  AU_TRUSTED("only arithmetic")

  [[nodiscard]] inline auto compose(const glm::vec3 &translation, const glm::quat &rotation, const glm::vec3 &scale)
      -> glm::mat4
  {
    const glm::mat3 r = glm::mat3_cast(rotation);
    return {glm::vec4(r[0] * scale.x, 0.0f), glm::vec4(r[1] * scale.y, 0.0f), glm::vec4(r[2] * scale.z, 0.0f),
            glm::vec4(translation, 1.0f)};
  }

  /** @brief The rotation that turns the axes into these three, which have length 1 and right angles between them. */
  AU_TRUSTED("only arithmetic")

  [[nodiscard]] inline auto quat_from_axes(const glm::vec3 &x, const glm::vec3 &y, const glm::vec3 &z) -> glm::quat
  {
    return glm::normalize(glm::quat_cast(glm::mat3(x, y, z)));
  }
} // namespace impw::math

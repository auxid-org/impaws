// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// Decodes the PNG and JPEG images of a model with stb_image. Impaws gives them as they are in the file.

#pragma once

#include <auxid/macros.hpp>
#include <auxid/validator.hpp>

#include <stb_image.h>

import auxid;

namespace example
{
  AU_PROFILE(trusted, "stb_image is a C library");

  struct Image
  {
    au::u32 width{1};
    au::u32 height{1};
    au::Vec<au::u8> texels{255, 255, 255, 255}; ///< Red, green, blue and alpha, from the top left.
  };

  /// One white texel if there is no image, so that the color of the material stays as it is.
  inline auto decode_image(au::Span<const au::u8> bytes) -> au::Result<Image>
  {
    if (bytes.empty())
      return Image{};
    int width = 0;
    int height = 0;
    int channels = 0;
    stbi_uc *texels =
        stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &width, &height, &channels, 4);
    if (texels == nullptr)
      return au::fail("cannot decode an image: {}", au::StringView(stbi_failure_reason()));
    Image image{.width = static_cast<au::u32>(width), .height = static_cast<au::u32>(height)};
    image.texels = au::Vec<au::u8>(texels, texels + au::usize{image.width} * image.height * 4);
    stbi_image_free(texels);
    return image;
  }
} // namespace example

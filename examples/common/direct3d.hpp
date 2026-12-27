// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// What the Direct3D 11 and the Direct3D 12 example have in common.

#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include "image.hpp"
#include "window.hpp"

#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>

namespace example
{
  AU_PROFILE(trusted, "Direct3D is a C++ library with raw pointers");

  using Microsoft::WRL::ComPtr;

#define EXAMPLE_HR(call)                                                                                               \
  if (const HRESULT hresult = (call); FAILED(hresult))                                                                 \
  return au::fail("{} has failed with {}", au::StringView(#call).substr(0, au::StringView(#call).find('(')),           \
                  static_cast<au::u32>(hresult))

  /// Two, so that the GPU can draw to one while the other is on the screen.
  constexpr au::u32 IMAGE_COUNT = 2;

  constexpr float BACKGROUND[4] = {0.10f, 0.12f, 0.16f, 1.0f};

  inline auto swapchain_description() -> DXGI_SWAP_CHAIN_DESC1
  {
    return {
        .Format = DXGI_FORMAT_R8G8B8A8_UNORM,
        .SampleDesc = {.Count = 1},
        .BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT,
        .BufferCount = IMAGE_COUNT,
        .SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD,
    };
  }

  /// @p entry is the function, and @p target what it is compiled for, such as vs_5_0.
  inline auto compile_shader(const au::String &source, const char *entry, const char *target)
      -> au::Result<ComPtr<ID3DBlob>>
  {
    ComPtr<ID3DBlob> code;
    ComPtr<ID3DBlob> errors;
    if (FAILED(D3DCompile(source.data(), source.size(), "mesh.hlsl", nullptr, nullptr, entry, target,
                          D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, &errors)))
      return au::fail("cannot compile a shader: {}",
                      au::StringView(errors != nullptr ? static_cast<const char *>(errors->GetBufferPointer()) : ""));
    return code;
  }
} // namespace example

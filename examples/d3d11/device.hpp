// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// What the Direct3D 11 example needs before it can draw: the device, the swapchain, frames, buffers and textures.

#pragma once

#include "../common/direct3d.hpp"

#include <d3d11.h>

namespace example
{
  AU_PROFILE(trusted, "Direct3D is a C++ library with raw pointers");

  class Device
  {
public:
    [[nodiscard]] auto create(const Window &window) -> au::Result<void>
    {
      // The debug layer finds mistakes. It is only there with the "Graphics Tools" of Windows.
      const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
      HRESULT result = E_FAIL;
      // WARP draws on the CPU, for a computer without a GPU.
      for (const D3D_DRIVER_TYPE driver : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP})
      {
        for (const UINT flags : {UINT{D3D11_CREATE_DEVICE_DEBUG}, UINT{0}})
        {
          if (FAILED(result))
            result = D3D11CreateDevice(nullptr, driver, nullptr, flags, &level, 1, D3D11_SDK_VERSION, &m_device,
                                       nullptr, &m_context);
        }
      }
      EXAMPLE_HR(result);

      ComPtr<IDXGIFactory2> factory;
      EXAMPLE_HR(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)));
      const DXGI_SWAP_CHAIN_DESC1 description = swapchain_description();
      EXAMPLE_HR(factory->CreateSwapChainForHwnd(m_device.Get(), glfwGetWin32Window(window.handle()), &description,
                                                 nullptr, nullptr, &m_swapchain));
      return {};
    }

    [[nodiscard]] auto handle() const -> ID3D11Device *
    {
      return m_device.Get();
    }

    /// Clears the picture. Draw between this and end_frame().
    [[nodiscard]] auto begin_frame(const Window &window) -> au::Result<ID3D11DeviceContext *>
    {
      if (m_width != window.width() || m_height != window.height())
        AU_TRY_DISCARD(resize(window));

      m_context->ClearRenderTargetView(m_color.Get(), BACKGROUND);
      m_context->ClearDepthStencilView(m_depth.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
      m_context->OMSetRenderTargets(1, m_color.GetAddressOf(), m_depth.Get());
      const D3D11_VIEWPORT viewport{
          .Width = static_cast<float>(m_width),
          .Height = static_cast<float>(m_height),
          .MaxDepth = 1.0f,
      };
      m_context->RSSetViewports(1, &viewport);
      return m_context.Get();
    }

    [[nodiscard]] auto end_frame() -> au::Result<void>
    {
      EXAMPLE_HR(m_swapchain->Present(1, 0));
      return {};
    }

    /// Without data, it is one that changes with each picture.
    [[nodiscard]] auto create_buffer(UINT usage, const void *data, au::usize size) const
        -> au::Result<ComPtr<ID3D11Buffer>>
    {
      const D3D11_BUFFER_DESC description{
          .ByteWidth = static_cast<UINT>(size),
          .Usage = data != nullptr ? D3D11_USAGE_IMMUTABLE : D3D11_USAGE_DEFAULT,
          .BindFlags = usage,
      };
      const D3D11_SUBRESOURCE_DATA content{.pSysMem = data};
      ComPtr<ID3D11Buffer> buffer;
      EXAMPLE_HR(m_device->CreateBuffer(&description, data != nullptr ? &content : nullptr, &buffer));
      return buffer;
    }

    [[nodiscard]] auto create_texture(const Image &source) const -> au::Result<ComPtr<ID3D11ShaderResourceView>>
    {
      const D3D11_TEXTURE2D_DESC description{
          .Width = source.width,
          .Height = source.height,
          .MipLevels = 1,
          .ArraySize = 1,
          .Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,
          .SampleDesc = {.Count = 1},
          .Usage = D3D11_USAGE_IMMUTABLE,
          .BindFlags = D3D11_BIND_SHADER_RESOURCE,
      };
      const D3D11_SUBRESOURCE_DATA content{.pSysMem = source.texels.data(), .SysMemPitch = source.width * 4};
      ComPtr<ID3D11Texture2D> texture;
      EXAMPLE_HR(m_device->CreateTexture2D(&description, &content, &texture));
      ComPtr<ID3D11ShaderResourceView> view;
      EXAMPLE_HR(m_device->CreateShaderResourceView(texture.Get(), nullptr, &view));
      return view;
    }

private:
    auto resize(const Window &window) -> au::Result<void>
    {
      m_width = window.width();
      m_height = window.height();
      // Nothing may use the old images any more.
      m_context->OMSetRenderTargets(0, nullptr, nullptr);
      m_color.Reset();
      EXAMPLE_HR(m_swapchain->ResizeBuffers(0, m_width, m_height, DXGI_FORMAT_UNKNOWN, 0));
      ComPtr<ID3D11Texture2D> image;
      EXAMPLE_HR(m_swapchain->GetBuffer(0, IID_PPV_ARGS(&image)));
      EXAMPLE_HR(m_device->CreateRenderTargetView(image.Get(), nullptr, &m_color));

      const D3D11_TEXTURE2D_DESC description{
          .Width = m_width,
          .Height = m_height,
          .MipLevels = 1,
          .ArraySize = 1,
          .Format = DXGI_FORMAT_D32_FLOAT,
          .SampleDesc = {.Count = 1},
          .Usage = D3D11_USAGE_DEFAULT,
          .BindFlags = D3D11_BIND_DEPTH_STENCIL,
      };
      ComPtr<ID3D11Texture2D> depth;
      EXAMPLE_HR(m_device->CreateTexture2D(&description, nullptr, &depth));
      EXAMPLE_HR(m_device->CreateDepthStencilView(depth.Get(), nullptr, m_depth.ReleaseAndGetAddressOf()));
      return {};
    }

    ComPtr<ID3D11Device> m_device;
    ComPtr<ID3D11DeviceContext> m_context;
    ComPtr<IDXGISwapChain1> m_swapchain;
    ComPtr<ID3D11RenderTargetView> m_color;
    ComPtr<ID3D11DepthStencilView> m_depth;
    au::u32 m_width{0};
    au::u32 m_height{0};
  };
} // namespace example

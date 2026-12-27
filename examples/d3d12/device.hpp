// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// What the Direct3D 12 example needs before it can draw: the device, the swapchain, frames, buffers and textures.

#pragma once

#include "../common/direct3d.hpp"

#include <d3d12.h>

#include <cstring>

namespace example
{
  AU_PROFILE(trusted, "Direct3D is a C++ library with raw pointers");

  /// The CPU prepares the next picture while the GPU draws the last one.
  constexpr au::u32 FRAMES_IN_FLIGHT = 2;

  struct Buffer
  {
    ComPtr<ID3D12Resource> handle;
    void *data{nullptr}; ///< The CPU can write here at any time.
  };

  class Device
  {
public:
    Device() = default;
    Device(const Device &) = delete;
    auto operator=(const Device &) -> Device & = delete;

    ~Device()
    {
      // What is still in use cannot be freed.
      wait_idle();
      if (m_event != nullptr)
        CloseHandle(m_event);
    }

    [[nodiscard]] auto create(const Window &window) -> au::Result<void>
    {
      // The debug layer finds mistakes. It is only there with the "Graphics Tools" of Windows.
      ComPtr<ID3D12Debug> debug;
      if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))
        debug->EnableDebugLayer();

      ComPtr<IDXGIFactory4> factory;
      EXAMPLE_HR(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)));
      if (FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&m_device))))
      {
        // WARP draws on the CPU, for a computer without a GPU.
        ComPtr<IDXGIAdapter> warp;
        EXAMPLE_HR(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)));
        EXAMPLE_HR(D3D12CreateDevice(warp.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&m_device)));
      }

      const D3D12_COMMAND_QUEUE_DESC queue{.Type = D3D12_COMMAND_LIST_TYPE_DIRECT};
      EXAMPLE_HR(m_device->CreateCommandQueue(&queue, IID_PPV_ARGS(&m_queue)));
      for (Frame &frame : m_frames)
        EXAMPLE_HR(m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&frame.allocator)));
      EXAMPLE_HR(m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_frames[0].allocator.Get(), nullptr,
                                             IID_PPV_ARGS(&m_commands)));
      EXAMPLE_HR(m_commands->Close());
      EXAMPLE_HR(m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)));
      m_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);

      const DXGI_SWAP_CHAIN_DESC1 description = swapchain_description();
      ComPtr<IDXGISwapChain1> swapchain;
      EXAMPLE_HR(factory->CreateSwapChainForHwnd(m_queue.Get(), glfwGetWin32Window(window.handle()), &description,
                                                 nullptr, nullptr, &swapchain));
      EXAMPLE_HR(swapchain.As(&m_swapchain));

      m_color_views = AU_TRY(create_heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, IMAGE_COUNT, false));
      m_depth_view = AU_TRY(create_heap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1, false));
      return {};
    }

    [[nodiscard]] auto handle() const -> ID3D12Device *
    {
      return m_device.Get();
    }

    [[nodiscard]] static auto color_format() -> DXGI_FORMAT
    {
      return DXGI_FORMAT_R8G8B8A8_UNORM;
    }

    [[nodiscard]] static auto depth_format() -> DXGI_FORMAT
    {
      return DXGI_FORMAT_D32_FLOAT;
    }

    /// Which of the FRAMES_IN_FLIGHT the CPU prepares now.
    [[nodiscard]] auto frame() const -> au::u32
    {
      return m_frame;
    }

    /// Clears the picture. Draw between this and end_frame().
    [[nodiscard]] auto begin_frame(const Window &window) -> au::Result<ID3D12GraphicsCommandList *>
    {
      const Frame &frame = m_frames[m_frame];
      wait_for(frame.done_at);
      if (m_width != window.width() || m_height != window.height())
        AU_TRY_DISCARD(resize(window));

      EXAMPLE_HR(frame.allocator->Reset());
      EXAMPLE_HR(m_commands->Reset(frame.allocator.Get(), nullptr));
      m_image = m_swapchain->GetCurrentBackBufferIndex();
      change_state(m_images[m_image].Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);

      const D3D12_CPU_DESCRIPTOR_HANDLE color = color_view(m_image);
      const D3D12_CPU_DESCRIPTOR_HANDLE depth = m_depth_view->GetCPUDescriptorHandleForHeapStart();
      m_commands->ClearRenderTargetView(color, BACKGROUND, 0, nullptr);
      m_commands->ClearDepthStencilView(depth, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
      m_commands->OMSetRenderTargets(1, &color, FALSE, &depth);
      const D3D12_VIEWPORT viewport{
          .Width = static_cast<float>(m_width),
          .Height = static_cast<float>(m_height),
          .MaxDepth = 1.0f,
      };
      m_commands->RSSetViewports(1, &viewport);
      const D3D12_RECT scissor{.right = static_cast<LONG>(m_width), .bottom = static_cast<LONG>(m_height)};
      m_commands->RSSetScissorRects(1, &scissor);
      return m_commands.Get();
    }

    [[nodiscard]] auto end_frame() -> au::Result<void>
    {
      change_state(m_images[m_image].Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
      AU_TRY_DISCARD(submit());
      EXAMPLE_HR(m_swapchain->Present(1, 0));
      m_frames[m_frame].done_at = m_last_submit;
      m_frame = (m_frame + 1) % FRAMES_IN_FLIGHT;
      return {};
    }

    /// The CPU writes to it directly, which is fast enough for a small model.
    [[nodiscard]] auto create_buffer(const void *data, au::usize size) const -> au::Result<Buffer>
    {
      const D3D12_HEAP_PROPERTIES heap{.Type = D3D12_HEAP_TYPE_UPLOAD};
      const D3D12_RESOURCE_DESC description{
          .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
          .Width = size,
          .Height = 1,
          .DepthOrArraySize = 1,
          .MipLevels = 1,
          .SampleDesc = {.Count = 1},
          .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
      };
      Buffer buffer;
      EXAMPLE_HR(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &description,
                                                   D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                   IID_PPV_ARGS(&buffer.handle)));
      const D3D12_RANGE reads_nothing{};
      EXAMPLE_HR(buffer.handle->Map(0, &reads_nothing, &buffer.data));
      if (data != nullptr)
        std::memcpy(buffer.data, data, size);
      return buffer;
    }

    [[nodiscard]] auto create_texture(const Image &source) -> au::Result<ComPtr<ID3D12Resource>>
    {
      const ComPtr<ID3D12Resource> texture =
          AU_TRY(create_image(source.width, source.height, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, D3D12_RESOURCE_FLAG_NONE,
                              D3D12_RESOURCE_STATE_COPY_DEST));

      // Rows of a texture begin at certain addresses only.
      const D3D12_RESOURCE_DESC description = texture->GetDesc();
      D3D12_PLACED_SUBRESOURCE_FOOTPRINT rows{};
      au::u64 size = 0;
      m_device->GetCopyableFootprints(&description, 0, 1, 0, &rows, nullptr, nullptr, &size);
      const Buffer staging = AU_TRY(create_buffer(nullptr, size));
      for (au::u32 y = 0; y < source.height; ++y)
        std::memcpy(static_cast<au::u8 *>(staging.data) + au::usize{y} * rows.Footprint.RowPitch,
                    source.texels.data() + au::usize{y} * source.width * 4, au::usize{source.width} * 4);

      EXAMPLE_HR(m_frames[0].allocator->Reset());
      EXAMPLE_HR(m_commands->Reset(m_frames[0].allocator.Get(), nullptr));
      const D3D12_TEXTURE_COPY_LOCATION to{
          .pResource = texture.Get(),
          .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX,
      };
      const D3D12_TEXTURE_COPY_LOCATION from{
          .pResource = staging.handle.Get(),
          .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT,
          .PlacedFootprint = rows,
      };
      m_commands->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
      change_state(texture.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
      AU_TRY_DISCARD(submit());
      wait_idle();
      return texture;
    }

    [[nodiscard]] auto create_heap(D3D12_DESCRIPTOR_HEAP_TYPE type, au::u32 count, bool is_for_shaders) const
        -> au::Result<ComPtr<ID3D12DescriptorHeap>>
    {
      const D3D12_DESCRIPTOR_HEAP_DESC description{
          .Type = type,
          .NumDescriptors = count,
          .Flags = is_for_shaders ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
      };
      ComPtr<ID3D12DescriptorHeap> heap;
      EXAMPLE_HR(m_device->CreateDescriptorHeap(&description, IID_PPV_ARGS(&heap)));
      return heap;
    }

    auto wait_idle() -> void
    {
      wait_for(m_last_submit);
    }

private:
    struct Frame
    {
      ComPtr<ID3D12CommandAllocator> allocator;
      au::u64 done_at{0}; ///< The value of the fence once the GPU has drawn it.
    };

    auto resize(const Window &window) -> au::Result<void>
    {
      m_width = window.width();
      m_height = window.height();
      wait_idle();
      for (ComPtr<ID3D12Resource> &image : m_images)
        image.Reset();
      EXAMPLE_HR(m_swapchain->ResizeBuffers(0, m_width, m_height, DXGI_FORMAT_UNKNOWN, 0));
      for (au::u32 i = 0; i < IMAGE_COUNT; ++i)
      {
        EXAMPLE_HR(m_swapchain->GetBuffer(i, IID_PPV_ARGS(&m_images[i])));
        m_device->CreateRenderTargetView(m_images[i].Get(), nullptr, color_view(i));
      }
      m_depth = AU_TRY(create_image(m_width, m_height, depth_format(), D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL,
                                    D3D12_RESOURCE_STATE_DEPTH_WRITE));
      m_device->CreateDepthStencilView(m_depth.Get(), nullptr, m_depth_view->GetCPUDescriptorHandleForHeapStart());
      return {};
    }

    auto create_image(au::u32 width, au::u32 height, DXGI_FORMAT format, D3D12_RESOURCE_FLAGS flags,
                      D3D12_RESOURCE_STATES state) const -> au::Result<ComPtr<ID3D12Resource>>
    {
      const D3D12_HEAP_PROPERTIES heap{.Type = D3D12_HEAP_TYPE_DEFAULT};
      const D3D12_RESOURCE_DESC description{
          .Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D,
          .Width = width,
          .Height = height,
          .DepthOrArraySize = 1,
          .MipLevels = 1,
          .Format = format,
          .SampleDesc = {.Count = 1},
          .Flags = flags,
      };
      const D3D12_CLEAR_VALUE clear{.Format = format, .DepthStencil = {.Depth = 1.0f}};
      ComPtr<ID3D12Resource> image;
      EXAMPLE_HR(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &description, state,
                                                   flags == D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL ? &clear : nullptr,
                                                   IID_PPV_ARGS(&image)));
      return image;
    }

    auto color_view(au::u32 image) const -> D3D12_CPU_DESCRIPTOR_HANDLE
    {
      D3D12_CPU_DESCRIPTOR_HANDLE view = m_color_views->GetCPUDescriptorHandleForHeapStart();
      view.ptr += au::usize{image} * m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
      return view;
    }

    auto change_state(ID3D12Resource *resource, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) const -> void
    {
      const D3D12_RESOURCE_BARRIER barrier{
          .Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
          .Transition =
              {
                  .pResource = resource,
                  .Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                  .StateBefore = from,
                  .StateAfter = to,
              },
      };
      m_commands->ResourceBarrier(1, &barrier);
    }

    auto submit() -> au::Result<void>
    {
      EXAMPLE_HR(m_commands->Close());
      ID3D12CommandList *lists[] = {m_commands.Get()};
      m_queue->ExecuteCommandLists(1, lists);
      ++m_last_submit;
      EXAMPLE_HR(m_queue->Signal(m_fence.Get(), m_last_submit));
      return {};
    }

    auto wait_for(au::u64 value) const -> void
    {
      if (m_fence != nullptr && m_fence->GetCompletedValue() < value &&
          SUCCEEDED(m_fence->SetEventOnCompletion(value, m_event)))
        WaitForSingleObject(m_event, INFINITE);
    }

    ComPtr<ID3D12Device> m_device;
    ComPtr<ID3D12CommandQueue> m_queue;
    ComPtr<ID3D12GraphicsCommandList> m_commands;
    Frame m_frames[FRAMES_IN_FLIGHT];
    au::u32 m_frame{0};
    ComPtr<ID3D12Fence> m_fence;
    HANDLE m_event{nullptr};
    au::u64 m_last_submit{0};
    ComPtr<IDXGISwapChain3> m_swapchain;
    ComPtr<ID3D12DescriptorHeap> m_color_views;
    ComPtr<ID3D12DescriptorHeap> m_depth_view;
    ComPtr<ID3D12Resource> m_images[IMAGE_COUNT];
    au::u32 m_image{0};
    ComPtr<ID3D12Resource> m_depth;
    au::u32 m_width{0};
    au::u32 m_height{0};
  };
} // namespace example

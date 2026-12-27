// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// What the WebGPU example needs before it can draw: the device, the canvas, frames, shaders, buffers and textures.

#pragma once

#include <webgpu/webgpu.h>

#include <cstdio>

#include "../common/image.hpp"
#include "../common/window.hpp"

namespace example
{
  AU_PROFILE(trusted, "WebGPU is a C library");

  inline auto to_wgpu(au::StringView text) -> WGPUStringView
  {
    return {text.data(), text.size()};
  }

  inline auto to_auxid(WGPUStringView text) -> au::StringView
  {
    return {text.data, text.length};
  }

  /// The browser frees everything when the page is closed, so the example frees nothing.
  class Device
  {
public:
    [[nodiscard]] auto create(const Window &) -> au::Result<void>
    {
      // With this, the program can wait for the browser, so that it reads from top to bottom like the other examples.
      const WGPUInstanceFeatureName can_wait = WGPUInstanceFeatureName_TimedWaitAny;
      WGPUInstanceDescriptor description = WGPU_INSTANCE_DESCRIPTOR_INIT;
      description.requiredFeatureCount = 1;
      description.requiredFeatures = &can_wait;
      m_instance = wgpuCreateInstance(&description);
      if (m_instance == nullptr)
        return au::fail("there is no WebGPU");

      WGPUEmscriptenSurfaceSourceCanvasHTMLSelector canvas = WGPU_EMSCRIPTEN_SURFACE_SOURCE_CANVAS_HTML_SELECTOR_INIT;
      canvas.selector = to_wgpu("#canvas");
      WGPUSurfaceDescriptor surface = WGPU_SURFACE_DESCRIPTOR_INIT;
      surface.nextInChain = &canvas.chain;
      m_surface = wgpuInstanceCreateSurface(m_instance, &surface);

      WGPUAdapter adapter = nullptr;
      WGPURequestAdapterCallbackInfo on_adapter = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
      on_adapter.mode = WGPUCallbackMode_WaitAnyOnly;
      on_adapter.userdata1 = &adapter;
      on_adapter.callback = [](WGPURequestAdapterStatus, WGPUAdapter found, WGPUStringView, void *result, void *) {
        *static_cast<WGPUAdapter *>(result) = found;
      };
      WGPURequestAdapterOptions options = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
      options.compatibleSurface = m_surface;
      wait(wgpuInstanceRequestAdapter(m_instance, &options, on_adapter));
      if (adapter == nullptr)
        return au::fail("this browser has no WebGPU for this GPU");

      WGPURequestDeviceCallbackInfo on_device = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
      on_device.mode = WGPUCallbackMode_WaitAnyOnly;
      on_device.userdata1 = &m_device;
      on_device.callback = [](WGPURequestDeviceStatus, WGPUDevice found, WGPUStringView, void *result, void *) {
        *static_cast<WGPUDevice *>(result) = found;
      };
      WGPUDeviceDescriptor device = WGPU_DEVICE_DESCRIPTOR_INIT;
      device.uncapturedErrorCallbackInfo.callback = [](const WGPUDevice *, WGPUErrorType, WGPUStringView message,
                                                       void *, void *) {
        std::fprintf(stderr, "WebGPU: %.*s\n", static_cast<int>(message.length), message.data);
      };
      wait(wgpuAdapterRequestDevice(adapter, &device, on_device));
      if (m_device == nullptr)
        return au::fail("there is no WebGPU device");
      m_queue = wgpuDeviceGetQueue(m_device);

      WGPUSurfaceCapabilities capabilities = WGPU_SURFACE_CAPABILITIES_INIT;
      wgpuSurfaceGetCapabilities(m_surface, adapter, &capabilities);
      m_color_format = capabilities.formats[0];
      return {};
    }

    [[nodiscard]] auto handle() const -> WGPUDevice
    {
      return m_device;
    }

    [[nodiscard]] auto color_format() const -> WGPUTextureFormat
    {
      return m_color_format;
    }

    [[nodiscard]] static auto depth_format() -> WGPUTextureFormat
    {
      return WGPUTextureFormat_Depth32Float;
    }

    /// Clears the picture. Draw between this and end_frame().
    [[nodiscard]] auto begin_frame(const Window &window) -> au::Result<WGPURenderPassEncoder>
    {
      if (m_width != window.width() || m_height != window.height())
        resize(window);

      WGPUSurfaceTexture image = WGPU_SURFACE_TEXTURE_INIT;
      wgpuSurfaceGetCurrentTexture(m_surface, &image);
      if (image.texture == nullptr)
        return au::fail("there is no image to draw to");
      m_image = image.texture;
      m_image_view = wgpuTextureCreateView(m_image, nullptr);

      WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
      color.view = m_image_view;
      color.loadOp = WGPULoadOp_Clear;
      color.storeOp = WGPUStoreOp_Store;
      color.clearValue = {0.10, 0.12, 0.16, 1.0};
      WGPURenderPassDepthStencilAttachment depth = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
      depth.view = m_depth_view;
      depth.depthLoadOp = WGPULoadOp_Clear;
      depth.depthStoreOp = WGPUStoreOp_Discard;
      depth.depthClearValue = 1.0f;
      WGPURenderPassDescriptor pass = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
      pass.colorAttachmentCount = 1;
      pass.colorAttachments = &color;
      pass.depthStencilAttachment = &depth;
      m_encoder = wgpuDeviceCreateCommandEncoder(m_device, nullptr);
      m_commands = wgpuCommandEncoderBeginRenderPass(m_encoder, &pass);
      return m_commands;
    }

    [[nodiscard]] auto end_frame() -> au::Result<void>
    {
      wgpuRenderPassEncoderEnd(m_commands);
      const WGPUCommandBuffer commands = wgpuCommandEncoderFinish(m_encoder, nullptr);
      wgpuQueueSubmit(m_queue, 1, &commands);
      // The browser shows the picture once the program waits for the next one. These are new each time.
      wgpuCommandBufferRelease(commands);
      wgpuRenderPassEncoderRelease(m_commands);
      wgpuCommandEncoderRelease(m_encoder);
      wgpuTextureViewRelease(m_image_view);
      wgpuTextureRelease(m_image);
      return {};
    }

    /// Without data, it is one that changes with each picture.
    [[nodiscard]] auto create_buffer(WGPUBufferUsage usage, const void *data, au::usize size) const -> WGPUBuffer
    {
      WGPUBufferDescriptor description = WGPU_BUFFER_DESCRIPTOR_INIT;
      description.usage = usage | WGPUBufferUsage_CopyDst;
      description.size = size;
      const WGPUBuffer buffer = wgpuDeviceCreateBuffer(m_device, &description);
      if (data != nullptr)
        write_buffer(buffer, data, size);
      return buffer;
    }

    /// Before the pictures of the next end_frame() are drawn.
    auto write_buffer(WGPUBuffer buffer, const void *data, au::usize size) const -> void
    {
      wgpuQueueWriteBuffer(m_queue, buffer, 0, data, size);
    }

    [[nodiscard]] auto create_texture(const Image &source) const -> WGPUTextureView
    {
      const WGPUExtent3D size{source.width, source.height, 1};
      WGPUTextureDescriptor description = WGPU_TEXTURE_DESCRIPTOR_INIT;
      description.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
      description.size = size;
      description.format = WGPUTextureFormat_RGBA8UnormSrgb;
      WGPUTexelCopyTextureInfo to = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
      to.texture = wgpuDeviceCreateTexture(m_device, &description);
      WGPUTexelCopyBufferLayout rows = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
      rows.bytesPerRow = source.width * 4;
      rows.rowsPerImage = source.height;
      wgpuQueueWriteTexture(m_queue, &to, source.texels.data(), source.texels.size(), &rows, &size);
      return wgpuTextureCreateView(to.texture, nullptr);
    }

    /// From WGSL.
    [[nodiscard]] auto create_shader(const au::String &source) const -> WGPUShaderModule
    {
      WGPUShaderSourceWGSL wgsl = WGPU_SHADER_SOURCE_WGSL_INIT;
      wgsl.code = to_wgpu(source);
      WGPUShaderModuleDescriptor description = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
      description.nextInChain = &wgsl.chain;
      return wgpuDeviceCreateShaderModule(m_device, &description);
    }

private:
    auto wait(WGPUFuture future) const -> void
    {
      WGPUFutureWaitInfo info = WGPU_FUTURE_WAIT_INFO_INIT;
      info.future = future;
      wgpuInstanceWaitAny(m_instance, 1, &info, UINT64_MAX);
    }

    auto resize(const Window &window) -> void
    {
      m_width = window.width();
      m_height = window.height();
      WGPUSurfaceConfiguration configuration = WGPU_SURFACE_CONFIGURATION_INIT;
      configuration.device = m_device;
      configuration.format = m_color_format;
      configuration.width = m_width;
      configuration.height = m_height;
      wgpuSurfaceConfigure(m_surface, &configuration);

      if (m_depth != nullptr)
      {
        wgpuTextureViewRelease(m_depth_view);
        wgpuTextureDestroy(m_depth);
        wgpuTextureRelease(m_depth);
      }
      WGPUTextureDescriptor description = WGPU_TEXTURE_DESCRIPTOR_INIT;
      description.usage = WGPUTextureUsage_RenderAttachment;
      description.size = {m_width, m_height, 1};
      description.format = depth_format();
      m_depth = wgpuDeviceCreateTexture(m_device, &description);
      m_depth_view = wgpuTextureCreateView(m_depth, nullptr);
    }

    WGPUInstance m_instance{};
    WGPUSurface m_surface{};
    WGPUDevice m_device{};
    WGPUQueue m_queue{};
    WGPUTextureFormat m_color_format{};
    WGPUTexture m_depth{};
    WGPUTextureView m_depth_view{};
    au::u32 m_width{0};
    au::u32 m_height{0};
    WGPUTexture m_image{};
    WGPUTextureView m_image_view{};
    WGPUCommandEncoder m_encoder{};
    WGPURenderPassEncoder m_commands{};
  };
} // namespace example

// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// A model with WebGPU, in a browser.

#include "device.hpp"
#include "../common/app.hpp"

#include <cstddef>

using namespace au;
using example::Model;
using example::Vertex;

AU_PROFILE(trusted, "WebGPU is a C library");

class Renderer
{
  public:
  static constexpr const char *TITLE = "Impaws: WebGPU";
  static constexpr int CLIENT_API = GLFW_NO_API;
  static constexpr iamath::DepthRange DEPTH_RANGE = iamath::DepthRange::ZeroToOne;

  auto create(const example::Window &window, const Model &model) -> Result<void>
  {
    AU_TRY_DISCARD(m_device.create(window));
    AU_TRY_DISCARD(create_pipeline());
    create_mesh(model);
    AU_TRY_DISCARD(create_textures(model));
    create_uniforms();
    return {};
  }

  auto render(const example::Window &window, const iamath::mat4 &camera) -> Result<void>
  {
    const WGPURenderPassEncoder commands = AU_TRY(m_device.begin_frame(window));

    m_device.write_buffer(m_camera_buffer, &camera, sizeof(camera));

    wgpuRenderPassEncoderSetPipeline(commands, m_pipeline);
    wgpuRenderPassEncoderSetBindGroup(commands, 0, m_uniforms, 0, nullptr);
    wgpuRenderPassEncoderSetVertexBuffer(commands, 0, m_vertex_buffer, 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderSetIndexBuffer(commands, m_index_buffer, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
    for (const example::Part &part : m_parts)
    {
      wgpuRenderPassEncoderSetBindGroup(commands, 1, m_textures[part.material], 0, nullptr);
      wgpuRenderPassEncoderDrawIndexed(commands, part.index_count, 1, part.first_index, 0, 0);
    }

    return m_device.end_frame();
  }

  private:
  auto create_pipeline() -> Result<void>
  {
    const WGPUShaderModule shader = m_device.create_shader(AU_TRY(example::read_shader("mesh.wgsl")));

    const auto attribute = [](u32 location, WGPUVertexFormat format, usize offset) {
      WGPUVertexAttribute result = WGPU_VERTEX_ATTRIBUTE_INIT;
      result.shaderLocation = location;
      result.format = format;
      result.offset = offset;
      return result;
    };
    const WGPUVertexAttribute attributes[] = {
        attribute(0, WGPUVertexFormat_Float32x3, offsetof(Vertex, position)),
        attribute(1, WGPUVertexFormat_Float32x3, offsetof(Vertex, normal)),
        attribute(2, WGPUVertexFormat_Float32x2, offsetof(Vertex, uv)),
        attribute(3, WGPUVertexFormat_Float32x3, offsetof(Vertex, color)),
    };
    WGPUVertexBufferLayout vertices = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
    vertices.stepMode = WGPUVertexStepMode_Vertex;
    vertices.arrayStride = sizeof(Vertex);
    vertices.attributeCount = 4;
    vertices.attributes = attributes;

    WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
    target.format = m_device.color_format();
    WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
    fragment.module = shader;
    fragment.entryPoint = example::to_wgpu("fragment_main");
    fragment.targetCount = 1;
    fragment.targets = &target;

    WGPUDepthStencilState depth = WGPU_DEPTH_STENCIL_STATE_INIT;
    depth.format = example::Device::depth_format();
    depth.depthWriteEnabled = WGPUOptionalBool_True;
    depth.depthCompare = WGPUCompareFunction_Less;

    // The layout of the groups comes from the shader.
    WGPURenderPipelineDescriptor description = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    description.vertex.module = shader;
    description.vertex.entryPoint = example::to_wgpu("vertex_main");
    description.vertex.bufferCount = 1;
    description.vertex.buffers = &vertices;
    description.fragment = &fragment;
    description.depthStencil = &depth;
    m_pipeline = wgpuDeviceCreateRenderPipeline(m_device.handle(), &description);
    wgpuShaderModuleRelease(shader);
    return {};
  }

  auto create_mesh(const Model &model) -> void
  {
    m_vertex_buffer =
        m_device.create_buffer(WGPUBufferUsage_Vertex, model.vertices.data(), model.vertices.size() * sizeof(Vertex));
    m_index_buffer =
        m_device.create_buffer(WGPUBufferUsage_Index, model.indices.data(), model.indices.size() * sizeof(u32));
    for (const example::Part &part : model.parts)
      m_parts.push_back(part);
  }

  auto create_textures(const Model &model) -> Result<void>
  {
    WGPUSamplerDescriptor description = WGPU_SAMPLER_DESCRIPTOR_INIT;
    description.addressModeU = WGPUAddressMode_Repeat;
    description.addressModeV = WGPUAddressMode_Repeat;
    description.magFilter = WGPUFilterMode_Linear;
    description.minFilter = WGPUFilterMode_Linear;
    const WGPUSampler sampler = wgpuDeviceCreateSampler(m_device.handle(), &description);

    for (const example::Material &material : model.materials)
    {
      WGPUBindGroupEntry entries[] = {WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT};
      entries[0].textureView = m_device.create_texture(AU_TRY(example::decode_image(material.image)));
      entries[1].binding = 1;
      entries[1].sampler = sampler;
      m_textures.push_back(create_group(1, entries));
    }
    return {};
  }

  auto create_uniforms() -> void
  {
    m_camera_buffer = m_device.create_buffer(WGPUBufferUsage_Uniform, nullptr, sizeof(iamath::mat4));
    WGPUBindGroupEntry entry = WGPU_BIND_GROUP_ENTRY_INIT;
    entry.buffer = m_camera_buffer;
    m_uniforms = create_group(0, {&entry, 1});
  }

  auto create_group(u32 index, Span<const WGPUBindGroupEntry> entries) const -> WGPUBindGroup
  {
    WGPUBindGroupDescriptor description = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    description.layout = wgpuRenderPipelineGetBindGroupLayout(m_pipeline, index);
    description.entryCount = entries.size();
    description.entries = entries.data();
    return wgpuDeviceCreateBindGroup(m_device.handle(), &description);
  }

  example::Device m_device;
  WGPURenderPipeline m_pipeline{};
  WGPUBuffer m_vertex_buffer{};
  WGPUBuffer m_index_buffer{};
  Vec<example::Part> m_parts;
  Vec<WGPUBindGroup> m_textures;
  WGPUBindGroup m_uniforms{};
  WGPUBuffer m_camera_buffer{};
};

auto main(int argc, char **argv) -> int
{
  return example::run(example::show_model<Renderer>, argc, argv);
}

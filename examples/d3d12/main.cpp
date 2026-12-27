// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// A model with Direct3D 12.

#include "device.hpp"
#include "../common/app.hpp"

#include <cstddef>
#include <climits>
#include <cstring>

using namespace au;
using example::ComPtr;
using example::Model;
using example::Vertex;

AU_PROFILE(trusted, "Direct3D is a C++ library with raw pointers");

class Renderer
{
  public:
  static constexpr const char *TITLE = "Impaws: Direct3D 12";
  static constexpr int CLIENT_API = GLFW_NO_API;
  static constexpr iamath::DepthRange DEPTH_RANGE = iamath::DepthRange::ZeroToOne;

  Renderer() = default;
  Renderer(const Renderer &) = delete;
  auto operator=(const Renderer &) -> Renderer & = delete;

  ~Renderer()
  {
    // The GPU may still read what is freed below.
    m_device.wait_idle();
  }

  auto create(const example::Window &window, const Model &model) -> Result<void>
  {
    AU_TRY_DISCARD(m_device.create(window));
    AU_TRY_DISCARD(create_pipeline());
    AU_TRY_DISCARD(create_mesh(model));
    AU_TRY_DISCARD(create_textures(model));
    return create_uniforms();
  }

  auto render(const example::Window &window, const iamath::mat4 &camera) -> Result<void>
  {
    ID3D12GraphicsCommandList *commands = AU_TRY(m_device.begin_frame(window));

    const u32 frame = m_device.frame();
    std::memcpy(m_camera_buffers[frame].data, &camera, sizeof(camera));

    commands->SetPipelineState(m_pipeline.Get());
    commands->SetGraphicsRootSignature(m_root_signature.Get());
    commands->SetGraphicsRootConstantBufferView(0, m_camera_buffers[frame].handle->GetGPUVirtualAddress());
    commands->SetDescriptorHeaps(1, m_texture_heap.GetAddressOf());
    commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    commands->IASetVertexBuffers(0, 1, &m_vertex_view);
    commands->IASetIndexBuffer(&m_index_view);
    for (const example::Part &part : m_parts)
    {
      D3D12_GPU_DESCRIPTOR_HANDLE texture = m_texture_heap->GetGPUDescriptorHandleForHeapStart();
      texture.ptr += u64{part.material} * m_descriptor_size;
      commands->SetGraphicsRootDescriptorTable(1, texture);
      commands->DrawIndexedInstanced(part.index_count, 1, part.first_index, 0, 0);
    }

    return m_device.end_frame();
  }

  private:
  auto create_pipeline() -> Result<void>
  {
    ID3D12Device *device = m_device.handle();

    // Parameter 0 is the camera, and parameter 1 the texture of the material.
    const D3D12_DESCRIPTOR_RANGE texture{.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV, .NumDescriptors = 1};
    const D3D12_ROOT_PARAMETER parameters[] = {
        {
            .ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV,
            .Descriptor = {.ShaderRegister = 0},
            .ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX,
        },
        {
            .ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE,
            .DescriptorTable = {.NumDescriptorRanges = 1, .pDescriptorRanges = &texture},
            .ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL,
        },
    };
    const D3D12_STATIC_SAMPLER_DESC sampler{
        .Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT,
        .AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP,
        .AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP,
        .AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP,
        .ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL,
    };
    const D3D12_ROOT_SIGNATURE_DESC signature{
        .NumParameters = 2,
        .pParameters = parameters,
        .NumStaticSamplers = 1,
        .pStaticSamplers = &sampler,
        .Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT,
    };
    ComPtr<ID3DBlob> signature_code;
    EXAMPLE_HR(D3D12SerializeRootSignature(&signature, D3D_ROOT_SIGNATURE_VERSION_1, &signature_code, nullptr));
    EXAMPLE_HR(device->CreateRootSignature(0, signature_code->GetBufferPointer(), signature_code->GetBufferSize(),
                                           IID_PPV_ARGS(&m_root_signature)));

    const String source = AU_TRY(example::read_shader("mesh.hlsl"));
    const auto vertex_code = AU_TRY(example::compile_shader(source, "vertex_main", "vs_5_0"));
    const auto fragment_code = AU_TRY(example::compile_shader(source, "fragment_main", "ps_5_0"));

    constexpr auto PER_VERTEX = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
    const D3D12_INPUT_ELEMENT_DESC attributes[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(Vertex, position), PER_VERTEX, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(Vertex, normal), PER_VERTEX, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(Vertex, uv), PER_VERTEX, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(Vertex, color), PER_VERTEX, 0},
    };
    D3D12_GRAPHICS_PIPELINE_STATE_DESC description{
        .pRootSignature = m_root_signature.Get(),
        .VS = {vertex_code->GetBufferPointer(), vertex_code->GetBufferSize()},
        .PS = {fragment_code->GetBufferPointer(), fragment_code->GetBufferSize()},
        .SampleMask = UINT_MAX,
        .RasterizerState =
            {
                .FillMode = D3D12_FILL_MODE_SOLID,
                .CullMode = D3D12_CULL_MODE_NONE,
                .DepthClipEnable = TRUE,
            },
        .DepthStencilState =
            {
                .DepthEnable = TRUE,
                .DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL,
                .DepthFunc = D3D12_COMPARISON_FUNC_LESS,
            },
        .InputLayout = {attributes, 4},
        .PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
        .NumRenderTargets = 1,
        .DSVFormat = example::Device::depth_format(),
        .SampleDesc = {.Count = 1},
    };
    description.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    description.RTVFormats[0] = example::Device::color_format();
    EXAMPLE_HR(device->CreateGraphicsPipelineState(&description, IID_PPV_ARGS(&m_pipeline)));
    return {};
  }

  auto create_mesh(const Model &model) -> Result<void>
  {
    const usize vertex_bytes = model.vertices.size() * sizeof(Vertex);
    const usize index_bytes = model.indices.size() * sizeof(u32);
    m_vertex_buffer = AU_TRY(m_device.create_buffer(model.vertices.data(), vertex_bytes));
    m_index_buffer = AU_TRY(m_device.create_buffer(model.indices.data(), index_bytes));
    m_vertex_view = {
        .BufferLocation = m_vertex_buffer.handle->GetGPUVirtualAddress(),
        .SizeInBytes = static_cast<UINT>(vertex_bytes),
        .StrideInBytes = sizeof(Vertex),
    };
    m_index_view = {
        .BufferLocation = m_index_buffer.handle->GetGPUVirtualAddress(),
        .SizeInBytes = static_cast<UINT>(index_bytes),
        .Format = DXGI_FORMAT_R32_UINT,
    };
    for (const example::Part &part : model.parts)
      m_parts.push_back(part);
    return {};
  }

  auto create_textures(const Model &model) -> Result<void>
  {
    // One descriptor for each material, in the same order.
    constexpr auto TYPE = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    m_texture_heap = AU_TRY(m_device.create_heap(TYPE, static_cast<u32>(model.materials.size()), true));
    m_descriptor_size = m_device.handle()->GetDescriptorHandleIncrementSize(TYPE);
    D3D12_CPU_DESCRIPTOR_HANDLE descriptor = m_texture_heap->GetCPUDescriptorHandleForHeapStart();

    for (const example::Material &material : model.materials)
    {
      m_textures.push_back(AU_TRY(m_device.create_texture(AU_TRY(example::decode_image(material.image)))));
      m_device.handle()->CreateShaderResourceView(m_textures.back().Get(), nullptr, descriptor);
      descriptor.ptr += m_descriptor_size;
    }
    return {};
  }

  auto create_uniforms() -> Result<void>
  {
    // One for each frame, because the GPU may still read that of the last one. The size has to be a multiple of 256.
    for (example::Buffer &buffer : m_camera_buffers)
      buffer = AU_TRY(m_device.create_buffer(nullptr, 256));
    return {};
  }

  example::Device m_device;
  ComPtr<ID3D12RootSignature> m_root_signature;
  ComPtr<ID3D12PipelineState> m_pipeline;
  example::Buffer m_vertex_buffer;
  example::Buffer m_index_buffer;
  D3D12_VERTEX_BUFFER_VIEW m_vertex_view{};
  D3D12_INDEX_BUFFER_VIEW m_index_view{};
  Vec<example::Part> m_parts;
  ComPtr<ID3D12DescriptorHeap> m_texture_heap;
  u32 m_descriptor_size{0};
  Vec<ComPtr<ID3D12Resource>> m_textures;
  example::Buffer m_camera_buffers[example::FRAMES_IN_FLIGHT];
};

auto main(int argc, char **argv) -> int
{
  return example::run(example::show_model<Renderer>, argc, argv);
}

// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// A model with Direct3D 11.

#include "device.hpp"
#include "../common/app.hpp"

#include <cstddef>

using namespace au;
using example::ComPtr;
using example::Model;
using example::Vertex;

AU_PROFILE(trusted, "Direct3D is a C++ library with raw pointers");

class Renderer
{
  public:
  static constexpr const char *TITLE = "Impaws: Direct3D 11";
  static constexpr int CLIENT_API = GLFW_NO_API;
  static constexpr iamath::DepthRange DEPTH_RANGE = iamath::DepthRange::ZeroToOne;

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
    ID3D11DeviceContext *commands = AU_TRY(m_device.begin_frame(window));

    commands->UpdateSubresource(m_camera_buffer.Get(), 0, nullptr, &camera, 0, 0);

    commands->IASetInputLayout(m_input_layout.Get());
    commands->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    commands->VSSetShader(m_vertex_shader.Get(), nullptr, 0);
    commands->RSSetState(m_rasterizer.Get());
    commands->PSSetShader(m_fragment_shader.Get(), nullptr, 0);
    commands->VSSetConstantBuffers(0, 1, m_camera_buffer.GetAddressOf());
    commands->PSSetSamplers(0, 1, m_sampler.GetAddressOf());
    const UINT stride = sizeof(Vertex);
    const UINT offset = 0;
    commands->IASetVertexBuffers(0, 1, m_vertex_buffer.GetAddressOf(), &stride, &offset);
    commands->IASetIndexBuffer(m_index_buffer.Get(), DXGI_FORMAT_R32_UINT, 0);
    for (const example::Part &part : m_parts)
    {
      commands->PSSetShaderResources(0, 1, m_textures[part.material].GetAddressOf());
      commands->DrawIndexed(part.index_count, part.first_index, 0);
    }

    return m_device.end_frame();
  }

  private:
  auto create_pipeline() -> Result<void>
  {
    ID3D11Device *device = m_device.handle();
    const String source = AU_TRY(example::read_shader("mesh.hlsl"));
    const auto vertex_code = AU_TRY(example::compile_shader(source, "vertex_main", "vs_5_0"));
    const auto fragment_code = AU_TRY(example::compile_shader(source, "fragment_main", "ps_5_0"));
    EXAMPLE_HR(device->CreateVertexShader(vertex_code->GetBufferPointer(), vertex_code->GetBufferSize(), nullptr,
                                          &m_vertex_shader));
    EXAMPLE_HR(device->CreatePixelShader(fragment_code->GetBufferPointer(), fragment_code->GetBufferSize(), nullptr,
                                         &m_fragment_shader));

    const D3D11_INPUT_ELEMENT_DESC attributes[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(Vertex, position), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(Vertex, normal), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(Vertex, uv), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(Vertex, color), D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    EXAMPLE_HR(device->CreateInputLayout(attributes, 4, vertex_code->GetBufferPointer(), vertex_code->GetBufferSize(),
                                         &m_input_layout));

    // Without a state for depth, the nearest triangle wins, which is right here.
    const D3D11_RASTERIZER_DESC rasterizer{
        .FillMode = D3D11_FILL_SOLID,
        .CullMode = D3D11_CULL_NONE,
        .DepthClipEnable = TRUE,
    };
    EXAMPLE_HR(device->CreateRasterizerState(&rasterizer, &m_rasterizer));
    return {};
  }

  auto create_mesh(const Model &model) -> Result<void>
  {
    m_vertex_buffer = AU_TRY(m_device.create_buffer(D3D11_BIND_VERTEX_BUFFER, model.vertices.data(),
                                                    model.vertices.size() * sizeof(Vertex)));
    m_index_buffer = AU_TRY(
        m_device.create_buffer(D3D11_BIND_INDEX_BUFFER, model.indices.data(), model.indices.size() * sizeof(u32)));
    for (const example::Part &part : model.parts)
      m_parts.push_back(part);
    return {};
  }

  auto create_textures(const Model &model) -> Result<void>
  {
    const D3D11_SAMPLER_DESC sampler{
        .Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT,
        .AddressU = D3D11_TEXTURE_ADDRESS_WRAP,
        .AddressV = D3D11_TEXTURE_ADDRESS_WRAP,
        .AddressW = D3D11_TEXTURE_ADDRESS_WRAP,
    };
    EXAMPLE_HR(m_device.handle()->CreateSamplerState(&sampler, &m_sampler));

    for (const example::Material &material : model.materials)
      m_textures.push_back(AU_TRY(m_device.create_texture(AU_TRY(example::decode_image(material.image)))));
    return {};
  }

  auto create_uniforms() -> Result<void>
  {
    m_camera_buffer = AU_TRY(m_device.create_buffer(D3D11_BIND_CONSTANT_BUFFER, nullptr, sizeof(iamath::mat4)));
    return {};
  }

  example::Device m_device;
  ComPtr<ID3D11VertexShader> m_vertex_shader;
  ComPtr<ID3D11PixelShader> m_fragment_shader;
  ComPtr<ID3D11InputLayout> m_input_layout;
  ComPtr<ID3D11RasterizerState> m_rasterizer;
  ComPtr<ID3D11Buffer> m_vertex_buffer;
  ComPtr<ID3D11Buffer> m_index_buffer;
  Vec<example::Part> m_parts;
  ComPtr<ID3D11SamplerState> m_sampler;
  Vec<ComPtr<ID3D11ShaderResourceView>> m_textures;
  ComPtr<ID3D11Buffer> m_camera_buffer;
};

auto main(int argc, char **argv) -> int
{
  return example::run(example::show_model<Renderer>, argc, argv);
}

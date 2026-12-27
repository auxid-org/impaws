// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// A skeletal animation with Vulkan 1.3.

#include "../vulkan/device.hpp"
#include "../common/app.hpp"

#include <cstddef>
#include <cstring>

using namespace au;
using example::AnimatedModel;
using example::SkinnedVertex;

AU_PROFILE(trusted, "Vulkan is a C library");

class Renderer
{
  public:
  static constexpr const char *TITLE = "Impaws: Vulkan, skeletal animation";
  static constexpr int CLIENT_API = GLFW_NO_API;
  static constexpr iamath::DepthRange DEPTH_RANGE = iamath::DepthRange::ZeroToOne;

  Renderer() = default;
  Renderer(const Renderer &) = delete;
  auto operator=(const Renderer &) -> Renderer & = delete;

  ~Renderer()
  {
    const VkDevice device = m_device.handle();
    if (device == nullptr)
      return;
    vkDeviceWaitIdle(device);
    vkDestroySampler(device, m_sampler, nullptr);
    vkDestroyDescriptorPool(device, m_descriptor_pool, nullptr);
    vkDestroyPipeline(device, m_pipeline, nullptr);
    vkDestroyPipelineLayout(device, m_pipeline_layout, nullptr);
    vkDestroyDescriptorSetLayout(device, m_uniform_layout, nullptr);
    vkDestroyDescriptorSetLayout(device, m_texture_layout, nullptr);
  }

  auto create(const example::Window &window, const AnimatedModel &model) -> Result<void>
  {
    AU_TRY_DISCARD(m_device.create(window));
    AU_TRY_DISCARD(create_pipeline());
    AU_TRY_DISCARD(create_mesh(model));
    AU_TRY_DISCARD(create_descriptor_pool(static_cast<u32>(model.materials().size())));
    AU_TRY_DISCARD(create_textures(model));
    return create_uniforms();
  }

  auto render(const example::Window &window, const iamath::mat4 &camera, Span<const iamath::mat4> joints)
      -> Result<void>
  {
    const VkCommandBuffer commands = AU_TRY(m_device.begin_frame(window));

    const u32 frame = m_device.frame();
    std::memcpy(m_camera_buffers[frame].data, &camera, sizeof(camera));
    std::memcpy(m_joint_buffers[frame].data, joints.data(), joints.size() * sizeof(iamath::mat4));

    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline_layout, 0, 1, &m_uniform_sets[frame],
                            0, nullptr);
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(commands, 0, 1, &m_vertex_buffer.handle, &offset);
    vkCmdBindIndexBuffer(commands, m_index_buffer.handle, 0, VK_INDEX_TYPE_UINT32);
    for (const example::Part &part : m_parts)
    {
      vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline_layout, 1, 1,
                              &m_textures[part.material], 0, nullptr);
      vkCmdDrawIndexed(commands, part.index_count, 1, part.first_index, 0, 0);
    }

    return m_device.end_frame();
  }

  private:
  auto create_pipeline() -> Result<void>
  {
    const VkDevice device = m_device.handle();

    // Set 0 has the uniforms of the picture, and set 1 the texture of the material.
    m_uniform_layout = AU_TRY(create_set_layout(VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_SHADER_STAGE_VERTEX_BIT, 2));
    m_texture_layout =
        AU_TRY(create_set_layout(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT, 1));
    const VkDescriptorSetLayout set_layouts[] = {m_uniform_layout, m_texture_layout};
    const VkPipelineLayoutCreateInfo layout{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 2,
        .pSetLayouts = set_layouts,
    };
    EXAMPLE_VK(vkCreatePipelineLayout(device, &layout, nullptr, &m_pipeline_layout));

    const VkVertexInputBindingDescription binding{.stride = sizeof(SkinnedVertex)};
    const VkVertexInputAttributeDescription attributes[] = {
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(SkinnedVertex, position)},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(SkinnedVertex, normal)},
        {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(SkinnedVertex, uv)},
        {3, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(SkinnedVertex, color)},
        {4, 0, VK_FORMAT_R16G16B16A16_UINT, offsetof(SkinnedVertex, joints)},
        {5, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(SkinnedVertex, weights)},
    };
    const VkPipelineVertexInputStateCreateInfo vertex_input{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount = 1,
        .pVertexBindingDescriptions = &binding,
        .vertexAttributeDescriptionCount = 6,
        .pVertexAttributeDescriptions = attributes,
    };
    const VkPipelineInputAssemblyStateCreateInfo input_assembly{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
    };
    const VkPipelineViewportStateCreateInfo viewport{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1,
        .scissorCount = 1,
    };
    const VkPipelineRasterizationStateCreateInfo rasterization{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .cullMode = VK_CULL_MODE_NONE,
        .lineWidth = 1.0f,
    };
    const VkPipelineMultisampleStateCreateInfo multisample{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
    };
    const VkPipelineDepthStencilStateCreateInfo depth{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = VK_TRUE,
        .depthWriteEnable = VK_TRUE,
        .depthCompareOp = VK_COMPARE_OP_LESS,
    };
    const VkPipelineColorBlendAttachmentState blend_attachment{
        .colorWriteMask =
            VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
    };
    const VkPipelineColorBlendStateCreateInfo blend{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = 1,
        .pAttachments = &blend_attachment,
    };
    const VkDynamicState dynamic_states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    const VkPipelineDynamicStateCreateInfo dynamic{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = 2,
        .pDynamicStates = dynamic_states,
    };
    const VkFormat color_format = m_device.color_format();
    const VkPipelineRenderingCreateInfo rendering{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
        .colorAttachmentCount = 1,
        .pColorAttachmentFormats = &color_format,
        .depthAttachmentFormat = example::Device::depth_format(),
    };

    const VkShaderModule vertex_shader = AU_TRY(m_device.create_shader(AU_TRY(example::read_shader("mesh.vert.spv"))));
    const VkShaderModule fragment_shader =
        AU_TRY(m_device.create_shader(AU_TRY(example::read_shader("mesh.frag.spv"))));
    const VkPipelineShaderStageCreateInfo stages[] = {
        {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_VERTEX_BIT,
            .module = vertex_shader,
            .pName = "main",
        },
        {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
            .module = fragment_shader,
            .pName = "main",
        },
    };
    const VkGraphicsPipelineCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .pNext = &rendering,
        .stageCount = 2,
        .pStages = stages,
        .pVertexInputState = &vertex_input,
        .pInputAssemblyState = &input_assembly,
        .pViewportState = &viewport,
        .pRasterizationState = &rasterization,
        .pMultisampleState = &multisample,
        .pDepthStencilState = &depth,
        .pColorBlendState = &blend,
        .pDynamicState = &dynamic,
        .layout = m_pipeline_layout,
    };
    const VkResult result = vkCreateGraphicsPipelines(device, nullptr, 1, &info, nullptr, &m_pipeline);
    vkDestroyShaderModule(device, vertex_shader, nullptr);
    vkDestroyShaderModule(device, fragment_shader, nullptr);
    EXAMPLE_VK(result);
    return {};
  }

  auto create_mesh(const AnimatedModel &model) -> Result<void>
  {
    m_vertex_buffer = AU_TRY(m_device.create_buffer(VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, model.vertices().data(),
                                                    model.vertices().size() * sizeof(SkinnedVertex)));
    m_index_buffer = AU_TRY(m_device.create_buffer(VK_BUFFER_USAGE_INDEX_BUFFER_BIT, model.indices().data(),
                                                   model.indices().size() * sizeof(u32)));
    for (const example::Part &part : model.parts())
      m_parts.push_back(part);
    return {};
  }

  auto create_descriptor_pool(u32 texture_count) -> Result<void>
  {
    const VkDescriptorPoolSize sizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, example::FRAMES_IN_FLIGHT * 2},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, texture_count},
    };
    const VkDescriptorPoolCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = example::FRAMES_IN_FLIGHT + texture_count,
        .poolSizeCount = 2,
        .pPoolSizes = sizes,
    };
    EXAMPLE_VK(vkCreateDescriptorPool(m_device.handle(), &info, nullptr, &m_descriptor_pool));
    return {};
  }

  auto create_textures(const AnimatedModel &model) -> Result<void>
  {
    const VkSamplerCreateInfo sampler{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
    };
    EXAMPLE_VK(vkCreateSampler(m_device.handle(), &sampler, nullptr, &m_sampler));

    for (const example::Material &material : model.materials())
    {
      const example::Texture texture = AU_TRY(m_device.create_texture(AU_TRY(example::decode_image(material.image))));
      const VkDescriptorSet set = AU_TRY(allocate_set(m_texture_layout));
      const VkDescriptorImageInfo image{m_sampler, texture.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
      const VkWriteDescriptorSet write{
          .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
          .dstSet = set,
          .descriptorCount = 1,
          .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
          .pImageInfo = &image,
      };
      vkUpdateDescriptorSets(m_device.handle(), 1, &write, 0, nullptr);
      m_textures.push_back(set);
    }
    return {};
  }

  auto create_uniforms() -> Result<void>
  {
    // One for each frame, because the GPU may still read that of the last one.
    for (u32 frame = 0; frame < example::FRAMES_IN_FLIGHT; ++frame)
    {
      m_uniform_sets[frame] = AU_TRY(allocate_set(m_uniform_layout));
      m_camera_buffers[frame] = AU_TRY(create_uniform(m_uniform_sets[frame], 0, sizeof(iamath::mat4)));
      m_joint_buffers[frame] =
          AU_TRY(create_uniform(m_uniform_sets[frame], 1, example::MAX_JOINTS * sizeof(iamath::mat4)));
    }
    return {};
  }

  auto create_uniform(VkDescriptorSet set, u32 binding, usize size) -> Result<example::Buffer>
  {
    const example::Buffer buffer = AU_TRY(m_device.create_buffer(VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, nullptr, size));
    const VkDescriptorBufferInfo info{buffer.handle, 0, size};
    const VkWriteDescriptorSet write{
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = set,
        .dstBinding = binding,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        .pBufferInfo = &info,
    };
    vkUpdateDescriptorSets(m_device.handle(), 1, &write, 0, nullptr);
    return buffer;
  }

  auto create_set_layout(VkDescriptorType type, VkShaderStageFlags stage, u32 count) const
      -> Result<VkDescriptorSetLayout>
  {
    Vec<VkDescriptorSetLayoutBinding> bindings;
    for (u32 i = 0; i < count; ++i)
      bindings.push_back({.binding = i, .descriptorType = type, .descriptorCount = 1, .stageFlags = stage});
    const VkDescriptorSetLayoutCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = count,
        .pBindings = bindings.data(),
    };
    VkDescriptorSetLayout layout = nullptr;
    EXAMPLE_VK(vkCreateDescriptorSetLayout(m_device.handle(), &info, nullptr, &layout));
    return layout;
  }

  auto allocate_set(VkDescriptorSetLayout layout) const -> Result<VkDescriptorSet>
  {
    const VkDescriptorSetAllocateInfo info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = m_descriptor_pool,
        .descriptorSetCount = 1,
        .pSetLayouts = &layout,
    };
    VkDescriptorSet set = nullptr;
    EXAMPLE_VK(vkAllocateDescriptorSets(m_device.handle(), &info, &set));
    return set;
  }

  example::Device m_device;
  VkDescriptorSetLayout m_uniform_layout{};
  VkDescriptorSetLayout m_texture_layout{};
  VkPipelineLayout m_pipeline_layout{};
  VkPipeline m_pipeline{};
  example::Buffer m_vertex_buffer;
  example::Buffer m_index_buffer;
  Vec<example::Part> m_parts;
  VkDescriptorPool m_descriptor_pool{};
  VkSampler m_sampler{};
  Vec<VkDescriptorSet> m_textures;
  VkDescriptorSet m_uniform_sets[example::FRAMES_IN_FLIGHT]{};
  example::Buffer m_camera_buffers[example::FRAMES_IN_FLIGHT];
  example::Buffer m_joint_buffers[example::FRAMES_IN_FLIGHT];
};

auto main(int argc, char **argv) -> int
{
  return example::run(example::show_animation<Renderer>, argc, argv);
}

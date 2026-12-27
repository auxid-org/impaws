// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// What both Vulkan examples need before they can draw: the device, the swapchain, frames, shaders, buffers and
// textures.

#pragma once

#include <vulkan/vulkan.h>

#include <vk_mem_alloc.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "../common/image.hpp"
#include "../common/window.hpp"

namespace example
{
  AU_PROFILE(trusted, "Vulkan is a C library");

#define EXAMPLE_VK(call)                                                                                               \
  if (const VkResult vk_result = (call); vk_result != VK_SUCCESS)                                                      \
  return au::fail("{} has failed with {}", au::StringView(#call).substr(0, au::StringView(#call).find('(')),           \
                  static_cast<int>(vk_result))

  /// The CPU prepares the next picture while the GPU draws the last one.
  constexpr au::u32 FRAMES_IN_FLIGHT = 2;

  struct Buffer
  {
    VkBuffer handle{};
    VmaAllocation memory{};
    void *data{nullptr}; ///< The CPU can write here at any time.
  };

  struct Texture
  {
    VkImage image{};
    VmaAllocation memory{};
    VkImageView view{};
  };

  /// It also owns the buffers and textures that it makes, and frees them at its end.
  class Device
  {
public:
    Device() = default;
    Device(const Device &) = delete;
    auto operator=(const Device &) -> Device & = delete;

    ~Device()
    {
      if (m_device != nullptr)
      {
        vkDeviceWaitIdle(m_device);
        destroy_swapchain();
        for (const Buffer &buffer : m_buffers)
          vmaDestroyBuffer(m_allocator, buffer.handle, buffer.memory);
        for (const Texture &texture : m_textures)
          destroy(texture);
        for (const Frame &frame : m_frames)
        {
          vkDestroyFence(m_device, frame.is_done, nullptr);
          vkDestroySemaphore(m_device, frame.has_image, nullptr);
        }
        vkDestroyCommandPool(m_device, m_command_pool, nullptr);
        vmaDestroyAllocator(m_allocator);
        vkDestroyDevice(m_device, nullptr);
      }
      if (m_instance != nullptr)
      {
        vkDestroySurfaceKHR(m_instance, m_surface, nullptr);
        if (m_messenger != nullptr)
          reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
              vkGetInstanceProcAddr(m_instance, "vkDestroyDebugUtilsMessengerEXT"))(m_instance, m_messenger, nullptr);
        vkDestroyInstance(m_instance, nullptr);
      }
    }

    [[nodiscard]] auto create(const Window &window) -> au::Result<void>
    {
      AU_TRY_DISCARD(create_instance());
      EXAMPLE_VK(glfwCreateWindowSurface(m_instance, window.handle(), nullptr, &m_surface));
      AU_TRY_DISCARD(choose_gpu());
      AU_TRY_DISCARD(create_device());
      AU_TRY_DISCARD(create_frames());
      return create_swapchain(window);
    }

    [[nodiscard]] auto handle() const -> VkDevice
    {
      return m_device;
    }

    [[nodiscard]] auto color_format() const -> VkFormat
    {
      return m_color_format;
    }

    [[nodiscard]] static auto depth_format() -> VkFormat
    {
      return VK_FORMAT_D32_SFLOAT;
    }

    /// Which of the FRAMES_IN_FLIGHT the CPU prepares now.
    [[nodiscard]] auto frame() const -> au::u32
    {
      return m_frame;
    }

    /// Clears the picture. Draw between this and end_frame().
    [[nodiscard]] auto begin_frame(const Window &window) -> au::Result<VkCommandBuffer>
    {
      const Frame &frame = m_frames[m_frame];
      EXAMPLE_VK(vkWaitForFences(m_device, 1, &frame.is_done, VK_TRUE, UINT64_MAX));

      if (m_extent.width != window.width() || m_extent.height != window.height())
        m_is_out_of_date = true;
      for (VkResult result = VK_ERROR_OUT_OF_DATE_KHR; result == VK_ERROR_OUT_OF_DATE_KHR;)
      {
        if (m_is_out_of_date)
          AU_TRY_DISCARD(create_swapchain(window));
        result = vkAcquireNextImageKHR(m_device, m_swapchain, UINT64_MAX, frame.has_image, nullptr, &m_image);
        m_is_out_of_date = result != VK_SUCCESS;
        if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR && result != VK_ERROR_OUT_OF_DATE_KHR)
          return au::fail("there is no image to draw to: {}", static_cast<int>(result));
      }
      EXAMPLE_VK(vkResetFences(m_device, 1, &frame.is_done));

      const VkCommandBuffer commands = frame.commands;
      EXAMPLE_VK(vkResetCommandBuffer(commands, 0));
      const VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
      EXAMPLE_VK(vkBeginCommandBuffer(commands, &begin));

      // What was in the images does not matter, because both are cleared.
      change_layout(commands, m_images[m_image].image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
      change_layout(commands, m_depth.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                    VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);

      const VkRenderingAttachmentInfo color{
          .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
          .imageView = m_images[m_image].view,
          .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
          .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
          .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
          .clearValue = {.color = {{0.10f, 0.12f, 0.16f, 1.0f}}},
      };
      const VkRenderingAttachmentInfo depth{
          .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
          .imageView = m_depth.view,
          .imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
          .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
          .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
          .clearValue = {.depthStencil = {.depth = 1.0f}},
      };
      const VkRenderingInfo rendering{
          .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
          .renderArea = {.extent = m_extent},
          .layerCount = 1,
          .colorAttachmentCount = 1,
          .pColorAttachments = &color,
          .pDepthAttachment = &depth,
      };
      vkCmdBeginRendering(commands, &rendering);

      // Y points down in Vulkan. A negative height turns it around, so that the camera is the same as elsewhere.
      const VkViewport viewport{
          .y = static_cast<float>(m_extent.height),
          .width = static_cast<float>(m_extent.width),
          .height = -static_cast<float>(m_extent.height),
          .maxDepth = 1.0f,
      };
      vkCmdSetViewport(commands, 0, 1, &viewport);
      const VkRect2D scissor{.extent = m_extent};
      vkCmdSetScissor(commands, 0, 1, &scissor);
      return commands;
    }

    [[nodiscard]] auto end_frame() -> au::Result<void>
    {
      const Frame &frame = m_frames[m_frame];
      vkCmdEndRendering(frame.commands);
      change_layout(frame.commands, m_images[m_image].image, VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
      EXAMPLE_VK(vkEndCommandBuffer(frame.commands));

      const VkSemaphoreSubmitInfo wait{
          .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
          .semaphore = frame.has_image,
          .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
      };
      const VkSemaphoreSubmitInfo signal{
          .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
          .semaphore = m_images[m_image].is_drawn,
          .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
      };
      AU_TRY_DISCARD(submit(frame.commands, frame.is_done, &wait, &signal));

      const VkPresentInfoKHR present{
          .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
          .waitSemaphoreCount = 1,
          .pWaitSemaphores = &m_images[m_image].is_drawn,
          .swapchainCount = 1,
          .pSwapchains = &m_swapchain,
          .pImageIndices = &m_image,
      };
      const VkResult result = vkQueuePresentKHR(m_queue, &present);
      if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR)
        m_is_out_of_date = true;
      else
        EXAMPLE_VK(result);
      m_frame = (m_frame + 1) % FRAMES_IN_FLIGHT;
      return {};
    }

    /// The CPU writes to it directly, which is fast enough for a small model.
    [[nodiscard]] auto create_buffer(VkBufferUsageFlags usage, const void *data, au::usize size) -> au::Result<Buffer>
    {
      const Buffer buffer = AU_TRY(allocate_buffer(usage, data, size));
      m_buffers.push_back(buffer);
      return buffer;
    }

    [[nodiscard]] auto create_texture(const Image &source) -> au::Result<Texture>
    {
      const Texture texture =
          AU_TRY(create_image({source.width, source.height}, VK_FORMAT_R8G8B8A8_SRGB,
                              VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT));
      m_textures.push_back(texture);
      const Buffer staging =
          AU_TRY(allocate_buffer(VK_BUFFER_USAGE_TRANSFER_SRC_BIT, source.texels.data(), source.texels.size()));

      const VkCommandBuffer commands = m_frames[0].commands;
      const VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
      EXAMPLE_VK(vkBeginCommandBuffer(commands, &begin));
      change_layout(commands, texture.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
      const VkBufferImageCopy copy{
          .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
          .imageExtent = {source.width, source.height, 1},
      };
      vkCmdCopyBufferToImage(commands, staging.handle, texture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
      change_layout(commands, texture.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
      EXAMPLE_VK(vkEndCommandBuffer(commands));
      AU_TRY_DISCARD(submit(commands, nullptr, nullptr, nullptr));
      EXAMPLE_VK(vkQueueWaitIdle(m_queue));
      vmaDestroyBuffer(m_allocator, staging.handle, staging.memory);
      return texture;
    }

    /// From SPIR-V.
    [[nodiscard]] auto create_shader(const au::String &code) const -> au::Result<VkShaderModule>
    {
      au::Vec<au::u32> words(code.size() / sizeof(au::u32));
      std::memcpy(words.data(), code.data(), words.size() * sizeof(au::u32));
      const VkShaderModuleCreateInfo info{
          .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
          .codeSize = words.size() * sizeof(au::u32),
          .pCode = words.data(),
      };
      VkShaderModule shader = nullptr;
      EXAMPLE_VK(vkCreateShaderModule(m_device, &info, nullptr, &shader));
      return shader;
    }

private:
    struct Frame
    {
      VkCommandBuffer commands{};
      VkFence is_done{};
      VkSemaphore has_image{};
    };

    struct SwapchainImage
    {
      VkImage image{};
      VkImageView view{};
      VkSemaphore is_drawn{};
    };

    static VKAPI_ATTR auto VKAPI_CALL on_message(VkDebugUtilsMessageSeverityFlagBitsEXT,
                                                 VkDebugUtilsMessageTypeFlagsEXT,
                                                 const VkDebugUtilsMessengerCallbackDataEXT *data, void *) -> VkBool32
    {
      std::fprintf(stderr, "Vulkan: %s\n", data->pMessage);
      return VK_FALSE;
    }

    static auto has_extension(au::Span<const VkExtensionProperties> available, const char *name) -> bool
    {
      return std::any_of(available.begin(), available.end(), [&](const VkExtensionProperties &extension) {
        return std::strcmp(extension.extensionName, name) == 0;
      });
    }

    auto create_instance() -> au::Result<void>
    {
      au::u32 count = 0;
      const char **needed = glfwGetRequiredInstanceExtensions(&count);
      if (needed == nullptr)
        return au::fail("there is no Vulkan");
      au::Vec<const char *> extensions;
      for (au::u32 i = 0; i < count; ++i)
        extensions.push_back(needed[i]);

      // The validation layer finds mistakes. It comes with the Vulkan SDK.
      const char *validation = "VK_LAYER_KHRONOS_validation";
      EXAMPLE_VK(vkEnumerateInstanceLayerProperties(&count, nullptr));
      au::Vec<VkLayerProperties> layers(count);
      EXAMPLE_VK(vkEnumerateInstanceLayerProperties(&count, layers.data()));
      const bool has_validation = std::any_of(layers.begin(), layers.end(), [&](const VkLayerProperties &layer) {
        return std::strcmp(layer.layerName, validation) == 0;
      });
      if (has_validation)
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);

      // Vulkan on macOS runs on top of Metal, and has to be asked for.
      EXAMPLE_VK(vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr));
      au::Vec<VkExtensionProperties> available(count);
      EXAMPLE_VK(vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data()));
      const bool has_portability = has_extension(available, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
      if (has_portability)
        extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);

      const VkApplicationInfo application{
          .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
          .apiVersion = VK_API_VERSION_1_3,
      };
      const VkInstanceCreateInfo info{
          .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
          .flags = has_portability ? VkInstanceCreateFlags{VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR} : 0,
          .pApplicationInfo = &application,
          .enabledLayerCount = has_validation ? 1u : 0u,
          .ppEnabledLayerNames = &validation,
          .enabledExtensionCount = static_cast<au::u32>(extensions.size()),
          .ppEnabledExtensionNames = extensions.data(),
      };
      EXAMPLE_VK(vkCreateInstance(&info, nullptr, &m_instance));
      if (!has_validation)
        return {};

      const VkDebugUtilsMessengerCreateInfoEXT messenger{
          .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
          .messageSeverity =
              VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
          .messageType =
              VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
          .pfnUserCallback = on_message,
      };
      EXAMPLE_VK(reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(
          m_instance, "vkCreateDebugUtilsMessengerEXT"))(m_instance, &messenger, nullptr, &m_messenger));
      return {};
    }

    /// The first with Vulkan 1.3 that can show pictures in this window. One with its own memory is better.
    auto choose_gpu() -> au::Result<void>
    {
      au::u32 count = 0;
      EXAMPLE_VK(vkEnumeratePhysicalDevices(m_instance, &count, nullptr));
      au::Vec<VkPhysicalDevice> gpus(count);
      EXAMPLE_VK(vkEnumeratePhysicalDevices(m_instance, &count, gpus.data()));
      for (const VkPhysicalDevice gpu : gpus)
      {
        VkPhysicalDeviceProperties properties;
        vkGetPhysicalDeviceProperties(gpu, &properties);
        const bool is_discrete = properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
        if (properties.apiVersion < VK_API_VERSION_1_3 || (m_gpu != nullptr && !is_discrete))
          continue;

        vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, nullptr);
        au::Vec<VkQueueFamilyProperties> families(count);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, families.data());
        for (au::u32 family = 0; family < count; ++family)
        {
          VkBool32 can_present = VK_FALSE;
          EXAMPLE_VK(vkGetPhysicalDeviceSurfaceSupportKHR(gpu, family, m_surface, &can_present));
          if (can_present == VK_FALSE || (families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0)
            continue;
          m_gpu = gpu;
          m_queue_family = family;
          break;
        }
        if (m_gpu == gpu && is_discrete)
          break;
      }
      if (m_gpu == nullptr)
        return au::fail("there is no GPU with Vulkan 1.3");
      return {};
    }

    auto create_device() -> au::Result<void>
    {
      const float priority = 1.0f;
      const VkDeviceQueueCreateInfo queue{
          .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
          .queueFamilyIndex = m_queue_family,
          .queueCount = 1,
          .pQueuePriorities = &priority,
      };
      const VkPhysicalDeviceVulkan13Features features{
          .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
          .synchronization2 = VK_TRUE,
          .dynamicRendering = VK_TRUE,
      };
      au::u32 count = 0;
      EXAMPLE_VK(vkEnumerateDeviceExtensionProperties(m_gpu, nullptr, &count, nullptr));
      au::Vec<VkExtensionProperties> available(count);
      EXAMPLE_VK(vkEnumerateDeviceExtensionProperties(m_gpu, nullptr, &count, available.data()));
      au::Vec<const char *> extensions{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
      // A device that has this one wants it enabled.
      if (has_extension(available, "VK_KHR_portability_subset"))
        extensions.push_back("VK_KHR_portability_subset");
      const VkDeviceCreateInfo info{
          .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
          .pNext = &features,
          .queueCreateInfoCount = 1,
          .pQueueCreateInfos = &queue,
          .enabledExtensionCount = static_cast<au::u32>(extensions.size()),
          .ppEnabledExtensionNames = extensions.data(),
      };
      EXAMPLE_VK(vkCreateDevice(m_gpu, &info, nullptr, &m_device));
      vkGetDeviceQueue(m_device, m_queue_family, 0, &m_queue);

      const VmaAllocatorCreateInfo allocator{
          .physicalDevice = m_gpu,
          .device = m_device,
          .instance = m_instance,
          .vulkanApiVersion = VK_API_VERSION_1_3,
      };
      EXAMPLE_VK(vmaCreateAllocator(&allocator, &m_allocator));
      return {};
    }

    auto create_frames() -> au::Result<void>
    {
      const VkCommandPoolCreateInfo pool{
          .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
          .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
          .queueFamilyIndex = m_queue_family,
      };
      EXAMPLE_VK(vkCreateCommandPool(m_device, &pool, nullptr, &m_command_pool));
      for (Frame &frame : m_frames)
      {
        const VkCommandBufferAllocateInfo commands{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool = m_command_pool,
            .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1,
        };
        EXAMPLE_VK(vkAllocateCommandBuffers(m_device, &commands, &frame.commands));
        const VkFenceCreateInfo fence{
            .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
            .flags = VK_FENCE_CREATE_SIGNALED_BIT,
        };
        EXAMPLE_VK(vkCreateFence(m_device, &fence, nullptr, &frame.is_done));
        const VkSemaphoreCreateInfo semaphore{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        EXAMPLE_VK(vkCreateSemaphore(m_device, &semaphore, nullptr, &frame.has_image));
      }
      return {};
    }

    /// Also when the size of the window has changed.
    auto create_swapchain(const Window &window) -> au::Result<void>
    {
      EXAMPLE_VK(vkDeviceWaitIdle(m_device));
      destroy_swapchain();

      VkSurfaceCapabilitiesKHR capabilities;
      EXAMPLE_VK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_gpu, m_surface, &capabilities));
      m_extent = capabilities.currentExtent;
      // The window decides on some systems, such as Wayland.
      if (m_extent.width == UINT32_MAX)
      {
        int width = 0;
        int height = 0;
        glfwGetFramebufferSize(window.handle(), &width, &height);
        m_extent = {static_cast<au::u32>(width), static_cast<au::u32>(height)};
      }
      au::u32 count = std::max(capabilities.minImageCount, FRAMES_IN_FLIGHT + 1);
      if (capabilities.maxImageCount != 0)
        count = std::min(count, capabilities.maxImageCount);

      au::u32 format_count = 0;
      EXAMPLE_VK(vkGetPhysicalDeviceSurfaceFormatsKHR(m_gpu, m_surface, &format_count, nullptr));
      au::Vec<VkSurfaceFormatKHR> formats(format_count);
      EXAMPLE_VK(vkGetPhysicalDeviceSurfaceFormatsKHR(m_gpu, m_surface, &format_count, formats.data()));
      // The shader writes sRGB itself, so not one of the formats that do it.
      const auto format = std::find_if(formats.begin(), formats.end(), [](const auto &found) {
        return found.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR &&
               (found.format == VK_FORMAT_B8G8R8A8_UNORM || found.format == VK_FORMAT_R8G8B8A8_UNORM);
      });
      if (format == formats.end())
        return au::fail("the window has no format with 8 bits");
      m_color_format = format->format;

      const VkSwapchainCreateInfoKHR info{
          .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
          .surface = m_surface,
          .minImageCount = count,
          .imageFormat = format->format,
          .imageColorSpace = format->colorSpace,
          .imageExtent = m_extent,
          .imageArrayLayers = 1,
          .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
          .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
          .preTransform = capabilities.currentTransform,
          .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
          .presentMode = VK_PRESENT_MODE_FIFO_KHR,
          .clipped = VK_TRUE,
      };
      EXAMPLE_VK(vkCreateSwapchainKHR(m_device, &info, nullptr, &m_swapchain));
      EXAMPLE_VK(vkGetSwapchainImagesKHR(m_device, m_swapchain, &count, nullptr));
      au::Vec<VkImage> images(count);
      EXAMPLE_VK(vkGetSwapchainImagesKHR(m_device, m_swapchain, &count, images.data()));
      for (const VkImage image : images)
      {
        SwapchainImage entry{.image = image};
        entry.view = AU_TRY(create_view(image, m_color_format, VK_IMAGE_ASPECT_COLOR_BIT));
        const VkSemaphoreCreateInfo semaphore{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        EXAMPLE_VK(vkCreateSemaphore(m_device, &semaphore, nullptr, &entry.is_drawn));
        m_images.push_back(entry);
      }
      m_depth = AU_TRY(create_image(m_extent, depth_format(), VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                                    VK_IMAGE_ASPECT_DEPTH_BIT));
      return {};
    }

    auto destroy_swapchain() -> void
    {
      destroy(m_depth);
      m_depth = {};
      for (const SwapchainImage &image : m_images)
      {
        vkDestroyImageView(m_device, image.view, nullptr);
        vkDestroySemaphore(m_device, image.is_drawn, nullptr);
      }
      m_images.clear();
      vkDestroySwapchainKHR(m_device, m_swapchain, nullptr);
      m_swapchain = nullptr;
    }

    auto allocate_buffer(VkBufferUsageFlags usage, const void *data, au::usize size) -> au::Result<Buffer>
    {
      const VkBufferCreateInfo info{
          .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
          .size = size,
          .usage = usage,
          .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
      };
      const VmaAllocationCreateInfo allocation{
          .flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT,
          .usage = VMA_MEMORY_USAGE_AUTO,
          .requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
      };
      Buffer buffer;
      VmaAllocationInfo memory;
      EXAMPLE_VK(vmaCreateBuffer(m_allocator, &info, &allocation, &buffer.handle, &buffer.memory, &memory));
      buffer.data = memory.pMappedData;
      if (data != nullptr)
        std::memcpy(buffer.data, data, size);
      return buffer;
    }

    auto create_image(VkExtent2D extent, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect)
        -> au::Result<Texture>
    {
      const VkImageCreateInfo info{
          .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
          .imageType = VK_IMAGE_TYPE_2D,
          .format = format,
          .extent = {extent.width, extent.height, 1},
          .mipLevels = 1,
          .arrayLayers = 1,
          .samples = VK_SAMPLE_COUNT_1_BIT,
          .tiling = VK_IMAGE_TILING_OPTIMAL,
          .usage = usage,
      };
      const VmaAllocationCreateInfo allocation{.usage = VMA_MEMORY_USAGE_AUTO};
      Texture texture;
      EXAMPLE_VK(vmaCreateImage(m_allocator, &info, &allocation, &texture.image, &texture.memory, nullptr));
      texture.view = AU_TRY(create_view(texture.image, format, aspect));
      return texture;
    }

    auto create_view(VkImage image, VkFormat format, VkImageAspectFlags aspect) const -> au::Result<VkImageView>
    {
      const VkImageViewCreateInfo info{
          .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
          .image = image,
          .viewType = VK_IMAGE_VIEW_TYPE_2D,
          .format = format,
          .subresourceRange = {.aspectMask = aspect, .levelCount = 1, .layerCount = 1},
      };
      VkImageView view = nullptr;
      EXAMPLE_VK(vkCreateImageView(m_device, &info, nullptr, &view));
      return view;
    }

    auto destroy(const Texture &texture) -> void
    {
      vkDestroyImageView(m_device, texture.view, nullptr);
      vmaDestroyImage(m_allocator, texture.image, texture.memory);
    }

    /// Waits for everything before it, which is simple, and costs little with so few of them.
    static auto change_layout(VkCommandBuffer commands, VkImage image, VkImageAspectFlags aspect, VkImageLayout from,
                              VkImageLayout to) -> void
    {
      const VkImageMemoryBarrier2 barrier{
          .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
          .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
          .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT,
          .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
          .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
          .oldLayout = from,
          .newLayout = to,
          .image = image,
          .subresourceRange = {.aspectMask = aspect, .levelCount = 1, .layerCount = 1},
      };
      const VkDependencyInfo dependency{
          .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
          .imageMemoryBarrierCount = 1,
          .pImageMemoryBarriers = &barrier,
      };
      vkCmdPipelineBarrier2(commands, &dependency);
    }

    auto submit(VkCommandBuffer commands, VkFence fence, const VkSemaphoreSubmitInfo *wait,
                const VkSemaphoreSubmitInfo *signal) const -> au::Result<void>
    {
      const VkCommandBufferSubmitInfo buffer{
          .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
          .commandBuffer = commands,
      };
      const VkSubmitInfo2 info{
          .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
          .waitSemaphoreInfoCount = wait != nullptr ? 1u : 0u,
          .pWaitSemaphoreInfos = wait,
          .commandBufferInfoCount = 1,
          .pCommandBufferInfos = &buffer,
          .signalSemaphoreInfoCount = signal != nullptr ? 1u : 0u,
          .pSignalSemaphoreInfos = signal,
      };
      EXAMPLE_VK(vkQueueSubmit2(m_queue, 1, &info, fence));
      return {};
    }

    VkInstance m_instance{};
    VkDebugUtilsMessengerEXT m_messenger{};
    VkSurfaceKHR m_surface{};
    VkPhysicalDevice m_gpu{};
    VkDevice m_device{};
    au::u32 m_queue_family{0};
    VkQueue m_queue{};
    VmaAllocator m_allocator{};
    VkCommandPool m_command_pool{};
    Frame m_frames[FRAMES_IN_FLIGHT]{};
    au::u32 m_frame{0};
    VkSwapchainKHR m_swapchain{};
    VkFormat m_color_format{};
    VkExtent2D m_extent{};
    au::Vec<SwapchainImage> m_images;
    au::u32 m_image{0};
    bool m_is_out_of_date{false};
    Texture m_depth{};
    au::Vec<Buffer> m_buffers;
    au::Vec<Texture> m_textures;
  };
} // namespace example

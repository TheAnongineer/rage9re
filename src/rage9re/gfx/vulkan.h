// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// Vulkan device layer. vulkan-1.dll (installed with the GPU driver) is loaded
// at run time, so the build needs only the Khronos headers
// (third_party/vulkan_headers).
#ifndef RAGE9RE_GFX_VULKAN_H_
#define RAGE9RE_GFX_VULKAN_H_
#include "rage9re/core/common.h"

#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_WIN32_KHR
#include <functional>
#include <vulkan/vulkan.h>

namespace rage9re {
namespace vk {

#define RAGE9RE_VK_GLOBAL(X)                \
  X(vkCreateInstance)                       \
  X(vkEnumerateInstanceExtensionProperties) \
  X(vkEnumerateInstanceLayerProperties)

#define RAGE9RE_VK_INSTANCE(X)                 \
  X(vkDestroyInstance)                         \
  X(vkEnumeratePhysicalDevices)                \
  X(vkGetPhysicalDeviceProperties)             \
  X(vkGetPhysicalDeviceFeatures)               \
  X(vkGetPhysicalDeviceQueueFamilyProperties)  \
  X(vkGetPhysicalDeviceMemoryProperties)       \
  X(vkGetPhysicalDeviceFormatProperties)       \
  X(vkEnumerateDeviceExtensionProperties)      \
  X(vkCreateDevice)                            \
  X(vkGetDeviceProcAddr)                       \
  X(vkCreateWin32SurfaceKHR)                   \
  X(vkDestroySurfaceKHR)                       \
  X(vkGetPhysicalDeviceSurfaceSupportKHR)      \
  X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) \
  X(vkGetPhysicalDeviceSurfaceFormatsKHR)      \
  X(vkGetPhysicalDeviceSurfacePresentModesKHR)

#define RAGE9RE_VK_DEVICE(X)       \
  X(vkDestroyDevice)               \
  X(vkGetDeviceQueue)              \
  X(vkDeviceWaitIdle)              \
  X(vkQueueSubmit)                 \
  X(vkQueueWaitIdle)               \
  X(vkCreateSwapchainKHR)          \
  X(vkDestroySwapchainKHR)         \
  X(vkGetSwapchainImagesKHR)       \
  X(vkAcquireNextImageKHR)         \
  X(vkQueuePresentKHR)             \
  X(vkCreateImage)                 \
  X(vkDestroyImage)                \
  X(vkCreateImageView)             \
  X(vkDestroyImageView)            \
  X(vkGetImageMemoryRequirements)  \
  X(vkBindImageMemory)             \
  X(vkCreateBuffer)                \
  X(vkDestroyBuffer)               \
  X(vkGetBufferMemoryRequirements) \
  X(vkBindBufferMemory)            \
  X(vkAllocateMemory)              \
  X(vkFreeMemory)                  \
  X(vkMapMemory)                   \
  X(vkUnmapMemory)                 \
  X(vkCreateSampler)               \
  X(vkDestroySampler)              \
  X(vkCreateRenderPass)            \
  X(vkDestroyRenderPass)           \
  X(vkCreateFramebuffer)           \
  X(vkDestroyFramebuffer)          \
  X(vkCreateShaderModule)          \
  X(vkDestroyShaderModule)         \
  X(vkCreatePipelineLayout)        \
  X(vkDestroyPipelineLayout)       \
  X(vkCreateGraphicsPipelines)     \
  X(vkDestroyPipeline)             \
  X(vkCreateDescriptorSetLayout)   \
  X(vkDestroyDescriptorSetLayout)  \
  X(vkCreateDescriptorPool)        \
  X(vkDestroyDescriptorPool)       \
  X(vkAllocateDescriptorSets)      \
  X(vkUpdateDescriptorSets)        \
  X(vkCreateCommandPool)           \
  X(vkDestroyCommandPool)          \
  X(vkAllocateCommandBuffers)      \
  X(vkFreeCommandBuffers)          \
  X(vkResetCommandBuffer)          \
  X(vkBeginCommandBuffer)          \
  X(vkEndCommandBuffer)            \
  X(vkCmdBeginRenderPass)          \
  X(vkCmdEndRenderPass)            \
  X(vkCmdBindPipeline)             \
  X(vkCmdBindDescriptorSets)       \
  X(vkCmdBindVertexBuffers)        \
  X(vkCmdBindIndexBuffer)          \
  X(vkCmdDraw)                     \
  X(vkCmdDrawIndexed)              \
  X(vkCmdSetViewport)              \
  X(vkCmdSetScissor)               \
  X(vkCmdPushConstants)            \
  X(vkCmdSetStencilCompareMask)    \
  X(vkCmdSetStencilWriteMask)      \
  X(vkCmdSetStencilReference)      \
  X(vkCmdPipelineBarrier)          \
  X(vkCmdCopyBuffer)               \
  X(vkCmdCopyBufferToImage)        \
  X(vkCmdCopyImageToBuffer)        \
  X(vkCreateFence)                 \
  X(vkDestroyFence)                \
  X(vkWaitForFences)               \
  X(vkResetFences)                 \
  X(vkCreateSemaphore)             \
  X(vkDestroySemaphore)

#define RAGE9RE_VK_DECLARE(name) extern PFN_##name name;
RAGE9RE_VK_GLOBAL(RAGE9RE_VK_DECLARE)
RAGE9RE_VK_INSTANCE(RAGE9RE_VK_DECLARE)
RAGE9RE_VK_DEVICE(RAGE9RE_VK_DECLARE)
#undef RAGE9RE_VK_DECLARE

void Check(VkResult result, const char* what);

struct Buffer {
  VkBuffer buffer = VK_NULL_HANDLE;
  VkDeviceMemory memory = VK_NULL_HANDLE;
  VkDeviceSize size = 0;
  void* mapped = nullptr;  // host-visible buffers stay mapped
};

struct Image {
  VkImage image = VK_NULL_HANDLE;
  VkDeviceMemory memory = VK_NULL_HANDLE;
  VkImageView view = VK_NULL_HANDLE;
};

// Instance, GPU, device and the window surface. One queue family does graphics
// and present.
class Context {
 public:
  Context(HWND window, bool validation);
  ~Context();
  Context(const Context&) = delete;
  Context& operator=(const Context&) = delete;

  VkInstance instance = VK_NULL_HANDLE;
  VkSurfaceKHR surface = VK_NULL_HANDLE;
  VkPhysicalDevice gpu = VK_NULL_HANDLE;
  VkDevice device = VK_NULL_HANDLE;
  VkQueue queue = VK_NULL_HANDLE;
  u32 family = 0;
  std::string gpuName;
  u32 apiVersion = 0;
  VkPhysicalDeviceMemoryProperties memoryProperties{};

  u32 memoryType(u32 bits, VkMemoryPropertyFlags flags) const;
  Buffer createBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                      bool hostVisible);
  void destroy(Buffer& buffer);
  Image createImage(u32 width, u32 height, VkFormat format,
                    VkImageUsageFlags usage, VkImageAspectFlags aspect,
                    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT);
  void destroy(Image& image);
  // Records and submits one command buffer and waits for it.
  void immediate(const std::function<void(VkCommandBuffer)>& record);
  // Copies data into a new device-local buffer through a staging buffer.
  Buffer upload(const void* data, VkDeviceSize size, VkBufferUsageFlags usage);
  VkShaderModule shader(const void* code, size_t size);

 private:
  HMODULE library = nullptr;
  VkCommandPool transientPool = VK_NULL_HANDLE;
};

// The swapchain and its per-image views; recreated when the window size
// changes.
class Swapchain {
 public:
  explicit Swapchain(Context& context) : context(context) {}
  ~Swapchain() { release(); }
  bool create(u32 width, u32 height);  // false while the window has no area
  void release();

  VkSwapchainKHR handle = VK_NULL_HANDLE;
  VkFormat format = VK_FORMAT_UNDEFINED;
  VkExtent2D extent{};
  std::vector<VkImage> images;
  std::vector<VkImageView> views;
  bool canCapture =
      false;  // images allow transfer-source copies (screenshots, verification)

 private:
  Context& context;
};

}  // namespace vk
}  // namespace rage9re

#endif  // RAGE9RE_GFX_VULKAN_H_

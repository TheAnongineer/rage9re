// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/gfx/vulkan.h"

namespace rage9re {
namespace vk {

#define RAGE9RE_VK_DEFINE(name) PFN_##name name = nullptr;
RAGE9RE_VK_GLOBAL(RAGE9RE_VK_DEFINE)
RAGE9RE_VK_INSTANCE(RAGE9RE_VK_DEFINE)
RAGE9RE_VK_DEVICE(RAGE9RE_VK_DEFINE)
#undef RAGE9RE_VK_DEFINE

void Check(VkResult result, const char* what) {
  if (result != VK_SUCCESS)
    throw Error(Format("Vulkan %s failed (VkResult %d)", what, int(result)));
}

namespace {
PFN_vkGetInstanceProcAddr getInstanceProcAddr = nullptr;

bool HasExtension(const std::vector<VkExtensionProperties>& list,
                  const char* name) {
  for (const auto& extension : list)
    if (strcmp(extension.extensionName, name) == 0) return true;
  return false;
}
}  // namespace

Context::Context(HWND window, bool validation) {
  library = LoadLibraryW(L"vulkan-1.dll");
  if (!library)
    throw Error(
        "vulkan-1.dll is not installed; update the GPU driver to one with "
        "Vulkan support.");
  getInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
      GetProcAddress(library, "vkGetInstanceProcAddr"));
  if (!getInstanceProcAddr)
    throw Error("vulkan-1.dll does not export vkGetInstanceProcAddr");
#define RAGE9RE_VK_LOAD(name) \
  name = reinterpret_cast<PFN_##name>(getInstanceProcAddr(nullptr, #name));
  RAGE9RE_VK_GLOBAL(RAGE9RE_VK_LOAD)
#undef RAGE9RE_VK_LOAD
  auto enumerateVersion = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
      getInstanceProcAddr(nullptr, "vkEnumerateInstanceVersion"));
  u32 loaderVersion = VK_API_VERSION_1_0;
  if (enumerateVersion) enumerateVersion(&loaderVersion);
  if (loaderVersion < VK_API_VERSION_1_1)
    throw Error("The Vulkan loader is older than 1.1; update the GPU driver.");

  std::vector<const char*> layers,
      extensions = {VK_KHR_SURFACE_EXTENSION_NAME,
                    VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
  if (validation) {
    u32 count = 0;
    vkEnumerateInstanceLayerProperties(&count, nullptr);
    std::vector<VkLayerProperties> available(count);
    vkEnumerateInstanceLayerProperties(&count, available.data());
    bool found = false;
    for (const auto& layer : available)
      found |= strcmp(layer.layerName, "VK_LAYER_KHRONOS_validation") == 0;
    if (found)
      layers.push_back("VK_LAYER_KHRONOS_validation");
    else
      Log("Vulkan validation was requested, but VK_LAYER_KHRONOS_validation is "
          "not installed (LunarG Vulkan SDK).");
  }
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.pApplicationName = "rage9re";
  app.pEngineName = "RAGE v9 reimplementation";
  app.apiVersion = VK_API_VERSION_1_1;
  VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  info.pApplicationInfo = &app;
  info.enabledLayerCount = u32(layers.size());
  info.ppEnabledLayerNames = layers.data();
  info.enabledExtensionCount = u32(extensions.size());
  info.ppEnabledExtensionNames = extensions.data();
  Check(vkCreateInstance(&info, nullptr, &instance), "vkCreateInstance");
#define RAGE9RE_VK_LOAD(name) \
  name = reinterpret_cast<PFN_##name>(getInstanceProcAddr(instance, #name));
  RAGE9RE_VK_INSTANCE(RAGE9RE_VK_LOAD)
#undef RAGE9RE_VK_LOAD

  VkWin32SurfaceCreateInfoKHR surfaceInfo{
      VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
  surfaceInfo.hinstance = GetModuleHandleW(nullptr);
  surfaceInfo.hwnd = window;
  Check(vkCreateWin32SurfaceKHR(instance, &surfaceInfo, nullptr, &surface),
        "vkCreateWin32SurfaceKHR");

  // Prefer a discrete GPU with a queue family that draws and presents to the
  // window.
  u32 count = 0;
  vkEnumeratePhysicalDevices(instance, &count, nullptr);
  std::vector<VkPhysicalDevice> gpus(count);
  vkEnumeratePhysicalDevices(instance, &count, gpus.data());
  int bestScore = -1;
  for (VkPhysicalDevice candidate : gpus) {
    VkPhysicalDeviceProperties properties;
    vkGetPhysicalDeviceProperties(candidate, &properties);
    if (properties.apiVersion < VK_API_VERSION_1_1) continue;
    u32 extensionCount = 0;
    vkEnumerateDeviceExtensionProperties(candidate, nullptr, &extensionCount,
                                         nullptr);
    std::vector<VkExtensionProperties> available(extensionCount);
    vkEnumerateDeviceExtensionProperties(candidate, nullptr, &extensionCount,
                                         available.data());
    if (!HasExtension(available, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) continue;
    u32 familyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, nullptr);
    std::vector<VkQueueFamilyProperties> families(familyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount,
                                             families.data());
    for (u32 i = 0; i < familyCount; ++i) {
      VkBool32 present = VK_FALSE;
      vkGetPhysicalDeviceSurfaceSupportKHR(candidate, i, surface, &present);
      if (!(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) || !present)
        continue;
      int score =
          properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU     ? 2
          : properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 1
                                                                            : 0;
      if (score > bestScore) {
        bestScore = score;
        gpu = candidate;
        family = i;
        gpuName = properties.deviceName;
        apiVersion = properties.apiVersion;
      }
      break;
    }
  }
  if (!gpu) throw Error("No Vulkan 1.1 GPU can draw to the window.");
  vkGetPhysicalDeviceMemoryProperties(gpu, &memoryProperties);

  float priority = 1;
  VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  queueInfo.queueFamilyIndex = family;
  queueInfo.queueCount = 1;
  queueInfo.pQueuePriorities = &priority;
  VkPhysicalDeviceFeatures supported{}, enabled{};
  vkGetPhysicalDeviceFeatures(gpu, &supported);
  enabled.textureCompressionBC =
      supported.textureCompressionBC;  // the package's textures are BC1-BC7
  enabled.samplerAnisotropy = supported.samplerAnisotropy;
  enabled.shaderSampledImageArrayDynamicIndexing =
      supported.shaderSampledImageArrayDynamicIndexing;
  const char* deviceExtensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
  VkDeviceCreateInfo deviceInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  deviceInfo.queueCreateInfoCount = 1;
  deviceInfo.pQueueCreateInfos = &queueInfo;
  deviceInfo.enabledExtensionCount = 1;
  deviceInfo.ppEnabledExtensionNames = deviceExtensions;
  deviceInfo.pEnabledFeatures = &enabled;
  Check(vkCreateDevice(gpu, &deviceInfo, nullptr, &device), "vkCreateDevice");
#define RAGE9RE_VK_LOAD(name) \
  name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(device, #name));
  RAGE9RE_VK_DEVICE(RAGE9RE_VK_LOAD)
#undef RAGE9RE_VK_LOAD
  vkGetDeviceQueue(device, family, 0, &queue);

  VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT |
                   VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  poolInfo.queueFamilyIndex = family;
  Check(vkCreateCommandPool(device, &poolInfo, nullptr, &transientPool),
        "vkCreateCommandPool");
}

Context::~Context() {
  if (device) {
    vkDeviceWaitIdle(device);
    if (transientPool) vkDestroyCommandPool(device, transientPool, nullptr);
    vkDestroyDevice(device, nullptr);
  }
  if (surface) vkDestroySurfaceKHR(instance, surface, nullptr);
  if (instance) vkDestroyInstance(instance, nullptr);
  if (library) FreeLibrary(library);
}

u32 Context::memoryType(u32 bits, VkMemoryPropertyFlags flags) const {
  for (u32 i = 0; i < memoryProperties.memoryTypeCount; ++i)
    if ((bits & (1u << i)) &&
        (memoryProperties.memoryTypes[i].propertyFlags & flags) == flags)
      return i;
  throw Error("No suitable GPU memory type");
}

Buffer Context::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                             bool hostVisible) {
  Buffer buffer;
  buffer.size = size;
  VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  info.size = size;
  info.usage = usage;
  info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  Check(vkCreateBuffer(device, &info, nullptr, &buffer.buffer),
        "vkCreateBuffer");
  VkMemoryRequirements requirements;
  vkGetBufferMemoryRequirements(device, buffer.buffer, &requirements);
  VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  allocation.allocationSize = requirements.size;
  allocation.memoryTypeIndex =
      memoryType(requirements.memoryTypeBits,
                 hostVisible ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                   VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
                             : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  Check(vkAllocateMemory(device, &allocation, nullptr, &buffer.memory),
        "vkAllocateMemory");
  Check(vkBindBufferMemory(device, buffer.buffer, buffer.memory, 0),
        "vkBindBufferMemory");
  if (hostVisible)
    Check(
        vkMapMemory(device, buffer.memory, 0, VK_WHOLE_SIZE, 0, &buffer.mapped),
        "vkMapMemory");
  return buffer;
}

void Context::destroy(Buffer& buffer) {
  if (buffer.buffer) vkDestroyBuffer(device, buffer.buffer, nullptr);
  if (buffer.memory) vkFreeMemory(device, buffer.memory, nullptr);
  buffer = Buffer();
}

Image Context::createImage(u32 width, u32 height, VkFormat format,
                           VkImageUsageFlags usage, VkImageAspectFlags aspect,
                           VkSampleCountFlagBits samples) {
  Image image;
  VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  info.imageType = VK_IMAGE_TYPE_2D;
  info.format = format;
  info.extent = {width, height, 1};
  info.mipLevels = 1;
  info.arrayLayers = 1;
  info.samples = samples;
  info.tiling = VK_IMAGE_TILING_OPTIMAL;
  info.usage = usage;
  info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  Check(vkCreateImage(device, &info, nullptr, &image.image), "vkCreateImage");
  VkMemoryRequirements requirements;
  vkGetImageMemoryRequirements(device, image.image, &requirements);
  VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  allocation.allocationSize = requirements.size;
  allocation.memoryTypeIndex = memoryType(requirements.memoryTypeBits,
                                          VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  Check(vkAllocateMemory(device, &allocation, nullptr, &image.memory),
        "vkAllocateMemory");
  Check(vkBindImageMemory(device, image.image, image.memory, 0),
        "vkBindImageMemory");
  VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  view.image = image.image;
  view.viewType = VK_IMAGE_VIEW_TYPE_2D;
  view.format = format;
  view.subresourceRange = {aspect, 0, 1, 0, 1};
  Check(vkCreateImageView(device, &view, nullptr, &image.view),
        "vkCreateImageView");
  return image;
}

void Context::destroy(Image& image) {
  if (image.view) vkDestroyImageView(device, image.view, nullptr);
  if (image.image) vkDestroyImage(device, image.image, nullptr);
  if (image.memory) vkFreeMemory(device, image.memory, nullptr);
  image = Image();
}

void Context::immediate(const std::function<void(VkCommandBuffer)>& record) {
  VkCommandBufferAllocateInfo allocation{
      VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  allocation.commandPool = transientPool;
  allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  allocation.commandBufferCount = 1;
  VkCommandBuffer commands;
  Check(vkAllocateCommandBuffers(device, &allocation, &commands),
        "vkAllocateCommandBuffers");
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  Check(vkBeginCommandBuffer(commands, &begin), "vkBeginCommandBuffer");
  record(commands);
  Check(vkEndCommandBuffer(commands), "vkEndCommandBuffer");
  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  submit.commandBufferCount = 1;
  submit.pCommandBuffers = &commands;
  Check(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit");
  Check(vkQueueWaitIdle(queue), "vkQueueWaitIdle");
  vkFreeCommandBuffers(device, transientPool, 1, &commands);
}

Buffer Context::upload(const void* data, VkDeviceSize size,
                       VkBufferUsageFlags usage) {
  Buffer staging = createBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
  memcpy(staging.mapped, data, size_t(size));
  Buffer result =
      createBuffer(size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT, false);
  immediate([&](VkCommandBuffer commands) {
    VkBufferCopy copy{0, 0, size};
    vkCmdCopyBuffer(commands, staging.buffer, result.buffer, 1, &copy);
  });
  destroy(staging);
  return result;
}

VkShaderModule Context::shader(const void* code, size_t size) {
  // dxc emits the SPIR-V as a byte array, which need not be 4-byte aligned.
  if (size % 4) throw Error("SPIR-V module size is not a multiple of 4");
  std::vector<u32> words(size / 4);
  memcpy(words.data(), code, size);
  VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  info.codeSize = size;
  info.pCode = words.data();
  VkShaderModule module;
  Check(vkCreateShaderModule(device, &info, nullptr, &module),
        "vkCreateShaderModule");
  return module;
}

bool Swapchain::create(u32 width, u32 height) {
  VkSurfaceCapabilitiesKHR caps;
  Check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(context.gpu, context.surface,
                                                  &caps),
        "surface capabilities");
  VkExtent2D size = caps.currentExtent;
  if (size.width == 0xFFFFFFFF) {
    size.width = std::min(std::max(width, caps.minImageExtent.width),
                          caps.maxImageExtent.width);
    size.height = std::min(std::max(height, caps.minImageExtent.height),
                           caps.maxImageExtent.height);
  }
  if (!size.width || !size.height) return false;

  u32 count = 0;
  vkGetPhysicalDeviceSurfaceFormatsKHR(context.gpu, context.surface, &count,
                                       nullptr);
  std::vector<VkSurfaceFormatKHR> formats(count);
  vkGetPhysicalDeviceSurfaceFormatsKHR(context.gpu, context.surface, &count,
                                       formats.data());
  if (formats.empty()) throw Error("The window surface has no formats");
  // The shaders tonemap and gamma-encode themselves, so the target is a UNORM
  // format.
  VkSurfaceFormatKHR chosen = formats[0];
  for (const auto& candidate : formats)
    if (candidate.format == VK_FORMAT_B8G8R8A8_UNORM &&
        candidate.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
      chosen = candidate;

  u32 image_count = caps.minImageCount + 1;
  if (caps.maxImageCount && image_count > caps.maxImageCount)
    image_count = caps.maxImageCount;
  canCapture =
      (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;

  VkSwapchainKHR previous = handle;
  for (VkImageView view : views)
    vkDestroyImageView(context.device, view, nullptr);
  views.clear();
  VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
  info.surface = context.surface;
  info.minImageCount = image_count;
  info.imageFormat = chosen.format;
  info.imageColorSpace = chosen.colorSpace;
  info.imageExtent = size;
  info.imageArrayLayers = 1;
  info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                    (canCapture ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0);
  info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
  info.preTransform = caps.currentTransform;
  info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
  info.clipped = VK_TRUE;
  info.oldSwapchain = previous;
  Check(vkCreateSwapchainKHR(context.device, &info, nullptr, &handle),
        "vkCreateSwapchainKHR");
  if (previous) vkDestroySwapchainKHR(context.device, previous, nullptr);
  format = chosen.format;
  extent = size;

  vkGetSwapchainImagesKHR(context.device, handle, &count, nullptr);
  this->images.resize(count);
  vkGetSwapchainImagesKHR(context.device, handle, &count, this->images.data());
  for (VkImage image : this->images) {
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageView handleView;
    Check(vkCreateImageView(context.device, &view, nullptr, &handleView),
          "vkCreateImageView");
    views.push_back(handleView);
  }
  return true;
}

void Swapchain::release() {
  for (VkImageView view : views)
    vkDestroyImageView(context.device, view, nullptr);
  views.clear();
  images.clear();
  if (handle) vkDestroySwapchainKHR(context.device, handle, nullptr);
  handle = VK_NULL_HANDLE;
}

}  // namespace vk
}  // namespace rage9re

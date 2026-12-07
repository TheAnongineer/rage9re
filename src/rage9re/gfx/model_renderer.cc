// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/gfx/model_renderer.h"

#include <algorithm>
#include <map>

#include "generated/shaders/model_pixel.h"
#include "generated/shaders/model_vertex.h"

namespace rage9re {

using vk::Check;

namespace {
const u32 SetsPerPool = 1024;
const VkDeviceSize ArenaBytes = 64ull << 20, ImageBlockBytes = 128ull << 20;

struct FormatInfo {
  VkFormat format = VK_FORMAT_UNDEFINED;
  u32 blockBytes = 0;  // 0: 4 bytes per pixel (RGBA8)
};

FormatInfo FormatOf(u32 dxgi) {
  switch (dxgi) {
    // sRGB data is sampled as UNORM; the pixel shader converts albedo to linear
    // itself.
    case 28:
    case 29:
      return {VK_FORMAT_R8G8B8A8_UNORM, 0};
    case 87:
    case 91:
      return {VK_FORMAT_B8G8R8A8_UNORM, 0};
    case 71:
    case 72:
      return {VK_FORMAT_BC1_RGBA_UNORM_BLOCK, 8};
    case 74:
    case 75:
      return {VK_FORMAT_BC2_UNORM_BLOCK, 16};
    case 77:
    case 78:
      return {VK_FORMAT_BC3_UNORM_BLOCK, 16};
    case 80:
      return {VK_FORMAT_BC4_UNORM_BLOCK, 8};
    case 83:
      return {VK_FORMAT_BC5_UNORM_BLOCK, 16};
    case 98:
    case 99:
      return {VK_FORMAT_BC7_UNORM_BLOCK, 16};
    default:
      return {};
  }
}

u64 MipBytes(const FormatInfo& f, u32 width, u32 height) {
  if (!f.blockBytes) return u64(width) * height * 4;
  return u64(std::max(1u, (width + 3) / 4)) * std::max(1u, (height + 3) / 4) *
         f.blockBytes;
}
}  // namespace

ModelRenderer::ModelRenderer(vk::Context& context, VkRenderPass renderPass,
                             VkDescriptorSetLayout frameLayout,
                             u32 framesInFlight)
    : context(context) {
  VkDevice device = context.device;
  VkDescriptorSetLayoutBinding bindings[2] = {
      {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
       nullptr},
      {1, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
  };
  VkDescriptorSetLayoutCreateInfo setInfo{
      VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  setInfo.bindingCount = 2;
  setInfo.pBindings = bindings;
  Check(vk::vkCreateDescriptorSetLayout(device, &setInfo, nullptr,
                                        &textureLayout),
        "model texture set layout");
  VkDescriptorSetLayout sets[2] = {frameLayout, textureLayout};
  VkPushConstantRange push{
      VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 16};
  VkPipelineLayoutCreateInfo layoutInfo{
      VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  layoutInfo.setLayoutCount = 2;
  layoutInfo.pSetLayouts = sets;
  layoutInfo.pushConstantRangeCount = 1;
  layoutInfo.pPushConstantRanges = &push;
  Check(vk::vkCreatePipelineLayout(device, &layoutInfo, nullptr, &layout),
        "model pipeline layout");

  VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  samplerInfo.magFilter = samplerInfo.minFilter = VK_FILTER_LINEAR;
  samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
  samplerInfo.addressModeU = samplerInfo.addressModeV =
      samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
  samplerInfo.maxLod = 16;
  Check(vk::vkCreateSampler(device, &samplerInfo, nullptr, &sampler),
        "model sampler");

  VkShaderModule vs = context.shader(kModelVertexSpv, sizeof kModelVertexSpv),
                 ps = context.shader(kModelPixelSpv, sizeof kModelPixelSpv);
  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0].sType = stages[1].sType =
      VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = vs;
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = ps;
  stages[0].pName = stages[1].pName = "main";
  VkVertexInputBindingDescription inputs[2] = {
      {0, sizeof(ModelVertex), VK_VERTEX_INPUT_RATE_VERTEX},
      {1, sizeof(float) * 12, VK_VERTEX_INPUT_RATE_INSTANCE}};
  VkVertexInputAttributeDescription attributes[7] = {
      {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
      {1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12},
      {2, 0, VK_FORMAT_R32G32_SFLOAT, 24},
      {3, 0, VK_FORMAT_R8G8B8A8_UNORM, 32},
      {4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0},
      {5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16},
      {6, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 32},
  };
  VkPipelineVertexInputStateCreateInfo vertexInput{
      VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  vertexInput.vertexBindingDescriptionCount = 2;
  vertexInput.pVertexBindingDescriptions = inputs;
  vertexInput.vertexAttributeDescriptionCount = 7;
  vertexInput.pVertexAttributeDescriptions = attributes;
  VkPipelineInputAssemblyStateCreateInfo assembly{
      VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo viewport{
      VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  viewport.viewportCount = 1;
  viewport.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo raster{
      VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  raster.polygonMode = VK_POLYGON_MODE_FILL;
  raster.cullMode = VK_CULL_MODE_NONE;  // the winding of the package's meshes
                                        // is not established yet
  raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
  raster.lineWidth = 1;
  VkPipelineMultisampleStateCreateInfo multisample{
      VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineDepthStencilStateCreateInfo depth{
      VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
  depth.depthTestEnable = VK_TRUE;
  depth.depthWriteEnable = VK_TRUE;
  depth.depthCompareOp = VK_COMPARE_OP_GREATER;  // reversed depth
  VkPipelineColorBlendAttachmentState blendAttachment{};
  blendAttachment.colorWriteMask =
      VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
      VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  VkPipelineColorBlendStateCreateInfo blend{
      VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  blend.attachmentCount = 1;
  blend.pAttachments = &blendAttachment;
  VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT,
                                    VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{
      VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  dynamic.dynamicStateCount = 2;
  dynamic.pDynamicStates = dynamicStates;
  VkGraphicsPipelineCreateInfo info{
      VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
  info.stageCount = 2;
  info.pStages = stages;
  info.pVertexInputState = &vertexInput;
  info.pInputAssemblyState = &assembly;
  info.pViewportState = &viewport;
  info.pRasterizationState = &raster;
  info.pMultisampleState = &multisample;
  info.pDepthStencilState = &depth;
  info.pColorBlendState = &blend;
  info.pDynamicState = &dynamic;
  info.layout = layout;
  info.renderPass = renderPass;
  Check(vk::vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr,
                                      &pipeline),
        "model pipeline");
  vk::vkDestroyShaderModule(device, vs, nullptr);
  vk::vkDestroyShaderModule(device, ps, nullptr);

  instanceBuffers.resize(framesInFlight);
  // Texture 0: white, for parts without a texture.
  std::vector<u8> white = {255, 255, 255, 255};
  addTexture(28, 1, 1, 1, white);
}

ModelRenderer::~ModelRenderer() {
  VkDevice device = context.device;
  vk::vkDeviceWaitIdle(device);
  for (Texture& t : textures) {
    if (t.view) vk::vkDestroyImageView(device, t.view, nullptr);
    if (t.image) vk::vkDestroyImage(device, t.image, nullptr);
  }
  for (MemoryBlock& b : imageMemory)
    vk::vkFreeMemory(device, b.memory, nullptr);
  for (Arena& a : arenas) context.destroy(a.buffer);
  context.destroy(staging);
  for (vk::Buffer& b : instanceBuffers) context.destroy(b);
  for (VkDescriptorPool pool : pools)
    vk::vkDestroyDescriptorPool(device, pool, nullptr);
  if (sampler) vk::vkDestroySampler(device, sampler, nullptr);
  if (pipeline) vk::vkDestroyPipeline(device, pipeline, nullptr);
  if (layout) vk::vkDestroyPipelineLayout(device, layout, nullptr);
  if (textureLayout)
    vk::vkDestroyDescriptorSetLayout(device, textureLayout, nullptr);
}

VkDescriptorSet ModelRenderer::allocateSet() {
  VkDevice device = context.device;
  if (pools.empty() || setsInPool >= SetsPerPool) {
    VkDescriptorPoolSize sizes[2] = {
        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, SetsPerPool},
        {VK_DESCRIPTOR_TYPE_SAMPLER, SetsPerPool}};
    VkDescriptorPoolCreateInfo poolInfo{
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.maxSets = SetsPerPool;
    poolInfo.poolSizeCount = 2;
    poolInfo.pPoolSizes = sizes;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    Check(vk::vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool),
          "model descriptor pool");
    pools.push_back(pool);
    setsInPool = 0;
  }
  VkDescriptorSetAllocateInfo allocation{
      VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  allocation.descriptorPool = pools.back();
  allocation.descriptorSetCount = 1;
  allocation.pSetLayouts = &textureLayout;
  VkDescriptorSet set = VK_NULL_HANDLE;
  Check(vk::vkAllocateDescriptorSets(device, &allocation, &set),
        "model descriptor set");
  ++setsInPool;
  return set;
}

void* ModelRenderer::stage(VkDeviceSize bytes) {
  if (staging.size < bytes) {
    context.destroy(staging);
    staging = context.createBuffer(
        std::max<VkDeviceSize>(AlignUp(bytes, 1 << 20), 16ull << 20),
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
  }
  return staging.mapped;
}

int ModelRenderer::addTexture(u32 format, u32 width, u32 height, u32 mips,
                              const std::vector<u8>& data) {
  FormatInfo f = FormatOf(format);
  if (f.format == VK_FORMAT_UNDEFINED || !width || !height) return -1;
  // Keep the mips the data holds in full.
  mips = std::max(1u, mips);
  u64 total = 0;
  u32 usable = 0;
  for (u32 m = 0; m < mips; ++m) {
    u64 bytes =
        MipBytes(f, std::max(1u, width >> m), std::max(1u, height >> m));
    if (total + bytes > data.size()) break;
    total += bytes;
    ++usable;
  }
  if (!usable) return -1;
  VkDevice device = context.device;
  Texture t;
  VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  imageInfo.imageType = VK_IMAGE_TYPE_2D;
  imageInfo.format = f.format;
  imageInfo.extent = {width, height, 1};
  imageInfo.mipLevels = usable;
  imageInfo.arrayLayers = 1;
  imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
  imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
  imageInfo.usage =
      VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  Check(vk::vkCreateImage(device, &imageInfo, nullptr, &t.image),
        "model texture image");
  VkMemoryRequirements requirements{};
  vk::vkGetImageMemoryRequirements(device, t.image, &requirements);
  u32 type = context.memoryType(requirements.memoryTypeBits,
                                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  MemoryBlock* block = nullptr;
  VkDeviceSize at = 0;
  for (MemoryBlock& b : imageMemory) {
    VkDeviceSize aligned = AlignUp(b.used, requirements.alignment);
    if (b.type == type && aligned + requirements.size <= b.size) {
      block = &b;
      at = aligned;
      break;
    }
  }
  if (!block) {
    MemoryBlock b;
    b.type = type;
    b.size = std::max(ImageBlockBytes, AlignUp(requirements.size, 1 << 20));
    VkMemoryAllocateInfo allocate{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocate.allocationSize = b.size;
    allocate.memoryTypeIndex = type;
    if (vk::vkAllocateMemory(device, &allocate, nullptr, &b.memory) !=
        VK_SUCCESS) {
      vk::vkDestroyImage(device, t.image, nullptr);
      return -1;  // out of video memory: the part draws untextured
    }
    imageMemory.push_back(b);
    block = &imageMemory.back();
    at = 0;
  }
  Check(vk::vkBindImageMemory(device, t.image, block->memory, at),
        "bind model texture");
  block->used = at + requirements.size;
  imageUsed += requirements.size;

  memcpy(stage(total), data.data(), size_t(total));
  context.immediate([&](VkCommandBuffer commands) {
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex =
        VK_QUEUE_FAMILY_IGNORED;
    barrier.image = t.image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, usable, 0, 1};
    vk::vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                             nullptr, 1, &barrier);
    std::vector<VkBufferImageCopy> copies;
    u64 offset = 0;
    for (u32 m = 0; m < usable; ++m) {
      u32 w = std::max(1u, width >> m), h = std::max(1u, height >> m);
      VkBufferImageCopy copy{};
      copy.bufferOffset = offset;
      copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, m, 0, 1};
      copy.imageExtent = {w, h, 1};
      copies.push_back(copy);
      offset += MipBytes(f, w, h);
    }
    vk::vkCmdCopyBufferToImage(commands, staging.buffer, t.image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               u32(copies.size()), copies.data());
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vk::vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0,
                             nullptr, 0, nullptr, 1, &barrier);
  });

  VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  viewInfo.image = t.image;
  viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
  viewInfo.format = f.format;
  viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, usable, 0, 1};
  Check(vk::vkCreateImageView(device, &viewInfo, nullptr, &t.view),
        "model texture view");
  t.set = allocateSet();
  VkDescriptorImageInfo imageDescriptor{
      VK_NULL_HANDLE, t.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkDescriptorImageInfo samplerDescriptor{sampler, VK_NULL_HANDLE,
                                          VK_IMAGE_LAYOUT_UNDEFINED};
  VkWriteDescriptorSet writes[2]{};
  writes[0].sType = writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
  writes[0].dstSet = writes[1].dstSet = t.set;
  writes[0].dstBinding = 0;
  writes[0].descriptorCount = 1;
  writes[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
  writes[0].pImageInfo = &imageDescriptor;
  writes[1].dstBinding = 1;
  writes[1].descriptorCount = 1;
  writes[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
  writes[1].pImageInfo = &samplerDescriptor;
  vk::vkUpdateDescriptorSets(device, 2, writes, 0, nullptr);
  textures.push_back(t);
  return int(textures.size()) - 1;
}

int ModelRenderer::addModel(const ModelMesh& mesh) {
  if (mesh.vertices.empty() || mesh.indices.empty()) return -1;
  VkDeviceSize vertexBytes = mesh.vertices.size() * sizeof(ModelVertex),
               indexBytes = mesh.indices.size() * sizeof(u32);
  VkDeviceSize need = AlignUp(vertexBytes, 16) + AlignUp(indexBytes, 16);
  if (arenas.empty() ||
      AlignUp(arenas.back().used, 16) + need > arenas.back().buffer.size) {
    Arena a;
    a.buffer = context.createBuffer(
        std::max(ArenaBytes, AlignUp(need, 1 << 20)),
        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
            VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        false);
    arenas.push_back(a);
  }
  Arena& arena = arenas.back();
  Model m;
  m.arena = u32(arenas.size() - 1);
  m.vertexOffset = AlignUp(arena.used, 16);
  m.indexOffset = m.vertexOffset + AlignUp(vertexBytes, 16);
  u8* staged = static_cast<u8*>(stage(need));
  memcpy(staged, mesh.vertices.data(), size_t(vertexBytes));
  memcpy(staged + AlignUp(vertexBytes, 16), mesh.indices.data(),
         size_t(indexBytes));
  context.immediate([&](VkCommandBuffer commands) {
    VkBufferCopy copy{0, m.vertexOffset, need};
    vk::vkCmdCopyBuffer(commands, staging.buffer, arena.buffer.buffer, 1,
                        &copy);
  });
  arena.used = m.vertexOffset + need;
  geometryUsed += need;
  m.parts = mesh.parts;
  if (m.parts.empty())
    m.parts.push_back({0, u32(mesh.indices.size()), -1, 0, {1, 1, 1}});
  models.push_back(std::move(m));
  return int(models.size()) - 1;
}

void ModelRenderer::record(VkCommandBuffer commands, VkDescriptorSet frameSet,
                           u32 frame,
                           const std::vector<ModelInstance>& instances) {
  if (instances.empty() || models.empty()) return;
  // Instances grouped by model, their matrices packed into this frame's
  // instance buffer.
  std::map<u32, std::vector<const ModelInstance*>> byModel;
  for (const ModelInstance& i : instances)
    if (i.model < models.size()) byModel[i.model].push_back(&i);
  VkDeviceSize needed = VkDeviceSize(instances.size()) * sizeof(float) * 12;
  vk::Buffer& buffer = instanceBuffers[frame % instanceBuffers.size()];
  if (buffer.size < needed) {
    context.destroy(buffer);
    buffer = context.createBuffer(std::max<VkDeviceSize>(needed * 2, 64 * 1024),
                                  VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, true);
  }
  float* out = static_cast<float*>(buffer.mapped);
  std::vector<std::pair<u32, std::pair<u32, u32>>>
      ranges;  // model, first, count
  u32 at = 0;
  for (const auto& group : byModel) {
    ranges.push_back({group.first, {at, u32(group.second.size())}});
    for (const ModelInstance* i : group.second)
      memcpy(out + size_t(at++) * 12, i->rows, sizeof i->rows);
  }
  vk::vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
  vk::vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout,
                              0, 1, &frameSet, 0, nullptr);
  VkDescriptorSet bound = VK_NULL_HANDLE;
  for (const auto& range : ranges) {
    const Model& m = models[range.first];
    VkBuffer buffers[2] = {arenas[m.arena].buffer.buffer, buffer.buffer};
    VkDeviceSize offsets[2] = {
        m.vertexOffset, VkDeviceSize(range.second.first) * sizeof(float) * 12};
    vk::vkCmdBindVertexBuffers(commands, 0, 2, buffers, offsets);
    vk::vkCmdBindIndexBuffer(commands, arenas[m.arena].buffer.buffer,
                             m.indexOffset, VK_INDEX_TYPE_UINT32);
    for (const ModelPart& part : m.parts) {
      const Texture& t =
          textures[part.texture >= 0 && size_t(part.texture) < textures.size()
                       ? size_t(part.texture)
                       : 0];
      if (t.set != bound) {
        vk::vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    layout, 1, 1, &t.set, 0, nullptr);
        bound = t.set;
      }
      float material[4] = {part.tint[0], part.tint[1], part.tint[2],
                           part.alphaCutoff};
      vk::vkCmdPushConstants(
          commands, layout,
          VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
          sizeof material, material);
      vk::vkCmdDrawIndexed(commands, part.indexCount, range.second.second,
                           part.firstIndex, 0, 0);
    }
  }
}

}  // namespace rage9re

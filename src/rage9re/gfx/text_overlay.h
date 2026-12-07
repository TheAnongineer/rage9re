// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The HUD overlay pass: alpha-blended, textured quads from the font atlas,
// recorded inside the world render pass after the world. Vertices are built by
// the game layer each frame.
#ifndef RAGE9RE_GFX_TEXT_OVERLAY_H_
#define RAGE9RE_GFX_TEXT_OVERLAY_H_
#include "rage9re/gfx/vulkan.h"

namespace rage9re {

struct OverlayVertex {
  float x, y;  // pixels, origin top-left
  float u, v;  // atlas coordinates
  u32 color;   // RGBA8, red in the lowest byte
};

class TextOverlay {
 public:
  static constexpr u32 MaxVertices = 1u << 17;

  TextOverlay(vk::Context& context, VkRenderPass renderPass,
              u32 framesInFlight);
  ~TextOverlay();
  TextOverlay(const TextOverlay&) = delete;
  TextOverlay& operator=(const TextOverlay&) = delete;

  void setAtlas(u32 width, u32 height, const std::vector<u8>& alpha);
  bool ready() const { return atlas.image != VK_NULL_HANDLE; }
  // Copies the vertices into this frame's buffer and records the draw.
  void record(VkCommandBuffer commands, u32 frame,
              const std::vector<OverlayVertex>& vertices, VkExtent2D extent);

 private:
  vk::Context& context;
  VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
  VkPipelineLayout layout = VK_NULL_HANDLE;
  VkPipeline pipeline = VK_NULL_HANDLE;
  VkDescriptorPool pool = VK_NULL_HANDLE;
  VkDescriptorSet descriptors = VK_NULL_HANDLE;
  VkSampler sampler = VK_NULL_HANDLE;
  vk::Image atlas;
  std::vector<vk::Buffer> buffers;  // one per frame in flight
};

}  // namespace rage9re

#endif  // RAGE9RE_GFX_TEXT_OVERLAY_H_

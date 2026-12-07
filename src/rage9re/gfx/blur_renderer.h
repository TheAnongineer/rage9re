// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The HUD's background blur (HUD_EFFECT_BACKGROUND_BLUR). When the HUD asks for
// blur, the world is drawn into a scene image (a render pass compatible with
// the world pass, so the world pipelines serve both) instead of the swapchain;
// the scene is downsampled to a quarter and blurred with two separable Gaussian
// iterations; the final pass presents the scene and draws the blurred image
// inside the requested rounded rectangles, under the HUD layers.
#ifndef RAGE9RE_GFX_BLUR_RENDERER_H_
#define RAGE9RE_GFX_BLUR_RENDERER_H_
#include "rage9re/gfx/vulkan.h"

namespace rage9re {

// A screen rectangle (pixels) showing the blurred background, with its corner
// radius and alpha.
struct BlurRect {
  float x = 0, y = 0, w = 0, h = 0, radius = 0, alpha = 1;
};

class BlurRenderer {
 public:
  // sceneFormat and the depth format must match the final pass, whose pipelines
  // the scene reuses.
  BlurRenderer(vk::Context& context, VkFormat sceneFormat,
               VkRenderPass finalPass);
  ~BlurRenderer();
  BlurRenderer(const BlurRenderer&) = delete;
  BlurRenderer& operator=(const BlurRenderer&) = delete;

  void resize(VkExtent2D extent);
  VkRenderPass scenePass() const { return scenePass_; }
  VkFramebuffer sceneFramebuffer() const { return sceneFramebuffer_; }
  // Between the scene pass and the final pass: downsample and blur.
  void blur(VkCommandBuffer commands);
  // Inside the final pass: the scene, then the blurred rectangles.
  void present(VkCommandBuffer commands);
  void regions(VkCommandBuffer commands, const std::vector<BlurRect>& rects);

 private:
  VkPipeline pipeline(const void* vs, size_t vsSize, const void* ps,
                      size_t psSize, VkRenderPass pass, bool blend);
  void blurPass(VkCommandBuffer commands, VkFramebuffer target,
                VkDescriptorSet source, float dx, float dy);
  void releaseTargets();
  void writeSet(VkDescriptorSet set, VkImageView view);

  vk::Context& context;
  VkFormat sceneFormat;
  VkRenderPass scenePass_ = VK_NULL_HANDLE, blurPass_ = VK_NULL_HANDLE;
  VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
  VkPipelineLayout layout = VK_NULL_HANDLE;
  VkDescriptorPool pool = VK_NULL_HANDLE;
  VkDescriptorSet sceneSet = VK_NULL_HANDLE, setA = VK_NULL_HANDLE,
                  setB = VK_NULL_HANDLE;
  VkSampler sampler = VK_NULL_HANDLE;
  VkPipeline blurPipeline = VK_NULL_HANDLE, presentPipeline = VK_NULL_HANDLE,
             regionPipeline = VK_NULL_HANDLE;
  vk::Image scene, sceneDepth, blurA, blurB;
  VkFramebuffer sceneFramebuffer_ = VK_NULL_HANDLE,
                framebufferA = VK_NULL_HANDLE, framebufferB = VK_NULL_HANDLE;
  VkExtent2D extent{0, 0}, small{0, 0};
};

}  // namespace rage9re

#endif  // RAGE9RE_GFX_BLUR_RENDERER_H_

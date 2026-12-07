// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The HUD vector layer: Scaleform shapes rendered with stencil-then-cover into
// a multisampled target of its own, resolved and composited over the world. The
// game layer builds a VectorScene (vertices already in target pixels) each
// frame.
#ifndef RAGE9RE_GFX_VECTOR_RENDERER_H_
#define RAGE9RE_GFX_VECTOR_RENDERER_H_
#include "rage9re/gfx/vulkan.h"

namespace rage9re {

struct VectorVertex {
  float x, y;
};

// Push constants of Vector.hlsl.
struct VectorParams {
  float mul[4] = {1, 1, 1, 1};
  float add[4] = {0, 0, 0, 0};
  float gradient[4] = {1, 0, 0, 1};   // target pixel -> gradient space
  float gradientT[4] = {0, 0, 0, 0};  // tx, ty, kind (0 solid, 1 linear, 2
                                      // radial, 3 missing image), ramp mix
  float rows[4] = {
      0, 0, 0,
      0};  // ramp row A and B (texture v), target size (set by the renderer)
  float color[4] = {1, 1, 1, 1};
};

struct VectorDraw {
  enum Op : u8 { Fill, Stroke, MaskBegin, MaskEnd };
  Op op = Fill;
  bool masked = false;
  u32 first = 0,
      count = 0;  // fan triangles (Fill, MaskBegin) or stroke triangles
  u32 coverFirst = 0, coverCount = 0;  // the cover quad (Fill, MaskBegin)
  VectorParams params;
};

struct VectorScene {
  std::vector<VectorVertex> vertices;
  std::vector<VectorDraw> draws;
  void clear() {
    vertices.clear();
    draws.clear();
  }
};

class VectorRenderer {
 public:
  static constexpr u32 MaxVertices = 1u << 21;
  static constexpr u32 MaxTextures = 128;

  // compositePass is the render pass the composite is recorded in (the world
  // pass).
  VectorRenderer(vk::Context& context, VkRenderPass compositePass,
                 u32 framesInFlight);
  ~VectorRenderer();
  VectorRenderer(const VectorRenderer&) = delete;
  VectorRenderer& operator=(const VectorRenderer&) = delete;

  void resize(VkExtent2D extent);
  // RGBA8 gradient ramps, 256 texels per row.
  void setRamps(const std::vector<u8>& rgba, u32 rows);
  // A movie image in a texture slot (BC blocks of mip 0; DXGI format 71 BC1, 77
  // BC3, 98 BC7).
  void setTexture(u32 slot, u32 format, u32 width, u32 height,
                  const std::vector<u8>& blocks);
  // Records the HUD pass (outside any render pass). Returns false when there
  // was nothing to draw.
  bool record(VkCommandBuffer commands, u32 frame, const VectorScene& scene);
  // Records the composite inside the world pass.
  void composite(VkCommandBuffer commands);
  VkSampleCountFlagBits samples() const { return sampleCount; }

 private:
  VkPipeline pipeline(bool color, bool blend, VkStencilOp pass,
                      VkStencilOp fail, VkCompareOp compare, const void* vs,
                      size_t vsSize, const void* ps, size_t psSize,
                      VkRenderPass pass_, VkSampleCountFlagBits samples,
                      bool vertexInput);
  void writeDescriptors();
  void uploadImage(vk::Image& image, u32 width, u32 height,
                   const std::vector<u8>& bytes);
  void releaseTargets();

  vk::Context& context;
  VkFormat stencilFormat = VK_FORMAT_UNDEFINED;
  VkImageAspectFlags stencilAspect = 0;
  VkSampleCountFlagBits sampleCount = VK_SAMPLE_COUNT_1_BIT;
  VkRenderPass renderPass = VK_NULL_HANDLE;
  VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
  VkPipelineLayout layout = VK_NULL_HANDLE;
  VkPipeline stencilParity = VK_NULL_HANDLE, coverFill = VK_NULL_HANDLE,
             stroke = VK_NULL_HANDLE;
  VkPipeline maskCover = VK_NULL_HANDLE, clearBits = VK_NULL_HANDLE,
             compositePipeline = VK_NULL_HANDLE;
  VkDescriptorPool pool = VK_NULL_HANDLE;
  VkDescriptorSet descriptors = VK_NULL_HANDLE;
  VkSampler sampler = VK_NULL_HANDLE;
  vk::Image ramps, colorMsaa, stencil, resolved, white;
  std::vector<vk::Image> textures = std::vector<vk::Image>(MaxTextures);
  VkFramebuffer framebuffer = VK_NULL_HANDLE;
  VkExtent2D extent{};
  std::vector<vk::Buffer> buffers;
  bool drawn = false;
};

}  // namespace rage9re

#endif  // RAGE9RE_GFX_VECTOR_RENDERER_H_

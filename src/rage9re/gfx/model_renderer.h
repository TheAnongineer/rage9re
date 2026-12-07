// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// World models: the map's drawables as instanced meshes in the world pass.
// Format decoders turn each package drawable into a ModelMesh (positions,
// normals, UVs and colours in one layout) and its textures into GPU images;
// each frame the game passes the visible instances with their object-to-world
// matrices. Drawn after the terrain, with the same lighting and fog. Geometry
// lives in shared 64 MiB buffers and images in 128 MiB memory blocks, so
// thousands of models need only a few device allocations.
#ifndef RAGE9RE_GFX_MODEL_RENDERER_H_
#define RAGE9RE_GFX_MODEL_RENDERER_H_
#include "rage9re/gfx/vulkan.h"

namespace rage9re {

struct ModelVertex {
  float position[3];
  float normal[3];
  float uv[2];
  u32 color =
      0xFFFFFFFFu;  // RGBA8, multiplies the albedo (vertex colour / tint)
};
static_assert(sizeof(ModelVertex) == 36, "ModelVertex must match Model.hlsl");

struct ModelPart {
  u32 firstIndex = 0, indexCount = 0;
  int texture = -1;       // from addTexture; -1 draws white
  float alphaCutoff = 0;  // > 0: cut-out parts (foliage, fences)
  float tint[3] = {1, 1, 1};
};

struct ModelMesh {
  std::vector<ModelVertex> vertices;
  std::vector<u32> indices;
  std::vector<ModelPart> parts;
};

struct ModelInstance {
  u32 model = 0;
  float rows[12] = {
      1, 0, 0, 0, 0, 1,
      0, 0, 0, 0, 1, 0};  // object-to-world: three rows of a 3 x 4 matrix
};

class ModelRenderer {
 public:
  ModelRenderer(vk::Context& context, VkRenderPass renderPass,
                VkDescriptorSetLayout frameLayout, u32 framesInFlight);
  ~ModelRenderer();
  ModelRenderer(const ModelRenderer&) = delete;
  ModelRenderer& operator=(const ModelRenderer&) = delete;

  // A texture from block-compressed or 32-bit data, mips largest first, packed
  // one after another. DXGI formats: 28/29 RGBA8, 87/91 BGRA8, 71/72 BC1, 74/75
  // BC2, 77/78 BC3, 80 BC4, 83 BC5, 98/99 BC7. sRGB variants are sampled as
  // UNORM: Model.hlsl linearises albedo itself. Returns its handle, or -1 when
  // the format is not supported.
  int addTexture(u32 format, u32 width, u32 height, u32 mips,
                 const std::vector<u8>& data);
  // Uploads a mesh; returns its model id (-1 for an empty mesh).
  int addModel(const ModelMesh& mesh);
  size_t modelCount() const { return models.size(); }
  size_t textureCount() const { return textures.size(); }
  u64 geometryBytes() const { return geometryUsed; }
  u64 textureBytes() const { return imageUsed; }
  // Records the instances' draws (inside the world render pass; viewport and
  // scissor set).
  void record(VkCommandBuffer commands, VkDescriptorSet frameSet, u32 frame,
              const std::vector<ModelInstance>& instances);

 private:
  struct Texture {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
  };
  struct Model {
    u32 arena = 0;
    VkDeviceSize vertexOffset = 0, indexOffset = 0;
    std::vector<ModelPart> parts;
  };
  struct Arena {
    vk::Buffer buffer;
    VkDeviceSize used = 0;
  };
  struct MemoryBlock {
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize size = 0, used = 0;
    u32 type = 0;
  };
  VkDescriptorSet allocateSet();
  void* stage(VkDeviceSize bytes);

  vk::Context& context;
  VkDescriptorSetLayout textureLayout = VK_NULL_HANDLE;
  VkPipelineLayout layout = VK_NULL_HANDLE;
  VkPipeline pipeline = VK_NULL_HANDLE;
  VkSampler sampler = VK_NULL_HANDLE;
  std::vector<VkDescriptorPool> pools;
  u32 setsInPool = 0;
  std::vector<Texture> textures;  // [0] is white
  std::vector<Model> models;
  std::vector<Arena> arenas;
  std::vector<MemoryBlock> imageMemory;
  vk::Buffer staging;
  u64 geometryUsed = 0, imageUsed = 0;
  std::vector<vk::Buffer> instanceBuffers;  // per frame in flight, host visible
};

}  // namespace rage9re

#endif  // RAGE9RE_GFX_MODEL_RENDERER_H_

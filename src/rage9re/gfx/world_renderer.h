// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The world pass on Vulkan: sky, terrain from the level heightmap and the sea,
// lit by the timecycle. The game layer owns the frame loop and passes a
// WorldFrame each frame; everything is in RAGE world space (metres, z up, y
// north).
#ifndef RAGE9RE_GFX_WORLD_RENDERER_H_
#define RAGE9RE_GFX_WORLD_RENDERER_H_
#include "rage9re/gfx/blur_renderer.h"
#include "rage9re/gfx/model_renderer.h"
#include "rage9re/gfx/text_overlay.h"
#include "rage9re/gfx/vector_renderer.h"
#include "rage9re/gfx/vulkan.h"

namespace rage9re {

struct WorldTerrain {
  int columns = 0, rows = 0;
  float minX = 0, minY = 0, cellWidth = 0, cellHeight = 0;
  const float* heights = nullptr;  // row-major from the south-west corner
  const float* shore = nullptr;    // 0-1 per cell: beach next to water
  const float* urban = nullptr;    // 0-1 per cell: built-up
};

struct WorldFrame {
  float camera[3]{};
  float yaw = 0, pitch = 0,
        fovY = 0.9f;  // radians; yaw 0 faces +y, positive yaw turns east
  float lightDirection[3]{0, 0, 1};  // towards the sun or moon
  float sunDisc = 0;
  float lightColor[3]{};
  float ambient[3]{};
  float zenith[3]{};
  float horizon[3]{};
  float sea[3]{};
  float fogDensity = 0;  // per metre
  float exposure = 1;
};

// BGRA pixels of one presented frame, top row first.
struct Capture {
  u32 width = 0, height = 0;
  std::vector<u8> bgra;
};

class WorldRenderer {
 public:
  WorldRenderer(HWND window, const WorldTerrain& terrain, bool validation);
  ~WorldRenderer();
  WorldRenderer(const WorldRenderer&) = delete;
  WorldRenderer& operator=(const WorldRenderer&) = delete;

  // Draws and presents one frame, with the HUD overlay on top when given; false
  // when the window has no area (minimised). blurs: screen rectangles where the
  // HUD shows the background blurred (HUD_EFFECT_BACKGROUND_BLUR).
  bool draw(const WorldFrame& frame, Capture* capture = nullptr,
            const std::vector<OverlayVertex>* hud = nullptr,
            const VectorScene* vectors = nullptr,
            const std::vector<BlurRect>* blurs = nullptr);
  // Scaleform gradient ramps for the vector layer (RGBA8, 256 texels per row).
  void setRamps(std::vector<u8> rgba, u32 rows);
  void setVectorTexture(u32 slot, u32 format, u32 width, u32 height,
                        const std::vector<u8>& blocks) {
    if (vector) vector->setTexture(slot, format, width, height, blocks);
  }
  // The movie viewer hides the world and clears to a flat colour instead.
  void setWorldVisible(bool visible, float red = 0.22f, float green = 0.23f,
                       float blue = 0.25f);
  // The HUD font atlas (R8 coverage); kept until the overlay pipeline exists.
  void setOverlayAtlas(u32 width, u32 height, std::vector<u8> alpha);
  void resized() { stale = true; }
  // The world's models: meshes and textures are added through it (null while
  // the window has no area yet); the instances to draw are set each frame.
  ModelRenderer* models();
  void setModelInstances(std::vector<ModelInstance> instances) {
    modelInstances = std::move(instances);
  }
  // The coarse heightmap terrain (debugging the placed world: --no-terrain,
  // F4).
  void setTerrainVisible(bool visible) { terrainVisible = visible; }
  bool isTerrainVisible() const { return terrainVisible; }
  const std::string& gpuName() const { return context->gpuName; }
  u32 apiVersion() const { return context->apiVersion; }

 private:
  static constexpr u32 FramesInFlight = 2;
  struct FrameResources {
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkFence done = VK_NULL_HANDLE;
    VkSemaphore acquired = VK_NULL_HANDLE;
    vk::Buffer constants;
    VkDescriptorSet descriptors = VK_NULL_HANDLE;
  };

  void createPipelines();
  void createGeometry(const WorldTerrain& terrain);
  bool rebuildTargets();
  void releaseTargets();

  HWND window;
  std::unique_ptr<vk::Context> context;
  std::unique_ptr<vk::Swapchain> swapchain;
  VkRenderPass renderPass = VK_NULL_HANDLE;
  VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
  VkPipelineLayout layout = VK_NULL_HANDLE;
  VkPipeline skyPipeline = VK_NULL_HANDLE, surfacePipeline = VK_NULL_HANDLE;
  VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
  VkCommandPool commandPool = VK_NULL_HANDLE;
  vk::Image depth;
  std::vector<VkFramebuffer> framebuffers;
  std::vector<VkSemaphore> rendered;  // one per swapchain image
  FrameResources frames[FramesInFlight];
  u32 frameIndex = 0;
  vk::Buffer vertices, indices;
  std::unique_ptr<TextOverlay> overlay;
  std::unique_ptr<VectorRenderer> vector;
  std::unique_ptr<BlurRenderer> blurRenderer;
  std::unique_ptr<ModelRenderer> modelRenderer;
  std::vector<ModelInstance> modelInstances;
  std::vector<u8> pendingRamps;
  u32 pendingRampRows = 0;
  bool worldVisible = true;
  bool terrainVisible = true;
  float clearColor[3] = {0, 0, 0};
  std::vector<u8> pendingAtlas;
  u32 pendingAtlasWidth = 0, pendingAtlasHeight = 0;
  u32 terrainIndexCount = 0, seaFirstIndex = 0, seaFirstVertex = 0;
  bool stale = true;
};

}  // namespace rage9re

#endif  // RAGE9RE_GFX_WORLD_RENDERER_H_

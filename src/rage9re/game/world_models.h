// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The placed world: streams the package's maps around the camera and draws
// their entities with the drawables and textures they name.
//   maps      WorldIndex finds the CMapData files whose streaming extents hold
//   the camera; a
//             worker parses their entities (archetype key, position, rotation,
//             scale, LOD).
//   models    an entity's archetype key is the content table's name_hash64 of
//   its drawable (or
//             fragment); workers decode it (Drawable) and its albedo textures
//             (TexturePools).
//   uploads   the main thread uploads finished models and textures within a
//   time budget. LOD       an entity draws within its LOD distance (its own,
//   else its archetype's default);
//             LOD parents draw beyond their children's distance.
//   LOD models  entities whose key has no drawable entry (the LOD and SLOD
//   levels) name a member
//             of a drawable dictionary by their archetype hash; workers decode
//             the member from a shared cache of inflated dictionaries.
// Not yet: decals, transparency, interiors.
#ifndef RAGE9RE_GAME_WORLD_MODELS_H_
#define RAGE9RE_GAME_WORLD_MODELS_H_
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>

#include "rage9re/gfx/model_renderer.h"
#include "rage9re/rage/drawable.h"
#include "rage9re/rage/texture_pools.h"
#include "rage9re/rage/world_index.h"

namespace rage9re {

struct WorldModelsStats {
  size_t maps = 0, placements = 0, models = 0, textures = 0, visible = 0,
         queued = 0, failedModels = 0;
  bool indexing = false;
  float indexProgress = 0;
};

class WorldModels {
 public:
  WorldModels(const ContentTable& table, const TexturePools& pools,
              ModelRenderer& renderer);
  ~WorldModels();
  WorldModels(const WorldModels&) = delete;
  WorldModels& operator=(const WorldModels&) = delete;

  // Integrates finished work, streams around the camera and returns the visible
  // instances.
  void update(const float camera[3], std::vector<ModelInstance>& visible);
  // True while the index is being built or maps, models or textures are still
  // on their way.
  bool busy() const;
  WorldModelsStats stats() const;

 private:
  struct Placement {
    float rows[12];
    float position[3];
    float lodDistance = 150, childLodDistance = 0;
    u32 slot = 0;
    u8 lodLevel = 0;
  };
  struct LoadedMap {
    u32 record = 0;
    std::vector<Placement> placements;
  };
  enum class SlotState : u8 { Unrequested, Queued, Ready, Failed };
  struct Slot {
    u64 key = 0;
    SlotState state = SlotState::Unrequested;
    int model = -1;
    float extent = 0;         // largest bounds dimension (diagnostics)
    bool dictionary = false;  // key = dictionary entry << 16 | member index
  };
  struct Job {
    float priority = 0;
    bool map = false;
    u32 id = 0;  // map record or slot
    u64 key =
        0;  // model key: name_hash64, or dictionary entry << 16 | member index
    bool dictionary = false;
    bool operator<(const Job& o) const {
      return priority > o.priority;
    }  // nearest first
  };
  struct DecodedTexture {
    int vid = 0;
    bool ok = false;
    PoolTexture texture;
  };
  struct DecodedModel {
    u32 slot = 0;
    bool ok = false;
    ModelMesh mesh;
    std::vector<int> partTextures;  // virtual texture ids, -1 none
    float extent = 0;
  };
  struct DecodedMap {
    u32 record = 0;
    std::vector<Placement> placements;  // slot holds nothing yet; keys in keys
    std::vector<u64> keys;
    std::vector<u8>
        dictionary;  // per placement: the key names a dictionary member
  };

  void work();
  void decodeMap(const Job& job);
  void decodeModel(const Job& job);
  int textureFor(u64 key);
  struct Dictionary {
    std::vector<u8> system, graphics;
    std::vector<DrawableDictionaryMember> members;
    size_t bytes() const { return system.size() + graphics.size(); }
  };
  // An inflated drawable dictionary (by content entry), from the cache or read
  // now.
  std::shared_ptr<const Dictionary> dictionaryAt(u32 entry);
  void enqueue(const Job& job);
  void integrate(double budgetSeconds);

  const ContentTable& table;
  const TexturePools& pools;
  ModelRenderer& renderer;

  // Index (built in the background when not cached).
  std::unique_ptr<WorldIndex> index;
  std::thread indexThread;
  std::atomic<bool> indexReady{false}, stop{false};
  std::atomic<float> indexProgress{0};

  // Work queue.
  mutable std::mutex queueLock;
  std::condition_variable queueSignal;
  std::vector<Job> queue;  // heap
  std::vector<std::thread> workers;
  std::atomic<int> working{0};

  // Results.
  mutable std::mutex resultLock;
  std::deque<DecodedTexture> textureResults;
  std::deque<DecodedModel> modelResults;
  std::deque<DecodedMap> mapResults;
  std::atomic<size_t> backlog{0};
  // Why parts draw untextured: no colour texture among the shader's parameters,
  // a key the pools lack, or a texture the pools hold but cannot give (BCPack
  // chunks, other formats).
  std::atomic<size_t> shadersWithout{0}, texturesMissing{0},
      texturesUnreadable{0}, texturesLoaded{0};

  // Inflated dictionaries (shared by workers), least recently used dropped
  // first.
  std::mutex dictionaryLock;
  std::vector<std::pair<u32, std::shared_ptr<const Dictionary>>> dictionaries;
  size_t dictionaryBytes = 0;

  // Texture virtual ids (shared by workers).
  std::mutex textureLock;
  std::unordered_map<u64, int> textureIds;
  int nextTexture = 0;

  // Main thread state.
  std::vector<int>
      textureReal;  // virtual id -> renderer texture, -2 pending, -1 failed
  std::vector<DecodedModel> waiting;  // models whose textures are still loading
  std::vector<Slot> slots;
  std::unordered_map<u64, u32> slotOf, dictionarySlotOf;
  std::vector<LoadedMap> loaded;
  std::vector<u8> mapState;  // per index record: 0 none, 1 queued, 2 loaded
  double lastStream = -1;
  size_t visibleCount = 0, failedModels = 0;
  bool loggedReady = false, loggedFull = false;
};

}  // namespace rage9re

#endif  // RAGE9RE_GAME_WORLD_MODELS_H_

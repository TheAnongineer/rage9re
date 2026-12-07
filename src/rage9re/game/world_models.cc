// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/game/world_models.h"

#include <cmath>

#include "rage9re/rage/drawable.h"
#include "rage9re/rage/map_data.h"

namespace rage9re {

namespace {
const float DefaultLodDistance = 150;
const size_t BacklogLimit = 96;  // decoded results waiting for upload
const u64 TextureBudget = 1536ull << 20, GeometryBudget = 1536ull << 20;
const u32 TextureMaxSize = 1024;
const size_t DictionaryCacheBytes = 256u << 20;

double Now() {
  static LARGE_INTEGER frequency = [] {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return f;
  }();
  LARGE_INTEGER t;
  QueryPerformanceCounter(&t);
  return double(t.QuadPart) / double(frequency.QuadPart);
}

bool Inside(const float* min, const float* max, const float* p, float margin) {
  for (int i = 0; i < 3; ++i)
    if (p[i] < min[i] - margin || p[i] > max[i] + margin) return false;
  return true;
}

float Distance(const float* a, const float* b) {
  float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
  return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Object-to-world rows from a unit quaternion (x, y, z, w), XY and Z scale and
// a position.
void Rows(const MapEntity& e, float* rows) {
  float x = e.rotation[0], y = e.rotation[1], z = e.rotation[2],
        w = e.rotation[3];
  float r[3][3] = {
      {1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)},
      {2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)},
      {2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)}};
  for (int i = 0; i < 3; ++i) {
    rows[i * 4 + 0] = r[i][0] * e.scaleXY;
    rows[i * 4 + 1] = r[i][1] * e.scaleXY;
    rows[i * 4 + 2] = r[i][2] * e.scaleZ;
    rows[i * 4 + 3] = e.position[i];
  }
}

bool IsSrgb(u32 dxgi) {
  return dxgi == 29 || dxgi == 72 || dxgi == 75 || dxgi == 78 || dxgi == 91 ||
         dxgi == 99;
}
bool IsColourFormat(u32 dxgi) {
  switch (dxgi) {
    case 28:
    case 29:
    case 87:
    case 91:
    case 71:
    case 72:
    case 74:
    case 75:
    case 77:
    case 78:
    case 98:
    case 99:
      return true;
    default:
      return false;  // BC4/BC5 (masks, normal maps), A8, float formats
  }
}
}  // namespace

WorldModels::WorldModels(const ContentTable& table, const TexturePools& pools,
                         ModelRenderer& renderer)
    : table(table), pools(pools), renderer(renderer) {
  index = WorldIndex::Load(table);
  if (index) {
    indexReady = true;
    Log("World index: %zu placement maps, %zu archetypes (cached).",
        index->maps.size(), index->archetypes.size());
  } else {
    Log("World index: not cached yet; reading levels.rpf's maps in the "
        "background (one time).");
    indexThread = std::thread([this]() {
      SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
      double start = Now();
      int lastTenth = -1;
      std::unique_ptr<WorldIndex> built = WorldIndex::Build(
          this->table,
          [&](float f) {
            indexProgress = f;
            int tenth = int(f * 10);
            if (tenth != lastTenth) {
              lastTenth = tenth;
              Log("World index: %d%%", int(f * 100));
            }
          },
          &stop);
      if (built) {
        Log("World index: %zu placement maps, %zu archetypes in %.0f s.",
            built->maps.size(), built->archetypes.size(), Now() - start);
        index = std::move(built);
        indexReady = true;
      }
    });
  }
  unsigned count =
      std::max(2u, std::min(3u, std::thread::hardware_concurrency() / 2));
  for (unsigned i = 0; i < count; ++i)
    workers.emplace_back([this]() { work(); });
}

WorldModels::~WorldModels() {
  stop = true;
  queueSignal.notify_all();
  for (std::thread& t : workers) t.join();
  if (indexThread.joinable()) indexThread.join();
}

void WorldModels::enqueue(const Job& job) {
  {
    std::lock_guard<std::mutex> lock(queueLock);
    queue.push_back(job);
    std::push_heap(queue.begin(), queue.end());
  }
  queueSignal.notify_one();
}

void WorldModels::work() {
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
  for (;;) {
    Job job;
    {
      std::unique_lock<std::mutex> lock(queueLock);
      queueSignal.wait(lock, [&] {
        return stop || (!queue.empty() && backlog < BacklogLimit);
      });
      if (stop) return;
      std::pop_heap(queue.begin(), queue.end());
      job = queue.back();
      queue.pop_back();
      ++working;
    }
    try {
      if (job.map)
        decodeMap(job);
      else
        decodeModel(job);
    } catch (const std::exception& error) {
      Log("World models: %s", error.what());
      if (!job.map) {
        DecodedModel failed;
        failed.slot = job.id;
        std::lock_guard<std::mutex> lock(resultLock);
        modelResults.push_back(std::move(failed));
        ++backlog;
      }
    }
    --working;
  }
}

void WorldModels::decodeMap(const Job& job) {
  const WorldMapRecord& record = index->maps[job.id];
  DecodedMap out;
  out.record = job.id;
  std::vector<u8> system, graphics;
  MapFile map;
  if (table.readResource(table.entries()[record.entry], system, graphics) &&
      MapFile::Parse(system, map)) {
    for (const MapEntity& e : map.entities) {
      if (!e.key) continue;
      u64 key = e.key;
      bool dictionary = false;
      if (!table.find(key, ContentExtension::Drawable) &&
          !table.find(key, ContentExtension::Fragment)) {
        // LOD models live in drawable dictionaries under the archetype's name
        // hash.
        const WorldDictionaryMember* member = index->member(e.archetype);
        if (!member) continue;
        key = (u64(member->entry) << 16) | (member->index & 0xFFFF);
        dictionary = true;
      }
      Placement p;
      Rows(e, p.rows);
      memcpy(p.position, e.position, 12);
      float lod = e.lodDistance;
      if (!(lod > 0)) {
        const WorldArchetypeRecord* a = index->archetype(e.archetype);
        lod = a && a->lodDistance > 0 ? a->lodDistance : DefaultLodDistance;
      }
      p.lodDistance = lod;
      p.childLodDistance = e.childLodDistance > 0 ? e.childLodDistance : 0;
      p.lodLevel = e.lodLevel;
      out.placements.push_back(p);
      out.keys.push_back(key);
      out.dictionary.push_back(dictionary);
    }
  }
  std::lock_guard<std::mutex> lock(resultLock);
  mapResults.push_back(std::move(out));
  ++backlog;
}

int WorldModels::textureFor(u64 key) {
  {
    std::lock_guard<std::mutex> lock(textureLock);
    auto found = textureIds.find(key);
    if (found != textureIds.end()) return found->second;
    int vid = nextTexture++;
    textureIds[key] = vid;
    // This thread loads it; later users only take the id.
    DecodedTexture result;
    result.vid = vid;
    textureLock.unlock();
    result.ok = pools.load(key, TextureMaxSize, result.texture) &&
                IsColourFormat(result.texture.dxgi);
    if (!result.ok) result.texture = PoolTexture();
    ++(result.ok ? texturesLoaded : texturesUnreadable);
    {
      std::lock_guard<std::mutex> results(resultLock);
      textureResults.push_back(std::move(result));
      ++backlog;
    }
    textureLock.lock();
    return vid;
  }
}

std::shared_ptr<const WorldModels::Dictionary> WorldModels::dictionaryAt(
    u32 entry) {
  {
    std::lock_guard<std::mutex> lock(dictionaryLock);
    for (size_t i = 0; i < dictionaries.size(); ++i)
      if (dictionaries[i].first == entry) {
        auto found = dictionaries[i];
        dictionaries.erase(dictionaries.begin() + std::ptrdiff_t(i));
        dictionaries.push_back(found);  // most recently used last
        return found.second;
      }
  }
  if (entry >= table.entries().size()) return nullptr;
  auto dictionary = std::make_shared<Dictionary>();
  if (!table.readResource(table.entries()[entry], dictionary->system,
                          dictionary->graphics))
    return nullptr;
  dictionary->members = DrawableDictionaryMembers(dictionary->system);
  std::lock_guard<std::mutex> lock(dictionaryLock);
  for (const auto& d : dictionaries)
    if (d.first == entry) return d.second;  // another worker read it meanwhile
  dictionaries.push_back({entry, dictionary});
  dictionaryBytes += dictionary->bytes();
  while (dictionaryBytes > DictionaryCacheBytes && dictionaries.size() > 1) {
    dictionaryBytes -= dictionaries.front().second->bytes();
    dictionaries.erase(dictionaries.begin());
  }
  return dictionary;
}

void WorldModels::decodeModel(const Job& job) {
  DecodedModel out;
  out.slot = job.id;
  Drawable drawable;
  bool decoded = false;
  if (job.dictionary) {
    std::shared_ptr<const Dictionary> dictionary =
        dictionaryAt(u32((job.key >> 16) & 0xFFFFFFFFull));
    size_t member = size_t(job.key & 0xFFFF);
    decoded = dictionary && member < dictionary->members.size() &&
              Drawable::DecodeAt(dictionary->system, dictionary->graphics,
                                 dictionary->members[member].base, drawable);
  } else {
    const ContentEntry* entry = table.find(job.key, ContentExtension::Drawable);
    if (!entry) entry = table.find(job.key, ContentExtension::Fragment);
    std::vector<u8> system, graphics;
    decoded = entry && table.readResource(*entry, system, graphics) &&
              Drawable::Decode(system, graphics, drawable);
  }
  if (decoded) {
    std::vector<int> shaderTexture(drawable.shaders.size(), -2);
    for (const DrawableGeometry& g : drawable.geometries) {
      const DrawableShader* shader = g.shader < drawable.shaders.size()
                                         ? &drawable.shaders[g.shader]
                                         : nullptr;
      u8 pass = shader ? shader->pass : 0;
      if (pass == 4) continue;  // decals need depth bias and blending
      int vid = -1;
      if (shader) {
        int& cached = shaderTexture[g.shader];
        if (cached == -2) {
          u64 pick = 0;
          u32 w, h, dxgi;
          for (const auto& t : shader->textures)
            if ((t.first == ShaderParameter::DiffuseTex ||
                 t.first == ShaderParameter::DiffuseTexAlternative) &&
                pools.describe(t.second, w, h, dxgi) && IsColourFormat(dxgi)) {
              pick = t.second;
              break;
            }
          if (!pick)
            for (const auto& t : shader->textures)
              if (t.first == ShaderParameter::EmissiveTex &&
                  pools.describe(t.second, w, h, dxgi) &&
                  IsColourFormat(dxgi)) {
                pick = t.second;
                break;
              }
          if (!pick)
            for (const auto& t : shader->textures)
              if (t.first != ShaderParameter::DirtDiffuseTex &&
                  t.first != ShaderParameter::TintPaletteTex &&
                  pools.describe(t.second, w, h, dxgi) && IsSrgb(dxgi) &&
                  w >= 16 && h >= 16) {
                pick = t.second;
                break;
              }
          if (!pick) {
            bool known = false;
            for (const auto& t : shader->textures)
              known |= pools.describe(t.second, w, h, dxgi);
            ++(shader->textures.empty() || known ? shadersWithout
                                                 : texturesMissing);
          }
          cached = pick ? textureFor(pick) : -1;
        }
        vid = cached;
      }
      ModelPart part;
      part.firstIndex = u32(out.mesh.indices.size());
      part.indexCount = u32(g.indices.size());
      part.alphaCutoff = pass == 8 ? 0.5f : pass == 2 ? 0.3f : 0.0f;
      if (vid < 0) part.tint[0] = part.tint[1] = part.tint[2] = 0.62f;
      u32 base = u32(out.mesh.vertices.size());
      for (const DrawableVertex& v : g.vertices) {
        ModelVertex m;
        memcpy(m.position, v.position, 12);
        memcpy(m.normal, v.normal, 12);
        memcpy(m.uv, v.uv, 8);
        m.color = 0xFFFFFFFFu;
        out.mesh.vertices.push_back(m);
      }
      for (u32 i : g.indices) out.mesh.indices.push_back(base + i);
      out.mesh.parts.push_back(part);
      out.partTextures.push_back(vid);
    }
    out.ok = !out.mesh.indices.empty();
    for (int a = 0; a < 3; ++a)
      out.extent =
          std::max(out.extent, drawable.boundsMax[a] - drawable.boundsMin[a]);
  }
  std::lock_guard<std::mutex> lock(resultLock);
  modelResults.push_back(std::move(out));
  ++backlog;
}

void WorldModels::integrate(double budgetSeconds) {
  double deadline = Now() + budgetSeconds;
  // Maps first (cheap), then textures, then models whose textures are all
  // settled.
  for (;;) {
    DecodedMap map;
    {
      std::lock_guard<std::mutex> lock(resultLock);
      if (mapResults.empty()) break;
      map = std::move(mapResults.front());
      mapResults.pop_front();
      --backlog;
    }
    if (mapState[map.record] != 1) continue;  // unloaded meanwhile
    LoadedMap m;
    m.record = map.record;
    m.placements = std::move(map.placements);
    for (size_t i = 0; i < m.placements.size(); ++i) {
      std::unordered_map<u64, u32>& lookup =
          map.dictionary[i] ? dictionarySlotOf : slotOf;
      auto found = lookup.find(map.keys[i]);
      if (found == lookup.end()) {
        found = lookup.emplace(map.keys[i], u32(slots.size())).first;
        Slot s;
        s.key = map.keys[i];
        s.dictionary = map.dictionary[i] != 0;
        slots.push_back(s);
      }
      m.placements[i].slot = found->second;
    }
    mapState[map.record] = 2;
    loaded.push_back(std::move(m));
  }
  while (Now() < deadline) {
    DecodedTexture t;
    {
      std::lock_guard<std::mutex> lock(resultLock);
      if (textureResults.empty()) break;
      t = std::move(textureResults.front());
      textureResults.pop_front();
      --backlog;
    }
    if (textureReal.size() <= size_t(t.vid))
      textureReal.resize(size_t(t.vid) + 1, -2);
    int id = -1;
    if (t.ok && renderer.textureBytes() < TextureBudget)
      id =
          renderer.addTexture(t.texture.dxgi, t.texture.width, t.texture.height,
                              t.texture.levels, t.texture.data);
    textureReal[t.vid] = id;
  }
  queueSignal.notify_all();
  auto settled = [&](const DecodedModel& m) {
    for (int vid : m.partTextures)
      if (vid >= 0 &&
          (size_t(vid) >= textureReal.size() || textureReal[vid] == -2))
        return false;
    return true;
  };
  auto upload = [&](DecodedModel& m) {
    Slot& slot = slots[m.slot];
    if (!m.ok || renderer.geometryBytes() >= GeometryBudget) {
      slot.state = SlotState::Failed;
      if (!m.ok) {
        ++failedModels;
        static const bool debugWorld =
            GetEnvironmentVariableA("GAME_REWRITE_DEBUG_WORLD", nullptr, 0) > 0;
        if (debugWorld && failedModels <= 12)
          Log("  failed model: key %016llX", (unsigned long long)slot.key);
      } else if (!loggedFull) {
        Log("World models: geometry budget reached; further models are "
            "skipped.");
        loggedFull = true;
      }
      return;
    }
    for (size_t i = 0; i < m.mesh.parts.size(); ++i) {
      int vid = m.partTextures[i];
      m.mesh.parts[i].texture = vid >= 0 ? textureReal[vid] : -1;
      if (vid >= 0 && textureReal[vid] < 0)
        m.mesh.parts[i].tint[0] = m.mesh.parts[i].tint[1] =
            m.mesh.parts[i].tint[2] = 0.62f;
    }
    int id = renderer.addModel(m.mesh);
    slot.model = id;
    slot.extent = m.extent;
    slot.state = id >= 0 ? SlotState::Ready : SlotState::Failed;
  };
  for (size_t i = 0; i < waiting.size() && Now() < deadline;) {
    if (settled(waiting[i])) {
      upload(waiting[i]);
      waiting.erase(waiting.begin() + std::ptrdiff_t(i));
    } else
      ++i;
  }
  while (Now() < deadline) {
    DecodedModel m;
    {
      std::lock_guard<std::mutex> lock(resultLock);
      if (modelResults.empty()) break;
      m = std::move(modelResults.front());
      modelResults.pop_front();
      --backlog;
    }
    if (settled(m))
      upload(m);
    else
      waiting.push_back(std::move(m));
  }
  queueSignal.notify_all();
}

void WorldModels::update(const float camera[3],
                         std::vector<ModelInstance>& visible) {
  visible.clear();
  if (!indexReady) return;
  if (mapState.empty()) mapState.assign(index->maps.size(), 0);
  integrate(0.008);

  double now = Now();
  if (lastStream < 0 || now - lastStream > 0.25) {
    lastStream = now;
    // Load the maps whose streaming extents hold the camera; drop the ones well
    // outside.
    for (size_t i = 0; i < index->maps.size(); ++i) {
      const WorldMapRecord& m = index->maps[i];
      if (mapState[i] == 0 &&
          Inside(m.streamingMin, m.streamingMax, camera, 25)) {
        mapState[i] = 1;
        Job job;
        job.map = true;
        job.id = u32(i);
        float centre[3] = {(m.entitiesMin[0] + m.entitiesMax[0]) / 2,
                           (m.entitiesMin[1] + m.entitiesMax[1]) / 2,
                           (m.entitiesMin[2] + m.entitiesMax[2]) / 2};
        job.priority = Distance(centre, camera) * 0.25f;
        enqueue(job);
      }
    }
    for (size_t i = 0; i < loaded.size();) {
      const WorldMapRecord& m = index->maps[loaded[i].record];
      if (!Inside(m.streamingMin, m.streamingMax, camera, 150)) {
        mapState[loaded[i].record] = 0;
        loaded.erase(loaded.begin() + std::ptrdiff_t(i));
      } else
        ++i;
    }
    // Queued maps the camera has left are dropped when their results arrive.
    for (size_t i = 0; i < index->maps.size(); ++i)
      if (mapState[i] == 1 && !Inside(index->maps[i].streamingMin,
                                      index->maps[i].streamingMax, camera, 150))
        mapState[i] = 0;
  }

  for (const LoadedMap& m : loaded)
    for (const Placement& p : m.placements) {
      float d = Distance(p.position, camera);
      if (d >= p.lodDistance) continue;
      bool parent = p.lodLevel != 0 && p.lodLevel != 5;
      if (parent && p.childLodDistance > 0 && d < p.childLodDistance) continue;
      Slot& slot = slots[p.slot];
      if (slot.state == SlotState::Ready) {
        ModelInstance instance;
        instance.model = u32(slot.model);
        memcpy(instance.rows, p.rows, sizeof instance.rows);
        visible.push_back(instance);
      } else if (slot.state == SlotState::Unrequested) {
        slot.state = SlotState::Queued;
        Job job;
        job.id = p.slot;
        job.key = slot.key;
        job.dictionary = slot.dictionary;
        job.priority = d;
        enqueue(job);
      }
    }
  visibleCount = visible.size();
  // GAME_REWRITE_DEBUG_WORLD=1: once streaming settles, the largest visible
  // models and where they are.
  static const bool debugWorld =
      GetEnvironmentVariableA("GAME_REWRITE_DEBUG_WORLD", nullptr, 0) > 0;
  if (debugWorld && !loggedReady && !busy() && !loaded.empty()) {
    struct Shown {
      float extent, distance;
      const Placement* p;
    };
    std::vector<Shown> shown;
    for (const LoadedMap& m : loaded)
      for (const Placement& p : m.placements) {
        const Slot& s = slots[p.slot];
        float d = Distance(p.position, camera);
        if (s.state != SlotState::Ready || d >= p.lodDistance) continue;
        if (p.lodLevel != 0 && p.lodLevel != 5 && p.childLodDistance > 0 &&
            d < p.childLodDistance)
          continue;
        float scale = std::max(
            std::fabs(p.rows[0]) + std::fabs(p.rows[4]) + std::fabs(p.rows[8]),
            0.001f);
        shown.push_back({s.extent * scale, d, &p});
      }
    std::sort(shown.begin(), shown.end(), [](const Shown& a, const Shown& b) {
      return a.extent > b.extent;
    });
    for (size_t i = 0; i < shown.size() && i < 12; ++i) {
      const Placement& p = *shown[i].p;
      Log("  visible: key %016llX lod level %u, extent %.0f m, distance %.0f m "
          "(lod %.0f, child %.0f) at %.0f %.0f %.0f",
          (unsigned long long)slots[p.slot].key, p.lodLevel, shown[i].extent,
          shown[i].distance, p.lodDistance, p.childLodDistance, p.position[0],
          p.position[1], p.position[2]);
    }
  }
  if (!loggedReady && !busy() && !loaded.empty()) {
    loggedReady = true;
    WorldModelsStats s = stats();
    Log("World models: %zu maps, %zu placements, %zu models, %zu textures, %zu "
        "visible (%.0f MB geometry, %.0f MB textures).",
        s.maps, s.placements, s.models, s.textures, s.visible,
        double(renderer.geometryBytes()) / 1048576.0,
        double(renderer.textureBytes()) / 1048576.0);
    Log("World models: textures %zu loaded, %zu unreadable (BCPack or format); "
        "shaders without a colour texture %zu, with keys "
        "missing from the pools %zu; models that failed to decode %zu.",
        size_t(texturesLoaded), size_t(texturesUnreadable),
        size_t(shadersWithout), size_t(texturesMissing), failedModels);
  }
}

bool WorldModels::busy() const {
  if (!indexReady) return true;
  {
    std::lock_guard<std::mutex> lock(queueLock);
    if (!queue.empty()) return true;
  }
  if (working > 0 || backlog > 0 || !waiting.empty()) return true;
  for (u8 s : mapState)
    if (s == 1) return true;
  return false;
}

WorldModelsStats WorldModels::stats() const {
  WorldModelsStats s;
  s.indexing = !indexReady;
  s.indexProgress = indexProgress;
  s.maps = loaded.size();
  for (const LoadedMap& m : loaded) s.placements += m.placements.size();
  s.models = renderer.modelCount();
  s.textures = renderer.textureCount();
  s.visible = visibleCount;
  s.failedModels = failedModels;
  std::lock_guard<std::mutex> lock(queueLock);
  s.queued = queue.size();
  return s;
}

}  // namespace rage9re

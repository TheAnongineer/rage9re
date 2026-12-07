// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/world_index.h"

#include <fstream>
#include <mutex>
#include <thread>

#include "rage9re/rage/drawable.h"
#include "rage9re/rage/map_data.h"

namespace rage9re {

namespace {
const char Magic[8] = {'W', 'I', 'N', 'D', 'E', 'X', '0', '2'};
std::wstring CachePath() {
  return UserDataDirectory() + L"\\cache\\world_index.bin";
}
}  // namespace

const WorldArchetypeRecord* WorldIndex::archetype(u32 name) const {
  auto it = std::lower_bound(
      archetypes.begin(), archetypes.end(), name,
      [](const WorldArchetypeRecord& a, u32 n) { return a.name < n; });
  return it != archetypes.end() && it->name == name ? &*it : nullptr;
}

const WorldDictionaryMember* WorldIndex::member(u32 name) const {
  auto it = std::lower_bound(
      members.begin(), members.end(), name,
      [](const WorldDictionaryMember& m, u32 n) { return m.name < n; });
  return it != members.end() && it->name == name ? &*it : nullptr;
}

std::unique_ptr<WorldIndex> WorldIndex::Load(const ContentTable& table) {
  std::ifstream in(CachePath(), std::ios::binary);
  if (!in) return nullptr;
  char magic[8];
  u64 stamp = 0, counts[3] = {};
  in.read(magic, 8);
  in.read(reinterpret_cast<char*>(&stamp), 8);
  in.read(reinterpret_cast<char*>(counts), sizeof counts);
  if (!in || memcmp(magic, Magic, 8) != 0 || stamp != table.stamp() ||
      counts[0] > (1u << 24) || counts[1] > (1u << 24) ||
      counts[2] > (1u << 26))
    return nullptr;
  std::unique_ptr<WorldIndex> index(new WorldIndex());
  index->maps.resize(size_t(counts[0]));
  index->archetypes.resize(size_t(counts[1]));
  index->members.resize(size_t(counts[2]));
  in.read(reinterpret_cast<char*>(index->maps.data()),
          std::streamsize(index->maps.size() * sizeof(WorldMapRecord)));
  in.read(
      reinterpret_cast<char*>(index->archetypes.data()),
      std::streamsize(index->archetypes.size() * sizeof(WorldArchetypeRecord)));
  in.read(
      reinterpret_cast<char*>(index->members.data()),
      std::streamsize(index->members.size() * sizeof(WorldDictionaryMember)));
  if (!in) return nullptr;
  for (const WorldMapRecord& m : index->maps)
    if (m.entry >= table.entries().size()) return nullptr;
  for (const WorldDictionaryMember& m : index->members)
    if (m.entry >= table.entries().size()) return nullptr;
  return index;
}

void WorldIndex::save(const ContentTable& table) const {
  CreateDirectoryW((UserDataDirectory() + L"\\cache").c_str(), nullptr);
  std::wstring temporary = CachePath() + L".part";
  {
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    if (!out) return;
    u64 stamp = table.stamp(),
        counts[3] = {maps.size(), archetypes.size(), members.size()};
    out.write(Magic, 8);
    out.write(reinterpret_cast<const char*>(&stamp), 8);
    out.write(reinterpret_cast<const char*>(counts), sizeof counts);
    out.write(reinterpret_cast<const char*>(maps.data()),
              std::streamsize(maps.size() * sizeof(WorldMapRecord)));
    out.write(
        reinterpret_cast<const char*>(archetypes.data()),
        std::streamsize(archetypes.size() * sizeof(WorldArchetypeRecord)));
    out.write(reinterpret_cast<const char*>(members.data()),
              std::streamsize(members.size() * sizeof(WorldDictionaryMember)));
    if (!out) return;
  }
  MoveFileExW(temporary.c_str(), CachePath().c_str(),
              MOVEFILE_REPLACE_EXISTING);
}

std::unique_ptr<WorldIndex> WorldIndex::Build(
    const ContentTable& table, const std::function<void(float)>& progress,
    const std::atomic<bool>* cancel) {
  // The base world: levels.rpf's maps and map types, read in file order.
  int levels = -1;
  for (size_t i = 0; i < table.sources().size(); ++i)
    if (Lower(table.sources()[i]) == "levels.rpf") levels = int(i);
  if (levels < 0) return nullptr;
  std::vector<u32> work;
  for (size_t i = 0; i < table.entries().size(); ++i) {
    const ContentEntry& e = table.entries()[i];
    if (e.resource &&
        (e.extension == ContentExtension::MapData ||
         e.extension == ContentExtension::MapTypes ||
         e.extension == ContentExtension::DrawableDictionary) &&
        table.archives()[e.archive].source == u16(levels))
      work.push_back(u32(i));
  }
  std::sort(work.begin(), work.end(), [&](u32 a, u32 b) {
    return table.entries()[a].offset < table.entries()[b].offset;
  });
  std::unique_ptr<WorldIndex> index(new WorldIndex());
  std::mutex lock;
  std::atomic<size_t> next{0}, done{0};
  std::atomic<bool> failed{false};
  unsigned threads =
      std::max(2u, std::min(4u, std::thread::hardware_concurrency()));
  std::vector<std::thread> pool;
  for (unsigned t = 0; t < threads; ++t)
    pool.emplace_back([&]() {
      std::vector<u8> system, graphics;
      std::vector<WorldMapRecord> maps;
      std::vector<WorldArchetypeRecord> types;
      std::vector<WorldDictionaryMember> members;
      for (;;) {
        if (cancel && cancel->load()) break;
        size_t i = next++;
        if (i >= work.size()) break;
        const ContentEntry& e = table.entries()[work[i]];
        try {
          if (e.extension == ContentExtension::DrawableDictionary) {
            // Only the root and its name array are needed: read the start of
            // the system pages, more when the array lies further in.
            if (table.readSystemPrefix(e, 4096, system) &&
                system.size() >= 0x40) {
              u64 pointer = rage9re::Load<u64>(system.data() + 0x20);
              u16 count = rage9re::Load<u16>(system.data() + 0x28);
              size_t end = (pointer >> 28) == 5 ? size_t(pointer & 0x0FFFFFFF) +
                                                      size_t(count) * 4
                                                : 0;
              if (end > system.size() && end <= e.system)
                table.readSystemPrefix(e, end, system);
              std::vector<DrawableDictionaryMember> list =
                  DrawableDictionaryMembers(system);
              for (size_t m = 0; m < list.size(); ++m)
                members.push_back({list[m].name, work[i], u32(m)});
            }
          } else if (table.readResource(e, system, graphics)) {
            if (e.extension == ContentExtension::MapData) {
              MapFile map;
              if (MapFile::Parse(system, map) && !map.entities.empty()) {
                WorldMapRecord r;
                r.entry = work[i];
                r.name = map.name;
                r.entities = u32(map.entities.size());
                memcpy(r.streamingMin, map.streamingMin, 12);
                memcpy(r.streamingMax, map.streamingMax, 12);
                memcpy(r.entitiesMin, map.entitiesMin, 12);
                memcpy(r.entitiesMax, map.entitiesMax, 12);
                maps.push_back(r);
              }
            } else
              for (const MapArchetype& a : ParseMapTypes(system)) {
                WorldArchetypeRecord r;
                r.name = a.name;
                r.lodDistance = a.lodDistance;
                r.radius = a.sphereRadius;
                r.assetType = a.assetType;
                types.push_back(r);
              }
          }
        } catch (const std::exception&) {
          failed = true;
        }
        size_t d = ++done;
        if (progress && (d % 2048 == 0 || d == work.size())) {
          std::lock_guard<std::mutex> guard(lock);
          progress(float(d) / float(work.size()));
        }
      }
      std::lock_guard<std::mutex> guard(lock);
      index->maps.insert(index->maps.end(), maps.begin(), maps.end());
      index->archetypes.insert(index->archetypes.end(), types.begin(),
                               types.end());
      index->members.insert(index->members.end(), members.begin(),
                            members.end());
    });
  for (std::thread& t : pool) t.join();
  if (cancel && cancel->load()) return nullptr;
  std::sort(index->maps.begin(), index->maps.end(),
            [](const WorldMapRecord& a, const WorldMapRecord& b) {
              return a.entry < b.entry;
            });
  std::sort(index->archetypes.begin(), index->archetypes.end(),
            [](const WorldArchetypeRecord& a, const WorldArchetypeRecord& b) {
              return a.name < b.name;
            });
  index->archetypes.erase(
      std::unique(
          index->archetypes.begin(), index->archetypes.end(),
          [](const WorldArchetypeRecord& a, const WorldArchetypeRecord& b) {
            return a.name == b.name;
          }),
      index->archetypes.end());
  std::stable_sort(
      index->members.begin(), index->members.end(),
      [](const WorldDictionaryMember& a, const WorldDictionaryMember& b) {
        return a.name != b.name ? a.name < b.name : a.entry < b.entry;
      });
  if (failed) Log("World index: some resources could not be parsed.");
  index->save(table);
  return index;
}

}  // namespace rage9re

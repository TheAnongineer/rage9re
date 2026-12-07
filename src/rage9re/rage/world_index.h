// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The spatial index of the world's placement maps, the default LOD distances of
// its archetypes and the members of its drawable dictionaries, built once from
// the content table by reading every CMapData (extension 73), CMapTypes
// (extension 74) and drawable dictionary (extension 4) resource of levels.rpf,
// then cached in %LOCALAPPDATA%\rage9re\cache\world_index.bin. Streaming uses
// it to find the maps whose streaming extents contain the camera.
#ifndef RAGE9RE_RAGE_WORLD_INDEX_H_
#define RAGE9RE_RAGE_WORLD_INDEX_H_
#include <atomic>
#include <functional>

#include "rage9re/rage/content_table.h"

namespace rage9re {

struct WorldMapRecord {
  u32 entry = 0;  // index into ContentTable::entries()
  u32 name = 0, entities = 0;
  float streamingMin[3]{}, streamingMax[3]{};
  float entitiesMin[3]{}, entitiesMax[3]{};
};

struct WorldArchetypeRecord {
  u32 name = 0;
  float lodDistance = 0, radius = 0;
  u32 assetType = 0;
};

// A drawable inside a dictionary. LOD entities name such a member: their
// archetype hash is the member's name hash, and their archetype key has no
// drawable entry of its own.
struct WorldDictionaryMember {
  u32 name = 0;
  u32 entry = 0;  // the dictionary's index into ContentTable::entries()
  u32 index = 0;  // position in the dictionary
};

class WorldIndex {
 public:
  // The cached index, or null when there is none for this content table.
  static std::unique_ptr<WorldIndex> Load(const ContentTable& table);
  // Reads every map and map-types resource (several GB on a hard disk:
  // minutes). progress gets the fraction done; cancel stops it (returning
  // null). The result is saved to the cache.
  static std::unique_ptr<WorldIndex> Build(
      const ContentTable& table, const std::function<void(float)>& progress,
      const std::atomic<bool>* cancel);

  std::vector<WorldMapRecord> maps;
  std::vector<WorldArchetypeRecord> archetypes;  // sorted by name
  std::vector<WorldDictionaryMember> members;    // sorted by name
  const WorldArchetypeRecord* archetype(u32 name) const;
  const WorldDictionaryMember* member(u32 name) const;

 private:
  void save(const ContentTable& table) const;
};

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_WORLD_INDEX_H_

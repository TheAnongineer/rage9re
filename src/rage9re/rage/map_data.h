// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// World placement metadata. Maps (CMapData, extension 73) and map types
// (CMapTypes, extension 74) are self-describing 0x7a resources ("0DRPz" at
// +0x10): a struct table (32-byte records: name hash, signature, flags, member
// table, size, member count), 16-byte member records (name hash, offset, type,
// subtype, reference, extra) and an instance table of 16-byte blocks (struct
// hash, byte size, pointer) holding every instance of one struct. Pointers are
// 0x50000000 | offset. Names are the case-sensitive joaat of the engine's class
// and member names; fields are found through the resource's own member table,
// so layout changes between files are tolerated. Format facts from the Leonida
// world notes and PercyStar's meta7a reader.
#ifndef RAGE9RE_RAGE_MAP_DATA_H_
#define RAGE9RE_RAGE_MAP_DATA_H_
#include "rage9re/core/common.h"

namespace rage9re {

class MetaResource {
 public:
  struct Member {
    u32 hash = 0, offset = 0;
    u8 type = 0;
    u16 reference = 0;
    u32 extra = 0;
  };
  struct Struct {
    u32 hash = 0, size = 0;
    std::vector<Member> members;
  };
  explicit MetaResource(const std::vector<u8>& system);
  bool valid() const { return ok; }
  const Struct* structure(u32 hash) const;
  // A member's offset inside its struct, or -1 when the schema lacks it.
  int offsetOf(u32 structHash, u32 memberHash) const;
  // Byte offsets of every stored instance of a struct.
  std::vector<size_t> objects(u32 structHash) const;
  const std::vector<u8>& bytes() const { return data; }

 private:
  struct Block {
    u32 hash = 0, size = 0;
    size_t base = SIZE_MAX;
  };
  const std::vector<u8>& data;
  std::vector<Struct> structs;
  std::vector<Block> blocks;
  bool ok = false;
};

struct MapEntity {
  u32 archetype = 0;  // joaat of the archetype (model) name
  u64 key = 0;  // MurmurHash3-x64-128 low 64 of that name = the content table's
                // hash64
  float position[3]{};
  float rotation[4]{
      0, 0, 0,
      1};  // world rotation x, y, z, w (the stored inverse, conjugated)
  float scaleXY = 1, scaleZ = 1;
  float lodDistance = -1;  // -1: the archetype's default
  float childLodDistance = 0;
  int parent = -1;  // index of the LOD parent in the same map
  u32 flags = 0, children = 0;
  u8 lodLevel =
      0;  // 0 HD, 1 LOD, 2 SLOD1, 3 SLOD2, 4 SLOD3, 5 orphan HD, 6 SLOD4
};

struct MapFile {
  u32 name = 0, parent = 0;
  float streamingMin[3]{}, streamingMax[3]{};
  float entitiesMin[3]{}, entitiesMax[3]{};
  std::vector<MapEntity> entities;
  // False when the resource is not a CMapData placement file. withEntities =
  // false reads only the root (name and extents).
  static bool Parse(const std::vector<u8>& system, MapFile& out,
                    bool withEntities = true);
};

struct MapArchetype {
  u32 name = 0, assetName = 0;
  u8 assetType =
      0;  // 1 fragment, 2 drawable, 3 drawable-dictionary member, 0 interior
  float lodDistance = 0;
  float boundsMin[3]{}, boundsMax[3]{};
  float sphereCentre[3]{}, sphereRadius = 0;
  u32 flags = 0;
};

// The archetype definitions (CBaseArchetypeDef and CMloArchetypeDef) of a
// CMapTypes resource.
std::vector<MapArchetype> ParseMapTypes(const std::vector<u8>& system);

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_MAP_DATA_H_

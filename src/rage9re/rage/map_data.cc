// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/map_data.h"

#include <cmath>

namespace rage9re {

namespace {
// Case-sensitive joaat of the class and member names.
const u32 CMapData = 0xD3593FA6, CEntityDef = 0xCE501483,
          CBaseArchetypeDef = 0x82D6FC83, CMloArchetypeDef = 0x10506455;
const u32 Name = 0xE6E17F14, Parent = 0xA99C4651, StreamingMin = 0xDD22821F,
          StreamingMax = 0xA22EA335, EntitiesMin = 0x1C75BCF1,
          EntitiesMax = 0x6D074437;
const u32 ArchetypeName = 0xA023A02C, Position = 0x01166164,
          Rotation = 0x77DD4010, ScaleXY = 0x9CA32637, ScaleZ = 0x10FB7C42,
          Flags = 0x67D26872, ArchetypeKey = 0xC8A7B90A, LodLevel = 0x6C8F1715,
          ParentIndex = 0xD89231BD, LodDist = 0xBF74DFA7,
          ChildLodDist = 0xCA974BCD, NumChildren = 0xA687AC89;
const u32 BbMin = 0xD9EF8236, BbMax = 0xE78AA618, BsCentre = 0xD61872FF,
          BsRadius = 0x82E8C5DE, AssetType = 0x069004B2, AssetName = 0x9A77C7C5;

size_t SystemOffset(u64 pointer) {
  return (pointer >> 28) == 5 ? size_t(pointer & 0x0FFFFFFF) : SIZE_MAX;
}

template <class T>
bool Read(const std::vector<u8>& d, size_t at, T& out) {
  if (at == SIZE_MAX || at + sizeof(T) > d.size()) return false;
  memcpy(&out, d.data() + at, sizeof(T));
  return true;
}

bool Finite(const float* v, int n) {
  for (int i = 0; i < n; ++i)
    if (!std::isfinite(v[i])) return false;
  return true;
}
}  // namespace

MetaResource::MetaResource(const std::vector<u8>& system) : data(system) {
  if (data.size() < 0x50 || memcmp(data.data() + 0x10, "0DRPz", 5) != 0) return;
  u16 structCount = Load<u16>(data.data() + 0x48),
      blockCount = Load<u16>(data.data() + 0x4C);
  size_t structTable = SystemOffset(Load<u64>(data.data() + 0x28)),
         blockTable = SystemOffset(Load<u64>(data.data() + 0x38));
  if (structTable == SIZE_MAX || blockTable == SIZE_MAX ||
      structTable + size_t(structCount) * 32 > data.size() ||
      blockTable + size_t(blockCount) * 16 > data.size())
    return;
  structs.resize(structCount);
  for (u16 i = 0; i < structCount; ++i) {
    const u8* s = data.data() + structTable + size_t(i) * 32;
    Struct& out = structs[i];
    out.hash = Load<u32>(s);
    out.size = Load<u32>(s + 0x18);
    size_t members = SystemOffset(Load<u64>(s + 0x10));
    u16 count = Load<u16>(s + 0x1E);
    if (members == SIZE_MAX || members + size_t(count) * 16 > data.size())
      return;
    out.members.resize(count);
    for (u16 j = 0; j < count; ++j) {
      const u8* m = data.data() + members + size_t(j) * 16;
      out.members[j] = {Load<u32>(m), Load<u32>(m + 4), m[8], Load<u16>(m + 10),
                        Load<u32>(m + 12)};
    }
  }
  blocks.resize(blockCount);
  for (u16 i = 0; i < blockCount; ++i) {
    const u8* b = data.data() + blockTable + size_t(i) * 16;
    blocks[i] = {Load<u32>(b), Load<u32>(b + 4),
                 SystemOffset(Load<u64>(b + 8))};
  }
  ok = true;
}

const MetaResource::Struct* MetaResource::structure(u32 hash) const {
  for (const Struct& s : structs)
    if (s.hash == hash) return &s;
  return nullptr;
}

int MetaResource::offsetOf(u32 structHash, u32 memberHash) const {
  const Struct* s = structure(structHash);
  if (!s) return -1;
  for (const Member& m : s->members)
    if (m.hash == memberHash) return int(m.offset);
  return -1;
}

std::vector<size_t> MetaResource::objects(u32 structHash) const {
  std::vector<size_t> out;
  const Struct* s = structure(structHash);
  if (!s || !s->size) return out;
  for (const Block& b : blocks) {
    if (b.hash != structHash || b.base == SIZE_MAX) continue;
    for (size_t i = 0; i < b.size / s->size; ++i) {
      size_t at = b.base + i * s->size;
      if (at + s->size <= data.size()) out.push_back(at);
    }
  }
  return out;
}

bool MapFile::Parse(const std::vector<u8>& system, MapFile& out,
                    bool withEntities) {
  MetaResource meta(system);
  if (!meta.valid() || !meta.structure(CMapData)) return false;
  out = MapFile();
  std::vector<size_t> roots = meta.objects(CMapData);
  if (!roots.empty()) {
    size_t r = roots.front();
    auto field = [&](u32 member) -> size_t {
      int o = meta.offsetOf(CMapData, member);
      return o < 0 ? SIZE_MAX : r + size_t(o);
    };
    Read(system, field(Name), out.name);
    Read(system, field(Parent), out.parent);
    Read(system, field(StreamingMin), out.streamingMin);
    Read(system, field(StreamingMax), out.streamingMax);
    Read(system, field(EntitiesMin), out.entitiesMin);
    Read(system, field(EntitiesMax), out.entitiesMax);
  }
  if (!withEntities || !meta.structure(CEntityDef)) return true;
  int oArchetype = meta.offsetOf(CEntityDef, ArchetypeName),
      oPosition = meta.offsetOf(CEntityDef, Position),
      oRotation = meta.offsetOf(CEntityDef, Rotation),
      oScaleXY = meta.offsetOf(CEntityDef, ScaleXY),
      oScaleZ = meta.offsetOf(CEntityDef, ScaleZ),
      oFlags = meta.offsetOf(CEntityDef, Flags),
      oKey = meta.offsetOf(CEntityDef, ArchetypeKey),
      oLod = meta.offsetOf(CEntityDef, LodLevel),
      oParent = meta.offsetOf(CEntityDef, ParentIndex),
      oLodDist = meta.offsetOf(CEntityDef, LodDist),
      oChildLodDist = meta.offsetOf(CEntityDef, ChildLodDist),
      oChildren = meta.offsetOf(CEntityDef, NumChildren);
  if (oArchetype < 0 || oPosition < 0 || oRotation < 0) return true;
  std::vector<size_t> objects = meta.objects(CEntityDef);
  out.entities.reserve(objects.size());
  for (size_t o : objects) {
    MapEntity e;
    auto at = [&](int member) -> size_t {
      return member < 0 ? SIZE_MAX : o + size_t(member);
    };
    Read(system, at(oArchetype), e.archetype);
    Read(system, at(oKey), e.key);
    Read(system, at(oPosition), e.position);
    float stored[4] = {0, 0, 0, 1};
    Read(system, at(oRotation), stored);
    // The stored quaternion is the inverse of the world rotation.
    e.rotation[0] = -stored[0];
    e.rotation[1] = -stored[1];
    e.rotation[2] = -stored[2];
    e.rotation[3] = stored[3];
    Read(system, at(oScaleXY), e.scaleXY);
    Read(system, at(oScaleZ), e.scaleZ);
    Read(system, at(oFlags), e.flags);
    Read(system, at(oLod), e.lodLevel);
    int16_t parent = -1;
    if (Read(system, at(oParent), parent)) e.parent = parent;
    Read(system, at(oLodDist), e.lodDistance);
    Read(system, at(oChildLodDist), e.childLodDistance);
    Read(system, at(oChildren), e.children);
    if (!Finite(e.position, 3) || !Finite(e.rotation, 4) ||
        std::fabs(e.position[0]) > 1e5f || std::fabs(e.position[1]) > 1e5f)
      continue;
    float q = e.rotation[0] * e.rotation[0] + e.rotation[1] * e.rotation[1] +
              e.rotation[2] * e.rotation[2] + e.rotation[3] * e.rotation[3];
    if (q < 0.5f || q > 1.5f) {
      e.rotation[0] = e.rotation[1] = e.rotation[2] = 0;
      e.rotation[3] = 1;
    }
    if (!(e.scaleXY > 0.001f && e.scaleXY < 1000)) e.scaleXY = 1;
    if (!(e.scaleZ > 0.001f && e.scaleZ < 1000)) e.scaleZ = 1;
    out.entities.push_back(e);
  }
  return true;
}

std::vector<MapArchetype> ParseMapTypes(const std::vector<u8>& system) {
  std::vector<MapArchetype> out;
  MetaResource meta(system);
  if (!meta.valid()) return out;
  for (u32 type : {CBaseArchetypeDef, CMloArchetypeDef}) {
    if (!meta.structure(type)) continue;
    int oName = meta.offsetOf(type, Name), oLod = meta.offsetOf(type, LodDist),
        oMin = meta.offsetOf(type, BbMin), oMax = meta.offsetOf(type, BbMax),
        oCentre = meta.offsetOf(type, BsCentre),
        oRadius = meta.offsetOf(type, BsRadius),
        oFlags = meta.offsetOf(type, Flags),
        oAssetType = meta.offsetOf(type, AssetType),
        oAssetName = meta.offsetOf(type, AssetName);
    if (oName < 0) continue;
    for (size_t o : meta.objects(type)) {
      MapArchetype a;
      auto at = [&](int member) -> size_t {
        return member < 0 ? SIZE_MAX : o + size_t(member);
      };
      Read(system, at(oName), a.name);
      Read(system, at(oAssetName), a.assetName);
      u32 assetType = 0;
      if (Read(system, at(oAssetType), assetType)) a.assetType = u8(assetType);
      Read(system, at(oLod), a.lodDistance);
      Read(system, at(oMin), a.boundsMin);
      Read(system, at(oMax), a.boundsMax);
      Read(system, at(oCentre), a.sphereCentre);
      Read(system, at(oRadius), a.sphereRadius);
      Read(system, at(oFlags), a.flags);
      if (a.name) out.push_back(a);
    }
  }
  return out;
}

}  // namespace rage9re

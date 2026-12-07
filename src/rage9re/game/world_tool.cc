// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// Command-line checks of the placed-world pipeline (no window):
//   --world-index          builds (or loads) the world index and summarises it
//   --content <name|key>   looks an asset up in the content table by name
//   (MurmurHash3) or by a
//                          16-digit key and decodes it: drawables and fragments
//                          (geometry, shaders, textures in the pools), maps
//                          (entities and how many resolve)
#include <cmath>

#include "rage9re/rage/content_table.h"
#include "rage9re/rage/drawable.h"
#include "rage9re/rage/map_data.h"
#include "rage9re/rage/texture_pools.h"
#include "rage9re/rage/world_index.h"

namespace rage9re {

namespace {
u64 Rotl(u64 x, int r) { return (x << r) | (x >> (64 - r)); }
u64 Mix(u64 k) {
  k ^= k >> 33;
  k *= 0xff51afd7ed558ccdull;
  k ^= k >> 33;
  k *= 0xc4ceb9fe1a85ec53ull;
  k ^= k >> 33;
  return k;
}
}  // namespace

// MurmurHash3 x64 128 with seed 0, low 64 bits: the content table's
// name_hash64.
u64 NameHash64(const std::string& name) {
  const u8* data = reinterpret_cast<const u8*>(name.data());
  size_t n = name.size(), blocks = n / 16;
  u64 h1 = 0, h2 = 0;
  const u64 c1 = 0x87c37b91114253d5ull, c2 = 0x4cf5ad432745937full;
  for (size_t i = 0; i < blocks; ++i) {
    u64 k1 = Load<u64>(data + i * 16), k2 = Load<u64>(data + i * 16 + 8);
    k1 *= c1, k1 = Rotl(k1, 31), k1 *= c2, h1 ^= k1;
    h1 = Rotl(h1, 27), h1 += h2, h1 = h1 * 5 + 0x52dce729;
    k2 *= c2, k2 = Rotl(k2, 33), k2 *= c1, h2 ^= k2;
    h2 = Rotl(h2, 31), h2 += h1, h2 = h2 * 5 + 0x38495ab5;
  }
  const u8* tail = data + blocks * 16;
  size_t rest = n & 15;
  u64 k1 = 0, k2 = 0;
  for (size_t i = rest; i > 8; --i) k2 ^= u64(tail[i - 1]) << ((i - 9) * 8);
  if (rest > 8) k2 *= c2, k2 = Rotl(k2, 33), k2 *= c1, h2 ^= k2;
  for (size_t i = std::min<size_t>(rest, 8); i > 0; --i)
    k1 ^= u64(tail[i - 1]) << ((i - 1) * 8);
  if (rest) k1 *= c1, k1 = Rotl(k1, 31), k1 *= c2, h1 ^= k1;
  h1 ^= n, h2 ^= n;
  h1 += h2, h2 += h1;
  h1 = Mix(h1), h2 = Mix(h2);
  h1 += h2;
  return h1;
}

int RunWorldTool(const std::wstring& package, const std::string& mode,
                 const std::string& argument) {
  std::unique_ptr<ContentTable> table = ContentTable::Open(package);
  if (!table) {
    Log("rpf9_content_table.sqlite is not in %s.", Narrow(package).c_str());
    return 2;
  }
  if (mode == "--world-index") {
    std::unique_ptr<WorldIndex> index = WorldIndex::Load(*table);
    if (!index) {
      int lastTenth = -1;
      index = WorldIndex::Build(
          *table,
          [&](float f) {
            if (int(f * 10) != lastTenth)
              Log("World index: %d%%", int(f * 100));
            lastTenth = int(f * 10);
          },
          nullptr);
    }
    if (!index) return 1;
    size_t entities = 0;
    for (const WorldMapRecord& m : index->maps) entities += m.entities;
    Log("World index: %zu placement maps, %zu entities, %zu archetypes, %zu "
        "dictionary members.",
        index->maps.size(), entities, index->archetypes.size(),
        index->members.size());
    return 0;
  }
  // --content
  u64 key = 0;
  bool hex =
      argument.size() == 16 &&
      argument.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos;
  if (hex)
    key = std::stoull(argument, nullptr, 16);
  else
    key = NameHash64(argument);
  Log("Key %016llX (%s)", (unsigned long long)key,
      hex ? "given" : "MurmurHash3 of the name");
  int shown = 0;
  for (const ContentEntry& e : table->entries()) {
    if (e.hash64 != key) continue;
    ++shown;
    Log("  %s +%llX: %s ext %u, stored %u, unpacked %u (system %u, graphics "
        "%u), archive %u",
        table->sourceOf(e).c_str(), (unsigned long long)e.offset,
        e.resource ? "resource" : "file", e.extension, e.stored, e.unpacked,
        e.system, e.graphics, e.archive);
    std::vector<u8> system, graphics;
    if (!e.resource || !table->readResource(e, system, graphics)) continue;
    if (e.extension == ContentExtension::Drawable ||
        e.extension == ContentExtension::Fragment) {
      Drawable d;
      if (!Drawable::Decode(system, graphics, d)) {
        Log("    no meshlet geometry");
        continue;
      }
      size_t vertices = 0;
      for (const DrawableGeometry& g : d.geometries)
        vertices += g.vertices.size();
      Log("    LOD %d: %zu geometries, %zu vertices, %zu triangles, bounds "
          "(%.1f %.1f %.1f)-(%.1f %.1f %.1f)",
          d.lod, d.geometries.size(), vertices, d.triangles(), d.boundsMin[0],
          d.boundsMin[1], d.boundsMin[2], d.boundsMax[0], d.boundsMax[1],
          d.boundsMax[2]);
      TexturePools pools(package + L"\\data\\ttdb");
      for (size_t i = 0; i < d.shaders.size(); ++i) {
        const DrawableShader& s = d.shaders[i];
        std::string list;
        for (const auto& t : s.textures) {
          u32 w = 0, h = 0, dxgi = 0;
          bool have = pools.describe(t.second, w, h, dxgi);
          PoolTexture loaded;
          bool readable = have && pools.load(t.second, 1024, loaded);
          list += Format(
              " %08X:%016llX%s", t.first, (unsigned long long)t.second,
              have ? Format("[%ux%u dxgi %u%s]", w, h, dxgi,
                            readable
                                ? Format(" %u levels", loaded.levels).c_str()
                                : " unreadable")
                         .c_str()
                   : "[not in pools]");
        }
        Log("    shader %zu %08X pass %u:%s", i, s.name, s.pass, list.c_str());
      }
    } else if (e.extension == ContentExtension::MapData) {
      MapFile map;
      if (!MapFile::Parse(system, map)) continue;
      size_t resolved = 0;
      for (const MapEntity& m : map.entities)
        if (table->find(m.key, ContentExtension::Drawable) ||
            table->find(m.key, ContentExtension::Fragment))
          ++resolved;
      Log("    map %08X: %zu entities (%zu resolve to drawables), streaming "
          "(%.0f %.0f %.0f)-(%.0f %.0f %.0f)",
          map.name, map.entities.size(), resolved, map.streamingMin[0],
          map.streamingMin[1], map.streamingMin[2], map.streamingMax[0],
          map.streamingMax[1], map.streamingMax[2]);
    }
  }
  if (!shown) Log("  no entry has this key");
  return shown ? 0 : 1;
}

}  // namespace rage9re

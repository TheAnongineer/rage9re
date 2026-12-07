// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The world texture pools: the RDS5/ETPF packs under data\ttdb (maps, props,
// terrain, interiors, ...), addressed by the 64-bit texture keys that drawable
// shaders store. Layout (PercyStar tex.rs, verified there over every pack; mip
// placement checked here):
//   header: "RDS5", u32 chunk count, +16 u32 ETPF offset / 256; chunk table
//   from 0x18, one u64
//     per chunk: low word bits 0-25 the chunk's end in the file / 256, bits
//     26-29 the next chunk's codec (0 raw, 1-7 BCPack, 8 zlib), bits 30-31 4
//     KiB units of its virtual end; high word bits 0-19 16 KiB units of the
//     virtual end. The first chunk starts at the ETPF offset.
//   ETPF: u32 texture count at +8, then 16-byte records {u32 width-1 | height-1
//   << 14,
//     u32 (DXGI format << 3) | (mip flag << 24), u32 4 KiB page, u32} and the
//     u64 keys.
//   Pixels: mipmapped textures use 4 KiB AMD tiles at every level and store the
//   levels smallest
//     first, so mip 0 ends the allocation and mip 1 precedes it; textures
//     without mips over 64 KiB use 64 KiB tiles. Allocation = distance to the
//     next texture.
// BCPack chunks (the Xbox hardware texture codec) are not decoded; such
// textures report failure.
#ifndef RAGE9RE_RAGE_TEXTURE_POOLS_H_
#define RAGE9RE_RAGE_TEXTURE_POOLS_H_
#include <mutex>

#include "rage9re/rage/archives.h"

namespace rage9re {

struct PoolTexture {
  u32 width = 0, height = 0;  // of the first level returned
  u32 dxgi = 0, levels = 0;
  std::vector<u8> data;  // linear blocks, levels largest first, packed
};

class TexturePools {
 public:
  // Opens every .ttpf under ttdbDirectory's subfolders except the UI packs.
  explicit TexturePools(const std::wstring& ttdbDirectory);
  size_t size() const { return index.size(); }
  size_t packs() const { return pools.size(); }
  bool describe(u64 key, u32& width, u32& height, u32& dxgi) const;
  // The levels from the largest one no wider or taller than maxSize down to the
  // smallest level that fills whole tiles. False when absent, BCPack-coded or
  // of an unsupported format.
  bool load(u64 key, u32 maxSize, PoolTexture& out) const;

 private:
  struct Chunk {
    u64 fileStart = 0, fileEnd = 0, virtualStart = 0, virtualSize = 0;
    u8 codec = 0;
  };
  struct Texture {
    u64 offset = 0, allocation = 0;
    u32 width = 0, height = 0;
    u8 dxgi = 0;
    bool mips = false;
  };
  struct Pool {
    std::unique_ptr<Archive> file;
    std::vector<Chunk> chunks;  // by virtual start
    std::vector<Texture> textures;
  };
  struct Key {
    u64 key;
    u32 pool, texture;
  };
  bool readVirtual(const Pool& pool, u64 offset, size_t size,
                   std::vector<u8>& out) const;
  const Texture* lookup(u64 key, const Pool*& pool) const;

  std::vector<Pool> pools;
  std::vector<Key> index;  // sorted by key
};

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_TEXTURE_POOLS_H_

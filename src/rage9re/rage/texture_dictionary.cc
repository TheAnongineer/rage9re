// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/texture_dictionary.h"

#include <algorithm>

#include "rage9re/core/inflate.h"

namespace rage9re {

namespace {
const u64 VirtualBase = 0x50000000, PhysicalBase = 0x60000000;

// One zlib stream of unknown size at offset; next receives the 16-byte-aligned
// position after it.
std::vector<u8> InflateAt(const Archive& archive, u64 offset, u64& next) {
  size_t window = 1u << 20, capacity = 4u << 20;
  for (;;) {
    std::vector<u8> input(window);
    size_t available = archive.readSome(offset, input.data(), window);
    std::vector<u8> output(capacity);
    InflateResult result =
        InflateZlib(input.data(), available, output.data(), output.size());
    if (result.status == InflateStatus::Done) {
      output.resize(result.produced);
      next = AlignUp(offset + result.consumed, 16);
      return output;
    }
    if (result.status == InflateStatus::Truncated && available == window &&
        window < (256u << 20))
      window *= 4;
    else if (result.status == InflateStatus::OutputFull &&
             capacity < (512u << 20))
      capacity *= 4;
    else
      throw Error(Format(
          "Texture dictionary stream at 0x%llX does not decode (status %d)",
          (unsigned long long)offset, int(result.status)));
  }
}

u64 Pointer(const std::vector<u8>& data, size_t field, u64 base, size_t limit) {
  if (field + 8 > data.size())
    throw Error("Texture dictionary field outside its segment.");
  u64 value = Load<u64>(data.data() + field);
  if (value < base || value - base >= limit)
    throw Error("Texture dictionary pointer outside its segment.");
  return value - base;
}

// Bytes mip 0 occupies in 4 KiB tiles.
size_t TiledSize(const DictionaryTexture& texture) {
  size_t blockBytes = texture.format == 71 ? 8 : 16,
         tileWidth = blockBytes == 8 ? 32 : 16;
  size_t across = (texture.width + 3) / 4, down = (texture.height + 3) / 4;
  return ((across + tileWidth - 1) / tileWidth) * ((down + 15) / 16) * 4096;
}

// Copies mip 0 out of its 4 KiB tiles into linear block rows.
bool Untile(const std::vector<u8>& physical, u64 start,
            DictionaryTexture& texture) {
  size_t blockBytes = texture.format == 71 ? 8 : 16;
  size_t tileWidth =
      blockBytes == 8 ? 32 : 16;  // blocks per tile row; every tile has 16 rows
  size_t across = (texture.width + 3) / 4, down = (texture.height + 3) / 4;
  size_t tilesAcross = (across + tileWidth - 1) / tileWidth,
         tileRows = (down + 15) / 16;
  if (start + tilesAcross * tileRows * 4096 > physical.size()) return false;
  texture.blocks.resize(across * down * blockBytes);
  for (size_t y = 0; y < down; ++y)
    for (size_t x = 0; x < across; ++x) {
      // Block order inside a tile, least significant bit first:
      // 8-byte blocks x0 y0 y1 x1 x2 y2 x3 y3 x4, 16-byte blocks y0 y1 x0 x1 y2
      // x2 y3 x3.
      size_t inTile =
          blockBytes == 8
              ? ((x & 1) | ((y & 3) << 1) | ((x & 6) << 2) | ((y & 4) << 3) |
                 ((x & 8) << 3) | ((y & 8) << 4) | ((x & 16) << 4))
              : ((y & 3) | ((x & 3) << 2) | ((y & 4) << 2) | ((x & 4) << 3) |
                 ((y & 8) << 3) | ((x & 8) << 4));
      size_t tile = (y / 16) * tilesAcross + x / tileWidth;
      memcpy(&texture.blocks[(y * across + x) * blockBytes],
             &physical[start + tile * 4096 + inTile * blockBytes], blockBytes);
    }
  return true;
}
}  // namespace

std::vector<DictionaryTexture> ReadTextureDictionary(const Archive& archive,
                                                     u64 offset, int parts) {
  u64 next = offset;
  std::vector<u8> header = InflateAt(archive, next, next);
  std::vector<u8> physical;
  for (int i = 1; i < parts; ++i) {
    std::vector<u8> part = InflateAt(archive, next, next);
    physical.insert(physical.end(), part.begin(), part.end());
  }
  if (header.size() < 0x40)
    throw Error("Texture dictionary header is too short.");
  u64 table = Pointer(header, 0x30, VirtualBase, header.size());
  size_t count = Load<u16>(header.data() + 0x38);
  std::vector<DictionaryTexture> textures;
  // Each texture's allocation runs to the next texture's data (or the segment
  // end); with more than one mip level, mip 0 is the last level in it (layout
  // per PercyStar's tex.rs).
  std::vector<u64> starts;
  for (size_t i = 0; i < count && !physical.empty(); ++i) {
    u64 entry =
        Pointer(header, size_t(table + 8 * i), VirtualBase, header.size());
    if (entry + 0x48 <= header.size())
      starts.push_back(
          Pointer(header, size_t(entry + 0x18), PhysicalBase, physical.size()));
  }
  std::sort(starts.begin(), starts.end());
  for (size_t i = 0; i < count; ++i) {
    u64 entry =
        Pointer(header, size_t(table + 8 * i), VirtualBase, header.size());
    if (entry + 0x48 > header.size())
      throw Error("Texture dictionary entry outside its segment.");
    u64 name =
        Pointer(header, size_t(entry + 0x30), VirtualBase, header.size());
    if (name + 8 <= header.size() && Load<u64>(header.data() + name) == 0)
      name += 8;
    DictionaryTexture texture;
    while (name < header.size() && header[size_t(name)])
      texture.name += char(header[size_t(name++)]);
    texture.width = Load<u16>(header.data() + entry + 0x38);
    texture.height = Load<u16>(header.data() + entry + 0x3A);
    texture.format = header[size_t(entry + 0x3F)];
    if ((texture.format == 71 || texture.format == 77 ||
         texture.format == 98) &&
        !physical.empty()) {
      u64 start =
          Pointer(header, size_t(entry + 0x18), PhysicalBase, physical.size());
      u8 swizzle = header[size_t(entry + 0x40)],
         mips = header[size_t(entry + 0x42)];
      auto after = std::upper_bound(starts.begin(), starts.end(), start);
      u64 end = after == starts.end() ? physical.size() : *after;
      size_t blockBytes = texture.format == 71 ? 8 : 16;
      size_t across = (texture.width + 3) / 4, down = (texture.height + 3) / 4;
      if (swizzle == 0) {
        // Linear: mip 0 as plain block rows.
        size_t size = across * down * blockBytes;
        u64 at = mips > 1 && end - start >= size ? end - size : start;
        if (at + size <= physical.size())
          texture.blocks.assign(physical.begin() + at,
                                physical.begin() + at + size);
      } else {
        size_t size = TiledSize(texture);
        u64 at = mips > 1 && end - start >= size ? end - size : start;
        if (!Untile(physical, at, texture)) texture.blocks.clear();
      }
    }
    textures.push_back(std::move(texture));
  }
  return textures;
}

}  // namespace rage9re

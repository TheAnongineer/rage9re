// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/texture_pools.h"

#include "rage9re/core/inflate.h"

namespace rage9re {

namespace {
struct FormatInfo {
  bool block = false;
  u32 bytes = 0;  // per block (block formats) or per pixel
};

FormatInfo Info(u32 dxgi) {
  switch (dxgi) {
    case 71:
    case 72:
    case 80:
    case 81:
      return {true, 8};
    case 74:
    case 75:
    case 77:
    case 78:
    case 83:
    case 84:
    case 95:
    case 96:
    case 98:
    case 99:
      return {true, 16};
    case 28:
    case 29:
    case 87:
    case 91:
    case 24:
      return {false, 4};
    case 49:
    case 54:
    case 56:
      return {false, 2};
    case 61:
    case 65:
      return {false, 1};
    default:
      return {};
  }
}

// Tile size in elements (blocks or pixels) for 4 KiB and 64 KiB tiles.
void Tile4K(u32 bpe, u32& tw, u32& th) {
  switch (bpe) {
    case 16:
      tw = 16, th = 16;
      break;
    case 8:
      tw = 32, th = 16;
      break;
    case 4:
      tw = 32, th = 32;
      break;
    case 2:
      tw = 64, th = 32;
      break;
    default:
      tw = 64, th = 64;
      break;
  }
}
void Tile64K(u32 bpe, u32& tw, u32& th, u32& shift) {
  switch (bpe) {
    case 16:
      tw = 64, th = 64, shift = 12;
      break;
    case 8:
      tw = 128, th = 64, shift = 13;
      break;
    case 4:
      tw = 128, th = 128, shift = 14;
      break;
    case 2:
      tw = 256, th = 128, shift = 15;
      break;
    default:
      tw = 256, th = 256, shift = 16;
      break;
  }
}

u32 Elements(u32 size, bool block) {
  return std::max(1u, block ? (size + 3) / 4 : size);
}

size_t Padded(u32 w, u32 h, const FormatInfo& f, bool big) {
  u32 ew = Elements(w, f.block), eh = Elements(h, f.block), tw, th, shift;
  if (big)
    Tile64K(f.bytes, tw, th, shift);
  else
    Tile4K(f.bytes, tw, th);
  return size_t((ew + tw - 1) / tw * tw) * ((eh + th - 1) / th * th) * f.bytes;
}

// Element index inside a 4 KiB AMD tile (SW_4KB_D) and inside a 64 KiB TTPF
// tile.
size_t Swizzle4K(u32 bpe, size_t x, size_t y) {
  switch (bpe) {
    case 16:
      return (y & 3) | (x & 3) << 2 | ((y >> 2) & 1) << 4 |
             ((x >> 2) & 1) << 5 | ((y >> 3) & 1) << 6 | ((x >> 3) & 1) << 7;
    case 8:
      return (x & 1) | (y & 3) << 1 | ((x >> 1) & 3) << 3 |
             ((y >> 2) & 1) << 5 | ((x >> 3) & 1) << 6 | ((y >> 3) & 1) << 7 |
             ((x >> 4) & 1) << 8;
    case 4:
      return (x & 3) | (y & 3) << 2 | ((x >> 2) & 1) << 4 |
             ((y >> 2) & 1) << 5 | ((y >> 3) & 1) << 6 | ((x >> 3) & 1) << 7 |
             ((y >> 4) & 1) << 8 | ((x >> 4) & 1) << 9;
    case 2:
      return (x & 7) | (y & 7) << 3 | ((x >> 3) & 1) << 6 |
             ((y >> 3) & 1) << 7 | ((x >> 4) & 1) << 8 | ((y >> 4) & 1) << 9 |
             ((x >> 5) & 1) << 10;
    default:
      return (y & 7) | ((x >> 1) & 1) << 3 | (x & 1) << 4 |
             ((x >> 2) & 1) << 5 | ((y >> 3) & 1) << 6 | ((x >> 3) & 1) << 7 |
             ((x >> 4) & 1) << 8 | ((y >> 4) & 1) << 9 | ((x >> 5) & 1) << 10 |
             ((y >> 5) & 1) << 11;
  }
}
size_t Swizzle64K(u32 bpe, size_t x, size_t y) {
  switch (bpe) {
    case 16:
      return (x & 1) | (y & 1) << 1 | ((x >> 1) & 1) << 2 |
             ((y >> 1) & 1) << 3 | ((y >> 2) & 1) << 4 | ((x >> 2) & 1) << 5 |
             ((y >> 3) & 1) << 6 | ((x >> 3) & 1) << 7 | ((y >> 4) & 1) << 8 |
             ((x >> 4) & 1) << 9 | ((y >> 5) & 1) << 10 | ((x >> 5) & 1) << 11;
    case 8:
      return (x & 1) | (y & 1) << 1 | ((x >> 1) & 3) << 2 |
             ((y >> 1) & 1) << 4 | ((y >> 2) & 1) << 5 | ((x >> 3) & 1) << 6 |
             ((y >> 3) & 1) << 7 | ((x >> 4) & 1) << 8 | ((y >> 4) & 1) << 9 |
             ((x >> 5) & 1) << 10 | ((y >> 5) & 1) << 11 | ((x >> 6) & 1) << 12;
    case 4:
      return (x & 3) | (y & 3) << 2 | ((x >> 2) & 1) << 4 |
             ((y >> 2) & 1) << 5 | ((y >> 3) & 1) << 6 | ((x >> 3) & 1) << 7 |
             ((y >> 4) & 1) << 8 | ((x >> 4) & 1) << 9 | ((y >> 5) & 1) << 10 |
             ((x >> 5) & 1) << 11 | ((y >> 6) & 1) << 12 | ((x >> 6) & 1) << 13;
    case 2:
      return (x & 7) | (y & 7) << 3 | ((x >> 3) & 1) << 6 |
             ((y >> 3) & 1) << 7 | ((x >> 4) & 1) << 8 | ((y >> 4) & 1) << 9 |
             ((x >> 5) & 1) << 10 | ((y >> 5) & 1) << 11 |
             ((x >> 6) & 1) << 12 | ((y >> 6) & 1) << 13 | ((x >> 7) & 1) << 14;
    default:
      return (y & 7) | ((x >> 1) & 1) << 3 | (x & 1) << 4 |
             ((x >> 2) & 1) << 5 | ((y >> 3) & 1) << 6 | ((x >> 3) & 1) << 7 |
             ((x >> 4) & 1) << 8 | ((y >> 4) & 1) << 9 | ((x >> 5) & 1) << 10 |
             ((y >> 5) & 1) << 11 | ((x >> 6) & 1) << 12 |
             ((y >> 6) & 1) << 13 | ((x >> 7) & 1) << 14 | ((y >> 7) & 1) << 15;
  }
}

void Deswizzle(const std::vector<u8>& raw, u32 w, u32 h, const FormatInfo& f,
               bool big, std::vector<u8>& out, size_t at) {
  u32 ew = Elements(w, f.block), eh = Elements(h, f.block), tw, th, shift = 0;
  if (big)
    Tile64K(f.bytes, tw, th, shift);
  else
    Tile4K(f.bytes, tw, th);
  size_t tilesAcross = (ew + tw - 1) / tw, perTile = size_t(tw) * th;
  for (size_t y = 0; y < eh; ++y)
    for (size_t x = 0; x < ew; ++x) {
      size_t tile = (y / th) * tilesAcross + x / tw;
      size_t element =
          big ? (tile << shift) | Swizzle64K(f.bytes, x % tw, y % th)
              : tile * perTile + Swizzle4K(f.bytes, x % tw, y % th);
      size_t source = element * f.bytes;
      if (source + f.bytes <= raw.size())
        memcpy(&out[at + (y * ew + x) * f.bytes], &raw[source], f.bytes);
    }
}

bool IsZlib(const u8* p, size_t n) {
  return n >= 2 && (p[0] & 15) == 8 && (p[0] >> 4) <= 7 &&
         ((u32(p[0]) << 8 | p[1]) % 31) == 0;
}
}  // namespace

TexturePools::TexturePools(const std::wstring& ttdbDirectory) {
  std::vector<std::wstring> paths;
  WIN32_FIND_DATAW folder;
  HANDLE folders = FindFirstFileW((ttdbDirectory + L"\\*").c_str(), &folder);
  if (folders != INVALID_HANDLE_VALUE) {
    do {
      if (!(folder.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
          folder.cFileName[0] == L'.')
        continue;
      if (_wcsicmp(folder.cFileName, L"ui") == 0) continue;
      std::wstring sub = ttdbDirectory + L"\\" + folder.cFileName;
      WIN32_FIND_DATAW item;
      HANDLE items = FindFirstFileW((sub + L"\\*.ttpf").c_str(), &item);
      if (items == INVALID_HANDLE_VALUE) continue;
      do paths.push_back(sub + L"\\" + item.cFileName);
      while (FindNextFileW(items, &item));
      FindClose(items);
    } while (FindNextFileW(folders, &folder));
    FindClose(folders);
  }
  std::sort(paths.begin(), paths.end());
  for (const std::wstring& path : paths) {
    Pool pool;
    try {
      pool.file = std::make_unique<Archive>(
          path, Narrow(path.substr(path.find_last_of(L"\\/") + 1)), false);
    } catch (const std::exception&) {
      continue;
    }
    std::vector<u8> head = pool.file->read(0, 24);
    if (memcmp(head.data(), "RDS5", 4) != 0) continue;
    u32 chunkCount = Load<u32>(head.data() + 4);
    u64 etpf = u64(Load<u32>(head.data() + 16)) * 256;
    std::vector<u8> table = pool.file->read(0x18, size_t(chunkCount) * 8);
    u64 previousEnd = etpf, virtualStart = 0;
    u8 codec = 0;
    for (u32 i = 0; i < chunkCount; ++i) {
      u32 lo = Load<u32>(table.data() + 8 * i),
          hi = Load<u32>(table.data() + 8 * i + 4);
      u64 fileEnd = u64(lo & 0x3FFFFFF) * 256,
          virtualEnd = u64(hi & 0xFFFFF) * 0x4000 + u64(lo >> 30) * 0x1000;
      u8 next = u8((lo >> 26) & 15);
      if (fileEnd > previousEnd && virtualEnd > virtualStart) {
        pool.chunks.push_back({previousEnd, fileEnd, virtualStart,
                               virtualEnd - virtualStart, codec});
        virtualStart = virtualEnd;
      }
      previousEnd = fileEnd;
      codec = next;
    }
    std::vector<u8> header = pool.file->read(etpf, 16);
    if (memcmp(header.data(), "ETPF", 4) != 0) continue;
    u32 count = Load<u32>(header.data() + 8);
    std::vector<u8> body = pool.file->read(etpf + 16, size_t(count) * 24);
    pool.textures.resize(count);
    std::vector<u64> starts(count);
    for (u32 i = 0; i < count; ++i) {
      const u8* r = body.data() + 16ull * i;
      u32 u0 = Load<u32>(r), u1 = Load<u32>(r + 4), u2 = Load<u32>(r + 8);
      Texture& t = pool.textures[i];
      t.width = (u0 & 0x3FFF) + 1;
      t.height = ((u0 >> 14) & 0x3FFF) + 1;
      t.dxgi = u8((u1 >> 3) & 0x7F);
      t.mips = (u1 >> 24) > 0;
      t.offset = u64(u2 & 0x1FFFFF) * 0x1000;
      starts[i] = t.offset;
    }
    std::sort(starts.begin(), starts.end());
    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
    u64 virtualEnd = pool.chunks.empty() ? 0
                                         : pool.chunks.back().virtualStart +
                                               pool.chunks.back().virtualSize;
    for (Texture& t : pool.textures) {
      auto next = std::upper_bound(starts.begin(), starts.end(), t.offset);
      t.allocation = (next != starts.end() ? *next : virtualEnd) - t.offset;
    }
    u32 poolIndex = u32(pools.size());
    for (u32 i = 0; i < count; ++i)
      index.push_back(
          {Load<u64>(body.data() + 16ull * count + 8ull * i), poolIndex, i});
    pools.push_back(std::move(pool));
  }
  std::sort(index.begin(), index.end(),
            [](const Key& a, const Key& b) { return a.key < b.key; });
  Log("Texture pools: %zu textures in %zu packs.", index.size(), pools.size());
}

const TexturePools::Texture* TexturePools::lookup(u64 key,
                                                  const Pool*& pool) const {
  auto it = std::lower_bound(index.begin(), index.end(), key,
                             [](const Key& k, u64 v) { return k.key < v; });
  if (it == index.end() || it->key != key) return nullptr;
  pool = &pools[it->pool];
  return &pool->textures[it->texture];
}

bool TexturePools::describe(u64 key, u32& width, u32& height, u32& dxgi) const {
  const Pool* pool = nullptr;
  const Texture* t = lookup(key, pool);
  if (!t) return false;
  width = t->width;
  height = t->height;
  dxgi = t->dxgi;
  return true;
}

bool TexturePools::readVirtual(const Pool& pool, u64 offset, size_t size,
                               std::vector<u8>& out) const {
  out.assign(size, 0);
  u64 end = offset + size;
  auto it = std::upper_bound(
      pool.chunks.begin(), pool.chunks.end(), offset,
      [](u64 v, const Chunk& c) { return v < c.virtualStart; });
  if (it != pool.chunks.begin()) --it;
  bool covered = false;
  for (; it != pool.chunks.end() && it->virtualStart < end; ++it) {
    if (it->virtualStart + it->virtualSize <= offset) continue;
    std::vector<u8> stored =
        pool.file->read(it->fileStart, size_t(it->fileEnd - it->fileStart));
    std::vector<u8> plain;
    if (IsZlib(stored.data(), stored.size())) {
      plain.resize(size_t(it->virtualSize));
      InflateResult r =
          InflateZlib(stored.data(), stored.size(), plain.data(), plain.size());
      if (r.status != InflateStatus::Done &&
          r.status != InflateStatus::OutputFull)
        return false;
      plain.resize(r.produced);
    } else if (stored.size() == it->virtualSize)
      plain = std::move(stored);
    else
      return false;  // BCPack
    u64 from = std::max(offset, it->virtualStart),
        to = std::min(end, it->virtualStart + u64(plain.size()));
    if (to > from) {
      memcpy(out.data() + (from - offset),
             plain.data() + (from - it->virtualStart), size_t(to - from));
      covered = true;
    }
  }
  return covered;
}

bool TexturePools::load(u64 key, u32 maxSize, PoolTexture& out) const {
  const Pool* pool = nullptr;
  const Texture* t = lookup(key, pool);
  if (!t) return false;
  FormatInfo f = Info(t->dxgi);
  if (!f.bytes) return false;
  out = PoolTexture();
  out.dxgi = t->dxgi;
  u32 ew = Elements(t->width, f.block), eh = Elements(t->height, f.block);
  bool big = (!t->mips || !f.block) && size_t(ew) * eh * f.bytes > 65536;
  size_t padded0 = Padded(t->width, t->height, f, big);
  // Mip 0 ends the allocation when the texture has mips (levels smallest
  // first).
  bool chain = t->mips && !big && t->allocation > padded0 &&
               t->allocation <= padded0 * 2 + 65536;
  struct Level {
    u64 at;
    u32 width, height;
    size_t padded;
  };
  std::vector<Level> levels;
  if (!chain)
    levels.push_back({t->offset, t->width, t->height, padded0});
  else {
    u64 cursor = t->offset + t->allocation;
    u32 tw, th;
    Tile4K(f.bytes, tw, th);
    for (u32 level = 0; level < 16; ++level) {
      u32 w = std::max(1u, t->width >> level),
          h = std::max(1u, t->height >> level);
      size_t padded = Padded(w, h, f, false);
      if (cursor < t->offset + padded) break;
      cursor -= padded;
      // Levels smaller than one tile share the packed mip tail; stop before
      // them.
      if (level > 0 && (Elements(w, f.block) < tw || Elements(h, f.block) < th))
        break;
      levels.push_back({cursor, w, h, padded});
    }
  }
  size_t first = 0;
  while (first + 1 < levels.size() &&
         std::max(levels[first].width, levels[first].height) > maxSize)
    ++first;
  size_t total = 0;
  for (size_t i = first; i < levels.size(); ++i)
    total += size_t(Elements(levels[i].width, f.block)) *
             Elements(levels[i].height, f.block) * f.bytes;
  out.data.assign(total, 0);
  size_t at = 0;
  for (size_t i = first; i < levels.size(); ++i) {
    const Level& l = levels[i];
    std::vector<u8> raw;
    if (!readVirtual(*pool, l.at, l.padded, raw)) {
      if (i == first) return false;
      out.data.resize(at);  // keep the levels read so far
      break;
    }
    Deswizzle(raw, l.width, l.height, f, big && i == 0, out.data, at);
    at += size_t(Elements(l.width, f.block)) * Elements(l.height, f.block) *
          f.bytes;
    ++out.levels;
  }
  out.width = levels[first].width;
  out.height = levels[first].height;
  return out.levels > 0;
}

}  // namespace rage9re

// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/texture_database.h"

#include <algorithm>

#include "rage9re/core/inflate.h"

namespace rage9re {

namespace {
const u32 PageBytes = 16384, MacroBytes = 65536, TileBytes = 4096;
}

TextureDatabase::TextureDatabase(const std::wstring& path)
    : file(path, "ttdb", false) {
  std::vector<u8> head = file.read(0, 24);
  if (memcmp(head.data(), "RDS5", 4) != 0)
    throw Error(Narrow(path) + " is not an RDS5 pack.");
  u32 count = Load<u32>(head.data() + 4);
  u64 virtualBytes = Load<u32>(head.data() + 8);
  std::vector<u8> table = file.read(0x18, size_t(count) * 8);
  std::vector<Chunk> all;
  for (u32 i = 0; i < count; ++i) {
    u64 entry = Load<u64>(table.data() + 8 * i);
    if (!entry) continue;
    Chunk c;
    c.offset = (entry & 0x3FFFFFF) * 256;
    c.codec = int((entry >> 26) & 15);
    c.page = u32((entry >> 32) & 0xFFFFF);
    all.push_back(c);
  }
  // A chunk's compressed bytes end at the next chunk in file order.
  std::vector<Chunk*> byOffset;
  for (Chunk& c : all) byOffset.push_back(&c);
  std::sort(
      byOffset.begin(), byOffset.end(),
      [](const Chunk* a, const Chunk* b) { return a->offset < b->offset; });
  for (size_t i = 0; i < byOffset.size(); ++i)
    byOffset[i]->bound = std::min(
        i + 1 < byOffset.size() ? byOffset[i + 1]->offset : file.size(),
        file.size());
  std::sort(all.begin(), all.end(),
            [](const Chunk& a, const Chunk& b) { return a.page < b.page; });
  for (size_t i = 0; i < all.size(); ++i) {
    u32 end =
        i + 1 < all.size() ? all[i + 1].page : u32(virtualBytes / PageBytes);
    all[i].pages = end > all[i].page ? end - all[i].page : 0;
    if (all[i].pages) chunks.push_back(all[i]);
  }
  u64 etpf = (0x18 + 8ull * count + 255) & ~255ull;
  std::vector<u8> index = file.read(etpf, 16);
  if (memcmp(index.data(), "ETPF", 4) != 0)
    throw Error(Narrow(path) + " lacks its ETPF index.");
  u32 n = Load<u32>(index.data() + 8);
  std::vector<u8> body = file.read(etpf + 16, size_t(n) * 24);
  for (u32 i = 0; i < n; ++i) {
    u64 id = Load<u64>(body.data() + 16ull * n + 8ull * i);
    records[id] = {Load<u64>(body.data() + 16ull * i),
                   Load<u64>(body.data() + 16ull * i + 8)};
  }
}

bool TextureDatabase::readVirtual(u32 page, size_t bytes,
                                  std::vector<u8>& out) const {
  u32 last = page + u32((bytes + PageBytes - 1) / PageBytes);
  out.assign(bytes, 0);
  auto it = std::upper_bound(chunks.begin(), chunks.end(), page,
                             [](u32 p, const Chunk& c) { return p < c.page; });
  if (it == chunks.begin()) return false;
  for (--it; it != chunks.end() && it->page < last; ++it) {
    if (it->codec != 8) {
      Log("UI texture data at page %u uses BCPack (codec %d), which is not "
          "supported yet.",
          it->page, it->codec);
      return false;
    }
    std::vector<u8> raw = file.read(it->offset, size_t(it->bound - it->offset));
    std::vector<u8> plain(size_t(it->pages) * PageBytes);
    InflateResult r =
        InflateZlib(raw.data(), raw.size(), plain.data(), plain.size());
    if (r.status != InflateStatus::Done &&
        r.status != InflateStatus::OutputFull)
      return false;
    u32 from = std::max(page, it->page),
        to = std::min(last, it->page + it->pages);
    if (to <= from) continue;
    size_t source = size_t(from - it->page) * PageBytes,
           target = size_t(from - page) * PageBytes;
    size_t length = std::min(size_t(to - from) * PageBytes, bytes - target);
    memcpy(out.data() + target, plain.data() + source, length);
  }
  return true;
}

bool TextureDatabase::load(u64 id, DictionaryTexture& out) const {
  auto found = records.find(id);
  if (found == records.end()) return false;
  const Record& record = found->second;
  out = DictionaryTexture();
  out.width = u16((record.descriptor & 0x3FFF) + 1);
  out.height = u16(((record.descriptor >> 14) & 0x3FFF) + 1);
  int code = int((record.descriptor >> 32) & 0xFF);
  size_t blockBytes;
  switch (code) {
    case 0x10:
    case 0x11:
      out.format = 98;
      blockBytes = 16;
      break;  // BC7
    case 0x38:
    case 0x39:
      out.format = 71;
      blockBytes = 8;
      break;  // BC1
    case 0x68:
    case 0x69:
      out.format = 77;
      blockBytes = 16;
      break;  // BC3
    default:
      Log("UI texture %016llX uses format code %02X, which is not supported "
          "yet.",
          (unsigned long long)id, code);
      return false;
  }
  size_t tileWidth = blockBytes == 16
                         ? 16
                         : 32;  // blocks per 4 KiB tile row; 16 rows per tile
  size_t across = (out.width + 3) / 4, down = (out.height + 3) / 4;
  size_t macrosAcross = (across + 4 * tileWidth - 1) / (4 * tileWidth),
         macrosDown = (down + 63) / 64;
  std::vector<u8> pixels;
  if (!readVirtual(u32(u32(record.location) >> 2),
                   macrosAcross * macrosDown * MacroBytes, pixels))
    return false;
  out.blocks.resize(across * down * blockBytes);
  for (size_t y = 0; y < down; ++y)
    for (size_t x = 0; x < across; ++x) {
      size_t inTile =
          blockBytes == 8
              ? ((x & 1) | ((y & 3) << 1) | ((x & 6) << 2) | ((y & 4) << 3) |
                 ((x & 8) << 3) | ((y & 8) << 4) | ((x & 16) << 4))
              : ((y & 3) | ((x & 3) << 2) | ((y & 4) << 2) | ((x & 4) << 3) |
                 ((y & 8) << 3) | ((x & 8) << 4));
      size_t tileX = x / tileWidth, tileY = y / 16;
      size_t inMacro = (tileY & 1) | ((tileX & 1) << 1) | ((tileY & 2) << 1) |
                       ((tileX & 2) << 2);
      size_t macro = (tileY / 4) * macrosAcross + tileX / 4;
      memcpy(&out.blocks[(y * across + x) * blockBytes],
             &pixels[(macro * 16 + inMacro) * TileBytes + inTile * blockBytes],
             blockBytes);
    }
  return true;
}

}  // namespace rage9re

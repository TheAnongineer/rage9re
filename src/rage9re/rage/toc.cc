// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/toc.h"

#include <cstring>

namespace rage9re {
namespace {

constexpr u64 kTagProtection = 0x286030A358A789FBull;
constexpr u64 kTagFile = 0x33F70DFAF2C50989ull;
constexpr u64 kTagHash64 = 0x73BCB72DCE74F11Full;
constexpr u64 kTagHash32 = 0xB7076B6245D35FB5ull;
constexpr u64 kTagResource = 0xBA180AFB232D1B4Bull;

const u8 kStage1Iv[16] = {0xfa, 0x0e, 0xd6, 0x53, 0x4c, 0xad, 0x7a, 0xc1,
                          0x0e, 0xc6, 0x5f, 0xba, 0xae, 0xd6, 0x01, 0xd6};

struct Column {
  u64 tag;
  u32 rows;
  u32 offset;
  u16 width;
};

void CbcDecrypt(const PayloadCipher& cipher, const PayloadCipher::Context& ctx,
                std::vector<u8>& buffer, size_t begin, size_t end,
                const u8 iv[16]) {
  if (begin > end || end > buffer.size())
    throw Error("TOC span outside the archive table");
  u8 previous[16];
  memcpy(previous, iv, 16);
  for (size_t at = begin; at + 16 <= end; at += 16) {
    u8 ciphertext[16];
    memcpy(ciphertext, buffer.data() + at, 16);
    u8 plain[16];
    cipher.decrypt16(ctx, ciphertext, plain);
    for (int k = 0; k < 16; ++k) buffer[at + k] = u8(plain[k] ^ previous[k]);
    memcpy(previous, ciphertext, 16);
  }
}

}  // namespace

const TocEntry* Toc::byAbsolute(u64 offset) const {
  auto it = absoluteIndex.find(offset);
  return it == absoluteIndex.end() ? nullptr : &list[it->second];
}

const TocEntry* Toc::byRelative(u64 offset) const {
  auto it = relativeIndex.find(offset);
  return it == relativeIndex.end() ? nullptr : &list[it->second];
}

std::unique_ptr<Toc> Toc::Decode(const Archive& archive, u64 base,
                                 const PayloadCipher& cipher) {
  const std::vector<u8> header = archive.read(base, 0x40);
  if (header.size() < 0x40 || memcmp(header.data(), "9FPR", 4) != 0)
    throw Error("no RPF9 header at " + Hex(base));
  const u32 tocEnd = Load<u32>(header.data() + 0x04);
  const u32 split = Load<u32>(header.data() + 0x08);
  const u16 count = Load<u16>(header.data() + 0x1A);
  const u32 fieldSize = Load<u32>(header.data() + 0x1C);
  const u16 columns = Load<u16>(header.data() + 0x20);
  const u16 secondary = Load<u16>(header.data() + 0x22);
  const u32 entries = Load<u32>(header.data() + 0x24);
  const u8 indexWidth = header[0x2C];
  const u32 tailBytes = Load<u32>(header.data() + 0x30);
  if (tocEnd < 0x40 || tocEnd > (64u << 20) || split < 0x40 || split > tocEnd ||
      columns == 0 || secondary > columns || entries == 0 ||
      (indexWidth != 1 && indexWidth != 2 && indexWidth != 4))
    throw Error("invalid RPF9 table header at " + Hex(base));

  std::vector<u8> table = archive.read(base, tocEnd);
  if (table.size() != tocEnd) throw Error("short RPF9 table at " + Hex(base));

  const u64 fieldStart = AlignUp(0x40 + u64(count) * 8, 16);
  const u64 stage1End = fieldStart + fieldSize - tailBytes;
  if (stage1End > tocEnd || fieldStart < 0x40)
    throw Error("invalid RPF9 field data");
  CbcDecrypt(cipher, cipher.context(0x10000001), table, 0x40, size_t(stage1End),
             kStage1Iv);

  std::unique_ptr<Toc> toc(new Toc());
  for (u16 i = 0; i < count; ++i) {
    const size_t rec = 0x40 + size_t(i) * 8;
    if (rec + 8 > table.size()) throw Error("short RPF9 section directory");
    const u16 type = Load<u16>(table.data() + rec);
    // Bytes +2 through +3 hold a section index that this reader does not need.
    const u32 offset = Load<u32>(table.data() + rec + 4);
    if (type != 1) continue;
    const u64 descriptor = fieldStart + offset;
    if (descriptor + 22 > table.size())
      throw Error("type 1 descriptor outside the table");
    const u32 selector = Load<u32>(table.data() + descriptor);
    const u16 algorithm = Load<u16>(table.data() + descriptor + 4);
    u8 iv[16];
    memcpy(iv, table.data() + descriptor + 6, 16);
    toc->stage2Selector_ = selector;
    toc->stage2Algorithm_ = algorithm;
    const PayloadCipher::Context& ctx = cipher.context(selector);
    CbcDecrypt(cipher, ctx, table, size_t(stage1End), split, iv);
    CbcDecrypt(cipher, ctx, table, split, tocEnd, iv);
    break;
  }

  const u64 columnStart = AlignUp(fieldStart + fieldSize, 16);
  if (columnStart + u64(columns) * 24 > tocEnd)
    throw Error("RPF9 column descriptors outside the table");
  std::vector<Column> descriptors;
  descriptors.reserve(columns);
  for (u16 i = 0; i < columns; ++i) {
    const u8* d = table.data() + columnStart + size_t(i) * 24;
    descriptors.push_back(Column{Load<u64>(d), Load<u32>(d + 8),
                                 Load<u32>(d + 12), Load<u16>(d + 16)});
  }

  const u16 primaryColumns = u16(columns - secondary);
  const u64 primaryMap = AlignUp(columnStart + u64(columns) * 24, indexWidth);
  const u64 primaryRows =
      AlignUp(primaryMap + u64(entries) * primaryColumns * indexWidth, 8);
  const u64 secondaryMap = AlignUp(split, indexWidth);
  const u64 secondaryRows =
      AlignUp(secondaryMap + u64(entries) * secondary * indexWidth, 8);

  auto indexAt = [&](u64 map, u32 entry, int column) -> u32 {
    const u64 at =
        map +
        (u64(entry) * (column < primaryColumns ? primaryColumns : secondary) +
         (column < primaryColumns ? column : column - primaryColumns)) *
            indexWidth;
    if (at + indexWidth > tocEnd) throw Error("RPF9 row map outside the table");
    if (indexWidth == 1) return table[size_t(at)];
    if (indexWidth == 2) return Load<u16>(table.data() + at);
    return Load<u32>(table.data() + at);
  };
  auto rowBytes = [&](int column, u32 entry) -> const u8* {
    const Column& d = descriptors[size_t(column)];
    const bool primary = column < primaryColumns;
    const u32 none = indexWidth == 1   ? 0xFF
                     : indexWidth == 2 ? 0xFFFF
                                       : 0xFFFFFFFFu;
    const u32 index =
        indexAt(primary ? primaryMap : secondaryMap, entry, column);
    if (index == none || index >= d.rows) return nullptr;
    const u64 at = (primary ? primaryRows : secondaryRows) + d.offset +
                   u64(index) * d.width;
    if (at + d.width > tocEnd) throw Error("RPF9 row outside the table");
    return table.data() + at;
  };

  for (u32 e = 0; e < entries; ++e) {
    TocEntry entry;
    entry.index = e;
    for (u16 c = 0; c < columns; ++c) {
      const u8* row = rowBytes(c, e);
      if (!row) continue;
      const Column& d = descriptors[c];
      if (d.tag == kTagFile && d.width >= 24) {
        const u64 w0 = Load<u64>(row), w1 = Load<u64>(row + 8),
                  w2 = Load<u64>(row + 16);
        entry.relative = (w0 & 0xFFFFFFFFFFull) * 16;
        entry.stored = u32((w1 & 0xFFFFFFFFFFull) * 16);
        entry.unpacked = u32(w2 & 0xFFFFFFFFFFFull);
        entry.extension = row[5];
        entry.resource = false;
      } else if (d.tag == kTagResource && d.width >= 20) {
        entry.stored = Load<u32>(row + 0x08) * 16;
        entry.relative = u64(Load<u32>(row + 0x0C)) * 16;
        entry.unpacked =
            (Load<u32>(row) & 0x7FFFFFF0u) + (Load<u32>(row + 4) & 0xFFFFFFF0u);
        entry.extension = row[0x10];
        entry.resource = true;
      } else if (d.tag == kTagHash64 && d.width >= 8) {
        entry.hash64 = Load<u64>(row);
      } else if (d.tag == kTagHash32 && d.width >= 4) {
        entry.hash32 = Load<u32>(row);
      } else if (d.tag == kTagProtection && d.width >= 22) {
        entry.protectedEntry = true;
        entry.protection.selector = Load<u32>(row);
        entry.protection.algorithm = Load<u16>(row + 4);
        memcpy(entry.protection.iv, row + 6, 16);
      }
    }
    entry.absolute = base + entry.relative;
    toc->absoluteIndex.emplace(entry.absolute, toc->list.size());
    toc->relativeIndex.emplace(entry.relative, toc->list.size());
    toc->list.push_back(entry);
  }
  return toc;
}

}  // namespace rage9re

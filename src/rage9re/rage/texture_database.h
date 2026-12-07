// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// A texture database pack (data\ttdb\ui\ttdb_ui.ttpf), which the UI style sheet
// addresses by 64-bit texture IDs (ported from the boot tool's
// TextureDatabase.cs). It is an RDS5 container:
//   0x00 "RDS5", u32 chunk count, u32 virtual size, ...
//   0x18 chunk table, one u64 per chunk: bits 0-25 file offset / 256, bits
//   26-29 codec (8 zlib;
//        1 and 7 BCPack, not supported), bits 32-51 virtual page (16 KiB). A
//        chunk inflates to the pages up to the next chunk's page.
//   then, on a 256-byte boundary, "ETPF", u32, u32 texture count, u32, one
//   16-byte record per texture ({u64 descriptor, u64 location}) and the sorted
//   u64 IDs.
// Descriptor: bits 0-13 width - 1, bits 14-27 height - 1, bits 32-39 format.
// Location: the virtual page << 2. Pixels use 64 KiB macro tiles of 4 x 4 Xbox
// 4 KiB tiles, macro tiles in rows, the 4 KiB tiles inside one in Morton order
// with the y bit first.
#ifndef RAGE9RE_RAGE_TEXTURE_DATABASE_H_
#define RAGE9RE_RAGE_TEXTURE_DATABASE_H_
#include <map>

#include "rage9re/rage/archives.h"
#include "rage9re/rage/texture_dictionary.h"

namespace rage9re {

class TextureDatabase {
 public:
  explicit TextureDatabase(const std::wstring& path);
  bool contains(u64 id) const { return records.count(id) != 0; }
  // Mip 0 as linear BC blocks (format 71 BC1, 77 BC3, 98 BC7); false when
  // absent or unreadable.
  bool load(u64 id, DictionaryTexture& out) const;
  size_t size() const { return records.size(); }

 private:
  struct Chunk {
    u64 offset = 0, bound = 0;
    int codec = 0;
    u32 page = 0, pages = 0;
  };
  struct Record {
    u64 descriptor = 0, location = 0;
  };
  bool readVirtual(u32 page, size_t bytes, std::vector<u8>& out) const;

  Archive file;
  std::vector<Chunk> chunks;  // sorted by page
  std::map<u64, Record> records;
};

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_TEXTURE_DATABASE_H_

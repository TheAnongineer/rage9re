// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// Native decoder for the RPF9 table of contents and the per-entry protection
// descriptors.
//
// The tables are encrypted in two stages:
//   stage 1: the section directory and its field data (selector 0x10000001,
//   algorithm 16, CBC);
//            it contains the type-1 descriptor {u32 selector, u16 algorithm,
//            u16 pad, u8 iv[16]};
//   stage 2: the directory tail plus the primary and secondary tables, using
//   that descriptor,
//            with the IV restarted at each span.
// Column descriptors and row maps then give each entry's file/resource storage
// row, name hashes, and (for protected entries) the 64-byte protection
// descriptor: {u32 selector, u16 algorithm, u16 pad, u8 iv[16], ...}. That
// descriptor is what PayloadCipher needs to decrypt the member.
#ifndef RAGE9RE_RAGE_TOC_H_
#define RAGE9RE_RAGE_TOC_H_

#include <map>
#include <memory>
#include <vector>

#include "rage9re/rage/archives.h"
#include "rage9re/rage/cipher.h"

namespace rage9re {

struct Protection {
  u32 selector = 0;
  u16 algorithm = 0;
  u8 iv[16] = {};
};

struct TocEntry {
  u32 index = 0;
  u64 relative = 0;  // offset from the archive start
  u64 absolute = 0;  // offset from the start of the source file
  u64 hash64 = 0;
  u32 hash32 = 0;
  u32 stored = 0, unpacked = 0;
  u8 extension = 0;
  bool resource = false;
  bool protectedEntry = false;
  Protection protection;
};

class Toc {
 public:
  // Decodes the table of the RPF9 archive that starts at `base` in `archive`.
  static std::unique_ptr<Toc> Decode(const Archive& archive, u64 base,
                                     const PayloadCipher& cipher);

  const std::vector<TocEntry>& entries() const { return list; }
  const TocEntry* byAbsolute(u64 offset) const;
  const TocEntry* byRelative(u64 offset) const;
  u32 stage2Selector() const { return stage2Selector_; }
  u32 stage2Algorithm() const { return stage2Algorithm_; }

 private:
  Toc() = default;
  std::vector<TocEntry> list;
  std::map<u64, size_t> absoluteIndex, relativeIndex;
  u32 stage2Selector_ = 0, stage2Algorithm_ = 0;
};

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_TOC_H_

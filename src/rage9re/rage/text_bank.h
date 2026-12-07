// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// A RAGE text bank resource (american_final.rpf, inside data.rpf). The resource
// is a virtual memory image based at 0x50000000: the u64 at 0x38 points to a
// block list of {u32 tag, u32 size, u64 pointer} records and the u16 at 0x4C
// counts them. Block 0 holds one 16-byte entry per string, whose second u64
// stores (offset << 20) | page, page p naming block p - 1. Block 2 is a hash
// table of 272-byte groups: 16 control bytes (0x80 marks an empty slot), then
// 16 slots of {u32 label hash, u32 0, u32 (index << 24) | 1, u32 index >> 8}.
// Labels are joaat hashes of the lower-case label name.
#ifndef RAGE9RE_RAGE_TEXT_BANK_H_
#define RAGE9RE_RAGE_TEXT_BANK_H_
#include <unordered_map>

#include "rage9re/rage/archives.h"

namespace rage9re {

class TextBank {
 public:
  explicit TextBank(std::vector<u8> resource);
  // The global text bank of package 1.0.2.1 (data.rpf + 0x19BE010, one zlib
  // stream).
  static TextBank LoadGame(const Archive& data);
  // A text bank resource whose first zlib stream starts at offset (the
  // per-language banks in data.rpf's data/lang/*_final.rpf archives).
  static TextBank LoadAt(const Archive& data, u64 offset);
  // The settings menu's text bank (data.rpf + 0x1B83010, two zlib chunks).
  static TextBank LoadSettings(const Archive& data);

  bool contains(const std::string& label) const {
    return indexOfLabel.count(Joaat(label.c_str())) != 0;
  }
  // The text of a label, or an empty string when the bank has none.
  std::string find(const std::string& label) const;
  // The text of a label by its hash (labels whose names are not known).
  std::string find(u32 labelHash) const;
  std::string text(size_t index) const;
  size_t size() const { return entries; }
  // Label hash of each entry index (0 when no hash slot names it).
  std::vector<u32> labels() const;

 private:
  u64 pointer(u64 value, u64 length) const;

  std::vector<u8> data;
  std::vector<u64> blockStart, blockSize;
  std::unordered_map<u32, size_t> indexOfLabel;
  size_t entries = 0;
};

// Reads one zlib stream (not a 64 KiB chain) that inflates to at most maxOutput
// bytes.
std::vector<u8> ReadStream(const Archive& archive, u64 offset,
                           size_t maxOutput);

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_TEXT_BANK_H_

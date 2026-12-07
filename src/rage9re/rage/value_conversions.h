// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The UI value conversion registry (data.rpf 0x1C330000, a gen9 PSO). UI
// documents name its conversions as "<owner>+<name>"
// (rage__fwuiValueConversionFromRegistry, and the StyleConversion of
// uiBehaviorStyledState: "common_controls+list_item_background"); the
// registry's root map is keyed by the joaat of that name and points at
// conversion objects of several classes. Known so far:
//   styled state (struct 90130782 / 066DF9EA): four style hashes, chosen by the
//   control's focus and
//     enabled state (focused+disabled, focused+enabled, neutral+disabled,
//     neutral+enabled);
//   dictionaries (7CA06CF1 hash -> hash, 8A722C91, 140C8EAF, 1A336FCE, ...)
//   with a default.
#ifndef RAGE9RE_RAGE_VALUE_CONVERSIONS_H_
#define RAGE9RE_RAGE_VALUE_CONVERSIONS_H_
#include <map>

#include "rage9re/rage/archives.h"

namespace rage9re {

class ValueConversions {
 public:
  void load(const Archive& data);
  bool loaded() const { return !entries.empty(); }
  size_t size() const { return entries.size(); }
  // The style (name hash) a styled-state conversion gives for a state; false
  // when the registry has no such conversion or it names no style for the
  // state.
  bool styledState(const std::string& sourceId, bool focused, bool enabled,
                   u32& style) const;

 private:
  struct Block {
    size_t start = 0, size = 0;
    u32 type = 0;
  };
  struct Entry {
    u32 type = 0;   // the conversion's struct type
    size_t at = 0;  // its offset in data
  };
  size_t resolve(u64 pointer, const Block** block) const;
  size_t member(u32 type, u32 name)
      const;  // offset of a struct member; SIZE_MAX when absent
  u32 u32At(size_t at) const;

  std::vector<u8> data;
  std::map<int, Block> blocks;
  std::map<u32, std::map<u32, size_t>>
      structs;  // type -> member name -> offset
  std::map<u32, Entry> entries;
};

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_VALUE_CONVERSIONS_H_

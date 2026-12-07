// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/value_conversions.h"

namespace rage9re {

namespace {
const u64 RegistryOffset =
    0x1C330000;  // one 64 KiB chunk (PSIN 0xAE20 + schema)
// Map pairs {u64 key, pointer value}: the root map's entries.
const u32 PairKey = 0x6098A50E, PairValue = 0x063FA3F2;
const u8 PointerType = 0x07;
// Styled-state conversion members, in the order the registry stores them.
const u32 FocusedDisabled = 0xC97B06E0, FocusedEnabled = 0xD54A5B42,
          NeutralDisabled = 0x4F247C5C, NeutralEnabled = 0xEAE4E11A;
}  // namespace

u32 ValueConversions::u32At(size_t at) const {
  if (at + 4 > data.size())
    throw Error("Value conversion read outside the registry.");
  return Load<u32>(data.data() + at);
}

size_t ValueConversions::resolve(u64 pointer, const Block** block) const {
  auto it = blocks.find(int(pointer & 0xFFFFF));
  u64 at = pointer >> 20;
  if (it == blocks.end() || at >= it->second.size)
    throw Error("Value conversion pointer outside its block.");
  *block = &it->second;
  return it->second.start + size_t(at);
}

size_t ValueConversions::member(u32 type, u32 name) const {
  auto s = structs.find(type);
  if (s == structs.end()) return SIZE_MAX;
  auto m = s->second.find(name);
  return m == s->second.end() ? SIZE_MAX : m->second;
}

void ValueConversions::load(const Archive& archive) {
  try {
    data = ReadChain(archive, RegistryOffset, 65536);
    if (data.size() < 16 || memcmp(data.data(), "PSIN", 4) != 0)
      throw Error("no PSIN section");
    size_t psinEnd = LoadBE32(data.data() + 4);
    auto aa = [&](size_t at) {
      if (at + 8 > data.size()) return false;
      for (int i = 0; i < 8; ++i)
        if (data[at + i] != 0xAA) return false;
      return true;
    };
    // Block table: 16-byte rows {8 x 0xAA, u32 type, u32 size}, ended by type
    // 70707070.
    std::vector<Block> table;
    size_t rows = 0;
    while (aa(16 + 16 * rows)) {
      u32 type = u32At(16 + 16 * rows + 8);
      ++rows;
      if (type == 0x70707070) break;
      Block b;
      b.type = type;
      b.size = u32At(16 + 16 * rows - 4);
      table.push_back(b);
    }
    size_t at = 16 + 16 * rows;
    blocks[1] = Block{at, u32At(12), 0};
    at += blocks[1].size;
    for (size_t i = 0; i < table.size(); ++i) {
      at = size_t(AlignUp(at, 16));
      table[i].start = at;
      if (at + table[i].size > psinEnd) throw Error("block outside PSIN");
      blocks[int(i + 2)] = table[i];
      at += table[i].size;
    }
    // LSCH: 32-byte struct records ({u64 id, 8 bytes, 8 x 0xAA, u32 size, u16,
    // u16 member count}), then 16-byte members ({u32 name, u32 offset, u8 type,
    // u8, u16, u32 reference}).
    if (psinEnd + 8 > data.size() ||
        memcmp(data.data() + psinEnd, "LSCH", 4) != 0)
      throw Error("no LSCH section");
    size_t body = psinEnd + 8, count = 0;
    while (aa(body + 32 * count + 16)) ++count;
    size_t m = body + 32 * count;
    std::map<u32, bool> pairTypes;
    for (size_t i = 0; i < count; ++i) {
      size_t record = body + 32 * i;
      u32 type = u32At(record);
      u32 size = u32At(record + 24);
      u16 members = Load<u16>(data.data() + record + 30);
      auto& offsets = structs[type];
      bool key = false, pointer = false;
      for (u16 k = 0; k < members; ++k, m += 16) {
        u32 name = u32At(m), offset = u32At(m + 4);
        if (name == 0x100) continue;
        offsets.emplace(name, offset);
        if (name == PairKey && offset == 0) key = true;
        if (name == PairValue && offset == 8 && data[m + 8] == PointerType)
          pointer = true;
      }
      if (key && pointer && size == 16) pairTypes[type] = true;
    }
    // The root map: every {name hash, pointer} pair.
    for (const auto& b : blocks) {
      if (!pairTypes.count(b.second.type)) continue;
      for (size_t p = 0; p + 16 <= b.second.size; p += 16) {
        u32 key = u32At(b.second.start + p);
        const Block* target = nullptr;
        size_t object =
            resolve(Load<u64>(data.data() + b.second.start + p + 8), &target);
        entries[key] = Entry{target->type, object};
      }
    }
    Log("UI value conversions: %zu in the registry.", entries.size());
  } catch (const Error& e) {
    entries.clear();
    Log("UI value conversions unavailable: %s", e.what());
  }
}

bool ValueConversions::styledState(const std::string& sourceId, bool focused,
                                   bool enabled, u32& style) const {
  auto it = entries.find(Joaat(sourceId.c_str()));
  if (it == entries.end()) return false;
  u32 name = focused ? (enabled ? FocusedEnabled : FocusedDisabled)
                     : (enabled ? NeutralEnabled : NeutralDisabled);
  size_t offset = member(it->second.type, name);
  if (offset == SIZE_MAX) return false;
  style = u32At(it->second.at + offset);
  return style != 0;
}

}  // namespace rage9re

// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/style_sheet.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace rage9re {

namespace {
// Struct types.
const u32 RootType = 0x5D09873F, GroupType = 0x61764C0C, EntryType = 0xEBBC845F,
          NodeType = 0x936422A6;
const u32 TextType = 0x817F7129, FillType = 0x6909EC99, ColorType = 0xB9FF6D54,
          ImageType = 0xF2AA5C5C;
const u32 Dictionary = 0x8E857C73, Texture = 0x5AAE9029,
          DatabaseTexture = 0x4374ABEB;
const u32 GradientType = 0xCB35F060, StopType = 0x4706E03D,
          LayoutHolderType = 0x8EB3D397, LayoutType = 0x6FEC1103;
// Members.
const u32 Groups = 0x9ED4821C, Name = 0x9D86E860, Entries = 0x702EFBD1,
          Nodes = 0x6FA8E478;
const u32 Children = 0xB4CA9F4D, States = 0xC5D72606, Level = 0x7C3938A2;
const u32 Font = 0x4F77C288, Size = 0x2A3F3AFD, Tracking = 0x2BAED8C4,
          Leading = 0x5783F24C;
const u32 FillValue = 0x2B97AE60, ColorName = 0x4E036667, Opacity = 0xBE14289F;
const u32 Stops = 0xB90290FE, From = 0x655DF3CD, To = 0x42C3AE99,
          StopPosition = 0x38A05778;
const u32 LayoutParams = 0x3518C7D8, TextCase = 0xB3CA61A2,
          TextHAlign = 0x551C3AE3, TextVAlign = 0x01F9E9B9;
const u32 StackParamsType = 0xB27652ED, StackPadding = 0x254553B2,
          StackOrientation = 0x74893BE4;
const u32 LayoutFloats[10] = {0x5137B1BD, 0x21BB0C13, 0x1B59899C, 0xD3BCA472,
                              0xDACCF529, 0x11510DCB, 0x96BEECA0, 0x52FDF336,
                              0x756E09E3, 0x7C4AC5F2};
const u32 HorizontalAlignment = 0xC59856D1, VerticalAlignment = 0xF9B3E658;
// Specialised layout: a holder whose LayoutParams member points at the panel's
// parameters; grid parameters hold columns and rows as {u64 pointer, u16 count,
// u16 capacity} arrays of tracks.
const u32 SpecializedHolderType = 0x0D061743, GridParamsType = 0x409448C7,
          Columns = 0xC5814F5C, Rows = 0x44DA2DE6;
const u32 TrackSize = 0xC052DEA7, TrackType = 0x3165B05D, TrackMin = 0xEBB52731,
          TrackMax = 0xDF03D633;
const u32 GradientRotation = 0x8D559FAF, GradientOffset = 0xDF24461C;
const u32 EffectType = 0x50465CD1, EffectSize = 0x45CF62C7;
const u32 RadiusType = 0x1B11554F, RadiusFirst = 0x20815F0A;
const u64 SheetOffset =
    0x1C33F000;  // nine 64 KiB chunks; the tenth (an LSNS tail) is not needed
}  // namespace

u32 StyleSheet::u32At(size_t at) const {
  if (at + 4 > data.size()) throw Error("Style sheet read outside its data.");
  return Load<u32>(data.data() + at);
}

void StyleSheet::load(const Archive& archive) {
  data = ReadChain(archive, SheetOffset, 9 * 65536);
  auto section = [&](const char* tag, size_t at) {
    if (at + 8 > data.size() || memcmp(data.data() + at, tag, 4) != 0)
      throw Error(Format("The style sheet lacks its %s section.", tag));
    return at;
  };
  auto matches = [&](size_t at, u8 value, size_t count) {
    if (at + count > data.size()) return false;
    for (size_t i = 0; i < count; ++i)
      if (data[at + i] != value) return false;
    return true;
  };
  size_t psin = section("PSIN", 0);
  size_t psinEnd = psin + LoadBE32(data.data() + psin + 4);
  readSchema(section("LSCH", psinEnd));

  std::vector<Block> table;
  size_t rows = 0;
  while (matches(psin + 16 + 16 * rows, 0xAA, 8)) {
    u32 type = u32At(psin + 16 + 16 * rows + 8);
    ++rows;
    if (type == 0x70707070) break;
    Block block;
    block.type = type;
    block.size = u32At(psin + 16 + 16 * rows - 4);
    table.push_back(block);
  }
  size_t at = psin + 16 + 16 * rows;
  blocks[1] = Block{at, u32At(psin + 12), 0};
  at += blocks[1].size;
  for (size_t i = 0; i < table.size(); ++i) {
    at = AlignUp(at, 16);
    table[i].start = at;
    if (at + table[i].size > psinEnd)
      throw Error("Style sheet block outside PSIN.");
    blocks[int(i + 2)] = table[i];
    at += table[i].size;
  }

  const Block* root = nullptr;
  for (const auto& b : blocks)
    if (b.second.type == RootType) root = &b.second;
  if (!root) throw Error("The style sheet has no root.");
  const u32 defaultTheme = Joaat("DEFAULT_THEME");
  size_t groupsField = root->start + offset(RootType, Groups);
  u32 groupCount = u32At(groupsField);
  size_t firstGroup = target(groupsField + 8, GroupType);
  for (u32 g = 0; g < groupCount; ++g) {
    size_t group = firstGroup + structs[GroupType].size * g;
    if (u32At(group + offset(GroupType, Name)) != defaultTheme) continue;
    size_t entriesField = group + offset(GroupType, Entries);
    u32 entryCount = u32At(entriesField);
    size_t firstEntry = target(entriesField + 8, EntryType);
    for (u32 e = 0; e < entryCount; ++e) {
      size_t entry = firstEntry + structs[EntryType].size * e;
      size_t field = entry + offset(EntryType, Nodes);
      u16 count = Load<u16>(data.data() + field + 8);
      std::vector<size_t> list;
      if (count) {
        size_t first = target(field, 0);
        for (u16 i = 0; i < count; ++i) {
          const Block* block = nullptr;
          size_t node = resolve(Load<u64>(data.data() + first + 8 * i), &block);
          if (block->type == NodeType) list.push_back(node);
        }
      }
      styles[u32At(entry + offset(EntryType, Name))] = list;
    }
  }
  if (styles.empty())
    throw Error("The style sheet has no DEFAULT_THEME styles.");
  Log("UI style sheet: %zu DEFAULT_THEME styles.", styles.size());
}

// LSCH: 32-byte struct records ({u64 id, flags, 8 x 0xAA, u32 size, u16 0, u16
// member count}), then 16-byte member records ({u32 name, u32 offset, u8 type,
// u8, u16, u32 reference}).
void StyleSheet::readSchema(size_t section) {
  size_t body = section + 8, count = 0;
  auto aa = [&](size_t at) {
    if (at + 8 > data.size()) return false;
    for (int i = 0; i < 8; ++i)
      if (data[at + i] != 0xAA) return false;
    return true;
  };
  while (aa(body + 32 * count + 16)) ++count;
  size_t member = body + 32 * count;
  for (size_t i = 0; i < count; ++i) {
    size_t record = body + 32 * i;
    Struct info;
    info.size = u32At(record + 24);
    u16 members = Load<u16>(data.data() + record + 30);
    for (u16 m = 0; m < members; ++m, member += 16) {
      u32 name = u32At(member);
      if (name != 0x100 && !info.offsets.count(name))
        info.offsets[name] = u32At(member + 4);
    }
    structs[u32At(record)] = info;
  }
}

size_t StyleSheet::resolve(u64 pointer, const Block** block) const {
  int index = int(pointer & 0xFFFFF);
  u64 at = pointer >> 20;
  auto it = blocks.find(index);
  if (it == blocks.end() || at >= it->second.size)
    throw Error("Style pointer outside its block.");
  *block = &it->second;
  return it->second.start + size_t(at);
}

size_t StyleSheet::target(size_t field, u32 expectedType) const {
  const Block* block = nullptr;
  size_t at = resolve(Load<u64>(data.data() + field), &block);
  if (expectedType && block->type != expectedType)
    throw Error("Style pointer to an unexpected type.");
  return at;
}

size_t StyleSheet::offset(u32 type, u32 member) const {
  auto s = structs.find(type);
  if (s == structs.end())
    throw Error(Format("Style schema lacks struct %08X.", type));
  auto m = s->second.offsets.find(member);
  if (m == s->second.offsets.end())
    throw Error(
        Format("Style schema lacks member %08X of %08X.", member, type));
  return m->second;
}

const std::vector<size_t>* StyleSheet::nodes(const std::string& style) const {
  u32 key = style.size() == 9 && style[0] == '#'
                ? u32(strtoul(style.c_str() + 1, nullptr, 16))
                : Joaat(style.c_str());
  auto it = styles.find(key);
  return it == styles.end() ? nullptr : &it->second;
}

bool StyleSheet::contains(const std::string& style) const {
  return nodes(style) != nullptr;
}

long StyleSheet::child(size_t node, u32 type) const {
  size_t field = node + offset(NodeType, Children);
  u16 count = Load<u16>(data.data() + field + 8);
  if (!count) return -1;
  size_t first = target(field, 0);
  for (u16 i = 0; i < count; ++i) {
    const Block* block = nullptr;
    size_t value = resolve(Load<u64>(data.data() + first + 8 * i), &block);
    if (block->type == type) return long(value);
  }
  return -1;
}

// The variant with the greatest level not above the requested one, among those
// without state conditions that carry a value of the requested kind (else the
// lowest such variant).
long StyleSheet::variant(const std::string& style, int level,
                         u32 childType) const {
  const std::vector<size_t>* list = nodes(style);
  if (!list) return -1;
  long best = -1, lowest = -1;
  int bestLevel = std::numeric_limits<int>::min(),
      lowestLevel = std::numeric_limits<int>::max();
  for (size_t node : *list) {
    if ((u32At(node + offset(NodeType, States)) & 0xFFFF) != 0 ||
        child(node, childType) < 0)
      continue;
    int nodeLevel = int(u32At(node + offset(NodeType, Level)));
    if (nodeLevel <= level && nodeLevel > bestLevel) {
      best = long(node);
      bestLevel = nodeLevel;
    }
    if (nodeLevel < lowestLevel) {
      lowest = long(node);
      lowestLevel = nodeLevel;
    }
  }
  return best >= 0 ? best : lowest;
}

bool StyleSheet::text(const std::string& style, int level,
                      UiTextStyle& out) const {
  long node = variant(style, level, TextType);
  if (node < 0) return false;
  size_t text = size_t(child(size_t(node), TextType));
  out = UiTextStyle();
  out.font = u32At(text + offset(TextType, Font));
  out.size = Load<u16>(data.data() + text + offset(TextType, Size));
  out.tracking = Load<float>(data.data() + text + offset(TextType, Tracking));
  out.leading = Load<float>(data.data() + text + offset(TextType, Leading));
  out.upperCase = int8_t(data[text + offset(TextType, TextCase)]) == 1;
  if (structs.at(TextType).offsets.count(TextHAlign)) {
    int h = data[text + offset(TextType, TextHAlign)],
        v = data[text + offset(TextType, TextVAlign)];
    out.hAlign = h <= 3 ? h : -1;  // 4: INVALID
    out.vAlign = v <= 2 ? v : -1;  // 3: INVALID
  }
  for (int i = 0; i < 6; ++i)
    out.flags[i] = data[text + offset(TextType, Size) + 2 + i];
  long fillNode = child(size_t(node), FillType);
  if (fillNode >= 0) {
    const Block* block = nullptr;
    size_t value = resolve(
        Load<u64>(data.data() + size_t(fillNode) + offset(FillType, FillValue)),
        &block);
    if (block->type == ColorType) {
      out.color = u32At(value + offset(ColorType, ColorName));
      out.opacity = int(u32At(value + offset(ColorType, Opacity)));
    }
  }
  long effect = child(size_t(node), EffectType);
  if (effect >= 0) {
    const Block* block = nullptr;
    size_t value = resolve(
        Load<u64>(data.data() + size_t(effect) + offset(EffectType, FillValue)),
        &block);
    if (block->type == ColorType) {
      out.outlineColor = u32At(value + offset(ColorType, ColorName));
      out.outlineOpacity = int(u32At(value + offset(ColorType, Opacity)));
      out.outlineSize = Load<float>(data.data() + size_t(effect) +
                                    offset(EffectType, EffectSize));
    }
  }
  return true;
}

bool StyleSheet::fill(const std::string& style, UiFillStyle& out) const {
  long node = variant(style, 1, FillType);
  if (node < 0) return false;
  size_t fillAt = size_t(child(size_t(node), FillType));
  out = UiFillStyle();
  long corners = child(size_t(node), RadiusType);
  if (corners >= 0)
    out.radius = std::max(0.0f, Load<float>(data.data() + size_t(corners) +
                                            offset(RadiusType, RadiusFirst)));
  long effect = child(size_t(node), EffectType);
  if (effect >= 0) {
    const Block* block = nullptr;
    size_t value = resolve(
        Load<u64>(data.data() + size_t(effect) + offset(EffectType, FillValue)),
        &block);
    if (block->type == ColorType) {
      out.strokeColor = u32At(value + offset(ColorType, ColorName));
      out.strokeOpacity = int(u32At(value + offset(ColorType, Opacity)));
      out.strokeSize = Load<float>(data.data() + size_t(effect) +
                                   offset(EffectType, EffectSize));
    }
  }
  const Block* block = nullptr;
  size_t value = resolve(
      Load<u64>(data.data() + fillAt + offset(FillType, FillValue)), &block);
  if (block->type == ColorType) {
    out.color = u32At(value + offset(ColorType, ColorName));
    out.opacity = int(u32At(value + offset(ColorType, Opacity)));
    return true;
  }
  if (block->type != GradientType) return false;
  size_t field = value + offset(GradientType, Stops);
  u16 count = Load<u16>(data.data() + field + 8);
  if (count) {
    size_t first = target(field, StopType);
    for (u16 i = 0; i < count; ++i) {
      size_t stop = first + structs.at(StopType).size * i;
      UiGradientStop s;
      s.position =
          Load<float>(data.data() + stop + offset(StopType, StopPosition));
      s.color = u32At(stop + offset(StopType, ColorName));
      s.opacity = int(u32At(stop + offset(StopType, Opacity)));
      out.stops.push_back(s);
    }
  }
  size_t from = value + offset(GradientType, From),
         to = value + offset(GradientType, To);
  out.from[0] = Load<float>(data.data() + from);
  out.from[1] = Load<float>(data.data() + from + 4);
  out.to[0] = Load<float>(data.data() + to);
  out.to[1] = Load<float>(data.data() + to + 4);
  out.rotation =
      Load<float>(data.data() + value + offset(GradientType, GradientRotation));
  size_t shift = value + offset(GradientType, GradientOffset);
  out.offset[0] = Load<float>(data.data() + shift);
  out.offset[1] = Load<float>(data.data() + shift + 4);
  return true;
}

std::string StyleSheet::describe(
    const std::string& style,
    const std::vector<std::string>& candidates) const {
  std::map<u32, std::string> names;
  for (const std::string& c : candidates) names[Joaat(c.c_str())] = c;
  const std::vector<size_t>* list = nodes(style);
  if (!list) return "not in DEFAULT_THEME\n";
  std::string out;
  // One struct's members; u64 values that are valid pointers are followed
  // (depth-limited).
  std::function<void(size_t, u32, int)> dump = [&](size_t value, u32 type,
                                                   int depth) {
    auto s = structs.find(type);
    std::string indent(size_t(depth) * 4 + 4, ' ');
    if (s == structs.end()) return;
    std::vector<std::pair<size_t, u32>> members;
    for (const auto& m : s->second.offsets)
      members.push_back({m.second, m.first});
    std::sort(members.begin(), members.end());
    for (const auto& m : members) {
      auto n = names.find(m.second);
      size_t at = value + m.first;
      if (at + 8 > data.size()) continue;
      out += Format("%s+%02zX %08X %-14s u32 %08X %08X f32 %g\n",
                    indent.c_str(), m.first, m.second,
                    n == names.end() ? "" : n->second.c_str(), u32At(at),
                    u32At(at + 4), double(Load<float>(data.data() + at)));
      if (depth >= 3) continue;
      u64 pointer = Load<u64>(data.data() + at);
      for (int field = 0; field < 2;
           ++field) {  // the pointer itself, or one after a {count, capacity}
                       // pair
        u64 p = field == 0
                    ? pointer
                    : (at + 16 <= data.size() ? Load<u64>(data.data() + at + 8)
                                              : 0);
        int index = int(p & 0xFFFFF);
        auto b = blocks.find(index);
        if (!p || b == blocks.end() || (p >> 20) >= b->second.size) continue;
        size_t target = b->second.start + size_t(p >> 20);
        u32 count = field == 0 ? Load<u16>(data.data() + at + 8) : u32At(at);
        out += Format("%s  -> block %d type %08X +%llX (count %u)\n",
                      indent.c_str(), index, b->second.type,
                      (unsigned long long)(p >> 20), count);
        auto ts = structs.find(b->second.type);
        size_t stride = ts == structs.end() ? 0 : ts->second.size;
        for (u32 k = 0; k < std::max(1u, std::min(count, 6u)) && stride; ++k)
          dump(target + k * stride, b->second.type, depth + 1);
        break;
      }
    }
  };
  for (size_t node : *list) {
    out += Format("node: states %08X level %u\n",
                  u32At(node + offset(NodeType, States)),
                  u32At(node + offset(NodeType, Level)));
    size_t field = node + offset(NodeType, Children);
    u16 count = Load<u16>(data.data() + field + 8);
    if (!count) continue;
    size_t first = target(field, 0);
    for (u16 i = 0; i < count; ++i) {
      const Block* block = nullptr;
      size_t value = resolve(Load<u64>(data.data() + first + 8 * i), &block);
      auto s = structs.find(block->type);
      out += Format("  child type %08X size %zu\n", block->type,
                    s == structs.end() ? size_t(0) : s->second.size);
      dump(value, block->type, 0);
    }
  }
  return out;
}

bool StyleSheet::stack(const std::string& style, int level, float& padding,
                       bool& horizontal) const {
  long node = variant(style, level, SpecializedHolderType);
  if (node < 0) return false;
  size_t holder = size_t(child(size_t(node), SpecializedHolderType));
  const Block* block = nullptr;
  size_t params =
      resolve(Load<u64>(data.data() + holder +
                        offset(SpecializedHolderType, LayoutParams)),
              &block);
  if (block->type != StackParamsType) return false;
  padding =
      Load<float>(data.data() + params + offset(StackParamsType, StackPadding));
  horizontal = u32At(params + offset(StackParamsType, StackOrientation)) ==
               0;  // PANEL_ORIENT_HORIZONTAL 0, VERTICAL 1
  return true;
}

bool StyleSheet::grid(const std::string& style, int level,
                      std::vector<UiTrackStyle>& rows,
                      std::vector<UiTrackStyle>& columns) const {
  rows.clear();
  columns.clear();
  long node = variant(style, level, SpecializedHolderType);
  if (node < 0) return false;
  size_t holder = size_t(child(size_t(node), SpecializedHolderType));
  const Block* block = nullptr;
  size_t params =
      resolve(Load<u64>(data.data() + holder +
                        offset(SpecializedHolderType, LayoutParams)),
              &block);
  if (block->type != GridParamsType) return false;
  auto read = [&](u32 member, std::vector<UiTrackStyle>& out) {
    size_t field = params + offset(GridParamsType, member);
    u16 count = Load<u16>(data.data() + field + 8);
    if (!count) return;
    const Block* items = nullptr;
    size_t first = resolve(Load<u64>(data.data() + field), &items);
    size_t stride = structs.at(items->type).size;
    for (u16 i = 0; i < count; ++i) {
      size_t at = first + stride * i;
      UiTrackStyle t;
      t.size = Load<float>(data.data() + at + offset(items->type, TrackSize));
      t.minSize = Load<float>(data.data() + at + offset(items->type, TrackMin));
      float max = Load<float>(data.data() + at + offset(items->type, TrackMax));
      if (max > 0 && max < 32678) t.maxSize = max;  // 32678 means unbounded
      u32 type = u32At(at + offset(items->type, TrackType));
      t.sizing = type == 0 ? 2 : type == 1 ? 1 : 0;
      out.push_back(t);
    }
  };
  read(Rows, rows);
  read(Columns, columns);
  return !rows.empty() || !columns.empty();
}

bool StyleSheet::image(const std::string& style, UiImageStyle& out) const {
  long node = variant(style, 1, ImageType);
  if (node < 0) return false;
  size_t at = size_t(child(size_t(node), ImageType));
  out.dictionary = Load<u64>(data.data() + at + offset(ImageType, Dictionary));
  out.texture = u32At(at + offset(ImageType, Texture));
  out.databaseTexture =
      Load<u64>(data.data() + at + offset(ImageType, DatabaseTexture));
  return true;
}

bool StyleSheet::layout(const std::string& style, int level,
                        UiLayoutStyle& out) const {
  long node = variant(style, level, LayoutHolderType);
  if (node < 0) return false;
  size_t holder = size_t(child(size_t(node), LayoutHolderType));
  size_t at = holder + offset(LayoutHolderType, LayoutParams);
  float values[10];
  for (int i = 0; i < 10; ++i) {
    float v =
        Load<float>(data.data() + at + offset(LayoutType, LayoutFloats[i]));
    values[i] = v >= std::numeric_limits<float>::max() ? std::nanf("") : v;
  }
  out.left = values[0];
  out.top = values[1];
  out.right = values[2];
  out.bottom = values[3];
  out.maxWidth = values[4];
  out.maxHeight = values[5];
  out.width = values[6];
  out.height = values[7];
  out.minWidth = values[8];
  out.minHeight = values[9];
  out.horizontal = int(u32At(at + offset(LayoutType, HorizontalAlignment)));
  out.vertical = int(u32At(at + offset(LayoutType, VerticalAlignment)));
  return true;
}

}  // namespace rage9re

// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/game/fwui.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iterator>

namespace rage9re {

// ---- substitutes
// -------------------------------------------------------------------------------

void UiSubstitutes::load(const std::wstring& path) {
  HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                            nullptr, OPEN_EXISTING, 0, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    Log("UI substitutes: %s not found; unknown palette colours and fonts fall "
        "back to defaults.",
        Narrow(path).c_str());
    return;
  }
  LARGE_INTEGER size{};
  GetFileSizeEx(file, &size);
  std::vector<u8> bytes(size_t(size.QuadPart));
  DWORD got = 0;
  ReadFile(file, bytes.data(), DWORD(bytes.size()), &got, nullptr);
  CloseHandle(file);
  document = ParseXml(bytes, Narrow(path));
  const XmlNode* root = document.get();
  if (const XmlNode* fontList = root->child("Fonts"))
    for (const XmlNode* f : fontList->all("Font")) {
      const std::string *alias = f->attribute("alias"),
                        *face = f->attribute("face");
      if (!alias || !face) continue;
      fonts[Joaat(alias->c_str())] = *face == "Title"  ? Face::Title
                                     : *face == "Bold" ? Face::Bold
                                                       : Face::Body;
    }
  if (const XmlNode* palette_node = root->child("Palette"))
    for (const XmlNode* c : palette_node->all("Color")) {
      // By name, or by hash (hash="EC236CD0") for palette entries whose names
      // are not known.
      const std::string *name = c->attribute("name"),
                        *hash = c->attribute("hash"),
                        *rgb = c->attribute("rgb"),
                        *alpha = c->attribute("alpha");
      int r = 0, g = 0, b = 0;
      if ((!name && !hash) || !rgb ||
          sscanf_s(rgb->c_str(), "%d,%d,%d", &r, &g, &b) != 3)
        continue;
      u32 key = name ? Joaat(name->c_str())
                     : u32(strtoul(hash->c_str(), nullptr, 16));
      colors[key] = u32(r & 255) | u32(g & 255) << 8 | u32(b & 255) << 16;
      if (alpha) alphas[key] = std::max(0, std::min(100, atoi(alpha->c_str())));
    }
  Log("UI substitutes: %zu palette colours and %zu font aliases from %s.",
      colors.size(), fonts.size(), Narrow(path).c_str());
}

void UiSubstitutes::loadViews(const std::wstring& path) {
  HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                            nullptr, OPEN_EXISTING, 0, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    Log("UI views: %s not found.", Narrow(path).c_str());
    return;
  }
  LARGE_INTEGER size{};
  GetFileSizeEx(file, &size);
  std::vector<u8> bytes(size_t(size.QuadPart));
  DWORD got = 0;
  ReadFile(file, bytes.data(), DWORD(bytes.size()), &got, nullptr);
  CloseHandle(file);
  viewDocuments.push_back(ParseXml(bytes, Narrow(path)));
  const XmlNode* views = viewDocuments.back()->child("NativeViews");
  Log("UI views: %zu from %s.", views ? views->all("View").size() : size_t(0),
      Narrow(path).c_str());
}

const XmlNode* UiSubstitutes::nativeView(const std::string& name) const {
  std::vector<const XmlNode*> roots;
  if (document) roots.push_back(document.get());
  for (const auto& d : viewDocuments) roots.push_back(d.get());
  for (const XmlNode* root : roots) {
    const XmlNode* views = root->child("NativeViews");
    if (!views) continue;
    for (const XmlNode* v : views->all("View")) {
      const std::string* n = v->attribute("name");
      if (n && *n == name && !v->children.empty())
        return v->children.front().get();
    }
  }
  return nullptr;
}

namespace {

// The engine's colour layout from a stored colour: 0x00BBGGRR plus alpha in
// percent. abgr: R in the low byte (as the package stores it), else 0xAARRGGBB.
void FromColor32(u32 c, bool abgr, u32& rgb, int& alpha) {
  u32 r = abgr ? c & 255 : (c >> 16) & 255, g = (c >> 8) & 255,
      b = abgr ? (c >> 16) & 255 : c & 255;
  rgb = r | g << 8 | b << 16;
  alpha = int(((c >> 24) & 255) * 100 + 127) / 255;
}

}  // namespace

bool UiSubstitutes::loadPalettePso(const std::vector<u8>& d,
                                   const std::string& source) {
  palette.clear();
  paletteAliases.clear();
  std::fill(std::begin(paletteDefaults), std::end(paletteDefaults), 0u);
  if (d.size() < 32 || memcmp(d.data(), "PSIN", 4) != 0) {
    Log("UI palette %s: not a PSIN document; the substitutes' colours are "
        "used.",
        source.c_str());
    return false;
  }
  // PSIN: the block table ({8 x AA, u32 type, u32 size} rows ending with type
  // 70707070), block 1 (the untabled region, its size at +12) right after it,
  // the tabled blocks 2.. 16-byte aligned.
  struct Block {
    size_t start = 0, size = 0;
    u32 type = 0;
  };
  const size_t psinEnd = std::min(d.size(), size_t(LoadBE32(d.data() + 4)));
  std::vector<Block> blocks(2);
  size_t rows = 0;
  std::vector<Block> table;
  for (;;) {
    size_t row = 16 + 16 * rows;
    if (row + 16 > psinEnd || std::any_of(d.begin() + row, d.begin() + row + 8,
                                          [](u8 b) { return b != 0xAA; }))
      break;
    ++rows;
    Block b;
    b.type = Load<u32>(d.data() + row + 8);
    b.size = Load<u32>(d.data() + row + 12);
    if (b.type == 0x70707070) break;
    table.push_back(b);
  }
  size_t at = 16 + 16 * rows;
  blocks[1] = Block{at, Load<u32>(d.data() + 12), 0};
  at += blocks[1].size;
  for (Block b : table) {
    at = size_t(AlignUp(at, 16));
    b.start = at;
    at += b.size;
    blocks.push_back(b);
  }
  auto inside = [&](const Block& b) { return b.start + b.size <= psinEnd; };
  // The root structure (0x40 bytes, the size of the exe's palette structure):
  // defaults at +0, the entries {pointer, u16 count} at +0x18 and the aliases
  // at +0x30, pointers as PSO pointers (block in the low 20 bits, byte offset
  // above). Its layout in the file is not confirmed; when its pointers do not
  // resolve, the entries are block 1 (whole 20-byte records) and no aliases.
  auto resolve = [&](u64 p, size_t bytes, size_t& out) {
    size_t index = size_t(p & 0xFFFFF), offset = size_t(p >> 20);
    if (index == 0 || index >= blocks.size() || !inside(blocks[index]) ||
        offset + bytes > blocks[index].size)
      return false;
    out = blocks[index].start + offset;
    return true;
  };
  size_t entries = 0, entryCount = 0, aliases = 0, aliasCount = 0;
  bool rooted = false;
  for (size_t i = 2; i < blocks.size() && !rooted; ++i) {
    const Block& b = blocks[i];
    if (b.size != 0x40 || !inside(b)) continue;
    const u8* r = d.data() + b.start;
    u16 ec = Load<u16>(r + 0x20), ac = Load<u16>(r + 0x38);
    size_t e = 0, a = 0;
    if (ec && resolve(Load<u64>(r + 0x18), size_t(ec) * 20, e) &&
        (!ac || resolve(Load<u64>(r + 0x30), size_t(ac) * 8, a))) {
      rooted = true;
      entries = e, entryCount = ec, aliases = a, aliasCount = ac;
      for (int v = 0; v < 4; ++v) paletteDefaults[v] = Load<u32>(r + 4 * v);
    }
  }
  if (!rooted) {
    if (!inside(blocks[1]) || blocks[1].size == 0 || blocks[1].size % 20 != 0) {
      Log("UI palette %s: PSIN block 1 (%zu bytes) is not a table of 20-byte "
          "colour entries; the substitutes' colours are used.",
          source.c_str(), blocks[1].size);
      return false;
    }
    entries = blocks[1].start;
    entryCount = blocks[1].size / 20;
  }
  // The exe keeps the entries sorted by hash (FUN_141eb59e0, binary search
  // FUN_1422fd8a0): a hash that does not ascend marks damaged data, and the
  // entries from there on are not used.
  size_t used = 0;
  u32 previous = 0;
  for (; used < entryCount; ++used) {
    const u8* e = d.data() + entries + 20 * used;
    u32 hash = Load<u32>(e);
    if (used && hash <= previous) break;
    previous = hash;
    palette[hash] = {Load<u32>(e + 4), Load<u32>(e + 8), Load<u32>(e + 12),
                     Load<u32>(e + 16)};
  }
  for (size_t i = 0; i < aliasCount; ++i)
    paletteAliases[Load<u32>(d.data() + aliases + 8 * i)] =
        Load<u32>(d.data() + aliases + 8 * i + 4);
  // Byte order: checked against the measured substitutes (R in the low byte in
  // this package).
  double lowError = 0, highError = 0;
  int compared = 0;
  for (const auto& known : colors) {
    auto it = palette.find(known.first);
    if (it == palette.end()) continue;
    for (int order = 0; order < 2; ++order) {
      u32 rgb = 0;
      int a = 0;
      FromColor32(it->second[0], order == 0, rgb, a);
      double e = 0;
      for (int ch = 0; ch < 3; ++ch)
        e += std::abs(int((rgb >> (8 * ch)) & 255) -
                      int((known.second >> (8 * ch)) & 255));
      (order == 0 ? lowError : highError) += e;
    }
    ++compared;
  }
  paletteAbgr = compared == 0 || lowError <= highError;
  Log("UI palette %s: %zu colours%s%s, %zu aliases; %s; byte order %s (%d "
      "measured colours compared, mean error %.1f).",
      source.c_str(), palette.size(),
      used < entryCount ? Format(" (%zu of %zu entries: the rest are not in "
                                 "hash order, damaged)",
                                 used, entryCount)
                              .c_str()
                        : "",
      rooted ? "" : " (from block 1; the root structure did not resolve)",
      paletteAliases.size(), rooted ? "defaults read" : "no defaults",
      paletteAbgr ? "R G B A" : "A R G B", compared,
      compared ? (paletteAbgr ? lowError : highError) / compared / 3 : 0.0);
  return !palette.empty();
}

bool UiSubstitutes::paletteColor(u32 nameHash, u32& argb) const {
  if (palette.empty()) return false;
  auto it = palette.find(nameHash);
  if (it == palette.end()) {
    // FUN_14231e960: a name the palette does not hold may stand for another
    // colour.
    auto alias = paletteAliases.find(nameHash);
    if (alias == paletteAliases.end()) return false;
    it = palette.find(alias->second);
    if (it == palette.end()) return false;
  }
  argb = it->second[size_t(std::max(0, std::min(3, paletteVariant)))];
  return true;
}

bool UiSubstitutes::color(u32 nameHash, u32& rgb, int* alpha) const {
  u32 argb = 0;
  if (paletteColor(nameHash, argb)) {
    int a = 100;
    FromColor32(argb, paletteAbgr, rgb, a);
    if (alpha) *alpha = a;
    return true;
  }
  auto it = colors.find(nameHash);
  if (it == colors.end()) return false;
  rgb = it->second;
  if (alpha) {
    auto a = alphas.find(nameHash);
    *alpha = a == alphas.end() ? 100 : a->second;
  }
  return true;
}

Face UiSubstitutes::font(u32 aliasHash) const {
  auto it = fonts.find(aliasHash);
  return it == fonts.end() ? Face::Body : it->second;
}

bool UiSubstitutes::reportMissingColor(u32 nameHash) const {
  if (!reported.insert(nameHash).second) return false;
  Log("UI palette colour %08X is unknown (not in %s); not drawn.", nameHash,
      palette.empty() ? "ui_substitutes.xml; the package palette is not loaded"
                      : "the package palette or ui_substitutes.xml");
  return true;
}

// ---- data
// --------------------------------------------------------------------------------------

void UiData::set(const std::string& path, const std::string& value) {
  auto it = values.find(path);
  if (it != values.end() && it->second == value) return;
  values[path] = value;
  ++version_;
}

void UiData::erase(const std::string& path) {
  if (values.erase(path) || lists.erase(path)) ++version_;
}

const std::string* UiData::get(const std::string& path) const {
  auto it = values.find(path);
  return it == values.end() ? nullptr : &it->second;
}

void UiData::setList(const std::string& path, std::vector<UiItem> items) {
  auto it = lists.find(path);
  if (it != lists.end() && it->second == items) return;
  lists[path] = std::move(items);
  ++version_;
}

const std::vector<UiItem>* UiData::list(const std::string& path) const {
  auto it = lists.find(path);
  return it == lists.end() ? nullptr : &it->second;
}

// ---- view
// --------------------------------------------------------------------------------------

namespace {

float Number(const XmlNode* node, float fallback) {
  if (!node) return fallback;
  const std::string* v = node->attribute("value");
  return v ? float(atof(v->c_str())) : fallback;
}

UiAlign AlignOf(const std::string& text, UiAlign fallback) {
  if (text.empty()) return fallback;
  if (text.find("LEFT") != std::string::npos ||
      text.find("TOP") != std::string::npos)
    return UiAlign::Start;
  if (text.find("RIGHT") != std::string::npos ||
      text.find("BOTTOM") != std::string::npos)
    return UiAlign::End;
  if (text.find("CENTER") != std::string::npos) return UiAlign::Center;
  if (text.find("STRETCH") != std::string::npos) return UiAlign::Stretch;
  return fallback;
}

bool Truthy(const std::string* v) {
  return v && !v->empty() && *v != "false" && *v != "0";
}

bool IsStack(const UiElement& e) {
  return e.type == "rage__fwuiStackPanel" ||
         e.type == "rage__fwuiVirtualizingStackPanel";
}
bool IsScroller(const UiElement& e) {
  return e.type == "rage__fwuiScrollViewer";
}
bool IsGrid(const UiElement& e) { return e.type == "rage__fwuiGrid"; }

std::vector<UiTrack> Tracks(const XmlNode* list) {
  std::vector<UiTrack> out;
  if (!list) return out;
  for (const auto& item : list->children) {
    UiTrack t;
    std::string type = item->childValue("type");
    t.size = Number(item->child("size"), 1);
    t.minSize = Number(item->child("minSize"), 0);
    t.maxSize = Number(item->child("maxSize"), INFINITY);
    t.sizing = type == "SIZING_TYPE_PIXEL"  ? 1
               : type == "SIZING_TYPE_AUTO" ? 2
                                            : 0;
    out.push_back(t);
  }
  return out;
}

u32 Blend(u32 a, u32 b, float t) {
  u32 out = 0;
  for (int i = 0; i < 4; ++i) {
    float x = float((a >> (8 * i)) & 255), y = float((b >> (8 * i)) & 255);
    out |= u32(std::max(0.0f, std::min(255.0f, x + (y - x) * t + 0.5f)))
           << (8 * i);
  }
  return out;
}

}  // namespace

UiView::UiView(const UiResources& resources, const StyleSheet& styles,
               const UiSubstitutes& substitutes, const TextBank& textBank,
               const XmlNode& rootNode)
    : resources(resources),
      styles(styles),
      substitutes(substitutes),
      textBank(textBank) {
  root_ = build(rootNode, rootNode.name, nullptr);
  resolveMasks(*root_);
  collectFocusable(*root_, focusables);
  if (!focusables.empty()) focusables.front()->focused = true;
  // The screen's hotkeys and the data that shows or hides their hints.
  if (const XmlNode* set = rootNode.child("BehaviorSet"))
    if (const XmlNode* behaviors = set->child("Behaviors"))
      for (const auto& b : behaviors->children) {
        const std::string* kind = b->attribute("type");
        if (!kind || *kind != "uiScreenHotkeyBehavior") continue;
        UiHotkey h;
        h.name = b->childValue("Name");
        h.hint = b->childValue("HintText");
        h.rawHint = b->childValue("RawHintText");
        h.message = b->childValue("Message");
        if (const XmlNode* op = b->child("FlowOp"))
          h.link = op->childValue("Link");
        if (const XmlNode* op = b->child("CodeEventOp"))
          if (const XmlNode* data = op->child("EventData"))
            h.event = data->childValue("data");
        if (const XmlNode* hv = b->child("HintVisible")) {
          const std::string* v = hv->attribute("value");
          h.staticVisible = h.visible = !v || *v != "false";
        }
        hotkeys_.push_back(h);
      }
  for (const UiBinding& b : root_->bindings)
    for (UiHotkey& h : hotkeys_) {
      const std::string prefix = "BehaviorSet.Behaviors." + h.name + ".";
      if (h.name.empty() || b.member.compare(0, prefix.size(), prefix) != 0)
        continue;
      const std::string member = b.member.substr(prefix.size());
      if (member == "HintVisible")
        h.visiblePath = b.path;
      else if (member == "Enabled")
        h.enabledPath = b.path;
      else if (member == "RawHintText")
        h.rawHintPath = b.path;
      else if (member == "HintText") {
        h.hintPath = b.path;
        h.hintValues = b.dictionary;
      }
    }
}

const UiHotkey* UiView::hotkey(const std::string& message, bool* exists) const {
  if (exists) *exists = false;
  for (const UiHotkey& h : hotkeys_) {
    if (h.message != message) continue;
    if (exists) *exists = true;
    if (h.enabled) return &h;
  }
  return nullptr;
}

// A mask names the element it masks by a path from itself: ^ steps to the
// parent, a name to the child of that name (searched below when it is not a
// direct child). Paths step through the object tree, where an element's
// Children list is a level of its own: from an element, ^ is its parent's
// Children (where a name picks a sibling: ^.PAN_Blur_Container) and ^.^ the
// parent itself (^.^.BehaviorSet.Behaviors.focusable.Focused).
UiElement* UiView::resolvePath(UiElement& from, const std::string& path) const {
  UiElement* at = &from;
  bool inChildren = false;
  size_t start = 0;
  while (at) {
    size_t end = path.find('.', start);
    std::string part = path.substr(
        start, end == std::string::npos ? std::string::npos : end - start);
    if (part == "^") {
      if (inChildren)
        inChildren = false;
      else {
        at = at->parent;
        inChildren = true;
      }
    } else if (part == "Children") {
      inChildren = true;
    } else if (!part.empty()) {
      inChildren = false;
      UiElement* found = nullptr;
      std::vector<UiElement*> queue{at};
      for (size_t q = 0; q < queue.size() && !found; ++q)
        for (auto& c : queue[q]->children) {
          if (c->name == part) {
            found = c.get();
            break;
          }
          queue.push_back(c.get());
        }
      at = found;
    }
    if (end == std::string::npos) break;
    start = end + 1;
  }
  return at;
}

void UiView::resolveMasks(UiElement& e) {
  if (e.mask && !e.maskPath.empty()) {
    UiElement* at = resolvePath(e, e.maskPath);
    if (at && at != &e) at->maskedBy = &e;
  }
  for (UiStyledState& s : e.styledStates) {
    s.targets.clear();
    for (const std::string& p : s.paths)
      if (UiElement* t = resolvePath(e, p)) s.targets.push_back(t);
  }
  for (auto& c : e.children) resolveMasks(*c);
}

void UiView::collectFocusable(UiElement& e, std::vector<UiElement*>& out) {
  if (e.focusable && e.visible) {
    out.push_back(&e);
    return;  // a focusable control inside a focusable row (a toggle's switch)
             // is part of the row
  }
  for (auto& c : e.children) collectFocusable(*c, out);
}

void UiView::moveFocus(int step) {
  if (focusables.empty()) return;
  int n = int(focusables.size());
  focusables[focusIndex]->focused = false;
  focusIndex = size_t(((int(focusIndex) + step) % n + n) % n);
  focusables[focusIndex]->focused = true;
}

const UiElement* UiView::focused() const {
  return focusables.empty() ? nullptr : focusables[focusIndex];
}

std::unique_ptr<UiElement> UiView::build(const XmlNode& node,
                                         const std::string& type,
                                         const UiItem* item) {
  auto e = std::make_unique<UiElement>();
  e->type = type;
  e->node = &node;
  e->item = item;
  e->name = node.childValue("Name");
  e->baseStyle = e->style = node.childValue("Style");
  e->color = node.childValue("Color");
  e->textLabel = node.childValue("Text");
  e->texture = node.childValue("Texture");
  e->textureDictionary = node.childValue("TextureDictionary");
  e->fillColorName = node.childValue("FillColor");
  e->rawText = node.childValue("RawText");
  if (const XmlNode* set = node.child("BehaviorSet"))
    if (const XmlNode* behaviors = set->child("Behaviors"))
      for (const auto& b : behaviors->children) {
        std::string slot = b->childValue("SlotType"),
                    symbol = b->childValue("SymbolName");
        const std::string* kind = b->attribute("type");
        if (kind && *kind == "uiMaskBehavior") {
          e->mask = true;
          if (const XmlNode* context = b->child("Context"))
            e->maskPath = context->childValue("Path");
        }
        if (kind && *kind == "uiVisibilityAnimationBehavior")
          e->animated = true;
        if (kind && *kind == "uiScreenFocusableBehavior") e->focusable = true;
        if (kind && (*kind == "uiBehaviorStyledState" ||
                     *kind == "uiBehaviorStyledStateMultiTarget" ||
                     *kind == "uiBehaviorStyledStateLocal")) {
          UiStyledState s;
          if (*kind == "uiBehaviorStyledStateLocal")
            s.paths.push_back(std::string());
          if (const XmlNode* conversion = b->child("StyleConversion"))
            s.source = conversion->childValue("SourceID");
          if (const XmlNode* context = b->child("Context"))
            s.paths.push_back(context->childValue("Path"));
          if (const XmlNode* contexts = b->child("Contexts"))
            for (const auto& c : contexts->children)
              s.paths.push_back(c->childValue("Path"));
          if (!s.source.empty() && !s.paths.empty())
            e->styledStates.push_back(s);
        }
        if (!slot.empty() && e->slot.empty()) e->slot = slot;
        if (!symbol.empty() && symbol != "flash.display.Sprite")
          e->symbol = symbol;
      }
  if (const XmlNode* set = node.child("BindingSet"))
    if (const XmlNode* links = set->child("LinkRequests"))
      for (const auto& link : links->children) {
        UiBinding b;
        if (const XmlNode* m = link->child("MemberPath"))
          b.member = m->childValue("Path");
        if (const XmlNode* s = link->child("BindingSetup")) {
          b.path = s->childValue("Path");
          b.absolute = s->childValue("PathType") == "PATH_ABSOLUTE";
        }
        if (const XmlNode* c = link->child("Converter")) {
          if (const XmlNode* creator = c->child("ItemCreator")) {
            b.itemTemplate = creator->childValue("DefaultType");
            if (const XmlNode* types = creator->child("TypeConverter"))
              if (const XmlNode* dict = types->child("Dictionary"))
                for (const auto& entry : dict->children)
                  if (const std::string* key = entry->attribute("key"))
                    b.typeTemplates[*key] = entry->value();
          }
          // rage__fwuiBoolHashValueConversion: a label for true and one for
          // false.
          if (c->child("OnTrue") || c->child("OnFalse")) {
            b.dictionary["true"] = b.dictionary["1"] = c->childValue("OnTrue");
            b.dictionary["false"] = b.dictionary["0"] =
                c->childValue("OnFalse");
          }
          b.fallback = c->childValue("Default");
          // rage__fwuiValueConversionFromRegistry common_controls+invert_bool:
          // a negation.
          const std::string source = c->childValue("SourceID");
          if (source.size() >= 12 &&
              source.compare(source.size() - 12, 12, "+invert_bool") == 0)
            b.invert = true;
          if (const XmlNode* invert = c->child("Invert")) {
            const std::string* v = invert->attribute("value");
            b.invert = v && *v == "true";
          }
          if (const XmlNode* d = c->child("ApplyDefault")) {
            const std::string* v = d->attribute("value");
            b.applyDefault = !v || *v != "false";
          }
          // rage__fwuiBoolValueConversion with TargetValue/Operator: a numeric
          // comparison (Visible = currentPageIndex == 1, selectedOptionIndex >=
          // 3, ...).
          if (const XmlNode* target = c->child("TargetValue")) {
            b.compare = true;
            b.op = c->childValue("Operator");
            if (const std::string* v = target->attribute("value"))
              b.target = float(atof(v->c_str()));
            if (const XmlNode* value = target->child("value")) {
              if (const std::string* v = value->attribute("value"))
                b.target = float(atof(v->c_str()));
              else if (!value->value().empty())
                b.target = float(atof(value->value().c_str()));
            } else if (!target->value().empty()) {
              b.target = float(atof(target->value().c_str()));
            }
          }
          if (const XmlNode* dict = c->child("Dictionary"))
            for (const auto& entry : dict->children)
              if (const std::string* key = entry->attribute("key")) {
                const std::string* v = entry->attribute(
                    "value");  // rage__fwuiIntIntDictionaryConversion
                b.dictionary[*key] = v ? *v : entry->value();
              }
        }
        if (!b.member.empty()) e->bindings.push_back(b);
      }
  if (const XmlNode* sp = node.child("SpecializedLayoutParams")) {
    const std::string* kind = sp->attribute("type");
    if (kind && *kind == "rage__StackPanelParams") {
      e->ownStack = true;
      e->padding = Number(sp->child("padding"), 0);
      e->horizontal =
          sp->childValue("orientation") == "PANEL_ORIENT_HORIZONTAL";
    } else if (kind && *kind == "rage__GridParams") {
      e->rows = Tracks(sp->child("rows"));
      e->columns = Tracks(sp->child("columns"));
      e->ownTracks = !e->rows.empty() || !e->columns.empty();
    }
  }
  if (const XmlNode* dp = node.child("DependencyLayoutParams")) {
    e->row = int(Number(dp->child("row"), 0));
    e->column = int(Number(dp->child("column"), 0));
    e->rowSpan = std::max(1, int(Number(dp->child("rowSpan"), 1)));
    e->columnSpan = std::max(1, int(Number(dp->child("columnSpan"), 1)));
  }
  if (const XmlNode* visible = node.child("Visible")) {
    const std::string* v = visible->attribute("value");
    e->staticVisible = !v || *v != "false";
  }
  if (const XmlNode* radius = node.child("RadiusProperties"))
    e->radius = Number(radius->child("RadiusX"), 0);
  if (const XmlNode* alpha = node.child("Alpha"))
    e->opacity = std::max(0.0f, std::min(1.0f, Number(alpha, 100) / 100));
  // FillProperties: an inline gradient (rage__fwuiGradientParameters: Records
  // of ratio, colour and alpha, and a rotation like the style sheet's).
  if (const XmlNode* fp = node.child("FillProperties"))
    if (const XmlNode* params = fp->child("FillParameters"))
      if (const XmlNode* records = params->child("Records")) {
        for (const auto& r : records->children) {
          UiGradientStop s;
          s.position = Number(r->child("Ratio"), 0);
          s.color = Joaat(r->childValue("Color").c_str());
          s.opacity = int(Number(r->child("Alpha"), 100));
          e->fill.stops.push_back(s);
        }
        e->fill.rotation = Number(params->child("Rotation"), 0);
        e->ownFill = !e->fill.stops.empty();
      }
  if (e->animated) e->alpha = 0;
  applyLayout(*e);
  if (const XmlNode* kids = node.child("Children"))
    for (const auto& k : kids->children) {
      const std::string* t = k->attribute("type");
      e->children.push_back(build(*k, t ? *t : k->name, item));
      e->children.back()->parent = e.get();
    }
  return e;
}

// The style's layout first, then the element's own LayoutParams. A size counts
// when its content mode is RAW (or when no mode is given); AUTO sizes to the
// content or stretches.
void UiView::applyLayout(UiElement& e) const {
  e.width = e.height = NAN;
  e.minWidth = e.minHeight = 0;
  e.maxWidth = e.maxHeight = INFINITY;
  for (float& m : e.margin) m = 0;
  e.h = e.v = UiAlign::Stretch;
  if (IsGrid(e) && !e.ownTracks) {
    e.rows.clear();
    e.columns.clear();
    std::vector<UiTrackStyle> rows, columns;
    if (!e.style.empty() && styles.loaded() &&
        styles.grid(e.style, textLevel, rows, columns)) {
      for (const UiTrackStyle& t : rows)
        e.rows.push_back({t.sizing, t.size, 0, 0, t.minSize, t.maxSize});
      for (const UiTrackStyle& t : columns)
        e.columns.push_back({t.sizing, t.size, 0, 0, t.minSize, t.maxSize});
    }
  }
  // A stack panel without its own StackPanelParams takes its style's
  // (PAGINATION_INDICATOR_LARGE: horizontal, padding 16).
  if (IsStack(e) && !e.ownStack && !e.style.empty() && styles.loaded()) {
    float padding = 0;
    bool horizontal = false;
    if (styles.stack(e.style, textLevel, padding, horizontal)) {
      e.padding = padding;
      e.horizontal = horizontal;
    }
  }
  UiLayoutStyle ls;
  if (!e.style.empty() && styles.loaded() &&
      styles.layout(e.style, textLevel, ls)) {
    const float* sides[4] = {&ls.left, &ls.top, &ls.right, &ls.bottom};
    for (int i = 0; i < 4; ++i)
      if (!std::isnan(*sides[i])) e.margin[i] = *sides[i];
    if (!std::isnan(ls.width)) e.width = ls.width;
    if (!std::isnan(ls.height)) e.height = ls.height;
    if (!std::isnan(ls.minWidth)) e.minWidth = ls.minWidth;
    if (!std::isnan(ls.minHeight)) e.minHeight = ls.minHeight;
    if (!std::isnan(ls.maxWidth)) e.maxWidth = ls.maxWidth;
    if (!std::isnan(ls.maxHeight)) e.maxHeight = ls.maxHeight;
    const UiAlign aligns[4] = {UiAlign::Start, UiAlign::Center, UiAlign::End,
                               UiAlign::Stretch};
    if (ls.horizontal >= 0 && ls.horizontal < 4) e.h = aligns[ls.horizontal];
    if (ls.vertical >= 0 && ls.vertical < 4) e.v = aligns[ls.vertical];
  }
  const XmlNode* lp = e.node->child("LayoutParams");
  if (!lp) return;
  float width = NAN, height = NAN;
  int widthMode = -1, heightMode = -1;
  for (const auto& c : lp->children) {
    const std::string& n = c->name;
    float v = Number(c.get(), NAN);
    if (n == "width")
      width = v;
    else if (n == "height")
      height = v;
    else if (n == "leftMargin")
      e.margin[0] = v;
    else if (n == "topMargin")
      e.margin[1] = v;
    else if (n == "rightMargin")
      e.margin[2] = v;
    else if (n == "bottomMargin")
      e.margin[3] = v;
    else if (n == "minWidth")
      e.minWidth = v;
    else if (n == "minHeight")
      e.minHeight = v;
    else if (n == "maxWidth")
      e.maxWidth = v;
    else if (n == "maxHeight")
      e.maxHeight = v;
    else if (n == "widthContentMode")
      widthMode = c->value() == "CONTENT_MODE_RAW" ? 1 : 0;
    else if (n == "heightContentMode")
      heightMode = c->value() == "CONTENT_MODE_RAW" ? 1 : 0;
    else if (n == "horizontalAlignment")
      e.h = AlignOf(c->value(), e.h);
    else if (n == "verticalAlignment")
      e.v = AlignOf(c->value(), e.v);
  }
  if (widthMode == 1 || (widthMode < 0 && !std::isnan(width)))
    e.width = width;
  else if (widthMode == 0)
    e.width = NAN;
  if (heightMode == 1 || (heightMode < 0 && !std::isnan(height)))
    e.height = height;
  else if (heightMode == 0)
    e.height = NAN;
}

const std::string* UiView::lookup(const UiElement& e, const UiBinding& b,
                                  const UiData& data) const {
  static const std::string yes = "true", no = "false";
  // A behaviour's state on an element named by a local path
  // (^.^.BehaviorSet.Behaviors.focusable.Focused).
  size_t behaviors =
      b.absolute ? std::string::npos : b.path.find("BehaviorSet.Behaviors.");
  if (behaviors != std::string::npos) {
    std::string owner =
        behaviors ? b.path.substr(0, behaviors - 1) : std::string();
    UiElement* at = owner.empty()
                        ? const_cast<UiElement*>(&e)
                        : resolvePath(const_cast<UiElement&>(e), owner);
    const std::string focused = ".Focused", linear = ".FocusLinearIndex";
    if (at && b.path.size() > focused.size() &&
        b.path.compare(b.path.size() - focused.size(), focused.size(),
                       focused) == 0)
      return at->focused ? &yes : &no;
    if (at && b.path.size() > linear.size() &&
        b.path.compare(b.path.size() - linear.size(), linear.size(), linear) ==
            0) {
      int index = 0, position = 0;
      for (const UiElement* f : focusables) {
        bool inside = false;
        for (const UiElement* p = f; p && !inside; p = p->parent)
          inside = p == at;
        if (!inside) continue;
        ++index;
        if (f->focused) position = index;
      }
      std::string& out = computed[b.path];
      out = position ? Format("%d", position) : std::string();
      return &out;
    }
    return nullptr;
  }
  if (!b.absolute) {
    static const char* states[3] = {".HasItemsOutOfView", ".HasItemsAbove",
                                    ".HasItemsBelow"};
    for (int s = 0; s < 3; ++s) {
      std::string state = states[s];
      if (b.path.size() <= state.size() ||
          b.path.compare(b.path.size() - state.size(), state.size(), state) !=
              0)
        continue;
      UiElement* at =
          resolvePath(const_cast<UiElement&>(e),
                      b.path.substr(0, b.path.size() - state.size()));
      if (!at) return nullptr;
      bool above = at->scroll > 0.5f,
           below = at->scroll + at->rect.h < at->content - 0.5f;
      return (s == 0 ? above || below : s == 1 ? above : below) ? &yes : &no;
    }
  }
  if (!b.absolute && e.item) {
    auto it = e.item->find(b.path);
    return it == e.item->end() ? nullptr : &it->second;
  }
  return data.get(b.path);
}

std::string UiView::labelText(const std::string& label) const {
  if (label.size() == 9 && label[0] == '#') {
    u32 hash = u32(strtoul(label.c_str() + 1, nullptr, 16));
    std::string text = textBank.find(hash);
    if (text.empty() && fallbackBank) text = fallbackBank->find(hash);
    return text;
  }
  std::string text = textBank.find(label);
  if (text.empty() && fallbackBank) text = fallbackBank->find(label);
  return text;
}

// After item creators rebuilt children: the focusable elements again, keeping
// the focused one when it still exists (else the same position, else the
// first).
void UiView::refreshFocus() {
  const UiElement* previous = focused();
  focusables.clear();
  collectFocusable(*root_, focusables);
  size_t keep = std::min(
      focusIndex, focusables.empty() ? size_t(0) : focusables.size() - 1);
  for (size_t i = 0; i < focusables.size(); ++i)
    if (focusables[i] == previous) keep = i;
  for (UiElement* f : focusables) f->focused = false;
  focusIndex = keep;
  if (!focusables.empty()) focusables[focusIndex]->focused = true;
  focusDirty = false;
}

void UiView::animateRoot(float from, float to, float seconds, bool quad,
                         float delay) {
  rootTween = RootTween();
  rootTween.active = true;
  rootTween.started =
      true;  // the screen fade no longer applies once a tween has run
  rootTween.quad = quad;
  rootTween.from = from;
  rootTween.to = to;
  rootTween.seconds = std::max(0.0f, seconds);
  rootTween.delay = std::max(0.0f, delay);
  root_->opacity = std::max(0.0f, std::min(1.0f, from));
}

void UiView::update(const UiData& data, double seconds) {
  if (rootTween.active) {
    float dt = float(seconds);
    if (rootTween.delay > 0) {
      float used = std::min(rootTween.delay, dt);
      rootTween.delay -= used;
      dt -= used;
    }
    if (rootTween.delay <= 0) {
      rootTween.time += dt;
      float p = rootTween.seconds > 0
                    ? std::min(1.0f, rootTween.time / rootTween.seconds)
                    : 1.0f;
      // QUAD: quadratic ease in and out.
      float k = !rootTween.quad ? p
                : p < 0.5f      ? 2 * p * p
                                : 1 - (2 - 2 * p) * (2 - 2 * p) / 2;
      root_->opacity = std::max(
          0.0f,
          std::min(1.0f, rootTween.from + (rootTween.to - rootTween.from) * k));
      if (p >= 1) rootTween.active = false;
    }
  } else if (root_->type == "UIScreen" && root_->opacity < 1 &&
             !rootTween.started) {
    root_->opacity =
        screenFade > 0
            ? std::min(1.0f, root_->opacity + float(seconds) / screenFade)
            : 1.0f;
  }
  updateElement(*root_, data, seconds);
  if (focusDirty) refreshFocus();
  for (UiHotkey& h : hotkeys_) {
    if (!h.visiblePath.empty()) {
      const std::string* v = data.get(h.visiblePath);
      h.visible = v ? Truthy(v) : h.staticVisible;
    }
    if (!h.enabledPath.empty()) {
      const std::string* v = data.get(h.enabledPath);
      h.enabled = !v || Truthy(v);
    }
    if (!h.rawHintPath.empty())
      if (const std::string* v = data.get(h.rawHintPath)) h.rawHint = *v;
    if (!h.hintPath.empty())
      if (const std::string* v = data.get(h.hintPath)) {
        auto it = h.hintValues.find(*v);
        h.hint = it != h.hintValues.end() ? it->second : *v;
      }
  }
}

void UiView::updateElement(UiElement& e, const UiData& data, double seconds) {
  // A styled state of an ancestor replaces the authored style; a bound style
  // (the radar size, for example) replaces either.
  std::string style = e.stateStyle.empty() ? e.baseStyle : e.stateStyle;
  for (const UiBinding& b : e.bindings) {
    if (b.member != "Style") continue;
    const std::string* v = lookup(e, b, data);
    if (v && !b.dictionary.empty()) {
      auto it = b.dictionary.find(*v);
      if (it != b.dictionary.end())
        style = it->second;
      else if (b.applyDefault && !b.fallback.empty())
        style = b.fallback;
    } else if (v) {
      style = *v;
    } else if (b.applyDefault && !b.fallback.empty()) {
      style = b.fallback;
    }
  }
  if (style != e.style) {
    e.style = style;
    applyLayout(e);
  }

  // Shown: by the engine's slot when the element has one, else by its authored
  // Visible; a bound Visible value narrows that when the data store holds it.
  bool want = e.slot.empty() ? e.staticVisible : shown.count(e.slot) != 0;
  std::string raw, label;
  auto converted = [&](const UiBinding& b,
                       const std::string* v) -> const std::string* {
    if (v && b.compare) {
      static const std::string yes = "true", no = "false";
      float value = float(atof(v->c_str()));
      const std::string& op = b.op;
      bool ok = op.empty() || op == "EQUAL" ? value == b.target
                : op == "NOT_EQUAL"         ? value != b.target
                : op == "GREATER_EQUAL"     ? value >= b.target
                : op == "GREATER"           ? value > b.target
                : op == "LESS_EQUAL"        ? value <= b.target
                : op == "LESS"              ? value < b.target
                                            : value == b.target;
      return ok ? &yes : &no;
    }
    if (v && !b.conversionId.empty()) {
      auto table = conversionsById.find(b.conversionId);
      if (table != conversionsById.end()) {
        auto it = table->second.find(*v);
        if (it != table->second.end()) return &it->second;
      }
    }
    if (!v || b.dictionary.empty()) return v;
    auto it = b.dictionary.find(*v);
    if (it != b.dictionary.end()) return &it->second;
    return b.applyDefault && !b.fallback.empty() ? &b.fallback : v;
  };
  for (size_t bi = 0; bi < e.bindings.size(); ++bi) {
    const UiBinding& b = e.bindings[bi];
    if (b.member == "Minimum" || b.member == "Maximum" || b.member == "Value") {
      if (const std::string* v = lookup(e, b, data))
        e.meter[b.member == "Minimum"   ? 0
                : b.member == "Maximum" ? 1
                                        : 2] = float(atof(v->c_str()));
    }
    if (b.member == "Visible") {
      if (const std::string* v = converted(b, lookup(e, b, data)))
        want = e.slot.empty() ? Truthy(v) != b.invert
                              : want && (Truthy(v) != b.invert);
    } else if (b.member == "Enabled") {
      if (const std::string* v = converted(b, lookup(e, b, data)))
        e.enabled = Truthy(v) != b.invert;
    } else if (b.member == "StyleLevel") {
      if (const std::string* v = lookup(e, b, data))
        e.styleLevel = atoi(v->c_str());
    } else if (b.member == "Color") {
      if (const std::string* v = converted(b, lookup(e, b, data))) e.color = *v;
    } else if (b.member == "Texture") {
      if (const std::string* v = converted(b, lookup(e, b, data)))
        e.texture = *v;
    } else if (b.member == "FillColor") {
      if (const std::string* v = converted(b, lookup(e, b, data)))
        e.fillColorName = *v;
    } else if (b.member.compare(0, 24, "BindingSet.LinkRequests.") == 0 &&
               b.member.size() > 37 &&
               b.member.compare(b.member.size() - 13, 13, ".ConversionID") ==
                   0) {
      // A converter chosen by data: the link request it names converts through
      // it.
      size_t index = size_t(atoi(b.member.c_str() + 24));
      if (const std::string* v = lookup(e, b, data))
        if (index < e.bindings.size()) e.bindings[index].conversionId = *v;
    } else if (b.member == "Alpha") {
      if (const std::string* v = converted(b, lookup(e, b, data)))
        e.opacity =
            std::max(0.0f, std::min(1.0f, float(atof(v->c_str())) / 100));
    } else if (b.member == "RawText" ||
               (b.member.size() > 17 &&
                b.member.compare(b.member.size() - 17, 17,
                                 ".RequestedRawText") == 0)) {
      // (uiTextAnimatedBehavior.RequestedRawText: the text it animates to)
      if (const std::string* v = converted(b, lookup(e, b, data))) raw = *v;
    } else if (b.member == "Text") {
      if (const std::string* v = converted(b, lookup(e, b, data))) label = *v;
    } else if (b.member == "Children" && !b.itemTemplate.empty()) {
      // An item creator: one instance of the template prefab per item of the
      // bound list.
      const std::vector<UiItem>* items =
          b.absolute || !e.item ? data.list(b.path) : nullptr;
      if (e.itemsVersion != data.version()) {
        e.itemsVersion = data.version();
        size_t count = items ? items->size() : 0;
        bool same = count == e.itemsBuilt && count == e.children.size();
        for (size_t i = 0; same && i < count; ++i)
          same = e.children[i]->item == &(*items)[i];
        if (!same) {
          e.children.clear();
          for (size_t i = 0; i < count; ++i) {
            // The template: by the item's Type through the creator's type
            // dictionary, else the default.
            std::string id = b.itemTemplate;
            auto type = (*items)[i].find("Type");
            if (type != (*items)[i].end()) {
              auto mapped = b.typeTemplates.find(type->second);
              if (mapped != b.typeTemplates.end()) id = mapped->second;
            }
            const XmlNode* prefab =
                prefabLoader ? prefabLoader(id) : resources.prefab(id);
            const XmlNode* object =
                prefab ? prefab->child("PrefabObject") : nullptr;
            if (!object) {
              Log("UI template %s is not in the package.", id.c_str());
              continue;
            }
            const std::string* t = object->attribute("type");
            e.children.push_back(
                build(*object, t ? *t : object->name, &(*items)[i]));
            e.children.back()->parent = &e;
            resolveMasks(*e.children.back());
          }
          e.itemsBuilt = count;
          focusDirty = true;
        }
      }
    }
  }
  if (e.animated) {
    // ANIMATED_SHOW / ANIMATED_HIDE: an alpha fade, hidden once fully faded
    // out.
    float step = float(seconds);
    e.alpha =
        want ? std::min(1.0f, e.alpha + (fadeIn > 0 ? step / fadeIn : 1.0f))
             : std::max(0.0f, e.alpha - (fadeOut > 0 ? step / fadeOut : 1.0f));
    e.visible = want || e.alpha > 0;
  } else {
    e.visible = want;
  }
  if (e.type == "UIText") {
    if (!raw.empty())
      e.text = raw.size() == 9 && raw[0] == '#' ? labelText(raw) : raw;
    else if (!label.empty()) {
      // A data-bound Text usually names a label; native states also supply
      // literals (the boot adjustments' titles and option names), which are
      // shown as given.
      std::string text = labelText(label);
      e.text = text.empty() ? label : text;
    } else if (!e.rawText.empty())
      e.text = e.rawText;
    else if (!e.textLabel.empty())
      e.text = labelText(e.textLabel);
    else
      e.text.clear();
  }
  if (conversions && conversions->loaded())
    for (const UiStyledState& s : e.styledStates) {
      u32 hash = 0;
      std::string next =
          conversions->styledState(s.source, e.focused, e.enabled, hash)
              ? Format("#%08X", hash)
              : std::string();
      for (UiElement* t : s.targets) t->stateStyle = next;
    }
  for (auto& child : e.children) updateElement(*child, data, seconds);
}

// ---- text
// --------------------------------------------------------------------------------------

// Rich text: ~b~ toggles bold, ~n~ breaks the line; other ~TOKENS~ (input
// icons, blips) are not drawn yet.
std::vector<std::vector<UiView::TextRun>> UiView::textLines(
    const UiElement& e, const Hud& hud, float maxWidthHud, float& sizeHud,
    float& widestHud) const {
  UiTextStyle ts;
  Face base = Face::Body;
  sizeHud = 26;
  if (!e.style.empty() && styles.loaded() &&
      styles.text(e.style, levelOf(e), ts)) {
    base = substitutes.font(ts.font);
    sizeHud = ts.size / 2.0f;
  }
  std::vector<std::vector<TextRun>> lines(1);
  widestHud = 0;
  // ParagraphStyle SINGLELINE: the text field does not wrap (explicit line
  // breaks still break).
  if (e.node && e.node->childValue("ParagraphStyle") == "SINGLELINE")
    maxWidthHud = INFINITY;
  std::string upper;
  if (ts.upperCase) {
    upper = e.text;
    for (char& ch : upper)
      if (ch >= 'a' && ch <= 'z') ch = char(ch - 'a' + 'A');
  }
  float lineWidth = 0, space = hud.measure(base, sizeHud, " ");
  bool bold = false;
  const std::string& text = ts.upperCase ? upper : e.text;
  for (size_t i = 0; i < text.size();) {
    if (text[i] == '~') {
      size_t end = text.find('~', i + 1);
      if (end == std::string::npos) break;
      std::string token = text.substr(i + 1, end - i - 1);
      if (token == "b")
        bold = !bold;
      else if (token == "n") {
        lines.emplace_back();
        lineWidth = 0;
      } else if (inlineIcon) {
        float width = inlineIcon(token, 0, 0, sizeHud, 1, false);
        if (width > 0) {
          TextRun run{std::string(), base, token, width};
          if (!lines.back().empty() &&
              lineWidth + space + width > maxWidthHud) {
            lines.emplace_back();
            lineWidth = 0;
          }
          lineWidth += (lines.back().empty() ? 0 : space) + width;
          widestHud = std::max(widestHud, lineWidth);
          lines.back().push_back(run);
        }
      }
      i = end + 1;
      continue;
    }
    if (text[i] == ' ' || text[i] == '\n') {
      if (text[i] == '\n') {
        lines.emplace_back();
        lineWidth = 0;
      }
      ++i;
      continue;
    }
    size_t end = i;
    while (end < text.size() && text[end] != ' ' && text[end] != '~' &&
           text[end] != '\n')
      ++end;
    Face face = bold && base == Face::Body ? Face::Bold : base;
    TextRun run{text.substr(i, end - i), face};
    float width = hud.measure(face, sizeHud, run.text);
    if (!lines.back().empty() && lineWidth + space + width > maxWidthHud) {
      lines.emplace_back();
      lineWidth = 0;
    }
    lineWidth += (lines.back().empty() ? 0 : space) + width;
    widestHud = std::max(widestHud, lineWidth);
    lines.back().push_back(run);
    i = end;
  }
  while (!lines.empty() && lines.back().empty()) lines.pop_back();
  return lines;
}

// ---- layout
// ------------------------------------------------------------------------------------

void UiView::layout(float designWidth, float designHeight, const Hud& hud) {
  layoutIn({0, 0, designWidth, designHeight}, hud);
}

void UiView::layoutIn(const UiRect& slot, const Hud& hud) {
  measure(*root_, slot.w, slot.h, hud);
  arrange(*root_, slot);
  placeScrollBars(*root_);
}

const UiElement* UiView::findPath(const std::string& path) const {
  const UiElement* at = nullptr;
  size_t start = 0;
  while (start <= path.size()) {
    size_t end = path.find('.', start);
    if (end == std::string::npos) end = path.size();
    std::string part = path.substr(start, end - start);
    start = end + 1;
    if (part.empty()) continue;  // a trailing separator (MV_ATM...PAN_Host.)
    if (!at) {
      at = root_->name == part ? root_.get() : find(part);
      if (!at) return nullptr;
      continue;
    }
    const UiElement* found = nullptr;
    std::vector<const UiElement*> queue{at};
    for (size_t q = 0; q < queue.size() && !found; ++q)
      for (const auto& c : queue[q]->children) {
        if (c->name == part) {
          found = c.get();
          break;
        }
        queue.push_back(c.get());
      }
    if (!found) return nullptr;
    at = found;
  }
  return at;
}

// A scroll bar shows only while the scroll viewer beside it has content out of
// view; its nub (the first rectangle in it) spans the visible share at the
// scroll position.
void UiView::placeScrollBars(UiElement& e) {
  if (e.type == "rage__fwuiScrollBarControl") {
    const UiElement* viewer = nullptr;
    for (const UiElement* p = e.parent; p && !viewer; p = p->parent) {
      std::vector<const UiElement*> queue{p};
      for (size_t q = 0; q < queue.size() && !viewer; ++q)
        for (const auto& c : queue[q]->children) {
          if (IsScroller(*c)) {
            viewer = c.get();
            break;
          }
          queue.push_back(c.get());
        }
    }
    bool needed = viewer && viewer->content > viewer->rect.h + 0.5f;
    e.clipped = !needed;
    if (needed)
      for (auto& c : e.children)
        if (c->type == "UIRectangle") {
          c->rect.h =
              std::max(16.0f, e.rect.h * viewer->rect.h / viewer->content);
          c->rect.y =
              e.rect.y + (e.rect.h - c->rect.h) *
                             (viewer->scroll /
                              std::max(1.0f, viewer->content - viewer->rect.h));
          break;
        }
    return;
  }
  for (auto& c : e.children) placeScrollBars(*c);
}

void UiView::measure(UiElement& e, float availableW, float availableH,
                     const Hud& hud) {
  if (!e.visible) {
    e.desiredW = e.desiredH = 0;
    return;
  }
  float mw = e.margin[0] + e.margin[2], mh = e.margin[1] + e.margin[3];
  float cw = std::isnan(e.width) ? availableW - mw : e.width,
        ch = std::isnan(e.height) ? availableH - mh : e.height;
  cw = std::max(e.minWidth, std::min(e.maxWidth, cw));
  ch = std::max(e.minHeight, std::min(e.maxHeight, ch));
  if (e.type == "uiSafezone") {
    cw *= safeframe[0];
    ch *= safeframe[1];
  }
  float contentW = 0, contentH = 0;
  if (e.type == "UIText") {
    float size = 0, widest = 0;
    auto lines = textLines(e, hud, std::min(cw, e.maxWidth) / 2, size, widest);
    UiTextStyle ts;
    Face face = Face::Body;
    if (!e.style.empty() && styles.loaded() &&
        styles.text(e.style, levelOf(e), ts))
      face = substitutes.font(ts.font);
    contentW = widest * 2;
    contentH = lines.size() * hud.lineHeight(face, size) * 2;
  } else if ((e.type == "UIImage" || e.type == "UIIcon") && imageSize &&
             imageSize(e, contentW, contentH)) {
    // the texture's own size
  } else if (IsScroller(e)) {
    for (auto& c : e.children) {
      measure(*c, cw, INFINITY, hud);
      if (!c->visible) continue;
      contentW = std::max(contentW, c->desiredW);
      contentH = std::max(contentH, c->desiredH);
    }
    if (std::isfinite(ch)) contentH = std::min(contentH, ch);
  } else if (IsStack(e)) {
    int count = 0;
    for (auto& c : e.children) {
      measure(*c, e.horizontal ? INFINITY : cw, e.horizontal ? ch : INFINITY,
              hud);
      if (!c->visible) continue;
      ++count;
      if (e.horizontal) {
        contentW += c->desiredW;
        contentH = std::max(contentH, c->desiredH);
      } else {
        contentH += c->desiredH;
        contentW = std::max(contentW, c->desiredW);
      }
    }
    if (count > 1)
      (e.horizontal ? contentW : contentH) += e.padding * (count - 1);
  } else if (IsGrid(e) && (!e.rows.empty() || !e.columns.empty())) {
    // Columns first: pixel tracks are fixed, auto tracks take their widest
    // child, and proportional tracks share what is left of the available width,
    // so that children (text that wraps) are measured at their column's width.
    // With no width to share, proportional columns size to their content like
    // auto ones.
    size_t nc = std::max<size_t>(1, e.columns.size()),
           nr = std::max<size_t>(1, e.rows.size());
    auto track = [](const std::vector<UiTrack>& tracks, size_t i) {
      return i < tracks.size() ? tracks[i] : UiTrack();
    };
    auto clampTrack = [](const UiTrack& t, float v) {
      return std::max(t.minSize, std::min(t.maxSize, v));
    };
    auto columnOf = [&](const UiElement& c) {
      return std::min(size_t(std::max(0, c.column)), nc - 1);
    };
    auto rowOf = [&](const UiElement& c) {
      return std::min(size_t(std::max(0, c.row)), nr - 1);
    };
    bool share = std::isfinite(cw);
    std::vector<float> colW(nc, 0), rowH(nr, 0);
    for (size_t i = 0; i < nc; ++i)
      if (track(e.columns, i).sizing == 1) colW[i] = track(e.columns, i).size;
    for (auto& c : e.children) {
      size_t col = columnOf(*c);
      if (track(e.columns, col).sizing != 2 || c->columnSpan != 1) continue;
      measure(*c, cw, INFINITY, hud);
      if (c->visible) colW[col] = std::max(colW[col], c->desiredW);
    }
    float fixed = 0, weights = 0;
    for (size_t i = 0; i < nc; ++i) {
      const UiTrack t = track(e.columns, i);
      if (t.sizing == 2) colW[i] = clampTrack(t, colW[i]);
      if (t.sizing == 0)
        weights += t.size;
      else
        fixed += colW[i];
    }
    for (size_t i = 0; i < nc; ++i) {
      const UiTrack t = track(e.columns, i);
      if (t.sizing == 0)
        colW[i] =
            share && weights > 0
                ? clampTrack(t, std::max(0.0f, cw - fixed) * t.size / weights)
                : 0;
    }
    for (auto& c : e.children) {
      size_t col = columnOf(*c), row = rowOf(*c),
             end = std::min(nc, col + size_t(c->columnSpan));
      float w = 0;
      bool open = false;
      for (size_t i = col; i < end; ++i) {
        w += colW[i];
        open = open || (!share && track(e.columns, i).sizing == 0);
      }
      const UiTrack r = track(e.rows, row);
      measure(*c, open ? INFINITY : w, r.sizing == 1 ? r.size : ch, hud);
      if (!c->visible) continue;
      if (open && c->columnSpan == 1)
        colW[col] = std::max(colW[col], c->desiredW);
      if (c->rowSpan == 1) rowH[row] = std::max(rowH[row], c->desiredH);
    }
    for (size_t i = 0; i < nc; ++i) contentW += colW[i];
    for (size_t i = 0; i < nr; ++i) {
      const UiTrack t = track(e.rows, i);
      contentH += t.sizing == 1 ? t.size : clampTrack(t, rowH[i]);
    }
  } else {
    for (auto& c : e.children) {
      measure(*c, cw, ch, hud);
      if (!c->visible) continue;
      contentW = std::max(contentW, c->desiredW);
      contentH = std::max(contentH, c->desiredH);
    }
  }
  float w = std::isnan(e.width) ? contentW : e.width,
        h = std::isnan(e.height) ? contentH : e.height;
  e.desiredW = std::max(e.minWidth, std::min(e.maxWidth, w)) + mw;
  e.desiredH = std::max(e.minHeight, std::min(e.maxHeight, h)) + mh;
}

void UiView::arrange(UiElement& e, const UiRect& slot) {
  if (!e.visible) {
    e.rect = {slot.x, slot.y, 0, 0};
    return;
  }
  float x0 = slot.x + e.margin[0], y0 = slot.y + e.margin[1];
  float aw = slot.w - e.margin[0] - e.margin[2],
        ah = slot.h - e.margin[1] - e.margin[3];
  float mw = e.margin[0] + e.margin[2], mh = e.margin[1] + e.margin[3];
  float w = !std::isnan(e.width)      ? e.width
            : e.h == UiAlign::Stretch ? aw
                                      : e.desiredW - mw;
  float h = !std::isnan(e.height)     ? e.height
            : e.v == UiAlign::Stretch ? ah
                                      : e.desiredH - mh;
  w = std::max(e.minWidth, std::min(e.maxWidth, w));
  h = std::max(e.minHeight, std::min(e.maxHeight, h));
  auto place = [](UiAlign a, float start, float available, float size) {
    switch (a) {
      case UiAlign::Start:
        return start;
      case UiAlign::End:
        return start + available - size;
      default:
        return start + (available - size) / 2;
    }
  };
  e.rect = {place(e.h, x0, aw, w), place(e.v, y0, ah, h), w, h};
  arrangeChildren(e);
}

// A scroll viewer shows its content at the content's full height, moved up by
// the scroll offset so that the focused element stays in view; whatever lies
// outside the viewer is not drawn.
void UiView::scrollToFocus(UiElement& viewer) {
  const UiElement* f = focused();
  for (const UiElement* p = f; p; p = p->parent)
    if (p == &viewer) {
      float top = f->rect.y - viewer.rect.y, bottom = top + f->rect.h;
      if (top < 0)
        viewer.scroll += top;
      else if (bottom > viewer.rect.h)
        viewer.scroll += bottom - viewer.rect.h;
      return;
    }
}

// Rows that reach outside the viewer are not drawn; a container taller than the
// viewer (the list itself) is not a row: its children are tested instead.
void UiView::clipTo(UiElement& e, const UiRect& view) {
  for (auto& c : e.children) {
    bool outside =
        c->rect.y < view.y - 1 || c->rect.y + c->rect.h > view.y + view.h + 1;
    c->clipped = c->rect.h > 0 && c->rect.h <= view.h + 1 && outside;
    if (!c->clipped) clipTo(*c, view);
  }
}

void UiView::arrangeChildren(UiElement& e) {
  UiRect r = e.rect;
  if (IsScroller(e)) {
    for (int pass = 0; pass < 2; ++pass) {
      for (auto& c : e.children)
        arrange(*c, {r.x, r.y - e.scroll, r.w, std::max(r.h, c->desiredH)});
      float content = 0;
      for (auto& c : e.children) content = std::max(content, c->rect.h);
      e.content = content;
      if (pass == 0) {
        scrollToFocus(e);
        e.scroll =
            std::max(0.0f, std::min(e.scroll, std::max(0.0f, content - r.h)));
      }
    }
    clipTo(e, r);
    return;
  }
  if (e.type == "uiSafezone") {
    float dx = r.w * (1 - safeframe[0]) / 2, dy = r.h * (1 - safeframe[1]) / 2;
    r = {r.x + dx, r.y + dy, r.w - 2 * dx, r.h - 2 * dy};
  }
  if (IsStack(e)) {
    float cursor = e.horizontal ? r.x : r.y;
    for (auto& c : e.children) {
      if (!c->visible) {
        arrange(*c, {r.x, r.y, 0, 0});
        continue;
      }
      if (e.horizontal) {
        arrange(*c, {cursor, r.y, c->desiredW, r.h});
        cursor += c->desiredW + e.padding;
      } else {
        arrange(*c, {r.x, cursor, r.w, c->desiredH});
        cursor += c->desiredH + e.padding;
      }
    }
    return;
  }
  if (IsGrid(e) && (!e.rows.empty() || !e.columns.empty())) {
    auto solve = [&](std::vector<UiTrack>& tracks, float total, bool columns) {
      if (tracks.empty()) tracks.push_back(UiTrack());
      float fixed = 0, weights = 0;
      for (size_t i = 0; i < tracks.size(); ++i) {
        UiTrack& t = tracks[i];
        if (t.sizing == 1)
          t.actual = t.size;
        else if (t.sizing == 2) {
          t.actual = 0;
          for (auto& c : e.children)
            if (c->visible && size_t(columns ? c->column : c->row) == i &&
                (columns ? c->columnSpan : c->rowSpan) == 1)
              t.actual =
                  std::max(t.actual, columns ? c->desiredW : c->desiredH);
          t.actual = std::max(t.minSize, std::min(t.maxSize, t.actual));
        } else {
          weights += t.size;
          continue;
        }
        fixed += t.actual;
      }
      float offset = columns ? r.x : r.y;
      for (UiTrack& t : tracks) {
        if (t.sizing == 0)
          t.actual = std::max(
              t.minSize,
              std::min(t.maxSize, weights > 0 ? std::max(0.0f, total - fixed) *
                                                    t.size / weights
                                              : 0));
        t.offset = offset;
        offset += t.actual;
      }
    };
    solve(e.columns, r.w, true);
    solve(e.rows, r.h, false);
    for (auto& c : e.children) {
      size_t col =
          std::min(size_t(std::max(0, c->column)), e.columns.size() - 1);
      size_t row = std::min(size_t(std::max(0, c->row)), e.rows.size() - 1);
      size_t colEnd = std::min(e.columns.size(), col + size_t(c->columnSpan)),
             rowEnd = std::min(e.rows.size(), row + size_t(c->rowSpan));
      float w = 0, h = 0;
      for (size_t i = col; i < colEnd; ++i) w += e.columns[i].actual;
      for (size_t i = row; i < rowEnd; ++i) h += e.rows[i].actual;
      arrange(*c, {e.columns[col].offset, e.rows[row].offset, w, h});
    }
    return;
  }
  for (auto& c : e.children) arrange(*c, r);
}

// ---- drawing
// -----------------------------------------------------------------------------------

bool UiView::colorOf(u32 nameHash, int opacity, u32& out) const {
  u32 rgb = 0;
  int own = 100;
  if (!substitutes.color(nameHash, rgb, &own)) {
    if (substitutes.reportMissingColor(nameHash) && !colorContext.empty())
      Log("UI palette colour %08X owner: %s", nameHash, colorContext.c_str());
    return false;
  }
  out = rgb | u32(std::max(0, std::min(100, opacity)) * own * 255 / 10000)
                  << 24;
  return true;
}

namespace {
u32 Faded(u32 color, float alpha) {
  return (color & 0x00FFFFFF) |
         u32(std::max(0.0f, std::min(1.0f, alpha)) * float(color >> 24) + 0.5f)
             << 24;
}
}  // namespace

bool UiView::fillColor(const UiElement& e, u32& out) const {
  UiFillStyle fill;
  if (!e.color.empty()) return colorOf(Joaat(e.color.c_str()), 100, out);
  if (e.style.empty() || !styles.loaded() || !styles.fill(e.style, fill))
    return false;
  if (fill.stops.empty()) return colorOf(fill.color, fill.opacity, out);
  return colorOf(fill.stops.front().color, fill.stops.front().opacity, out);
}

// A gradient runs along its rotation (degrees; -90 left to right, 0 top to
// bottom) across the rectangle, from the corner where it starts (t = 0) to the
// opposite one (t = 1). The rectangle is cut at the stops along an axis-aligned
// gradient, else into a grid, and each piece is shaded between its corner
// colours.
void UiView::drawFill(Hud& hud, const UiFillStyle& fill, float x, float y,
                      float w, float h, float alpha) const {
  if (w <= 0 || h <= 0) return;
  u32 color = 0;
  if (fill.stops.empty()) {
    if (colorOf(fill.color, fill.opacity, color))
      hud.rect(x, y, w, h, Faded(color, alpha));
    return;
  }
  std::vector<u32> stopColors;
  bool known = true;
  for (const UiGradientStop& s : fill.stops) {
    u32 c = 0;
    known = colorOf(s.color, s.opacity, c) && known;
    stopColors.push_back(Faded(c, alpha));
  }
  if (!known) return;
  const float pi = 3.14159265f;
  float angle = fill.rotation * pi / 180, dx = -std::sin(angle),
        dy = std::cos(angle);
  if (std::fabs(dx) < 1e-4f) dx = 0;
  if (std::fabs(dy) < 1e-4f) dy = 0;
  float length = std::fabs(w * dx) + std::fabs(h * dy), cx = x + w / 2,
        cy = y + h / 2;
  auto at = [&](float px, float py) {
    float t =
        length > 0 ? 0.5f + ((px - cx) * dx + (py - cy) * dy) / length : 0;
    if (t <= fill.stops.front().position) return stopColors.front();
    for (size_t i = 1; i < fill.stops.size(); ++i)
      if (t <= fill.stops[i].position) {
        float span = fill.stops[i].position - fill.stops[i - 1].position;
        return Blend(stopColors[i - 1], stopColors[i],
                     span > 0 ? (t - fill.stops[i - 1].position) / span : 1);
      }
    return stopColors.back();
  };
  // Cuts: along x for a horizontal gradient (the stops' positions), along y for
  // a vertical one.
  std::vector<float> xs{x, x + w}, ys{y, y + h};
  auto cutAt = [&](std::vector<float>& cuts, float start, float size, float d) {
    for (const UiGradientStop& s : fill.stops) {
      float p = start + size / 2 + (s.position - 0.5f) * length / d;
      if (p > start && p < start + size) cuts.push_back(p);
    }
  };
  if (dy == 0)
    cutAt(xs, x, w, dx);
  else if (dx == 0)
    cutAt(ys, y, h, dy);
  else
    for (int i = 1; i < 16; ++i) {
      xs.push_back(x + w * i / 16);
      ys.push_back(y + h * i / 16);
    }
  std::sort(xs.begin(), xs.end());
  std::sort(ys.begin(), ys.end());
  for (size_t j = 0; j + 1 < ys.size(); ++j)
    for (size_t i = 0; i + 1 < xs.size(); ++i) {
      float x0 = xs[i], x1 = xs[i + 1], y0 = ys[j], y1 = ys[j + 1];
      if (x1 - x0 <= 0 || y1 - y0 <= 0) continue;
      hud.gradientRect(x0, y0, x1 - x0, y1 - y0, at(x0, y0), at(x1, y0),
                       at(x0, y1), at(x1, y1));
    }
}

bool UiView::fillOf(const UiElement& e, UiFillStyle& out) const {
  out = UiFillStyle();
  if (!e.color.empty()) {
    out.color = Joaat(e.color.c_str());
    return true;
  }
  if (e.ownFill) {
    out = e.fill;
    return true;
  }
  return !e.style.empty() && styles.loaded() && styles.fill(e.style, out);
}

bool UiView::fillColorAt(const UiFillStyle& fill, float t, float alpha,
                         u32& out) const {
  if (fill.stops.empty()) {
    if (!colorOf(fill.color, fill.opacity, out)) return false;
    out = Faded(out, alpha);
    return true;
  }
  std::vector<u32> colors;
  for (const UiGradientStop& s : fill.stops) {
    u32 c = 0;
    if (!colorOf(s.color, s.opacity, c)) return false;
    colors.push_back(Faded(c, alpha));
  }
  out = colors.back();
  if (t <= fill.stops.front().position)
    out = colors.front();
  else
    for (size_t i = 1; i < fill.stops.size(); ++i)
      if (t <= fill.stops[i].position) {
        float span = fill.stops[i].position - fill.stops[i - 1].position;
        out = Blend(colors[i - 1], colors[i],
                    span > 0 ? (t - fill.stops[i - 1].position) / span : 1);
        break;
      }
  return true;
}

void UiView::draw(
    Hud& hud,
    const std::function<void(const UiElement&, float)>& control) const {
  drawElement(*root_, hud, control, 1.0f);
}

void UiView::drawElement(
    const UiElement& e, Hud& hud,
    const std::function<void(const UiElement&, float)>& control,
    float alpha) const {
  if (!e.visible || e.clipped || e.rect.w < 0 || e.rect.h < 0) return;
  colorContext =
      e.name + " [" + e.type + "] style=" + e.style + " color=" + e.color;
  const float k = 0.5f;  // design units -> HUD units (1080 tall)
  float x = e.rect.x * k, y = e.rect.y * k, w = e.rect.w * k, h = e.rect.h * k;
  float a = alpha * e.alpha * e.opacity;
  if (a <= 0) return;

  // An element with a mask is clipped to the mask's rectangle (rounded corners
  // are applied by the shapes that support them: the radar map and rounded
  // rectangles).
  float savedClip[4];
  bool hadClip = hud.clip(savedClip);
  if (e.maskedBy && e.maskedBy->rect.w > 0 && e.maskedBy->rect.h > 0) {
    const UiRect& m = e.maskedBy->rect;
    float c[4] = {m.x * k, m.y * k, (m.x + m.w) * k, (m.y + m.h) * k};
    if (hadClip) {
      c[0] = std::max(c[0], savedClip[0]);
      c[1] = std::max(c[1], savedClip[1]);
      c[2] = std::min(c[2], savedClip[2]);
      c[3] = std::min(c[3], savedClip[3]);
    }
    hud.setClip(c[0], c[1], c[2], c[3]);
  }

  if (e.mask) {
    // A mask defines the clip of the element it names; it is not painted
    // itself.
  } else if (e.type == "UICircle" || (e.type == "UIRectangle" &&
                                      (e.radius > 0 || rectanglesAsControls))) {
    control(e, a);  // rounded (or all, when the owner asks): drawn as a vector
                    // shape by the owner
  } else if (e.type == "UIRectangle") {
    u32 color = 0;
    UiFillStyle fill;
    if (!e.color.empty()) {
      if (colorOf(Joaat(e.color.c_str()), 100, color))
        hud.rect(x, y, w, h, Faded(color, a));
    } else if (e.ownFill) {
      drawFill(hud, e.fill, x, y, w, h, a);
    } else if (!e.style.empty() && styles.loaded() &&
               styles.fill(e.style, fill)) {
      drawFill(hud, fill, x, y, w, h, a);
    }
  } else if (e.type == "UIMeter") {
    // The filled share in FillColor, and a nub (NubSizeX x NubSizeY design
    // units, NubColor) at the value, outlined in StrokeColor (StrokeThickness
    // in tenths of a unit).
    float range = e.meter[1] - e.meter[0],
          share =
              range > 0
                  ? std::max(0.0f,
                             std::min(1.0f, (e.meter[2] - e.meter[0]) / range))
                  : 0;
    std::string fillName = e.fillColorName,
                nubName = e.node->childValue("NubColor"),
                strokeName = e.node->childValue("StrokeColor");
    u32 fill = Rgba(255, 255, 255), nub = 0, stroke = 0;
    colorOf(Joaat((fillName.empty() ? std::string("COLOR_THEME_ACCENT_PRIMARY")
                                    : fillName)
                      .c_str()),
            100, fill);
    hud.rect(x, y, w * share, h, Faded(fill, a));
    float nw = Number(e.node->child("NubSizeX"), 0) * k,
          nh = Number(e.node->child("NubSizeY"), 0) * k;
    if (nw > 0 && nh > 0 && !nubName.empty() &&
        colorOf(Joaat(nubName.c_str()), 100, nub)) {
      float nx = x + w * share - nw / 2, ny = y + (h - nh) / 2,
            line = Number(e.node->child("StrokeThickness"), 0) / 10 * k;
      if (line > 0 && !strokeName.empty() &&
          colorOf(Joaat(strokeName.c_str()), 100, stroke))
        hud.rect(nx - line, ny - line, nw + 2 * line, nh + 2 * line,
                 Faded(stroke, a));
      hud.rect(nx, ny, nw, nh, Faded(nub, a));
    }
  } else if (e.type == "UIText" && !e.text.empty()) {
    float size = 0, widest = 0;
    auto lines = textLines(e, hud, std::max(1.0f, w + 0.5f), size, widest);
    UiTextStyle ts;
    u32 color = Rgba(255, 255, 255);
    Face face = Face::Body;
    bool styled = !e.style.empty() && styles.loaded() &&
                  styles.text(e.style, levelOf(e), ts);
    if (styled) face = substitutes.font(ts.font);
    if (!e.color.empty())
      colorOf(Joaat(e.color.c_str()), 100, color);
    else if (styled && ts.color)
      colorOf(ts.color, ts.opacity, color);
    color = Faded(color, a);
    // The element's HAlign / VAlign when it sets them, else its text style's
    // (MENU_CENTRAL_MESSAGE: centred); LEFT and TOP otherwise.
    std::string halign = e.node->childValue("HAlign");
    if (halign.empty() && styled)
      halign = ts.hAlign == 1 ? "RIGHT" : ts.hAlign == 2 ? "CENTER" : "LEFT";
    float line = hud.lineHeight(face, size),
          space = hud.measure(face, size, " ");
    // VAlign: the text block within the element's rectangle (TOP when absent).
    std::string valign = e.node->childValue("VAlign");
    if (valign.empty() && styled)
      valign = ts.vAlign == 1 ? "CENTER" : ts.vAlign == 2 ? "BOTTOM" : "TOP";
    const float block = line * float(lines.size());
    const float top = valign == "CENTER"   ? y + (h - block) / 2
                      : valign == "BOTTOM" ? y + h - block
                                           : y;
    // The style's outline: the text drawn around itself in the outline colour
    // first.
    u32 outline = 0;
    float ring = 0;
    if (styled && ts.outlineSize > 0 &&
        colorOf(ts.outlineColor, ts.outlineOpacity, outline)) {
      outline = Faded(outline, a);
      ring = std::max(1.0f, ts.outlineSize / 8);
    }
    for (size_t l = 0; l < lines.size(); ++l) {
      float lineWidth = 0;
      for (size_t i = 0; i < lines[l].size(); ++i)
        lineWidth +=
            (lines[l][i].icon.empty()
                 ? hud.measure(lines[l][i].face, size, lines[l][i].text)
                 : lines[l][i].width) +
            (i ? space : 0);
      float start = halign == "RIGHT"    ? x + w - lineWidth
                    : halign == "CENTER" ? x + (w - lineWidth) / 2
                                         : x;
      if (ring > 0) {
        static const float around[8][2] = {
            {-1, 0},        {1, 0},        {0, -1},       {0, 1},
            {-0.7f, -0.7f}, {0.7f, -0.7f}, {-0.7f, 0.7f}, {0.7f, 0.7f}};
        for (const auto& d : around) {
          float pen = start + d[0] * ring;
          for (const TextRun& run : lines[l])
            pen += (run.icon.empty() ? hud.text(run.face, size, pen,
                                                top + line * l + d[1] * ring,
                                                outline, run.text)
                                     : run.width) +
                   space;
        }
      }
      float pen = start;
      for (const TextRun& run : lines[l]) {
        if (!run.icon.empty()) {
          if (inlineIcon)
            inlineIcon(run.icon, pen, top + line * l, size, a, true);
          pen += run.width + space;
        } else {
          pen +=
              hud.text(run.face, size, pen, top + line * l, color, run.text) +
              space;
        }
      }
    }
  } else if (e.type == "uiTrapezoid" || e.type == "UIIcon") {
    control(e, a);
  } else if (e.type == "uiCompassView" || e.type == "UIMapViewRadar" ||
             (!e.symbol.empty() && e.type == "rage__fwuiObjectBase") ||
             (e.type == "UIImage" &&
              (!e.style.empty() || !e.texture.empty()))) {
    control(e, a);
  }
  if (e.type != "UIMapViewRadar" &&
      !e.mask)  // the radar draws its own map and blips; masks only clip
    for (const auto& c : e.children) drawElement(*c, hud, control, a);

  if (e.maskedBy) {
    if (hadClip)
      hud.setClip(savedClip[0], savedClip[1], savedClip[2], savedClip[3]);
    else
      hud.clearClip();
  }
}

std::string UiView::describe() const {
  std::string out;
  std::function<void(const UiElement&, int)> walk = [&](const UiElement& e,
                                                        int depth) {
    std::string text = e.text;
    for (char& c : text)
      if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    if (text.size() > 48) text = text.substr(0, 48) + "...";
    std::string annotation;
    if (!e.style.empty()) annotation += " style " + e.style;
    if (!text.empty()) annotation += " text \"" + text + "\"";
    out += Format("%s%s \"%s\" %s %.0f,%.0f %.0fx%.0f%s\n",
                  std::string(size_t(depth) * 2, ' ').c_str(), e.type.c_str(),
                  e.name.c_str(), e.visible ? "" : "(hidden)", e.rect.x,
                  e.rect.y, e.rect.w, e.rect.h, annotation.c_str());
    if (e.visible)
      for (const auto& c : e.children) walk(*c, depth + 1);
  };
  walk(*root_, 0);
  return out;
}

const UiElement* UiView::find(const std::string& name) const {
  std::vector<const UiElement*> stack{root_.get()};
  while (!stack.empty()) {
    const UiElement* e = stack.back();
    stack.pop_back();
    if (e->name == name) return e;
    for (const auto& c : e->children) stack.push_back(c.get());
  }
  return nullptr;
}

}  // namespace rage9re

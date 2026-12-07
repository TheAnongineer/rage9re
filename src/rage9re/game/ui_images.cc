// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/game/ui_images.h"

namespace rage9re {

const std::vector<UiDictionaryLocation>& UiDictionaries() {
  static const std::vector<UiDictionaryLocation> list = {
      {"boot_flow", 0x9174010, 2},
      {"controls_core", 0x9493010, 3},
      {"hdr_sdr_calibration", 0x9495010, 2},
      {"settings_menu", 0x9B13010, 3}};
  return list;
}

UiImages::UiImages(const StyleSheet& styles, GfxLibrary& library,
                   const std::wstring& packageDirectory,
                   const Archive* textures)
    : styles(styles), library(library), textures(textures) {
  for (const UiDictionaryLocation& d : UiDictionaries())
    dictionaries.push_back({d.name, d.offset, d.parts});
  std::wstring path = packageDirectory + L"\\data\\ttdb\\ui\\ttdb_ui.ttpf";
  try {
    database.reset(new TextureDatabase(path));
    Log("UI textures: %zu in ttdb_ui.ttpf.", database->size());
  } catch (const Error& e) {
    Log("UI textures unavailable: %s", e.what());
  }
}

UiImages::Dictionary* UiImages::load(Dictionary& d) {
  if (!d.loaded && textures) {
    d.loaded = true;
    try {
      d.textures = ReadTextureDictionary(*textures, d.offset, d.parts);
      d.entries.resize(d.textures.size());
      Log("UI dictionary %s: %zu textures.", d.name, d.textures.size());
    } catch (const Error& e) {
      Log("UI dictionary %s: %s", d.name, e.what());
    }
  }
  return &d;
}

UiImages::Entry UiImages::fromDictionary(Dictionary& d, size_t i) {
  Entry& e = d.entries[i];
  if (e.slot < 0 && !d.textures[i].blocks.empty()) {
    DictionaryTexture& t = d.textures[i];
    e.width = float(t.width);
    e.height = float(t.height);
    e.slot =
        library.addTexture(t.format, t.width, t.height, std::move(t.blocks));
  }
  return e;
}

int UiImages::named(const std::string& dictionary, const std::string& texture,
                    float& width, float& height) {
  for (Dictionary& d : dictionaries) {
    if (dictionary != d.name) continue;
    load(d);
    for (size_t i = 0; i < d.textures.size(); ++i)
      if (Lower(d.textures[i].name) == Lower(texture)) {
        Entry e = fromDictionary(d, i);
        width = e.width;
        height = e.height;
        return e.slot;
      }
  }
  return -1;
}

int UiImages::slot(const std::string& style, float& width, float& height) {
  auto it = cache.find(style);
  if (it == cache.end()) {
    Entry entry;
    UiImageStyle image;
    if (database && styles.loaded() && styles.image(style, image)) {
      DictionaryTexture texture;
      if (image.databaseTexture &&
          database->load(image.databaseTexture, texture)) {
        entry.width = float(texture.width);
        entry.height = float(texture.height);
        entry.slot =
            library.addTexture(texture.format, texture.width, texture.height,
                               std::move(texture.blocks));
        Log("UI image %s: texture %016llX, %ux%u, format %u, slot %d.",
            style.c_str(), (unsigned long long)image.databaseTexture,
            texture.width, texture.height, texture.format, entry.slot);
      } else if (image.texture) {
        // A dictionary texture: the first UI dictionary holding a texture with
        // this name hash.
        for (Dictionary& d : dictionaries) {
          load(d);
          for (size_t i = 0; i < d.textures.size() && entry.slot < 0; ++i)
            if (Joaat(d.textures[i].name.c_str()) == image.texture) {
              entry = fromDictionary(d, i);
              Log("UI image %s: %s/%s, %.0fx%.0f, slot %d.", style.c_str(),
                  d.name, d.textures[i].name.c_str(), entry.width, entry.height,
                  entry.slot);
            }
          if (entry.slot >= 0) break;
        }
        if (entry.slot < 0)
          Log("UI image %s: texture %08X (dictionary %016llX) is not in the UI "
              "dictionaries.",
              style.c_str(), image.texture,
              (unsigned long long)image.dictionary);
      } else {
        Log("UI image %s: texture %016llX (dictionary %016llX, texture %08X) "
            "is not loaded.",
            style.c_str(), (unsigned long long)image.databaseTexture,
            (unsigned long long)image.dictionary, image.texture);
      }
    }
    it = cache.emplace(style, entry).first;
  }
  width = it->second.width;
  height = it->second.height;
  return it->second.slot;
}

int UiImages::slotOf(const UiElement& e, float& width, float& height) {
  if (!e.style.empty() && e.texture.empty())
    return slot(e.style, width, height);
  if (e.texture.empty()) return -1;
  int s = named(e.textureDictionary, e.texture, width, height);
  for (size_t i = 0; s < 0 && i < dictionaries.size(); ++i)
    s = named(dictionaries[i].name, e.texture, width, height);
  return s;
}

void UiImages::draw(VectorSceneBuilder& out, const UiElement& e, float alpha,
                    float ps, const float* tint) {
  float iw = 0, ih = 0;
  int s = slotOf(e, iw, ih);
  if (s < 0 || iw <= 0 || ih <= 0 || e.rect.w <= 0 || e.rect.h <= 0) return;
  std::string stretch = "FILL";
  if (const XmlNode* sp = e.node->child("SpecializedLayoutParams"))
    if (!sp->childValue("Stretch").empty()) stretch = sp->childValue("Stretch");
  float x = e.rect.x * ps, y = e.rect.y * ps, w = e.rect.w * ps,
        h = e.rect.h * ps;
  // The image's placement: FILL distorts to the box, UNIFORM fits inside it,
  // UNIFORM_TO_FILL covers it (cropped by the box).
  float dx = x, dy = y, dw = w, dh = h;
  if (stretch == "UNIFORM" || stretch == "UNIFORM_TO_FILL") {
    float k = stretch == "UNIFORM" ? std::min(w / iw, h / ih)
                                   : std::max(w / iw, h / ih);
    dw = iw * k;
    dh = ih * k;
    dx = x + (w - dw) / 2;
    dy = y + (h - dh) / 2;
  }
  float x0 = std::max(x, dx), y0 = std::max(y, dy),
        x1 = std::min(x + w, dx + dw), y1 = std::min(y + h, dy + dh);
  if (x1 <= x0 || y1 <= y0) return;
  VectorParams p;
  p.gradient[0] = 1 / dw;
  p.gradient[1] = 0;
  p.gradient[2] = 0;
  p.gradient[3] = 1 / dh;
  p.gradientT[0] = -dx / dw;
  p.gradientT[1] = -dy / dh;
  p.gradientT[2] = 4;
  if (const XmlNode* flip = e.node->child("FlipHorizontal")) {
    const std::string* v = flip->attribute("value");
    if (v && *v == "true") {
      p.gradient[0] = -1 / dw;
      p.gradientT[0] = (dx + dw) / dw;
    }
  }
  p.rows[0] = float(s);
  if (tint)
    for (int i = 0; i < 3; ++i) p.mul[i] = tint[i];
  p.mul[3] = alpha;
  out.polygon({{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}, p);
}

}  // namespace rage9re

// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// Images for the UI framework: a style's image loaded once into a texture slot
// and drawn into an element's rectangle with its stretch mode
// (rage__fwuiStretchParams: FILL, UNIFORM, UNIFORM_TO_FILL). A style names
// either a texture database ID (data\ttdb\ui\ttdb_ui.ttpf) or a texture
// dictionary (64-bit name hash, function unknown) and a texture (joaat of its
// name); the dictionary is found by the texture name among the UI dictionaries
// in textures.rpf.
#ifndef RAGE9RE_GAME_UI_IMAGES_H_
#define RAGE9RE_GAME_UI_IMAGES_H_
#include "rage9re/game/fwui.h"
#include "rage9re/game/gfx_player.h"
#include "rage9re/rage/style_sheet.h"
#include "rage9re/rage/texture_database.h"

namespace rage9re {

// The UI texture dictionaries in textures.rpf (offsets from the census; their
// names are in the encrypted table of contents, and the UI flow blocks name
// them as streaming resources).
struct UiDictionaryLocation {
  const char* name;
  u64 offset;
  int parts;
};
const std::vector<UiDictionaryLocation>& UiDictionaries();

class UiImages {
 public:
  UiImages(const StyleSheet& styles, GfxLibrary& library,
           const std::wstring& packageDirectory, const Archive* textures);
  // A texture by dictionary and texture name (native drawing: calibration art,
  // steppers).
  int named(const std::string& dictionary, const std::string& texture,
            float& width, float& height);
  // The texture slot of a style's image and its size; -1 when the style has
  // none or it cannot load.
  int slot(const std::string& style, float& width, float& height);
  // An image element's texture: its style's image, or its TextureDictionary and
  // Texture.
  int slotOf(const UiElement& e, float& width, float& height);
  // Draws a UIImage element (design units; pixelScale = pixels per design
  // unit), multiplied by tint (RGB 0..1) when given (the element's Color).
  void draw(VectorSceneBuilder& out, const UiElement& e, float alpha,
            float pixelScale, const float* tint = nullptr);

 private:
  struct Entry {
    int slot = -1;
    float width = 0, height = 0;
  };
  const StyleSheet& styles;
  GfxLibrary& library;
  struct Dictionary {
    const char* name;
    u64 offset;
    int parts;
    bool loaded = false;
    std::vector<DictionaryTexture> textures;
    std::vector<Entry> entries;
  };
  Entry fromDictionary(Dictionary& d, size_t index);
  Dictionary* load(Dictionary& d);
  std::unique_ptr<TextureDatabase> database;
  const Archive* textures = nullptr;
  std::vector<Dictionary> dictionaries;
  std::map<std::string, Entry> cache;
};

}  // namespace rage9re

#endif  // RAGE9RE_GAME_UI_IMAGES_H_

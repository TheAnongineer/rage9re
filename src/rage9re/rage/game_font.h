// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// Vector fonts from the package's Scaleform font library (gfxfontlib_efigs: an
// uncompressed GFx v42 file stored as a zlib chain at data.rpf + 0xADF3000).
// Each DefineFont3 tag (SWF tag 75) stores glyph outlines as SWF shape records
// in 1/20480 em, a UTF-16 code table, the ascent and descent, and one advance
// per glyph. Glyphs are rasterised (even-odd fill, 4x4 supersampling) into one
// alpha atlas for the HUD.
#ifndef RAGE9RE_RAGE_GAME_FONT_H_
#define RAGE9RE_RAGE_GAME_FONT_H_
#include <unordered_map>

#include "rage9re/rage/archives.h"

namespace rage9re {

struct AtlasGlyph {
  float u0 = 0, v0 = 0, u1 = 0, v1 = 0;  // texture coordinates
  float x = 0, y = 0, width = 0,
        height = 0;  // box relative to the pen on the baseline, in pixels at
                     // the face size
};

struct FontFace {
  std::string name;
  float size = 0;                 // pixel size the glyphs were rasterised at
  float ascent = 0, descent = 0;  // pixels at that size
  float fallbackAdvance = 0;
  std::unordered_map<u32, AtlasGlyph> glyphs;
  std::unordered_map<u32, float> advances;
  float advance(u32 codepoint) const {
    auto found = advances.find(codepoint);
    return found == advances.end() ? fallbackAdvance : found->second;
  }
};

struct FontAtlas {
  u32 width = 0, height = 0;
  std::vector<u8> alpha;         // width * height coverage values
  float whiteU = 0, whiteV = 0;  // a fully covered texel, for solid rectangles
  std::vector<FontFace> faces;
};

struct FaceRequest {
  std::string font;  // DefineFont3 name, e.g. "robin_pro_regular"
  float size;        // rasterisation size in pixels
};

// Loads the font library from data.rpf and rasterises the requested faces (in
// order).
FontAtlas BuildFontAtlas(const Archive& data,
                         const std::vector<FaceRequest>& faces);

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_GAME_FONT_H_

// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// HUD drawing: text in the package's fonts and solid rectangles, laid out on a
// virtual canvas 1080 units tall (as wide as the window's aspect allows) and
// emitted as overlay vertices.
#ifndef RAGE9RE_GAME_HUD_H_
#define RAGE9RE_GAME_HUD_H_
#include "rage9re/gfx/text_overlay.h"
#include "rage9re/rage/game_font.h"

namespace rage9re {

enum class Face { Title = 0, Body = 1, Bold = 2 };
enum class Align { Left, Center, Right };

inline u32 Rgba(u8 r, u8 g, u8 b, u8 a = 255) {
  return u32(r) | u32(g) << 8 | u32(b) << 16 | u32(a) << 24;
}

class Hud {
 public:
  explicit Hud(const FontAtlas& atlas) : atlas(atlas) {}

  void begin(float pixelWidth, float pixelHeight);
  float width() const { return canvasWidth; }  // virtual units
  float height() const { return 1080; }

  void rect(float x, float y, float w, float h, u32 color);
  // A rectangle with a colour per corner (linear gradients): top left, top
  // right, bottom left, bottom right.
  void gradientRect(float x, float y, float w, float h, u32 topLeft,
                    u32 topRight, u32 bottomLeft, u32 bottomRight);
  // Draws text whose line box starts at (x, top); returns its width.
  float text(Face face, float size, float x, float top, u32 color,
             const std::string& utf8, Align align = Align::Left);
  float measure(Face face, float size, const std::string& utf8) const;
  float lineHeight(Face face, float size) const;
  std::vector<std::string> wrap(Face face, float size, const std::string& utf8,
                                float maxWidth) const;

  const std::vector<OverlayVertex>& vertices() const { return out; }
  // Everything drawn afterwards is clipped to this rectangle (HUD units) until
  // clearClip.
  void setClip(float x0, float y0, float x1, float y1);
  void clearClip() { clipping = false; }
  bool clip(float out[4]) const;

 private:
  void quad(float x0, float y0, float x1, float y1, float u0, float v0,
            float u1, float v1, u32 color);

  const FontAtlas& atlas;
  float scale = 1, canvasWidth = 1920;
  bool clipping = false;
  float clipRect[4] = {0, 0, 0, 0};  // pixels
  std::vector<OverlayVertex> out;
};

}  // namespace rage9re

#endif  // RAGE9RE_GAME_HUD_H_

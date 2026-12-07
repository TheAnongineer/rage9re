// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/game/hud.h"

namespace rage9re {

namespace {
// Decodes UTF-8; malformed bytes become U+FFFD.
std::vector<u32> Decode(const std::string& text) {
  std::vector<u32> codepoints;
  for (size_t i = 0; i < text.size();) {
    u8 c = u8(text[i]);
    int extra = c < 0x80         ? 0
                : (c >> 5) == 6  ? 1
                : (c >> 4) == 14 ? 2
                : (c >> 3) == 30 ? 3
                                 : -1;
    if (extra < 0 || i + extra >= text.size() + (extra ? 0 : 1)) {
      codepoints.push_back(0xFFFD);
      ++i;
      continue;
    }
    u32 value = extra == 0   ? c
                : extra == 1 ? c & 0x1F
                : extra == 2 ? c & 0x0F
                             : c & 0x07;
    bool valid = true;
    for (int k = 1; k <= extra; ++k) {
      u8 next = u8(text[i + k]);
      valid &= (next & 0xC0) == 0x80;
      value = value << 6 | (next & 0x3F);
    }
    codepoints.push_back(valid ? value : 0xFFFD);
    i += valid ? extra + 1 : 1;
  }
  return codepoints;
}
}  // namespace

void Hud::begin(float pixelWidth, float pixelHeight) {
  out.clear();
  clipping = false;
  scale = std::max(1.0f, pixelHeight) / 1080.0f;
  canvasWidth = std::max(1.0f, pixelWidth) / scale;
}

void Hud::setClip(float x0, float y0, float x1, float y1) {
  clipping = true;
  clipRect[0] = x0 * scale;
  clipRect[1] = y0 * scale;
  clipRect[2] = x1 * scale;
  clipRect[3] = y1 * scale;
}

bool Hud::clip(float result[4]) const {
  if (!clipping) return false;
  for (int i = 0; i < 4; ++i) result[i] = clipRect[i] / scale;
  return true;
}

void Hud::quad(float x0, float y0, float x1, float y1, float u0, float v0,
               float u1, float v1, u32 color) {
  x0 *= scale;
  y0 *= scale;
  x1 *= scale;
  y1 *= scale;
  if (clipping) {
    // Trim the quad to the clip rectangle, moving its texture coordinates with
    // it.
    float cx0 = std::max(x0, clipRect[0]), cy0 = std::max(y0, clipRect[1]),
          cx1 = std::min(x1, clipRect[2]), cy1 = std::min(y1, clipRect[3]);
    if (cx0 >= cx1 || cy0 >= cy1) return;
    float du = x1 > x0 ? (u1 - u0) / (x1 - x0) : 0,
          dv = y1 > y0 ? (v1 - v0) / (y1 - y0) : 0;
    u0 += (cx0 - x0) * du;
    u1 -= (x1 - cx1) * du;
    v0 += (cy0 - y0) * dv;
    v1 -= (y1 - cy1) * dv;
    x0 = cx0, y0 = cy0, x1 = cx1, y1 = cy1;
  }
  OverlayVertex a{x0, y0, u0, v0, color}, b{x1, y0, u1, v0, color},
      c{x0, y1, u0, v1, color}, d{x1, y1, u1, v1, color};
  out.insert(out.end(), {a, b, c, b, d, c});
}

void Hud::rect(float x, float y, float w, float h, u32 color) {
  quad(x, y, x + w, y + h, atlas.whiteU, atlas.whiteV, atlas.whiteU,
       atlas.whiteV, color);
}

void Hud::gradientRect(float x, float y, float w, float h, u32 topLeft,
                       u32 topRight, u32 bottomLeft, u32 bottomRight) {
  float x0 = x * scale, y0 = y * scale, x1 = (x + w) * scale,
        y1 = (y + h) * scale, u = atlas.whiteU, v = atlas.whiteV;
  if (clipping) {
    // Clip, re-evaluating the bilinear corner colours at the new corners.
    float cx0 = std::max(x0, clipRect[0]), cy0 = std::max(y0, clipRect[1]),
          cx1 = std::min(x1, clipRect[2]), cy1 = std::min(y1, clipRect[3]);
    if (cx0 >= cx1 || cy0 >= cy1) return;
    auto mix = [](u32 a, u32 b, float t) {
      u32 r = 0;
      for (int i = 0; i < 4; ++i) {
        float p = float((a >> (8 * i)) & 255), q = float((b >> (8 * i)) & 255);
        r |= u32(p + (q - p) * t + 0.5f) << (8 * i);
      }
      return r;
    };
    auto at = [&](float px, float py) {
      float s = x1 > x0 ? (px - x0) / (x1 - x0) : 0,
            t = y1 > y0 ? (py - y0) / (y1 - y0) : 0;
      return mix(mix(topLeft, topRight, s), mix(bottomLeft, bottomRight, s), t);
    };
    u32 tl = at(cx0, cy0), tr = at(cx1, cy0), bl = at(cx0, cy1),
        br = at(cx1, cy1);
    topLeft = tl, topRight = tr, bottomLeft = bl, bottomRight = br;
    x0 = cx0, y0 = cy0, x1 = cx1, y1 = cy1;
  }
  OverlayVertex a{x0, y0, u, v, topLeft}, b{x1, y0, u, v, topRight},
      c{x0, y1, u, v, bottomLeft}, d{x1, y1, u, v, bottomRight};
  out.insert(out.end(), {a, b, c, b, d, c});
}

float Hud::measure(Face face, float size, const std::string& utf8) const {
  const FontFace& font = atlas.faces[size_t(face)];
  float k = size / font.size, width = 0;
  for (u32 c : Decode(utf8)) width += font.advance(c) * k;
  return width;
}

float Hud::lineHeight(Face face, float size) const {
  const FontFace& font = atlas.faces[size_t(face)];
  return (font.ascent + font.descent) * size / font.size;
}

float Hud::text(Face face, float size, float x, float top, u32 color,
                const std::string& utf8, Align align) {
  const FontFace& font = atlas.faces[size_t(face)];
  float k = size / font.size, width = measure(face, size, utf8);
  if (align == Align::Center)
    x -= width / 2;
  else if (align == Align::Right)
    x -= width;
  float pen = x, baseline = top + font.ascent * k;
  for (u32 c : Decode(utf8)) {
    auto glyph = font.glyphs.find(c);
    if (glyph != font.glyphs.end()) {
      const AtlasGlyph& g = glyph->second;
      quad(pen + g.x * k, baseline + g.y * k, pen + (g.x + g.width) * k,
           baseline + (g.y + g.height) * k, g.u0, g.v0, g.u1, g.v1, color);
    }
    pen += font.advance(c) * k;
  }
  return width;
}

std::vector<std::string> Hud::wrap(Face face, float size,
                                   const std::string& utf8,
                                   float maxWidth) const {
  std::vector<std::string> lines;
  std::string line, word;
  auto flushWord = [&]() {
    if (word.empty()) return;
    std::string candidate = line.empty() ? word : line + " " + word;
    if (!line.empty() && measure(face, size, candidate) > maxWidth) {
      lines.push_back(line);
      line = word;
    } else {
      line = candidate;
    }
    word.clear();
  };
  for (char c : utf8) {
    if (c == ' ' || c == '\n') {
      flushWord();
      if (c == '\n') {
        lines.push_back(line);
        line.clear();
      }
    } else {
      word += c;
    }
  }
  flushWord();
  if (!line.empty()) lines.push_back(line);
  return lines;
}

}  // namespace rage9re

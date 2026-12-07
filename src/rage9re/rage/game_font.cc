// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/game_font.h"

#include <cmath>
#include <map>

namespace rage9re {

namespace {

const u64 LibraryOffset = 0xADF3000;
const float Em = 20480.0f;

struct Point {
  float x, y;
};
using Contours = std::vector<std::vector<Point>>;

struct SourceFont {
  std::string name;
  float ascent = 0, descent = 0;
  std::map<u32, Contours> outlines;
  std::map<u32, float> advances;  // font units
};

class BitReader {
 public:
  BitReader(const std::vector<u8>& data, size_t position)
      : data(data), position(position) {}
  int unsignedBits(int count) {
    int value = 0;
    for (int i = 0; i < count; ++i) {
      if (position >= data.size())
        throw Error("A font glyph runs past the font library.");
      value = (value << 1) | ((data[position] >> (7 - bit)) & 1);
      if (++bit == 8) {
        bit = 0;
        ++position;
      }
    }
    return value;
  }
  int signedBits(int count) {
    int value = unsignedBits(count);
    return count > 0 && (value & (1 << (count - 1))) ? value - (1 << count)
                                                     : value;
  }

 private:
  const std::vector<u8>& data;
  size_t position;
  int bit = 0;
};

// SWF shape records to closed polygons; quadratic edges are flattened.
Contours Outline(const std::vector<u8>& data, size_t at) {
  BitReader bits(data, at);
  int fillBits = bits.unsignedBits(4), lineBits = bits.unsignedBits(4);
  Contours contours;
  float x = 0, y = 0;
  auto lineTo = [&](float nextX, float nextY) {
    if (contours.empty()) contours.push_back({{x, y}});
    contours.back().push_back({nextX, nextY});
  };
  for (int records = 0; records < 100000; ++records) {
    if (bits.unsignedBits(1) == 0) {
      int flags = bits.unsignedBits(5);
      if (flags == 0) break;
      if (flags & 1) {
        int size = bits.unsignedBits(5);
        x = float(bits.signedBits(size));
        y = float(bits.signedBits(size));
        contours.push_back({{x, y}});
      }
      if (flags & 2) bits.unsignedBits(fillBits);
      if (flags & 4) bits.unsignedBits(fillBits);
      if (flags & 8) bits.unsignedBits(lineBits);
      if (flags & 16) throw Error("A font glyph defines new styles.");
    } else if (bits.unsignedBits(1) == 1) {
      int size = bits.unsignedBits(4) + 2;
      float nextX = x, nextY = y;
      if (bits.unsignedBits(1) == 1) {
        nextX += float(bits.signedBits(size));
        nextY += float(bits.signedBits(size));
      } else if (bits.unsignedBits(1) == 1) {
        nextY += float(bits.signedBits(size));
      } else {
        nextX += float(bits.signedBits(size));
      }
      lineTo(nextX, nextY);
      x = nextX;
      y = nextY;
    } else {
      int size = bits.unsignedBits(4) + 2;
      float controlX = x + float(bits.signedBits(size)),
            controlY = y + float(bits.signedBits(size));
      float endX = controlX + float(bits.signedBits(size)),
            endY = controlY + float(bits.signedBits(size));
      const int steps = 8;
      for (int s = 1; s <= steps; ++s) {
        float t = float(s) / steps, u = 1 - t;
        lineTo(u * u * x + 2 * u * t * controlX + t * t * endX,
               u * u * y + 2 * u * t * controlY + t * t * endY);
      }
      x = endX;
      y = endY;
    }
  }
  return contours;
}

std::vector<SourceFont> LoadLibrary(const Archive& archive,
                                    const std::vector<std::string>& names) {
  std::vector<u8> data = ReadChain(archive, LibraryOffset, 8u << 20);
  if (data.size() < 16 || data[0] != 'G' || data[1] != 'F' || data[2] != 'X' ||
      Load<u32>(data.data() + 4) != data.size())
    throw Error("The font library is not an uncompressed GFx file.");
  std::vector<SourceFont> fonts;
  size_t position = 8 + (5 + 4 * (data[8] >> 3) + 7) / 8 + 4;
  while (position + 2 <= data.size()) {
    u16 header = Load<u16>(data.data() + position);
    u32 code = header >> 6, length = header & 0x3F;
    position += 2;
    if (length == 0x3F) {
      if (position + 4 > data.size()) break;
      length = Load<u32>(data.data() + position);
      position += 4;
    }
    if (code == 0 || position + length > data.size()) break;
    if (code == 75) {
      const u8* tag = data.data() + position;
      std::string name(reinterpret_cast<const char*>(tag + 5), tag[4]);
      while (!name.empty() && name.back() == '\0') name.pop_back();
      bool wanted = std::find(names.begin(), names.end(), name) != names.end();
      bool loaded = std::any_of(
          fonts.begin(), fonts.end(),
          [&](const SourceFont& font) { return font.name == name; });
      if (wanted && !loaded) {
        u8 flags = tag[2];
        if (!(flags & 0x80) || !(flags & 0x04))
          throw Error("Font " + name +
                      " is not a DefineFont3 with layout and UTF-16 codes.");
        bool wideOffsets = (flags & 0x08) != 0;
        size_t table = position + 5 + tag[4] + 2;
        size_t count = Load<u16>(data.data() + table - 2);
        auto offset = [&](size_t i) -> size_t {
          return wideOffsets ? Load<u32>(data.data() + table + 4 * i)
                             : Load<u16>(data.data() + table + 2 * i);
        };
        size_t codes = table + offset(count), layout = codes + 2 * count;
        SourceFont font;
        font.name = name;
        font.ascent = Load<int16_t>(data.data() + layout);
        font.descent = Load<int16_t>(data.data() + layout + 2);
        for (size_t i = 0; i < count; ++i) {
          u32 character = Load<u16>(data.data() + codes + 2 * i);
          font.outlines[character] = Outline(data, table + offset(i));
          font.advances[character] =
              Load<int16_t>(data.data() + layout + 6 + 2 * i);
        }
        fonts.push_back(std::move(font));
      }
    }
    position += length;
  }
  for (const std::string& name : names)
    if (std::none_of(fonts.begin(), fonts.end(),
                     [&](const SourceFont& font) { return font.name == name; }))
      throw Error("Font " + name + " is missing from the font library.");
  return fonts;
}

struct Raster {
  int x0 = 0, y0 = 0, width = 0,
      height = 0;  // pixel box relative to the pen on the baseline
  std::vector<u8> alpha;
};

// Even-odd scanline fill with 4x4 supersampling.
Raster Rasterise(const Contours& contours, float scale) {
  Raster raster;
  float minX = 1e30f, minY = 1e30f, maxX = -1e30f, maxY = -1e30f;
  for (const auto& contour : contours)
    for (const Point& p : contour) {
      minX = std::min(minX, p.x * scale);
      maxX = std::max(maxX, p.x * scale);
      minY = std::min(minY, p.y * scale);
      maxY = std::max(maxY, p.y * scale);
    }
  if (minX > maxX) return raster;
  raster.x0 = int(std::floor(minX)) - 1;
  raster.y0 = int(std::floor(minY)) - 1;
  raster.width = int(std::ceil(maxX)) + 1 - raster.x0;
  raster.height = int(std::ceil(maxY)) + 1 - raster.y0;
  std::vector<u16> coverage(size_t(raster.width) * raster.height, 0);
  const int sub = 4;
  std::vector<float> crossings;
  for (int row = 0; row < raster.height * sub; ++row) {
    float y = raster.y0 + (row + 0.5f) / sub;
    crossings.clear();
    for (const auto& contour : contours) {
      size_t n = contour.size();
      for (size_t i = 0; i < n; ++i) {
        Point a = contour[i], b = contour[(i + 1) % n];
        float ay = a.y * scale, by = b.y * scale;
        if ((ay <= y && y < by) || (by <= y && y < ay))
          crossings.push_back(a.x * scale +
                              (y - ay) * (b.x - a.x) * scale / (by - ay));
      }
    }
    std::sort(crossings.begin(), crossings.end());
    for (size_t k = 0; k + 1 < crossings.size(); k += 2) {
      int from = int(std::ceil((crossings[k] - raster.x0) * sub - 0.5f));
      int to = int(std::ceil((crossings[k + 1] - raster.x0) * sub - 0.5f));
      from = std::max(from, 0);
      to = std::min(to, raster.width * sub);
      for (int column = from; column < to; ++column)
        coverage[size_t(row / sub) * raster.width + column / sub]++;
    }
  }
  raster.alpha.resize(coverage.size());
  for (size_t i = 0; i < coverage.size(); ++i)
    raster.alpha[i] = u8(std::min(255, coverage[i] * 255 / (sub * sub)));
  return raster;
}

std::vector<u32> Codepoints() {
  std::vector<u32> list;
  for (u32 c = 32; c < 127; ++c) list.push_back(c);
  for (u32 c = 160; c < 256; ++c) list.push_back(c);
  for (u32 c : {0x2013u, 0x2014u, 0x2018u, 0x2019u, 0x201Cu, 0x201Du, 0x2022u,
                0x2026u, 0x20ACu})
    list.push_back(c);
  return list;
}

}  // namespace

FontAtlas BuildFontAtlas(const Archive& data,
                         const std::vector<FaceRequest>& requests) {
  std::vector<std::string> names;
  for (const FaceRequest& request : requests)
    if (std::find(names.begin(), names.end(), request.font) == names.end())
      names.push_back(request.font);
  std::vector<SourceFont> fonts = LoadLibrary(data, names);

  struct Pending {
    size_t face;
    u32 codepoint;
    Raster raster;
  };
  std::vector<Pending> pending;
  FontAtlas atlas;
  for (size_t f = 0; f < requests.size(); ++f) {
    const SourceFont& source = *std::find_if(
        fonts.begin(), fonts.end(),
        [&](const SourceFont& font) { return font.name == requests[f].font; });
    float scale = requests[f].size / Em;
    FontFace face;
    face.name = source.name;
    face.size = requests[f].size;
    face.ascent = source.ascent * scale;
    face.descent = source.descent * scale;
    auto space = source.advances.find(' ');
    face.fallbackAdvance =
        (space != source.advances.end() ? space->second : Em / 3) * scale;
    for (u32 c : Codepoints()) {
      auto outline = source.outlines.find(c);
      if (outline == source.outlines.end()) continue;
      face.advances[c] = source.advances.at(c) * scale;
      Raster raster = Rasterise(outline->second, scale);
      if (raster.width > 0) pending.push_back({f, c, std::move(raster)});
    }
    atlas.faces.push_back(std::move(face));
  }

  // Shelf packing, tallest first, below a 4x4 white block.
  std::vector<size_t> order(pending.size());
  for (size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
    return pending[a].raster.height > pending[b].raster.height;
  });
  atlas.width = 2048;
  std::vector<std::pair<int, int>> placed(pending.size());
  int x = 8, y = 0, shelf = 4;
  for (size_t i : order) {
    const Raster& raster = pending[i].raster;
    if (x + raster.width + 1 > int(atlas.width)) {
      x = 0;
      y += shelf + 1;
      shelf = 0;
    }
    placed[i] = {x, y};
    x += raster.width + 1;
    shelf = std::max(shelf, raster.height);
  }
  atlas.height = u32(y + shelf + 1);
  if (atlas.height > 4096)
    throw Error("The HUD font atlas does not fit 2048 x 4096.");
  atlas.alpha.assign(size_t(atlas.width) * atlas.height, 0);
  for (int wy = 0; wy < 4; ++wy)
    for (int wx = 0; wx < 4; ++wx)
      atlas.alpha[size_t(wy) * atlas.width + wx] = 255;
  atlas.whiteU = 2.0f / atlas.width;
  atlas.whiteV = 2.0f / atlas.height;
  for (size_t i = 0; i < pending.size(); ++i) {
    const Raster& raster = pending[i].raster;
    int px = placed[i].first, py = placed[i].second;
    for (int row = 0; row < raster.height; ++row)
      memcpy(&atlas.alpha[size_t(py + row) * atlas.width + px],
             &raster.alpha[size_t(row) * raster.width], size_t(raster.width));
    AtlasGlyph glyph;
    glyph.u0 = float(px) / atlas.width;
    glyph.v0 = float(py) / atlas.height;
    glyph.u1 = float(px + raster.width) / atlas.width;
    glyph.v1 = float(py + raster.height) / atlas.height;
    glyph.x = float(raster.x0);
    glyph.y = float(raster.y0);
    glyph.width = float(raster.width);
    glyph.height = float(raster.height);
    atlas.faces[pending[i].face].glyphs[pending[i].codepoint] = glyph;
  }
  return atlas;
}

}  // namespace rage9re

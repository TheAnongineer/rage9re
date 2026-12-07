// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The UI style sheet (data.rpf 0x1C33F000, a gen9 PSO: PSIN, LSCH, LENM, LSNS),
// ported from the boot tool's StyleSheet.cs. Styles, members and colours are
// joaat hashes; the strings are not in the package. The DEFAULT_THEME group
// holds 1,111 styles, each a list of nodes with a state bitset, a UI text size
// level (1 small .. 4 extra large) and typed values: text style, layout
// parameters (3840 x 2160 units), image and fill (a named colour or a gradient
// of them).
#ifndef RAGE9RE_RAGE_STYLE_SHEET_H_
#define RAGE9RE_RAGE_STYLE_SHEET_H_
#include <cmath>
#include <map>

#include "rage9re/rage/archives.h"

namespace rage9re {

struct UiTextStyle {
  u32 font = 0;  // font alias hash ($Font11, $Font12, ...)
  int size = 0;  // 4K pixels
  float tracking = 0, leading = 0;
  u32 color = 0;      // palette name hash, 0 when the style has no fill
  int opacity = 100;  // percent
  bool upperCase =
      false;  // the style's case flag (member B3CA61A2: 1 upper, -2 as written)
  // The text field's alignment (members HAlign 551C3AE3 and VAlign 01F9E9B9,
  // the exe's enums at .rdata 0x14658F9B0): horizontal 0 LEFT, 1 RIGHT, 2
  // CENTER, 3 JUSTIFY; vertical 0 TOP, 1 CENTER, 2 BOTTOM. -1 when the style
  // leaves it unset (INVALID).
  int hAlign = -1, vAlign = -1;
  u8 flags[6] =
      {};  // the bytes after the size (case and other flags), for diagnostics
  // The text effect (child 50465CD1): an outline in a palette colour, its size
  // in 4K units (BUTTON_PROMPT_TEXT_*: COLOR 767674AD, 12).
  u32 outlineColor = 0;
  int outlineOpacity = 100;
  float outlineSize = 0;
};

struct UiGradientStop {
  float position = 0;
  u32 color = 0;
  int opacity = 100;
};

struct UiFillStyle {
  u32 color = 0;  // solid fill: palette name hash
  int opacity = 100;
  std::vector<UiGradientStop> stops;  // a gradient when not empty
  float from[2] = {0, 0},
        to[2] = {
            0,
            0};  // a 2 x 2 matrix (identity in most styles; function unknown)
  // The gradient's direction in degrees: -90 runs left to right, 0 top to
  // bottom, 180 bottom to top (DIVIDER_LIGHT_GRADIENT_FADE_RIGHT,
  // ..._CENTRAL_VERTICAL, HOME_FOOTER_GRADIENT).
  float rotation = 0;
  float offset[2] = {0,
                     0};  // design units (function not confirmed; not applied)
  // An outline around the shape (the style's effect child): palette colour,
  // opacity, width.
  u32 strokeColor = 0;
  int strokeOpacity = 100;
  float strokeSize = 0;
  float radius =
      0;  // corner radius (child 1B11554F: four corners, -1 = as the first)
};

// An image: a texture database ID (ttdb_ui.ttpf), or a texture dictionary and
// texture hash.
struct UiImageStyle {
  u64 dictionary = 0, databaseTexture = 0;
  u32 texture = 0;
};

// NaN means unset. Alignment: 0 start, 1 centre, 2 end, 3 stretch.
struct UiLayoutStyle {
  float left, top, right, bottom, maxWidth, maxHeight, width, height, minWidth,
      minHeight;
  int horizontal = -1, vertical = -1;
};

// A grid row or column from a style's specialised layout: sizing 0
// proportional, 1 pixel, 2 auto. A grid track, with the runtime's sizing (0
// proportional, 1 pixel, 2 auto; the style sheet's own enum is 0 auto, 1 pixel,
// 2 star).
struct UiTrackStyle {
  int sizing = 0;
  float size = 1, minSize = 0, maxSize = INFINITY;
};

// Styles are named, or given by name hash as "#XXXXXXXX" (style conversions in
// the value conversion registry hold hashes).
class StyleSheet {
 public:
  void load(const Archive& data);
  bool loaded() const { return !styles.empty(); }
  bool contains(const std::string& style) const;
  bool text(const std::string& style, int level, UiTextStyle& out) const;
  bool fill(const std::string& style, UiFillStyle& out) const;
  bool image(const std::string& style, UiImageStyle& out) const;
  bool layout(const std::string& style, int level, UiLayoutStyle& out) const;
  // A style's grid definition (its specialised layout parameters), when it has
  // one.
  bool grid(const std::string& style, int level,
            std::vector<UiTrackStyle>& rows,
            std::vector<UiTrackStyle>& columns) const;
  // A style's stack panel parameters (StackPanelParams B27652ED: padding,
  // orientation 0 horizontal / 1 vertical), when it has them.
  bool stack(const std::string& style, int level, float& padding,
             bool& horizontal) const;
  // Diagnostics: every node of a style with its child values, their struct
  // members (named when a candidate's joaat matches) and raw contents.
  std::string describe(const std::string& style,
                       const std::vector<std::string>& candidates) const;

 private:
  struct Block {
    size_t start = 0, size = 0;
    u32 type = 0;
  };
  struct Struct {
    size_t size = 0;
    std::map<u32, size_t> offsets;
  };
  const std::vector<size_t>* nodes(const std::string& style) const;
  long variant(const std::string& style, int level, u32 childType) const;
  long child(size_t node, u32 type) const;
  size_t target(size_t field, u32 expectedType) const;
  size_t resolve(u64 pointer, const Block** block) const;
  size_t offset(u32 type, u32 member) const;
  u32 u32At(size_t at) const;
  void readSchema(size_t section);

  std::vector<u8> data;
  std::map<int, Block> blocks;
  std::map<u32, Struct> structs;
  std::map<u32, std::vector<size_t>> styles;
};

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_STYLE_SHEET_H_

// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// Scaleform GFx movies (SWF with GFx extensions, "GFX" + version 42), the
// package's UI format. The reader covers what the HUD and frontend movies use:
// shapes (DefineShape 1-4 with solid, gradient and bitmap fills and line
// styles), morph shapes (DefineMorphShape 1/2), sprites with PlaceObject2 /
// RemoveObject2 timelines and frame labels, SymbolClass / ExportAssets names,
// external image names (DefineExternalImage2) and the movie name
// (ExporterInfo). ActionScript (DoABC) is not interpreted: the engine places
// and plays symbols itself. Coordinates are converted from twips to pixels.
#ifndef RAGE9RE_RAGE_GFX_H_
#define RAGE9RE_RAGE_GFX_H_
#include <map>
#include <unordered_map>

#include "rage9re/rage/archives.h"

namespace rage9re {
namespace gfx {

struct Point {
  float x = 0, y = 0;
};

// x' = a x + c y + tx, y' = b x + d y + ty (SWF: a = scaleX, b = rotateSkew0, c
// = rotateSkew1, d = scaleY).
struct Matrix {
  float a = 1, b = 0, c = 0, d = 1, tx = 0, ty = 0;
  Point apply(Point p) const {
    return {a * p.x + c * p.y + tx, b * p.x + d * p.y + ty};
  }
  Matrix operator*(const Matrix& child) const;  // this after child
  Matrix inverse() const;
  float scale() const;  // geometric mean of the axis scales
};

struct ColorTransform {
  float mul[4] = {1, 1, 1, 1};
  float add[4] = {0, 0, 0, 0};  // 0-1 units
  ColorTransform operator*(const ColorTransform& child) const;
};

struct GradientStop {
  float ratio = 0;  // 0-1
  float color[4] = {0, 0, 0, 1};
};

struct FillStyle {
  enum Kind : u8 { Solid, Linear, Radial, Bitmap };
  Kind kind = Solid;
  float color[4] = {0, 0, 0, 1};  // solid fills; RGBA 0-1, not premultiplied
  Matrix matrix;  // gradient square (+-16384 units) or bitmap space to shape
                  // pixels
  std::vector<GradientStop> stops;
  u16 bitmap = 0;
  int rampRow = -1;  // gradient row in the movie's ramp atlas
  int rampRowEnd =
      -1;  // morph shapes: the end gradient's row, blended by rampMix
  float rampMix = 0;
};

struct LineStyle {
  float width = 0;  // pixels; 0 is a hairline
  float color[4] = {0, 0, 0, 1};
  bool hasFill = false;
  FillStyle fill;
};

struct Edge {
  Point from, control, to;
  bool curve = false;
};

// A run of edges sharing one fill-style pair and line style (indices into the
// shape's style lists plus one; 0 is none).
struct Path {
  int fill0 = 0, fill1 = 0, line = 0;
  std::vector<Edge> edges;
};

struct Shape {
  float bounds[4] = {0, 0, 0, 0};  // xmin, xmax, ymin, ymax
  std::vector<FillStyle> fills;
  std::vector<LineStyle> lines;
  std::vector<Path> paths;
};

struct MorphShape {
  Shape start,
      end;  // same topology: paths, edges and styles correspond one to one
  Shape at(float ratio) const;
};

struct PlaceCommand {
  enum Kind : u8 { Place, Remove };
  Kind kind = Place;
  u16 depth = 0;
  bool move = false, hasCharacter = false, hasMatrix = false, hasColor = false,
       hasRatio = false, hasClip = false;
  u16 character = 0, ratio = 0, clipDepth = 0;
  Matrix matrix;
  ColorTransform color;
  std::string name;
  // PlaceObject3 (70) state. BlendMode follows the SWF enum (1 = normal); the
  // vector layer applies visibility only, while blend, cache and filters are
  // recorded for later use.
  u8 blendMode = 1;
  bool hasBlend = false, hasCache = false, hasVisible = false, hasImage = false,
       hasFilters = false;
  bool cacheAsBitmap = false, visible = true;
  std::string className;
};

struct Sprite {
  std::vector<std::vector<PlaceCommand>>
      frames;  // commands applied when entering each frame
  std::map<std::string, int> labels;
};

// An external image (DefineExternalImage2): the movie's texture dictionary
// holds it under the file name in lower case without ".dds", resampled to a
// power-of-two size.
struct ImageInfo {
  std::string name;
  u16 width = 0, height = 0;  // size the movie was authored with
};

struct Character {
  enum Kind : u8 { None, ShapeKind, MorphKind, SpriteKind, ImageKind };
  Kind kind = None;
  int index = -1;  // into shapes, morphs, sprites or images
};

class Movie {
 public:
  std::string name;  // ExporterInfo name ("hud", "minimap", ...)
  float width = 0, height = 0, frameRate = 30;
  std::vector<Shape> shapes;
  std::vector<MorphShape> morphs;
  std::vector<Sprite> sprites;
  Sprite root;
  std::vector<ImageInfo> images;
  std::unordered_map<u16, Character> characters;
  std::map<std::string, u16>
      symbols;  // SymbolClass and ExportAssets names -> character
  std::map<u16, u32> tagCounts;  // every tag code, root and sprite timelines
  std::vector<std::vector<GradientStop>>
      ramps;  // one per gradient fill (FillStyle::rampRow)
  std::vector<u8>
      abc;  // the DoABC block (ActionScript 3 bytecode), see rage/Abc.h

  static std::unique_ptr<Movie> Parse(std::vector<u8> bytes);
  // A movie from data.rpf by its name (see Movies()).
  static std::unique_ptr<Movie> Load(const Archive& data,
                                     const std::string& name);
  // A symbol by full class name, export name, or the part after the last '.';
  // -1 when absent.
  int find(const std::string& symbol) const;
  // Index into images for a bitmap fill's character. A missing shared/alias
  // fill id resolves to the nearest defined image character at or below it,
  // then to the first image; -1 when the movie defines no images.
  int bitmapImageIndex(u16 character) const;
  // Every gradient as a 256-texel RGBA8 ramp, one row each (row =
  // FillStyle::rampRow).
  std::vector<u8> rampAtlas() const;
};

// The UI movies in data.rpf (package 1.0.2.1), located by the census: name ->
// offset.
const std::vector<std::pair<std::string, u64>>& Movies();

// Each movie's texture dictionary in data.rpf (a pgDictionary<grcTexture>
// resource whose textures are named <movie>_i<id>): movie -> offset of its
// first zlib stream and its number of streams.
struct DictionaryLocation {
  const char* movie;
  u64 offset;
  int parts;
};
const std::vector<DictionaryLocation>& MovieDictionaries();

}  // namespace gfx
}  // namespace rage9re

#endif  // RAGE9RE_RAGE_GFX_H_

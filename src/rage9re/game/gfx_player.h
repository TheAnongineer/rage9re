// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// Playing Scaleform symbols: a library of loaded movies, symbol instances with
// their own timelines (display lists per depth, nested sprites playing
// independently, morph ratios, colour transforms, clip masks), and the builder
// that turns instances into the vector layer's scene (stencil fans and cover
// quads in screen pixels). ActionScript is not run: the engine decides what to
// place where and which frames to play.
#ifndef RAGE9RE_GAME_GFX_PLAYER_H_
#define RAGE9RE_GAME_GFX_PLAYER_H_
#include <map>

#include "rage9re/gfx/vector_renderer.h"
#include "rage9re/rage/gfx.h"

namespace rage9re {
class WorldRenderer;
}

namespace rage9re {

class GfxLibrary {
 public:
  explicit GfxLibrary(const Archive& data) : data(data) {}
  const gfx::Movie& movie(const std::string& name);  // loads on first use
  int rampBase(const gfx::Movie& movie) const;
  u32 rampRows() const { return u32(std::max(1, totalRows)); }
  std::vector<u8> rampAtlas() const;
  u32 version() const { return version_; }  // changes when a movie is added
  // A texture the engine makes itself (format 28 = RGBA8); returns its slot or
  // -1.
  int addTexture(u32 format, u32 width, u32 height, std::vector<u8> bytes);
  // A gradient ramp the engine makes (256 RGBA8 texels, straight alpha);
  // returns its row in the atlas. Identical ramps share a row.
  int addRamp(const std::vector<u8>& rgba);
  // The texture slot and authored size of a bitmap character; slot -1 when the
  // image was not found.
  int imageSlot(const gfx::Movie& movie, u16 bitmap,
                const gfx::ImageInfo** info = nullptr) const;
  // The texture slot of a movie's image by its index in movie.images; -1 when
  // not loaded.
  int imageSlotAt(const gfx::Movie& movie, size_t imageIndex) const;
  // Sends new ramps and images to the renderer.
  void upload(WorldRenderer& renderer);

 private:
  const Archive& data;
  std::vector<std::unique_ptr<gfx::Movie>> movies;
  std::vector<int> bases;
  std::vector<std::vector<int>> slots;  // per movie, per image
  struct Pending {
    int slot;
    u32 format, width, height;
    std::vector<u8> blocks;
  };
  std::vector<Pending> pending;
  int nextSlot = 0;
  int totalRows = 0;
  std::map<std::vector<u8>, int> engineRamps;  // ramp texels -> atlas row
  u32 version_ = 0, uploadedVersion = ~0u;
};

class VectorSceneBuilder {
 public:
  explicit VectorSceneBuilder(const GfxLibrary& library) : library(library) {}

  void begin(float width, float height);
  void shape(const gfx::Movie& movie, const gfx::Shape& shape,
             const gfx::Matrix& world, const gfx::ColorTransform& color);
  // Shapes drawn between beginMask and endMaskDefinition define a clip; draws
  // until endMask are clipped to it (one level).
  void beginMask();
  void endMaskDefinition();
  void endMask();
  void clipRect(float x0, float y0, float x1, float y1);
  // A filled polygon in screen pixels (even-odd), e.g. HUD frames and markers
  // the engine draws.
  void polygon(const std::vector<gfx::Point>& points,
               const VectorParams& params);
  static std::vector<gfx::Point> RoundedRect(float x, float y, float w, float h,
                                             float radius);
  static std::vector<gfx::Point> Circle(float x, float y, float radius);
  bool bounds(
      float out[4]) const;  // extents of every vertex emitted since begin
  VectorScene& scene() { return result; }
  // Bitmap fills whose external image is not in the package: drawn as grey
  // placeholders (viewer) or skipped (game).
  bool missingImages = true;

 private:
  void emitFill(const std::vector<std::pair<gfx::Point, gfx::Point>>& segments,
                const VectorParams& params);
  void flatten(const gfx::Edge& edge, const gfx::Matrix& world,
               std::vector<gfx::Point>& points) const;

  const GfxLibrary& library;
  VectorScene result;
  float width = 1, height = 1;
  bool maskMode = false;
  int maskLevel = 0;
  float extents[4] = {0, 0, 0, 0};
  bool any = false;
};

class SymbolInstance {
 public:
  SymbolInstance(const gfx::Movie& movie,
                 int character);  // character -1: the movie's root timeline
  int frameCount() const;
  int frame() const { return current; }
  void gotoFrame(int frame);
  void advance();  // one timeline frame; nested sprites advance too
  bool playing = true, loop = true;
  bool atEnd() const { return current >= frameCount() - 1; }
  void draw(VectorSceneBuilder& out, const gfx::Matrix& world,
            const gfx::ColorTransform& color) const;
  const gfx::Movie& movie() const { return *movie_; }

 private:
  struct Slot {
    u16 character = 0;
    gfx::Matrix matrix;
    gfx::ColorTransform color;
    u16 ratio = 0, clipDepth = 0;
    u8 blendMode = 1;
    bool cacheAsBitmap = false, visible = true;
    std::unique_ptr<SymbolInstance> child;
  };
  void reset();
  void apply(const std::vector<gfx::PlaceCommand>& commands);
  void setCharacter(Slot& slot, u16 character);
  void drawCharacter(VectorSceneBuilder& out, u16 character, u16 ratio,
                     const SymbolInstance* child, const gfx::Matrix& world,
                     const gfx::ColorTransform& color) const;

  const gfx::Movie* movie_;
  int character;
  const gfx::Sprite* sprite = nullptr;
  int current = -1;
  std::map<u16, Slot> display;
};

}  // namespace rage9re

#endif  // RAGE9RE_GAME_GFX_PLAYER_H_

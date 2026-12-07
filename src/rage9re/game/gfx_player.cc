// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/game/gfx_player.h"

#include <cmath>

#include "rage9re/gfx/world_renderer.h"
#include "rage9re/rage/texture_dictionary.h"

namespace rage9re {

using gfx::ColorTransform;
using gfx::Matrix;
using gfx::Point;

// --- Library
// --------------------------------------------------------------------------------
const gfx::Movie& GfxLibrary::movie(const std::string& name) {
  for (const auto& movie : movies)
    if (movie->name == name) return *movie;
  std::unique_ptr<gfx::Movie> loaded = gfx::Movie::Load(data, name);
  loaded->name = name;
  bases.push_back(totalRows);
  totalRows += int(loaded->ramps.size());
  // The movie's images come from its texture dictionary beside it in data.rpf.
  std::vector<int> movieSlots(loaded->images.size(), -1);
  for (const gfx::DictionaryLocation& location : gfx::MovieDictionaries()) {
    if (name != location.movie) continue;
    std::vector<DictionaryTexture> textures =
        ReadTextureDictionary(data, location.offset, location.parts);
    int found = 0;
    for (size_t i = 0; i < loaded->images.size(); ++i)
      for (DictionaryTexture& texture : textures)
        if (Lower(texture.name) == loaded->images[i].name &&
            !texture.blocks.empty() &&
            nextSlot < int(VectorRenderer::MaxTextures)) {
          movieSlots[i] = nextSlot++;
          pending.push_back({movieSlots[i], texture.format, texture.width,
                             texture.height, std::move(texture.blocks)});
          ++found;
          break;
        }
    Log("GFx %s: %d of %zu images from its texture dictionary (%zu textures).",
        name.c_str(), found, loaded->images.size(), textures.size());
  }
  slots.push_back(movieSlots);
  movies.push_back(std::move(loaded));
  ++version_;
  return *movies.back();
}

int GfxLibrary::imageSlotAt(const gfx::Movie& movie, size_t imageIndex) const {
  for (size_t m = 0; m < movies.size(); ++m)
    if (movies[m].get() == &movie)
      return imageIndex < slots[m].size() ? slots[m][imageIndex] : -1;
  return -1;
}

int GfxLibrary::imageSlot(const gfx::Movie& movie, u16 bitmap,
                          const gfx::ImageInfo** info) const {
  for (size_t m = 0; m < movies.size(); ++m) {
    if (movies[m].get() != &movie) continue;
    int found = movie.bitmapImageIndex(bitmap);
    if (found < 0 || size_t(found) >= movie.images.size()) return -1;
    size_t index = size_t(found);
    if (info) *info = &movie.images[index];
    return index < slots[m].size() ? slots[m][index] : -1;
  }
  return -1;
}

int GfxLibrary::addTexture(u32 format, u32 width, u32 height,
                           std::vector<u8> bytes) {
  if (nextSlot >= int(VectorRenderer::MaxTextures)) return -1;
  pending.push_back({nextSlot, format, width, height, std::move(bytes)});
  return nextSlot++;
}

void GfxLibrary::upload(WorldRenderer& renderer) {
  if (uploadedVersion != version_) {
    renderer.setRamps(rampAtlas(), rampRows());
    uploadedVersion = version_;
  }
  for (Pending& texture : pending)
    renderer.setVectorTexture(u32(texture.slot), texture.format, texture.width,
                              texture.height, texture.blocks);
  pending.clear();
}

int GfxLibrary::rampBase(const gfx::Movie& movie) const {
  for (size_t i = 0; i < movies.size(); ++i)
    if (movies[i].get() == &movie) return bases[i];
  return 0;
}

int GfxLibrary::addRamp(const std::vector<u8>& rgba) {
  if (rgba.size() != 256 * 4) return -1;
  auto it = engineRamps.find(rgba);
  if (it != engineRamps.end()) return it->second;
  int row = totalRows++;
  engineRamps.emplace(rgba, row);
  ++version_;
  return row;
}

std::vector<u8> GfxLibrary::rampAtlas() const {
  std::vector<u8> atlas(size_t(rampRows()) * 256 * 4, 0);
  for (const auto& r : engineRamps)
    memcpy(&atlas[size_t(r.second) * 256 * 4], r.first.data(), 256 * 4);
  for (size_t i = 0; i < movies.size(); ++i) {
    std::vector<u8> rows = movies[i]->rampAtlas();
    size_t bytes = movies[i]->ramps.size() * 256 * 4;
    if (bytes) memcpy(&atlas[size_t(bases[i]) * 256 * 4], rows.data(), bytes);
  }
  return atlas;
}

// --- Scene builder
// --------------------------------------------------------------------------
void VectorSceneBuilder::begin(float w, float h) {
  result.clear();
  width = std::max(1.0f, w);
  height = std::max(1.0f, h);
  maskMode = false;
  maskLevel = 0;
  any = false;
}

bool VectorSceneBuilder::bounds(float out[4]) const {
  if (!any) return false;
  memcpy(out, extents, sizeof extents);
  return true;
}

void VectorSceneBuilder::flatten(const gfx::Edge& edge, const Matrix& world,
                                 std::vector<Point>& points) const {
  Point from = world.apply(edge.from), to = world.apply(edge.to);
  if (points.empty()) points.push_back(from);
  if (!edge.curve) {
    points.push_back(to);
    return;
  }
  Point control = world.apply(edge.control);
  float dx = from.x - 2 * control.x + to.x, dy = from.y - 2 * control.y + to.y;
  int steps = std::max(
      1, std::min(64, int(std::sqrt(std::sqrt(dx * dx + dy * dy)) * 1.5f) + 1));
  for (int s = 1; s <= steps; ++s) {
    float t = float(s) / steps, u = 1 - t;
    points.push_back({u * u * from.x + 2 * u * t * control.x + t * t * to.x,
                      u * u * from.y + 2 * u * t * control.y + t * t * to.y});
  }
}

void VectorSceneBuilder::emitFill(
    const std::vector<std::pair<Point, Point>>& segments,
    const VectorParams& params) {
  if (segments.empty()) return;
  VectorDraw draw;
  draw.op = maskMode ? VectorDraw::MaskBegin : VectorDraw::Fill;
  draw.masked = maskLevel > 0;
  draw.params = params;
  draw.first = u32(result.vertices.size());
  Point pivot = segments[0].first;
  float x0 = pivot.x, x1 = pivot.x, y0 = pivot.y, y1 = pivot.y;
  for (const auto& segment : segments) {
    result.vertices.push_back({pivot.x, pivot.y});
    result.vertices.push_back({segment.first.x, segment.first.y});
    result.vertices.push_back({segment.second.x, segment.second.y});
    for (const Point& p : {segment.first, segment.second}) {
      x0 = std::min(x0, p.x);
      x1 = std::max(x1, p.x);
      y0 = std::min(y0, p.y);
      y1 = std::max(y1, p.y);
    }
  }
  draw.count = u32(result.vertices.size()) - draw.first;
  x0 -= 1;
  y0 -= 1;
  x1 += 1;
  y1 += 1;
  draw.coverFirst = u32(result.vertices.size());
  result.vertices.insert(
      result.vertices.end(),
      {{x0, y0}, {x1, y0}, {x0, y1}, {x1, y0}, {x1, y1}, {x0, y1}});
  draw.coverCount = 6;
  result.draws.push_back(draw);
  if (!maskMode) {
    if (!any) {
      extents[0] = x0;
      extents[1] = x1;
      extents[2] = y0;
      extents[3] = y1;
      any = true;
    } else {
      extents[0] = std::min(extents[0], x0);
      extents[1] = std::max(extents[1], x1);
      extents[2] = std::min(extents[2], y0);
      extents[3] = std::max(extents[3], y1);
    }
  }
}

void VectorSceneBuilder::shape(const gfx::Movie& movie, const gfx::Shape& shape,
                               const Matrix& world,
                               const ColorTransform& color) {
  int base = library.rampBase(movie);
  float rows = float(library.rampRows());
  std::vector<std::pair<Point, Point>> segments;
  std::vector<Point> points;
  for (size_t f = 0; f < shape.fills.size(); ++f) {
    int style = int(f) + 1;
    segments.clear();
    for (const gfx::Path& path : shape.paths) {
      if ((path.fill0 == style) == (path.fill1 == style)) continue;
      for (const gfx::Edge& edge : path.edges) {
        points.clear();
        flatten(edge, world, points);
        for (size_t i = 1; i < points.size(); ++i)
          segments.emplace_back(points[i - 1], points[i]);
      }
    }
    const gfx::FillStyle& fill = shape.fills[f];
    VectorParams params;
    memcpy(params.mul, color.mul, sizeof params.mul);
    memcpy(params.add, color.add, sizeof params.add);
    if (fill.kind == gfx::FillStyle::Solid) {
      memcpy(params.color, fill.color, sizeof params.color);
    } else if (fill.kind == gfx::FillStyle::Bitmap) {
      const gfx::ImageInfo* info = nullptr;
      int slot = library.imageSlot(movie, fill.bitmap, &info);
      if (slot < 0 || !info || !info->width || !info->height) {
        if (!missingImages) continue;
        params.gradientT[2] = 3;
      } else {
        // The fill matrix maps image pixels (x20) to the shape; invert it to
        // image uv.
        Matrix image = fill.matrix;
        image.a /= 20;
        image.b /= 20;
        image.c /= 20;
        image.d /= 20;
        Matrix toImage = (world * image).inverse();
        float w = info->width, h = info->height;
        params.gradient[0] = toImage.a / w;
        params.gradient[1] = toImage.b / h;
        params.gradient[2] = toImage.c / w;
        params.gradient[3] = toImage.d / h;
        params.gradientT[0] = toImage.tx / w;
        params.gradientT[1] = toImage.ty / h;
        params.gradientT[2] = 4;
        params.rows[0] = float(slot);
      }
    } else {
      Matrix toGradient = (world * fill.matrix).inverse();
      params.gradient[0] = toGradient.a;
      params.gradient[1] = toGradient.b;
      params.gradient[2] = toGradient.c;
      params.gradient[3] = toGradient.d;
      params.gradientT[0] = toGradient.tx;
      params.gradientT[1] = toGradient.ty;
      params.gradientT[2] = fill.kind == gfx::FillStyle::Linear ? 1.0f : 2.0f;
      params.gradientT[3] = fill.rampRowEnd >= 0 ? fill.rampMix : 0.0f;
      params.rows[0] = (base + std::max(0, fill.rampRow) + 0.5f) / rows;
      params.rows[1] =
          (base +
           std::max(0, fill.rampRowEnd >= 0 ? fill.rampRowEnd : fill.rampRow) +
           0.5f) /
          rows;
    }
    emitFill(segments, params);
  }
  if (maskMode) return;
  // Strokes: one quad per flattened segment.
  float scale = world.scale();
  for (const gfx::Path& path : shape.paths) {
    if (path.line <= 0 || size_t(path.line) > shape.lines.size()) continue;
    const gfx::LineStyle& line = shape.lines[size_t(path.line) - 1];
    float half = std::max(0.5f, line.width * scale * 0.5f);
    VectorDraw draw;
    draw.op = VectorDraw::Stroke;
    draw.masked = maskLevel > 0;
    memcpy(draw.params.mul, color.mul, sizeof draw.params.mul);
    memcpy(draw.params.add, color.add, sizeof draw.params.add);
    memcpy(draw.params.color, line.color, sizeof draw.params.color);
    draw.first = u32(result.vertices.size());
    points.clear();
    Point last{1e30f, 1e30f};
    for (const gfx::Edge& edge : path.edges) {
      Point from = world.apply(edge.from);
      if (std::fabs(from.x - last.x) > 0.01f ||
          std::fabs(from.y - last.y) > 0.01f)
        points.clear();
      size_t start = points.size();
      flatten(edge, world, points);
      for (size_t i = std::max<size_t>(1, start); i < points.size(); ++i) {
        Point a = points[i - 1], b = points[i];
        float dx = b.x - a.x, dy = b.y - a.y,
              length = std::sqrt(dx * dx + dy * dy);
        if (length < 1e-4f) continue;
        float nx = -dy / length * half, ny = dx / length * half;
        result.vertices.insert(result.vertices.end(), {{a.x + nx, a.y + ny},
                                                       {a.x - nx, a.y - ny},
                                                       {b.x + nx, b.y + ny},
                                                       {b.x + nx, b.y + ny},
                                                       {a.x - nx, a.y - ny},
                                                       {b.x - nx, b.y - ny}});
      }
      last = world.apply(edge.to);
    }
    draw.count = u32(result.vertices.size()) - draw.first;
    if (draw.count) result.draws.push_back(draw);
  }
}

void VectorSceneBuilder::beginMask() { maskMode = true; }

void VectorSceneBuilder::endMaskDefinition() {
  maskMode = false;
  ++maskLevel;
}

void VectorSceneBuilder::endMask() {
  if (maskLevel <= 0) return;
  --maskLevel;
  VectorDraw draw;
  draw.op = VectorDraw::MaskEnd;
  draw.coverFirst = u32(result.vertices.size());
  result.vertices.insert(result.vertices.end(), {{-1, -1},
                                                 {width + 1, -1},
                                                 {-1, height + 1},
                                                 {width + 1, -1},
                                                 {width + 1, height + 1},
                                                 {-1, height + 1}});
  draw.coverCount = 6;
  result.draws.push_back(draw);
}

void VectorSceneBuilder::polygon(const std::vector<Point>& points,
                                 const VectorParams& params) {
  std::vector<std::pair<Point, Point>> segments;
  for (size_t i = 0; i < points.size(); ++i)
    segments.emplace_back(points[i], points[(i + 1) % points.size()]);
  emitFill(segments, params);
}

std::vector<Point> VectorSceneBuilder::RoundedRect(float x, float y, float w,
                                                   float h, float r) {
  std::vector<Point> points;
  r = std::min(r, std::min(w, h) / 2);
  const float corners[4][3] = {{x + w - r, y + r, -90},
                               {x + w - r, y + h - r, 0},
                               {x + r, y + h - r, 90},
                               {x + r, y + r, 180}};
  for (const auto& corner : corners)
    for (int s = 0; s <= 6; ++s) {
      float angle = (corner[2] + s * 15) * 3.14159265f / 180;
      points.push_back(
          {corner[0] + r * std::cos(angle), corner[1] + r * std::sin(angle)});
    }
  return points;
}

std::vector<Point> VectorSceneBuilder::Circle(float x, float y, float r) {
  std::vector<Point> points;
  for (int s = 0; s < 24; ++s) {
    float angle = s * 2 * 3.14159265f / 24;
    points.push_back({x + r * std::cos(angle), y + r * std::sin(angle)});
  }
  return points;
}

void VectorSceneBuilder::clipRect(float x0, float y0, float x1, float y1) {
  beginMask();
  std::vector<std::pair<Point, Point>> segments = {{{x0, y0}, {x1, y0}},
                                                   {{x1, y0}, {x1, y1}},
                                                   {{x1, y1}, {x0, y1}},
                                                   {{x0, y1}, {x0, y0}}};
  emitFill(segments, VectorParams());
  endMaskDefinition();
}

// --- Instances
// ------------------------------------------------------------------------------
SymbolInstance::SymbolInstance(const gfx::Movie& movie, int character)
    : movie_(&movie), character(character) {
  if (character < 0) {
    sprite = &movie.root;
  } else {
    auto found = movie.characters.find(u16(character));
    if (found != movie.characters.end() &&
        found->second.kind == gfx::Character::SpriteKind)
      sprite = &movie.sprites[size_t(found->second.index)];
  }
  gotoFrame(0);
}

int SymbolInstance::frameCount() const {
  return sprite ? std::max<int>(1, int(sprite->frames.size())) : 1;
}

void SymbolInstance::reset() {
  display.clear();
  current = -1;
}

void SymbolInstance::setCharacter(Slot& slot, u16 id) {
  slot.character = id;
  slot.child.reset();
  auto found = movie_->characters.find(id);
  if (found != movie_->characters.end() &&
      found->second.kind == gfx::Character::SpriteKind)
    slot.child.reset(new SymbolInstance(*movie_, id));
}

void SymbolInstance::apply(const std::vector<gfx::PlaceCommand>& commands) {
  for (const gfx::PlaceCommand& command : commands) {
    if (command.kind == gfx::PlaceCommand::Remove) {
      display.erase(command.depth);
      continue;
    }
    auto existing = display.find(command.depth);
    if (!command.move || existing == display.end()) {
      if (!command.hasCharacter) continue;
      Slot& slot = display[command.depth];
      slot = Slot();
      setCharacter(slot, command.character);
      if (command.hasMatrix) slot.matrix = command.matrix;
      if (command.hasColor) slot.color = command.color;
      if (command.hasRatio) slot.ratio = command.ratio;
      if (command.hasClip) slot.clipDepth = command.clipDepth;
      if (command.hasBlend) slot.blendMode = command.blendMode;
      if (command.hasCache) slot.cacheAsBitmap = command.cacheAsBitmap;
      if (command.hasVisible) slot.visible = command.visible;
      continue;
    }
    Slot& slot = existing->second;
    if (command.hasCharacter && command.character != slot.character)
      setCharacter(slot, command.character);
    if (command.hasMatrix) slot.matrix = command.matrix;
    if (command.hasColor) slot.color = command.color;
    if (command.hasRatio) slot.ratio = command.ratio;
    if (command.hasClip) slot.clipDepth = command.clipDepth;
    if (command.hasBlend) slot.blendMode = command.blendMode;
    if (command.hasCache) slot.cacheAsBitmap = command.cacheAsBitmap;
    if (command.hasVisible) slot.visible = command.visible;
  }
}

void SymbolInstance::gotoFrame(int frame) {
  if (!sprite) {
    current = 0;
    return;
  }
  frame = std::max(0, std::min(frame, frameCount() - 1));
  if (frame < current) reset();
  while (current < frame) {
    ++current;
    if (size_t(current) < sprite->frames.size())
      apply(sprite->frames[size_t(current)]);
  }
}

void SymbolInstance::advance() {
  for (auto& entry : display)
    if (entry.second.child) entry.second.child->advance();
  if (!sprite || !playing) return;
  if (current + 1 < frameCount()) {
    gotoFrame(current + 1);
  } else if (loop && frameCount() > 1) {
    reset();
    gotoFrame(0);
  }
}

void SymbolInstance::drawCharacter(VectorSceneBuilder& out, u16 id, u16 ratio,
                                   const SymbolInstance* child,
                                   const Matrix& world,
                                   const ColorTransform& color) const {
  if (child) {
    child->draw(out, world, color);
    return;
  }
  auto found = movie_->characters.find(id);
  if (found == movie_->characters.end()) return;
  const gfx::Character& c = found->second;
  if (c.kind == gfx::Character::ShapeKind)
    out.shape(*movie_, movie_->shapes[size_t(c.index)], world, color);
  else if (c.kind == gfx::Character::MorphKind)
    out.shape(*movie_, movie_->morphs[size_t(c.index)].at(ratio / 65535.0f),
              world, color);
}

void SymbolInstance::draw(VectorSceneBuilder& out, const Matrix& world,
                          const ColorTransform& color) const {
  if (!sprite) {
    drawCharacter(out, u16(character), 0, nullptr, world, color);
    return;
  }
  bool clipping = false;
  u16 clipUntil = 0;
  for (const auto& entry : display) {
    u16 depth = entry.first;
    const Slot& slot = entry.second;
    if (clipping && depth > clipUntil) {
      out.endMask();
      clipping = false;
    }
    if (!slot.visible) continue;
    Matrix placed = world * slot.matrix;
    if (slot.clipDepth) {
      if (clipping) out.endMask();
      out.beginMask();
      drawCharacter(out, slot.character, slot.ratio, slot.child.get(), placed,
                    ColorTransform());
      out.endMaskDefinition();
      clipping = true;
      clipUntil = slot.clipDepth;
      continue;
    }
    drawCharacter(out, slot.character, slot.ratio, slot.child.get(), placed,
                  color * slot.color);
  }
  if (clipping) out.endMask();
}

}  // namespace rage9re

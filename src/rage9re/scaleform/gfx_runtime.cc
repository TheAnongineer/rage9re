// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/scaleform/gfx_runtime.h"

#include <algorithm>
#include <memory>

namespace rage9re {
namespace gfx {

namespace {

// A display-list cursor with the same place/remove/frame rules as
// SymbolInstance, but without a renderer. It proves that root and nested
// timelines advance and that placed characters resolve.
class TimelineCursor {
 public:
  TimelineCursor(const Movie& movie, int character) : movie_(movie) {
    if (character < 0) {
      sprite_ = &movie.root;
    } else {
      auto found = movie.characters.find(u16(character));
      if (found != movie.characters.end() &&
          found->second.kind == Character::SpriteKind)
        sprite_ = &movie.sprites[size_t(found->second.index)];
    }
    gotoFrame(0);
  }

  int frame() const { return current; }
  int frameCount() const {
    return sprite_ ? std::max<int>(1, int(sprite_->frames.size())) : 1;
  }

  void advance() {
    for (auto& entry : display)
      if (entry.second.child) entry.second.child->advance();
    if (!sprite_) return;
    if (current + 1 < frameCount()) {
      gotoFrame(current + 1);
    } else if (frameCount() > 1) {
      reset();
      gotoFrame(0);
    }
  }

  int placements() const {
    int count = 0;
    for (const auto& entry : display)
      if (entry.second.visible) ++count;
    return count;
  }

  int drawable() const { return drawable(0); }

  void nestedFrames(std::vector<int>& out) const { nestedFrames(out, 0); }

 private:
  struct Node {
    u16 character = 0;
    bool visible = true;
    std::unique_ptr<TimelineCursor> child;
  };

  int drawable(int depth) const {
    if (depth > 16) return 0;
    int count = 0;
    for (const auto& entry : display) {
      if (!entry.second.visible) continue;
      auto found = movie_.characters.find(entry.second.character);
      if (found == movie_.characters.end()) continue;
      const Character& c = found->second;
      if (c.kind == Character::ShapeKind || c.kind == Character::MorphKind ||
          c.kind == Character::ImageKind)
        ++count;
      else if (c.kind == Character::SpriteKind && entry.second.child)
        count += entry.second.child->drawable(depth + 1);
    }
    return count;
  }

  void nestedFrames(std::vector<int>& out, int depth) const {
    if (depth > 16) return;
    for (const auto& entry : display)
      if (entry.second.child) {
        out.push_back(entry.second.child->frame());
        entry.second.child->nestedFrames(out, depth + 1);
      }
  }

  void reset() {
    display.clear();
    current = -1;
  }

  void setCharacter(Node& node, u16 id) {
    node.character = id;
    node.child.reset();
    auto found = movie_.characters.find(id);
    if (found != movie_.characters.end() &&
        found->second.kind == Character::SpriteKind)
      node.child.reset(new TimelineCursor(movie_, id));
  }

  void apply(const std::vector<PlaceCommand>& commands) {
    for (const PlaceCommand& command : commands) {
      if (command.kind == PlaceCommand::Remove) {
        display.erase(command.depth);
        continue;
      }
      auto existing = display.find(command.depth);
      if (!command.move || existing == display.end()) {
        if (!command.hasCharacter) continue;
        Node& node = display[command.depth];
        node = Node();
        setCharacter(node, command.character);
        if (command.hasVisible) node.visible = command.visible;
        continue;
      }
      Node& node = existing->second;
      if (command.hasCharacter && command.character != node.character)
        setCharacter(node, command.character);
      if (command.hasVisible) node.visible = command.visible;
    }
  }

  void gotoFrame(int frame) {
    if (!sprite_) {
      current = 0;
      return;
    }
    frame = std::max(0, std::min(frame, frameCount() - 1));
    if (frame < current) reset();
    while (current < frame) {
      ++current;
      if (size_t(current) < sprite_->frames.size())
        apply(sprite_->frames[size_t(current)]);
    }
  }

  const Movie& movie_;
  const Sprite* sprite_ = nullptr;
  int current = -1;
  std::map<u16, Node> display;
};

struct FillUse {
  int fillStyles = 0;
  int uses = 0;
};

void CollectFills(const Shape& shape, std::map<u16, FillUse>& uses) {
  for (size_t f = 0; f < shape.fills.size(); ++f) {
    const FillStyle& fill = shape.fills[f];
    if (fill.kind != FillStyle::Bitmap) continue;
    FillUse& use = uses[fill.bitmap];
    ++use.fillStyles;
    int style = int(f) + 1;
    for (const Path& path : shape.paths)
      if ((path.fill0 == style) != (path.fill1 == style)) {
        ++use.uses;
        break;
      }
  }
}

}  // namespace

GfxRuntimeReport InspectMovie(const Movie& movie, int frames) {
  GfxRuntimeReport report;
  report.movie = movie.name;
  report.width = movie.width;
  report.height = movie.height;
  report.frameRate = movie.frameRate;
  report.rootFrames = int(movie.root.frames.size());
  report.shapes = int(movie.shapes.size());
  report.morphs = int(movie.morphs.size());
  report.sprites = int(movie.sprites.size());
  report.images = int(movie.images.size());
  report.characters = int(movie.characters.size());
  report.symbols = int(movie.symbols.size());
  report.tags = movie.tagCounts;
  auto place3 = movie.tagCounts.find(70);
  report.placeObject3 =
      place3 == movie.tagCounts.end() ? 0 : int(place3->second);
  for (const Sprite& sprite : movie.sprites) {
    int count = int(sprite.frames.size());
    report.totalSpriteFrames += count;
    report.maxSpriteFrames = std::max(report.maxSpriteFrames, count);
  }

  std::map<u16, FillUse> fills;
  for (const Shape& shape : movie.shapes) CollectFills(shape, fills);
  for (const MorphShape& morph : movie.morphs) CollectFills(morph.start, fills);
  for (const auto& entry : fills) {
    BitmapFillReport fill;
    fill.character = entry.first;
    fill.fillStyles = entry.second.fillStyles;
    fill.uses = entry.second.uses;
    auto found = movie.characters.find(entry.first);
    fill.defined = found != movie.characters.end() &&
                   found->second.kind == Character::ImageKind;
    fill.imageIndex = movie.bitmapImageIndex(entry.first);
    if (fill.imageIndex >= 0 && size_t(fill.imageIndex) < movie.images.size())
      fill.image = movie.images[size_t(fill.imageIndex)].name;
    report.bitmapFills.push_back(fill);
  }

  auto countCommands =
      [&report](const std::vector<std::vector<PlaceCommand>>& frames) {
        for (const auto& frame : frames)
          for (const PlaceCommand& command : frame) {
            if (command.kind != PlaceCommand::Place) continue;
            if (command.hasClip) ++report.clipPlacements;
            if (command.hasBlend) ++report.blendPlacements;
            if (command.hasVisible && !command.visible)
              ++report.invisiblePlacements;
          }
      };
  countCommands(movie.root.frames);
  for (const Sprite& sprite : movie.sprites) countCommands(sprite.frames);

  int playable = movie.find("Main_Animation");
  TimelineCursor cursor(movie, playable);
  for (int i = 0; i < std::max(1, frames); ++i) {
    TimelineStep step;
    step.frame = i;
    step.rootFrame = cursor.frame();
    step.placements = cursor.placements();
    step.draws = cursor.drawable();
    cursor.nestedFrames(step.nestedFrames);
    report.timeline.push_back(step);
    cursor.advance();
  }
  if (report.timeline.size() > 1) {
    const TimelineStep& first = report.timeline.front();
    for (size_t i = 1; i < report.timeline.size(); ++i)
      if (report.timeline[i].rootFrame != first.rootFrame ||
          report.timeline[i].nestedFrames != first.nestedFrames) {
        report.framesAdvanced = true;
        break;
      }
  }
  for (const TimelineStep& step : report.timeline)
    if (step.draws > 0) report.renderData = true;

  int aliases = 0;
  for (const BitmapFillReport& fill : report.bitmapFills)
    if (!fill.defined && fill.imageIndex >= 0) ++aliases;

  report.ok = report.rootFrames > 0 && report.shapes > 0 && report.renderData &&
              (report.timeline.size() < 2 || report.framesAdvanced);
  report.summary = Format(
      "%s %.0fx%.0f %.1ffps root=%d playable=%d frames=%d advance=%d "
      "drawable=%d "
      "shapes=%d morphs=%d sprites=%d images=%d chars=%d symbols=%d "
      "place3=%d clips=%d blends=%d hidden=%d bitmapFills=%d aliases=%d",
      report.movie.c_str(), report.width, report.height, report.frameRate,
      report.rootFrames, playable, cursor.frameCount(),
      report.framesAdvanced ? 1 : 0,
      report.timeline.empty() ? 0 : report.timeline.front().draws,
      report.shapes, report.morphs, report.sprites, report.images,
      report.characters, report.symbols, report.placeObject3,
      report.clipPlacements, report.blendPlacements, report.invisiblePlacements,
      int(report.bitmapFills.size()), aliases);
  return report;
}

GfxRuntimeReport LoadAndInspect(const Archive& data, const std::string& name,
                                int frames) {
  std::unique_ptr<Movie> movie = Movie::Load(data, name);
  GfxRuntimeReport report = InspectMovie(*movie, frames);
  report.movie = name;
  return report;
}

}  // namespace gfx
}  // namespace rage9re

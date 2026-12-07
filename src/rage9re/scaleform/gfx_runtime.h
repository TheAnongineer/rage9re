// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// Headless checks for parsed GFx movies: tag/character/timeline inventory and a
// small display-list simulation that advances the authored clip without a
// window or renderer. Tests and tools use it to prove that a movie loads and
// that its frames change; it does not implement ActionScript.
#ifndef RAGE9RE_SCALEFORM_GFX_RUNTIME_H_
#define RAGE9RE_SCALEFORM_GFX_RUNTIME_H_
#include <map>
#include <string>
#include <vector>

#include "rage9re/rage/archives.h"
#include "rage9re/rage/gfx.h"

namespace rage9re {
namespace gfx {

struct TimelineStep {
  int frame = 0;
  int rootFrame = 0;
  int placements = 0;  // visible display-list entries
  int draws = 0;       // entries that resolve to shape, morph or image data
  std::vector<int> nestedFrames;  // current frames of nested sprite instances
};

struct BitmapFillReport {
  u16 character = 0;
  int fillStyles = 0;  // bitmap fill definitions referring to the character
  int uses = 0;        // paths that select the character's fill style
  int imageIndex = -1;
  std::string image;  // resolved image name
  bool defined =
      false;  // the character id itself names an image (not an alias)
};

struct GfxRuntimeReport {
  bool ok = false;
  std::string movie;
  float width = 0, height = 0, frameRate = 0;
  int rootFrames = 0, shapes = 0, morphs = 0, sprites = 0, images = 0,
      characters = 0, symbols = 0;
  int maxSpriteFrames = 0, totalSpriteFrames = 0;
  int placeObject3 = 0, clipPlacements = 0, blendPlacements = 0,
      invisiblePlacements = 0;
  std::map<u16, u32> tags;
  std::vector<BitmapFillReport> bitmapFills;
  std::vector<TimelineStep> timeline;
  bool framesAdvanced = false;
  bool renderData = false;
  std::string summary;
};

// Inspect a parsed movie. frames is how many timeline steps to simulate; the
// authored Main_Animation clip is played when the movie exports one, otherwise
// the root timeline.
GfxRuntimeReport InspectMovie(const Movie& movie, int frames = 8);
GfxRuntimeReport LoadAndInspect(const Archive& data, const std::string& name,
                                int frames = 8);

}  // namespace gfx
}  // namespace rage9re

#endif  // RAGE9RE_SCALEFORM_GFX_RUNTIME_H_

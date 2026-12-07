// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// --gfx: shows one Scaleform movie or symbol from data.rpf, fitted to the
// window over a flat background, playing its timeline (or held at --frame).
// Space pauses, Left/Right step frames, Esc leaves.
#ifndef RAGE9RE_GAME_GFX_VIEWER_H_
#define RAGE9RE_GAME_GFX_VIEWER_H_
#include "rage9re/game/window.h"
#include "rage9re/rage/archives.h"

namespace rage9re {

struct GfxViewerOptions {
  std::string movie,
      symbol;      // symbol empty: the movie's root timeline at stage scale
  int frame = -1;  // hold this frame; -1 plays
  int frames = 0;  // leave after this many rendered frames
  std::wstring capturePath;
  bool validation = false;
};

int RunGfxViewer(Window& window, const Mounts& mounts,
                 const GfxViewerOptions& options);

}  // namespace rage9re

#endif  // RAGE9RE_GAME_GFX_VIEWER_H_

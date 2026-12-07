// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// A Scaleform movie hosted the way fwui hosts UIMovieView.MovieFileName: a
// movie, its authored display list, and the movie's own AVM2 Main/script.
// Loading failures are a null MovieView so callers keep their existing authored
// path.
#ifndef RAGE9RE_GAME_MOVIE_VIEW_H_
#define RAGE9RE_GAME_MOVIE_VIEW_H_
#include <memory>
#include <string>

#include "rage9re/game/gfx_player.h"
#include "rage9re/gfx/vector_renderer.h"
#include "rage9re/rage/gfx.h"
#include "rage9re/scaleform/avm2.h"

namespace rage9re {

class MovieView {
 public:
  // character -1 is the movie's root timeline; a symbol id hosts that exported
  // clip.
  static std::unique_ptr<MovieView> Load(GfxLibrary& library,
                                         const std::string& name,
                                         int character = -1);
  ~MovieView();

  void update(double seconds);
  void draw(VectorSceneBuilder& out, const gfx::Matrix& world,
            const gfx::ColorTransform& color) const;

  const gfx::Movie& movie() const { return *movie_; }
  const avm2::RunReport* report() const;
  const std::string& name() const { return name_; }

 private:
  MovieView(const gfx::Movie& movie, int character, std::string name);
  void start();

  const gfx::Movie* movie_ = nullptr;
  std::string name_;
  std::unique_ptr<SymbolInstance> instance_;
  std::unique_ptr<abc::File> abc_;
  std::unique_ptr<avm2::Vm> vm_;
  avm2::Value root_;
  double clock_ = 0;
};

}  // namespace rage9re

#endif  // RAGE9RE_GAME_MOVIE_VIEW_H_

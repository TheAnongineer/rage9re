// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/game/gfx_viewer.h"

#include "rage9re/game/gfx_player.h"
#include "rage9re/game/hud.h"
#include "rage9re/game/world_view.h"
#include "rage9re/gfx/world_renderer.h"
#include "rage9re/rage/game_font.h"

namespace rage9re {

int RunGfxViewer(Window& window, const Mounts& mounts,
                 const GfxViewerOptions& options) {
  const Archive& data = mounts["data"];
  GfxLibrary library(data);
  const gfx::Movie& movie = library.movie(options.movie);
  int character = -1;
  if (!options.symbol.empty()) {
    character = movie.find(options.symbol);
    if (character < 0) {
      Log("Symbols in %s:", movie.name.c_str());
      for (const auto& symbol : movie.symbols)
        Log("  %5u  %s", symbol.second, symbol.first.c_str());
      throw Error("Movie " + movie.name + " has no symbol " + options.symbol);
    }
  }
  Log("GFx movie %s: stage %.0f x %.0f at %.0f fps; %zu shapes, %zu morph "
      "shapes, %zu sprites, %zu images, %zu gradients, %zu symbols.",
      movie.name.c_str(), movie.width, movie.height, movie.frameRate,
      movie.shapes.size(), movie.morphs.size(), movie.sprites.size(),
      movie.images.size(), movie.ramps.size(), movie.symbols.size());

  // A flat terrain the renderer needs but does not draw.
  float flat[4] = {0, 0, 0, 0};
  WorldTerrain terrain;
  terrain.columns = terrain.rows = 2;
  terrain.cellWidth = terrain.cellHeight = 1;
  terrain.heights = terrain.shore = terrain.urban = flat;
  WorldRenderer renderer(window.handle(), terrain, options.validation);
  renderer.setWorldVisible(false);
  library.upload(renderer);
  FontAtlas atlas = BuildFontAtlas(data, {{"gta_art_deco_condensed_bold", 72},
                                          {"robin_pro_regular", 40},
                                          {"robin_pro_bold", 40}});
  renderer.setOverlayAtlas(atlas.width, atlas.height, atlas.alpha);
  Hud hud(atlas);

  SymbolInstance instance(movie, character);
  if (options.frame >= 0) {
    instance.gotoFrame(options.frame);
    instance.playing = false;
  }
  Log("Showing %s, %d frames.",
      character < 0 ? "the root timeline" : options.symbol.c_str(),
      instance.frameCount());

  VectorSceneBuilder builder(library);
  LARGE_INTEGER frequency, previous, now;
  QueryPerformanceFrequency(&frequency);
  QueryPerformanceCounter(&previous);
  double clock = 0;
  int frames = 0, exitCode = 0;
  bool fitted = false;
  gfx::Matrix fit;
  while (window.pump()) {
    if (window.minimized()) {
      WaitMessage();
      continue;
    }
    if (window.takeResized()) {
      renderer.resized();
      fitted = false;
    }
    QueryPerformanceCounter(&now);
    double dt = std::min(0.1, double(now.QuadPart - previous.QuadPart) /
                                  double(frequency.QuadPart));
    previous = now;
    if (window.takePressed(VK_ESCAPE)) break;
    if (window.takePressed(VK_SPACE)) instance.playing = !instance.playing;
    if (window.takePressed(VK_RIGHT)) instance.gotoFrame(instance.frame() + 1);
    if (window.takePressed(VK_LEFT)) instance.gotoFrame(instance.frame() - 1);
    // Live playback steps at the movie's frame rate; scripted runs step once
    // per rendered frame.
    if (instance.playing) {
      if (options.frames > 0)
        instance.advance();
      else
        for (clock += dt; clock >= 1.0 / movie.frameRate;
             clock -= 1.0 / movie.frameRate)
          instance.advance();
    }

    RECT client{};
    GetClientRect(window.handle(), &client);
    float width = float(std::max(1L, client.right)),
          height = float(std::max(1L, client.bottom));
    if (!fitted) {
      // The root timeline at stage scale; a symbol fitted to 80% of the window.
      if (character < 0) {
        float scale = std::min(width / std::max(1.0f, movie.width),
                               height / std::max(1.0f, movie.height));
        fit = {scale,
               0,
               0,
               scale,
               (width - movie.width * scale) / 2,
               (height - movie.height * scale) / 2};
      } else {
        builder.begin(width, height);
        instance.draw(builder, gfx::Matrix(), gfx::ColorTransform());
        float box[4];
        if (builder.bounds(box) && box[1] > box[0] && box[3] > box[2]) {
          float scale = std::min(width * 0.8f / (box[1] - box[0]),
                                 height * 0.8f / (box[3] - box[2]));
          fit = {scale,
                 0,
                 0,
                 scale,
                 width / 2 - (box[0] + box[1]) / 2 * scale,
                 height / 2 - (box[2] + box[3]) / 2 * scale};
        }
      }
      fitted = true;
    }
    builder.begin(width, height);
    instance.draw(builder, fit, gfx::ColorTransform());

    hud.begin(width, height);
    std::string label =
        movie.name +
        (character < 0 ? std::string(" (root)") : "  " + options.symbol) +
        Format("   frame %d / %d%s", instance.frame() + 1,
               instance.frameCount(), instance.playing ? "" : "  paused");
    hud.text(Face::Body, 26, 24, 16, Rgba(235, 235, 235), label);
    hud.text(
        Face::Body, 22, 24, 1080 - 44, Rgba(170, 170, 170),
        Format("%zu draws, %zu vertices    Space pause   Left/Right step   Esc "
               "leave",
               builder.scene().draws.size(), builder.scene().vertices.size()));
    window.setTitle("rage9re | gfx " + label);

    bool last = options.frames > 0 && frames + 1 >= options.frames;
    Capture capture;
    WorldFrame unused;
    if (!renderer.draw(
            unused, last && !options.capturePath.empty() ? &capture : nullptr,
            &hud.vertices(), &builder.scene()))
      continue;
    ++frames;
    if (last) {
      if (!capture.bgra.empty()) {
        SaveBmp(options.capturePath, capture.width, capture.height,
                capture.bgra);
        Log("Frame %d (timeline frame %d) saved to %s", frames,
            instance.frame() + 1, Narrow(options.capturePath).c_str());
      }
      break;
    }
  }
  return exitCode;
}

}  // namespace rage9re

// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The in-game HUD: the package's MV_HUD movie view (fwui data in data.rpf) laid
// out and drawn by the UI runtime, with the engine doing what the game's native
// HUD code does:
//   - visibility slots: compass and radar while the player has control, the
//   help and mission
//     feeds while they hold messages, wanted stars at a wanted level, the
//     stinger;
//   - the data store the view binds to: FeedsRoot.HelpFeed (PRINT_HELP),
//   FeedsRoot.MissionFeed
//     (UI_FEED_POST_MISSION_NAME), ScriptDatastoreRoot.wantedInfo
//     (SET_PLAYER_WANTED_LEVEL), SubtitleData.Lines (PRINT), RadarStyle;
//   - show/hide fades timed by the package's UI motion table;
//   - native controls in their laid-out rectangles: the compass
//   (uiCompassView), the radar
//     (UIMapViewRadar, clipped to its data-defined mask), Scaleform display
//     objects (stinger, wanted stars), rounded rectangles and background blur;
//   - native views the package lacks (the subtitle container), from
//   ui_substitutes.xml.
#ifndef RAGE9RE_GAME_HUD_SCREEN_H_
#define RAGE9RE_GAME_HUD_SCREEN_H_
#include "rage9re/game/fwui.h"
#include "rage9re/game/game_state.h"
#include "rage9re/game/gfx_player.h"
#include "rage9re/game/script_commands.h"
#include "rage9re/game/ui_images.h"
#include "rage9re/gfx/blur_renderer.h"
#include "rage9re/rage/abc.h"
#include "rage9re/rage/value_conversions.h"

namespace rage9re {

// The radar's image: a texture slot covering a world rectangle (metres; first
// row is the south).
struct MinimapSource {
  int slot = -1;
  float minX = 0, minY = 0, width = 1, height = 1;
};

// A screen rectangle (pixels) where the background is shown blurred, with its
// corner radius.
using BlurRegion = BlurRect;

class HudScreen {
 public:
  HudScreen(const Archive& data, GfxLibrary& library, const TextBank& text,
            const std::wstring& substitutesPath,
            const std::wstring& packageDirectory, const Archive* textures);
  // The UI data shared with other screens (the boot flow, menus).
  const UiResources& uiResources() const { return resources; }
  const StyleSheet& uiStyles() const { return styles; }
  const UiSubstitutes& uiSubstitutes() const { return substitutes; }
  // A duration of the package's UI motion table (MOTION_DURATION_FAST ...),
  // seconds.
  float uiMotion(const char* name, float fallback) const {
    return motion(name, fallback);
  }
  // The package's palette (main_colortable) for every view built on these
  // substitutes.
  bool loadPalette(const std::vector<u8>& psin, const std::string& source) {
    return substitutes.loadPalettePso(psin, source);
  }
  const ValueConversions& uiConversions() const { return conversions; }
  // assets\data (with a trailing separator): ui_substitutes.xml,
  // boot_screens.xml, settings_catalog.xml.
  const std::wstring& dataDirectory() const { return dataDirectory_; }
  UiImages& uiImages() { return *images; }
  bool ready() const { return view != nullptr; }
  void setMinimap(const MinimapSource& source) { minimap = source; }
  // The player's setup: UI text size level (1..4), subtitles on or off,
  // subtitle size level.
  void applySetup(int textLevel, bool subtitlesOn, int subtitleLevel);
  // UiStingerProvider: the mission-complete stinger plays in its slot.
  void missionComplete();
  void update(double seconds, const GameState& state,
              const ScriptCommands& commands, bool gameplay, bool instant);
  void draw(Hud& hud, VectorSceneBuilder& vectors, float pixelWidth,
            float pixelHeight);
  // Areas drawn this frame with HUD_EFFECT_BACKGROUND_BLUR (pixels), for the
  // renderer.
  const std::vector<BlurRegion>& blurRegions() const { return blurs; }
  // A subtitle line from the package's movie subtitle data (debug): the first
  // event label the global text bank holds.
  std::string sampleSubtitleLabel() const;
  // The laid-out MV_HUD tree (--ui-trace), one element per line.
  std::string describe() const;

 private:
  void drawControl(const UiElement& e, float alpha, Hud& hud,
                   VectorSceneBuilder& vectors, float pixelScale);
  std::unique_ptr<UiImages> images;
  float motion(const char* name, float fallback) const;

  UiResources resources;
  StyleSheet styles;
  UiSubstitutes substitutes;
  ValueConversions conversions;
  std::wstring dataDirectory_;
  UiData data;
  std::unique_ptr<UiView> view, subtitles;
  std::vector<u8> motionTable;
  GfxLibrary& library;
  const TextBank& textBank;
  const gfx::Movie* hudMovie = nullptr;
  std::unique_ptr<SymbolInstance> compass, stinger, star;
  double stingerClock = 0, stingerHold = 0;
  MinimapSource minimap;
  float yaw = 0, playerX = 0, playerY = 0;
  int wantedLevel = 0;
  bool subtitlesOn = true;
  // general.hud::WantedStars / WantedStar constants from the HUD movie's
  // ActionScript.
  struct {
    double maxStars = 6, displayed = 6, spacing = 72, offsetX = 32,
           offsetY = 32, inactiveAlpha = 0.3;
  } stars;
  std::vector<BlurRegion> blurs;
};

}  // namespace rage9re

#endif  // RAGE9RE_GAME_HUD_SCREEN_H_

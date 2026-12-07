// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The startup, as the executable runs it: application state 2 shows the
// platform splash; state 3's enter runs the startup sequencer, which brings up
// the core services (steps 2, 1, 3, 4, 5, 6) and, in step 0xD, runs the UI
// while the boot_flow app is active. The app is launched by a flow state (type
// E307CF7F) once an engaged user is present. boot_flow is the flow block
// boot_flow_new/flow/boot_flow_main: encrypted in the package, so a decrypted
// copy (--decrypted) is used when supplied, else the reconstruction
// assets\data\boot_flow_main.xml, whose screen order follows the footage below.
// The boot screens, in the order the console shows them (PS5 reference footage,
// cross-checked with the package data):
//   1. the platform splash (xbs_splash.png, the package's Xbox splash image);
//   2. first boot only: the screen narration prompt;
//   3. loading artwork (the loading_screen_* movies' own images);
//   4. the Rockstar stinger: the movie the content boot's GROUP_EARLY change
//   set names
//      (core_stinger_binks: $(common)/movies/Stinger/RSG_STINGER.bk2, in
//      movies.rpf), played by RAD's binkplay.exe docked in the game window;
//   5. first boot (or --setup): navigation, UI text size, subtitles, subtitle
//   size, brightness
//      (SCRN_SDR) and "Finish setup?" (SCRN_FinalizeOptions);
//   6. the legal notices (copyright, photosensitivity health warning);
//   then the core flow starts the session.
// The boot flow's own screens are not in the readable UI data (the boot_flow
// resource), so the screens are drawn by the engine from the package's text
// banks, with layouts from the footage; the readable SCRN_SDR /
// SCRN_FinalizeOptions documents supply their texts.
#ifndef RAGE9RE_GAME_BOOT_FLOW_H_
#define RAGE9RE_GAME_BOOT_FLOW_H_
#include "rage9re/game/gfx_player.h"
#include "rage9re/game/hud.h"
#include "rage9re/game/hud_screen.h"
#include "rage9re/game/window.h"
#include "rage9re/gfx/world_renderer.h"
#include "rage9re/rage/content.h"
#include "rage9re/rage/text_bank.h"

namespace rage9re {

class ContentTable;

// First-boot choices, kept in %LOCALAPPDATA%\rage9re\setup.xml in the boot
// tool's version-3 format, so both programs share them. Option values follow
// the setup selectors: navigation 0 Minimap (Dynamic), 1 Minimap & Compass
// (Dynamic), 2 Minimap Always On; text and subtitle size 0 Small .. 3 Extra
// Large; subtitles 0 Off, 1 On; brightness 0..100.
struct BootSetup {
  bool narration = false;
  int navigation = 0, textSize = 0, subtitles = 0, subtitleSize = 1,
      brightness = 50;
  std::string language =
      "en";  // chosen on the language screen; the per-language text bank
  std::vector<std::pair<std::string, int>>
      options;  // settings menu values, kept as found
  bool load();  // false on first boot
  void save() const;
};

struct BootOptions {
  bool setup = false;      // run the setup screens even when a setup exists
  std::string onlyScreen;  // automation: show one screen for `frames` frames,
                           // capture it, stop
  int frames = 0;
  std::wstring capturePath;
  bool autoAccept =
      false;  // test aid: each screen continues by itself after a moment
  bool trace = false;     // --ui-trace: log the laid-out tree of data screens
  std::string input;      // --boot-input: scripted keys for tests
                          // ("rb,down,right"), one every 15 frames
  bool settings = false;  // --settings: open the settings menu during the boot
                          // (after the setup screens)
};

struct BootContext {
  Window& window;
  WorldRenderer& renderer;
  Hud& hud;
  VectorSceneBuilder& vectors;
  GfxLibrary& library;
  TextBank& game;
  const TextBank& settings;
  const Content& content;
  const Mounts& mounts;
  std::wstring packageDirectory;
  HudScreen& hudScreen;  // the UI resources, styles, substitutes and images
  const ContentTable* contentTable =
      nullptr;             // UI documents by path (null: reconstructions only)
  std::wstring decrypted;  // the user's decrypted folder (--decrypted)
};

// Runs the sequence; false when the window was closed (or an automated capture
// finished).
bool RunBootFlow(BootContext& context, const BootOptions& options,
                 BootSetup& setup);

}  // namespace rage9re

#endif  // RAGE9RE_GAME_BOOT_FLOW_H_

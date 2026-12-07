// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The world view after the content boot: the level heightmap, the sea and the
// sky, lit from the level's timecycle (TIME.XML keyframes, WEATHER.XML weather
// types, W_*.XML values), with a free camera.
//
// The session is run by the core flow (CoreFlow.h): clock, weather cycle, story
// progress, pause menu, mission list and intros, saving. The free camera stands
// in for the player. Controller: left stick moves, right stick looks, RT/LT
// rise/sink, hold A to move faster, LB/RB change the weather, D-pad left/right
// changes the hour, Y mission intro, View mission list, Menu pauses. Keyboard:
// W A S D move, arrow keys look, E/Q rise/sink, Shift faster, [ and ] change
// the weather (C returns to the cycle), - and + change the hour, Enter mission
// intro, M mission list, K completes the current mission (debug), F5/F9
// save/load, F1 help, F12 screenshot, Esc pause (Q quits from the pause menu).
#ifndef RAGE9RE_GAME_WORLD_VIEW_H_
#define RAGE9RE_GAME_WORLD_VIEW_H_
#include "rage9re/game/window.h"
#include "rage9re/rage/content.h"

namespace rage9re {

struct WorldOptions {
  bool validation =
      false;            // enable the Khronos validation layer when installed
  bool verify = false;  // draw, check the rendered pixels, exit
  int frames = 0;       // leave after this many frames (0: run until closed)
  std::wstring capturePath;  // save the last frame as a BMP
  bool haveStart = false;
  float start[5]{};  // x, y, z, yaw, pitch
  float hour = -1;   // start hour; -1 keeps the saved or new-game time
  std::string
      weather;  // start weather override; empty follows the WEATHER.XML cycle
  bool newGame = false;   // ignore the saved progress
  double clockScale = 1;  // game clock speed multiplier
  bool traceCommands = false;
  bool completeAtStart = false;  // --debug-complete
  bool debugFeeds = false;  // --debug-hud-feeds: wanted level, mission name and
                            // a subtitle at start
  bool debugModels = false;  // --debug-models: test boxes in front of the start
                             // position (model renderer check)
  bool worldModels = true;  // the package's placed drawables (--no-world-models
                            // turns them off)
  bool settle = false;  // --settle: frames count only once world streaming is
                        // idle (captures)
  bool terrain =
      true;  // --no-terrain hides the coarse heightmap terrain (F4 toggles it)
  bool bootFlow = false;   // the boot sequence before the session (BootFlow.h)
  bool bootSetup = false;  // --setup: run the first-boot setup screens again
  std::string bootScreen;  // --boot-screen <name>: capture one boot screen
  bool bootAuto =
      false;  // --boot-auto: boot screens continue by themselves (testing)
  bool uiTrace = false;  // --ui-trace: log the layout of data screens
  std::string
      bootInput;  // --boot-input: scripted keys for the boot screens (tests)
  bool bootSettings =
      false;  // --settings: open the settings menu during the boot
  std::wstring
      packageDirectory;  // the package folder (splash image, binkplay.exe)
  std::wstring
      decrypted;  // --decrypted: the user's decrypted documents (the boot flow)
};

// Returns the process exit code.
int RunWorld(Window& window, Content& content, const Mounts& mounts,
             const WorldOptions& options);

void SaveBmp(const std::wstring& path, u32 width, u32 height,
             const std::vector<u8>& bgra);

}  // namespace rage9re

#endif  // RAGE9RE_GAME_WORLD_VIEW_H_

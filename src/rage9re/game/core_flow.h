// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The core flow: an engine stand-in for the encrypted core script (script.rpf,
// nested archive 0x1000, 00002010.rsc, mounted by core_script_basic). It does
// the session-level work such a script does, from the package's own data and
// only through ScriptCommands:
//   session start (fade out, load progress or start a new game, spawn, fade
//   in), story mode (GROUP_GAMEMODE_STORY000 is applied by the content boot),
//   the game clock and the WEATHER.XML weather cycle, story progress over the
//   CMissions list, the pause menu, the mission list and mission intros
//   (chapter, title and synopsis from the text bank), and saving.
// It authors no mission gameplay: the mission programs are in the encrypted
// story000_script.rpf.
#ifndef RAGE9RE_GAME_CORE_FLOW_H_
#define RAGE9RE_GAME_CORE_FLOW_H_
#include "rage9re/game/gfx_player.h"
#include "rage9re/game/hud.h"
#include "rage9re/game/script_commands.h"
#include "rage9re/game/story_progress.h"
#include "rage9re/game/window.h"
#include "rage9re/rage/content.h"

namespace rage9re {

struct CoreFlowOptions {
  bool newGame = false;
  bool instant =
      false;  // automation (--verify, --frames): no fade or banner timing
  bool haveStart = false;
  float start[5]{};     // x, y, z, yaw, pitch
  float hour = -1;      // a start hour that overrides the save
  std::string weather;  // a weather that overrides the cycle
  bool completeAtStart =
      false;  // test: complete the current mission at once (not saved)
  bool debugFeeds =
      false;  // test: wanted level 3 and the current mission's name at start
};

class CoreFlow {
 public:
  CoreFlow(Content& content, const MissionList& missions,
           ScriptCommands& commands, GameState& state, StoryProgress& progress,
           const CoreFlowOptions& options);

  void start();
  // Handles this frame's input and advances the session; false once the player
  // quits.
  bool update(double seconds, Window& window, const Pad& pad);
  bool cameraInput() const { return overlay == Overlay::None; }
  // The flow's own debug screens (pause, mission list, intro, controls, F3
  // corner) and the fade. The game HUD itself is the package's MV_HUD view
  // (HudScreen).
  void draw(Hud& hud) const;
  // True once after a mission was completed (the HUD plays the stinger).
  bool takeMissionComplete() {
    bool done = missionCompleted;
    missionCompleted = false;
    return done;
  }

 private:
  enum class Overlay { None, Pause, Missions, Intro, Help };

  void showCurrentMission();
  Progress snapshot() const;
  void saveProgress();
  void loadProgress();
  void completeCurrent();
  void logWeather();
  std::string chapterText(const Mission& mission) const;

  Content& content;
  const MissionList& missions;
  ScriptCommands& commands;
  GameState& state;
  StoryProgress& storage;
  CoreFlowOptions options;
  Progress progress;
  std::vector<const Mission*>
      story;  // missions without variants, in list order
  Overlay overlay = Overlay::None, introReturn = Overlay::None;
  int selection = 0;
  const Mission* intro = nullptr;
  int shownWeatherA = -1, shownWeatherB = -1;
  bool debugCorner = false;
  bool missionCompleted = false;
};

}  // namespace rage9re

#endif  // RAGE9RE_GAME_CORE_FLOW_H_

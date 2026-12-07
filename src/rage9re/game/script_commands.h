// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// Script commands with RAGE native names. The core flow (the stand-in for the
// encrypted core script, script.rpf 0x2010) drives the session only through
// these; a script VM can bind the same commands if decrypted programs are ever
// supplied. --trace-commands logs every call.
//
// Headings follow RAGE: degrees, 0 = north (+y), increasing counter-clockwise
// (90 = west).
#ifndef RAGE9RE_GAME_SCRIPT_COMMANDS_H_
#define RAGE9RE_GAME_SCRIPT_COMMANDS_H_
#include "rage9re/game/game_state.h"
#include "rage9re/rage/text_bank.h"

namespace rage9re {

class ScriptCommands {
 public:
  ScriptCommands(GameState& state, const WeatherData& weather,
                 const TextBank& text, bool trace);

  // CLOCK
  void SET_CLOCK_TIME(int hours, int minutes, int seconds);
  void ADVANCE_CLOCK_TIME_TO(int hours, int minutes, int seconds);
  void PAUSE_CLOCK(bool paused);
  int GET_CLOCK_HOURS() const;
  int GET_CLOCK_MINUTES() const;
  // MISC (weather)
  void SET_WEATHER_TYPE_NOW(const std::string& name);
  void SET_WEATHER_TYPE_OVERTIME_PERSIST(const std::string& name,
                                         float seconds);
  void CLEAR_OVERRIDE_WEATHER();
  u32 GET_PREV_WEATHER_TYPE_HASH_NAME() const;
  u32 GET_NEXT_WEATHER_TYPE_HASH_NAME() const;
  // PLAYER / ENTITY
  int PLAYER_PED_ID() const { return 1; }
  void SET_ENTITY_COORDS(int entity, float x, float y, float z);
  void SET_ENTITY_HEADING(int entity, float heading);
  float GET_ENTITY_HEADING(int entity) const;
  // CAM
  void DO_SCREEN_FADE_OUT(int milliseconds);
  void DO_SCREEN_FADE_IN(int milliseconds);
  bool IS_SCREEN_FADED_OUT() const;
  bool IS_SCREEN_FADED_IN() const;
  // HUD: a text label from the game text bank, or literal text when no label
  // matches.
  void PRINT_HELP(const std::string& labelOrText, int milliseconds);
  // A subtitle line (the game's BEGIN_TEXT_COMMAND_PRINT /
  // END_TEXT_COMMAND_PRINT pair).
  void PRINT(const std::string& labelOrText, int milliseconds);
  // The mission name feed (FeedsRoot.MissionFeed). The v9 native's name is not
  // known; this is the engine's name for the call a mission script makes when
  // it starts.
  void UI_FEED_POST_MISSION_NAME(const std::string& labelOrText,
                                 int milliseconds);
  // PLAYER (wanted level 0..5, ScriptDatastoreRoot.wantedInfo)
  void SET_PLAYER_WANTED_LEVEL(int player, int level, bool delayed);
  int GET_PLAYER_WANTED_LEVEL(int /*player*/) const { return wantedLevel; }
  // Counts down the HUD messages; called once per frame while the game runs.
  void ADVANCE_HUD_TIMERS(double seconds);

  // The HUD messages being shown and the time they have left.
  std::string helpText, subtitleText, missionNameText;
  double helpSeconds = 0, subtitleSeconds = 0, missionNameSeconds = 0;
  int wantedLevel = 0;
  const WeatherData& weatherData() const { return weather; }

 private:
  void trace(const std::string& call) const;

  GameState& state;
  const WeatherData& weather;
  const TextBank& text;
  bool tracing;
};

}  // namespace rage9re

#endif  // RAGE9RE_GAME_SCRIPT_COMMANDS_H_

// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/game/script_commands.h"

#include <cmath>

namespace rage9re {

namespace {
const float Pi = 3.14159265358979f;
}

ScriptCommands::ScriptCommands(GameState& state, const WeatherData& weather,
                               const TextBank& text, bool trace)
    : state(state), weather(weather), text(text), tracing(trace) {}

void ScriptCommands::trace(const std::string& call) const {
  if (tracing)
    Log("[cmd %02d:%02d] %s", state.clock.hours(), state.clock.minute(),
        call.c_str());
}

void ScriptCommands::SET_CLOCK_TIME(int hours, int minutes, int seconds) {
  trace(Format("SET_CLOCK_TIME(%d, %d, %d)", hours, minutes, seconds));
  state.clock.set(hours, minutes, seconds);
}

void ScriptCommands::ADVANCE_CLOCK_TIME_TO(int hours, int minutes,
                                           int seconds) {
  trace(Format("ADVANCE_CLOCK_TIME_TO(%d, %d, %d)", hours, minutes, seconds));
  double before = state.clock.minutes;
  state.clock.set(hours, minutes, seconds);
  double advanced = state.clock.minutes - before;
  if (advanced < 0) advanced += 1440;
  state.weather.advance(advanced);  // the weather moves on with the clock
}

void ScriptCommands::PAUSE_CLOCK(bool paused) {
  trace(Format("PAUSE_CLOCK(%s)", paused ? "TRUE" : "FALSE"));
  state.clock.paused = paused;
}

int ScriptCommands::GET_CLOCK_HOURS() const { return state.clock.hours(); }
int ScriptCommands::GET_CLOCK_MINUTES() const { return state.clock.minute(); }

void ScriptCommands::SET_WEATHER_TYPE_NOW(const std::string& name) {
  trace("SET_WEATHER_TYPE_NOW(\"" + name + "\")");
  int type = weather.typeIndex(name);
  if (type < 0)
    throw Error("SET_WEATHER_TYPE_NOW: WEATHER.XML has no weather " + name);
  state.weather.setNow(type);
}

void ScriptCommands::SET_WEATHER_TYPE_OVERTIME_PERSIST(const std::string& name,
                                                       float seconds) {
  trace(Format("SET_WEATHER_TYPE_OVERTIME_PERSIST(\"%s\", %.1f)", name.c_str(),
               seconds));
  int type = weather.typeIndex(name);
  if (type < 0)
    throw Error(
        "SET_WEATHER_TYPE_OVERTIME_PERSIST: WEATHER.XML has no weather " +
        name);
  // Real seconds become game minutes at the clock's rate.
  state.weather.setOverTime(
      type, seconds * 1000.0 / state.clock.msPerMinute * state.clock.scale);
}

void ScriptCommands::CLEAR_OVERRIDE_WEATHER() {
  trace("CLEAR_OVERRIDE_WEATHER()");
  state.weather.clearOverride();
}

u32 ScriptCommands::GET_PREV_WEATHER_TYPE_HASH_NAME() const {
  return Joaat(weather.types[state.weather.current()].name.c_str());
}
u32 ScriptCommands::GET_NEXT_WEATHER_TYPE_HASH_NAME() const {
  return Joaat(weather.types[state.weather.next()].name.c_str());
}

void ScriptCommands::SET_ENTITY_COORDS(int entity, float x, float y, float z) {
  trace(Format("SET_ENTITY_COORDS(%d, %.1f, %.1f, %.1f)", entity, x, y, z));
  if (entity != PLAYER_PED_ID()) return;
  state.player.x = x;
  state.player.y = y;
  state.player.z = z;
}

void ScriptCommands::SET_ENTITY_HEADING(int entity, float heading) {
  trace(Format("SET_ENTITY_HEADING(%d, %.1f)", entity, heading));
  if (entity == PLAYER_PED_ID()) state.player.yaw = -heading * Pi / 180;
}

float ScriptCommands::GET_ENTITY_HEADING(int entity) const {
  if (entity != PLAYER_PED_ID()) return 0;
  float heading = std::fmod(-state.player.yaw * 180 / Pi, 360.0f);
  return heading < 0 ? heading + 360 : heading;
}

void ScriptCommands::DO_SCREEN_FADE_OUT(int milliseconds) {
  trace(Format("DO_SCREEN_FADE_OUT(%d)", milliseconds));
  state.fade.out(milliseconds);
}

void ScriptCommands::DO_SCREEN_FADE_IN(int milliseconds) {
  trace(Format("DO_SCREEN_FADE_IN(%d)", milliseconds));
  state.fade.in(milliseconds);
}

bool ScriptCommands::IS_SCREEN_FADED_OUT() const {
  return state.fade.alpha >= 1;
}
bool ScriptCommands::IS_SCREEN_FADED_IN() const {
  return state.fade.alpha <= 0;
}

void ScriptCommands::PRINT_HELP(const std::string& labelOrText,
                                int milliseconds) {
  trace("PRINT_HELP(\"" + labelOrText + Format("\", %d)", milliseconds));
  std::string label = text.find(labelOrText);
  helpText = label.empty() ? labelOrText : label;
  helpSeconds = milliseconds / 1000.0;
}

void ScriptCommands::PRINT(const std::string& labelOrText, int milliseconds) {
  trace("PRINT(\"" + labelOrText + Format("\", %d)", milliseconds));
  std::string label = text.find(labelOrText);
  subtitleText = label.empty() ? labelOrText : label;
  subtitleSeconds = milliseconds / 1000.0;
}

void ScriptCommands::UI_FEED_POST_MISSION_NAME(const std::string& labelOrText,
                                               int milliseconds) {
  trace("UI_FEED_POST_MISSION_NAME(\"" + labelOrText +
        Format("\", %d)", milliseconds));
  std::string label = text.find(labelOrText);
  missionNameText = label.empty() ? labelOrText : label;
  missionNameSeconds = milliseconds / 1000.0;
}

void ScriptCommands::SET_PLAYER_WANTED_LEVEL(int player, int level,
                                             bool delayed) {
  trace(Format("SET_PLAYER_WANTED_LEVEL(%d, %d, %s)", player, level,
               delayed ? "TRUE" : "FALSE"));
  wantedLevel = std::max(0, std::min(5, level));
}

void ScriptCommands::ADVANCE_HUD_TIMERS(double seconds) {
  helpSeconds = std::max(0.0, helpSeconds - seconds);
  subtitleSeconds = std::max(0.0, subtitleSeconds - seconds);
  missionNameSeconds = std::max(0.0, missionNameSeconds - seconds);
}

}  // namespace rage9re

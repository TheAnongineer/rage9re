// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// Session state that the core script would own: the game clock, the weather
// cycle, the player and the screen fade. Rates that are not in readable package
// data are engine defaults: 2,000 ms per game minute (RAGE v7), each
// WeatherCycles entry lasting TimeMult x 120 game minutes, and a 30-minute
// blend into the next entry.
#ifndef RAGE9RE_GAME_GAME_STATE_H_
#define RAGE9RE_GAME_GAME_STATE_H_
#include "rage9re/rage/world_data.h"

namespace rage9re {

struct GameClock {
  double minutes = 11 * 60;  // since midnight
  double msPerMinute = 2000;
  double scale = 1;  // --clock-scale
  bool paused = false;

  void advance(double seconds);
  void set(int hours, int minutes, int seconds);
  float hour() const { return float(minutes / 60.0); }
  int hours() const { return int(minutes / 60) % 24; }
  int minute() const { return int(minutes) % 60; }
};

class WeatherState {
 public:
  double minutesPerUnit = 120;  // game minutes per TimeMult unit
  double blendMinutes = 30;

  void init(const WeatherData& data);
  void advance(double gameMinutes);
  // The weather on screen: a pair of types and the blend between them (0 =
  // first only).
  int current() const;
  int next() const;
  float blend() const;
  void setNow(int type);
  void setOverTime(int type, double gameMinutes);
  void clearOverride();
  bool overridden() const { return override_; }
  // Restores a saved cycle position (clamped to the cycle) and ends any
  // override.
  void setPosition(int entry, double elapsed);
  // Cycle position, for saving.
  int entry = 0;
  double elapsed = 0;

 private:
  std::vector<int> types;       // per cycle entry
  std::vector<double> lengths;  // game minutes per cycle entry
  bool override_ = false;
  int from = 0, to = 0;
  double transition = 0, transitionElapsed = 0;
};

struct PlayerState {
  float x = -4200, y = -6800,
        z = 700;  // the free camera stands in for the player ped
  float yaw = 0.55f,
        pitch = -0.14f;  // radians; yaw 0 faces +y, positive turns east
};

struct ScreenFade {
  float alpha = 0, target = 0, rate = 0;  // alpha 1 = black
  void out(int milliseconds);
  void in(int milliseconds);
  void update(double seconds);
};

struct GameState {
  GameClock clock;
  WeatherState weather;
  PlayerState player;
  ScreenFade fade;
};

}  // namespace rage9re

#endif  // RAGE9RE_GAME_GAME_STATE_H_

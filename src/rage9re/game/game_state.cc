// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/game/game_state.h"

#include <cmath>

namespace rage9re {

void GameClock::advance(double seconds) {
  if (paused) return;
  minutes = std::fmod(minutes + seconds * 1000.0 / msPerMinute * scale, 1440.0);
  if (minutes < 0) minutes += 1440;
}

void GameClock::set(int h, int m, int s) {
  minutes = std::fmod(((h % 24 + 24) % 24) * 60.0 + m + s / 60.0, 1440.0);
}

void WeatherState::init(const WeatherData& data) {
  types.clear();
  lengths.clear();
  for (const WeatherCycleEntry& item : data.cycle) {
    int type = data.typeIndex(item.name);
    if (type < 0) continue;
    types.push_back(type);
    lengths.push_back(std::max(1.0, item.timeMult * minutesPerUnit));
  }
  if (types.empty()) {  // no cycle: hold the first weather
    types.push_back(0);
    lengths.push_back(1e9);
  }
  entry = 0;
  elapsed = 0;
}

void WeatherState::advance(double gameMinutes) {
  if (override_) {
    transitionElapsed = std::min(transition, transitionElapsed + gameMinutes);
    if (transitionElapsed >= transition) from = to;
    return;
  }
  elapsed += gameMinutes;
  for (int guard = 0; elapsed >= lengths[entry] && guard < 1000; ++guard) {
    elapsed -= lengths[entry];
    entry = (entry + 1) % int(types.size());
  }
}

int WeatherState::current() const { return override_ ? from : types[entry]; }

int WeatherState::next() const {
  return override_ ? to : types[(entry + 1) % types.size()];
}

float WeatherState::blend() const {
  if (override_)
    return transition > 0 && from != to ? float(transitionElapsed / transition)
                                        : 0.0f;
  double window = std::min(blendMinutes, lengths[entry]);
  double into = elapsed - (lengths[entry] - window);
  return into <= 0 || current() == next() ? 0.0f
                                          : float(std::min(1.0, into / window));
}

void WeatherState::setNow(int type) {
  override_ = true;
  from = to = type;
  transition = transitionElapsed = 0;
}

void WeatherState::setOverTime(int type, double gameMinutes) {
  int shown = blend() >= 0.5f ? next() : current();
  override_ = true;
  from = shown;
  to = type;
  transition = std::max(0.0, gameMinutes);
  transitionElapsed = 0;
  if (transition == 0) from = to;
}

void WeatherState::clearOverride() { override_ = false; }

void WeatherState::setPosition(int position, double minutes) {
  override_ = false;
  entry = (position >= 0 && position < int(types.size())) ? position : 0;
  elapsed = std::max(0.0, std::min(minutes, lengths[entry]));
}

void ScreenFade::out(int milliseconds) {
  target = 1;
  if (milliseconds <= 0) alpha = 1;
  rate = milliseconds > 0 ? 1000.0f / milliseconds : 0;
}

void ScreenFade::in(int milliseconds) {
  target = 0;
  if (milliseconds <= 0) alpha = 0;
  rate = milliseconds > 0 ? 1000.0f / milliseconds : 0;
}

void ScreenFade::update(double seconds) {
  if (alpha < target)
    alpha = std::min(target, alpha + rate * float(seconds));
  else if (alpha > target)
    alpha = std::max(target, alpha - rate * float(seconds));
}

}  // namespace rage9re

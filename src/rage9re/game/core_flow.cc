// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/game/core_flow.h"

#include <cmath>
#include <xinput.h>

namespace rage9re {

namespace {
const float Pi = 3.14159265358979f;
const u32 White = Rgba(255, 255, 255), Grey = Rgba(170, 170, 170),
          Gold = Rgba(240, 196, 76);

u32 WithAlpha(u32 color, float alpha) {
  u32 a = u32(std::max(0.0f, std::min(1.0f, alpha)) * float(color >> 24));
  return (color & 0x00FFFFFF) | a << 24;
}

// Text over the world gets a soft drop shadow so it reads against a bright sky.
void Shadowed(Hud& hud, Face face, float size, float x, float top, u32 color,
              const std::string& text, Align align) {
  float offset = std::max(1.5f, size / 28);
  hud.text(face, size, x + offset, top + offset,
           WithAlpha(Rgba(0, 0, 0, 150), float(color >> 24) / 255), text,
           align);
  hud.text(face, size, x, top, color, text, align);
}
}  // namespace

CoreFlow::CoreFlow(Content& content, const MissionList& missions,
                   ScriptCommands& commands, GameState& state,
                   StoryProgress& progress, const CoreFlowOptions& options)
    : content(content),
      missions(missions),
      commands(commands),
      state(state),
      storage(progress),
      options(options) {
  for (const Mission& mission : missions.missions)
    if (mission.variantOf.empty()) story.push_back(&mission);
}

std::string CoreFlow::chapterText(const Mission& mission) const {
  return mission.chapter ? Format("CHAPTER %d", mission.chapter)
                         : std::string("STORY");
}

void CoreFlow::start() {
  // Session start: black screen, then the saved session or a new game.
  commands.DO_SCREEN_FADE_OUT(0);
  bool loaded = !options.newGame && storage.load(progress);
  if (loaded) {
    state.clock.minutes = progress.clockMinutes;
    state.weather.setPosition(progress.weatherEntry, progress.weatherElapsed);
  } else {
    progress = Progress();
    commands.SET_CLOCK_TIME(11, 0, 0);
  }
  if (options.hour >= 0)
    commands.SET_CLOCK_TIME(int(options.hour),
                            int((options.hour - int(options.hour)) * 60), 0);
  if (!options.weather.empty()) commands.SET_WEATHER_TYPE_NOW(options.weather);

  PlayerState spawn = loaded ? progress.player : PlayerState();
  if (options.haveStart) {
    spawn.x = options.start[0];
    spawn.y = options.start[1];
    spawn.z = options.start[2];
    spawn.yaw = options.start[3];
    spawn.pitch = options.start[4];
  }
  int player = commands.PLAYER_PED_ID();
  commands.SET_ENTITY_COORDS(player, spawn.x, spawn.y, spawn.z);
  commands.SET_ENTITY_HEADING(player, -spawn.yaw * 180 / Pi);
  state.player.pitch = spawn.pitch;
  commands.DO_SCREEN_FADE_IN(options.instant ? 0 : 1500);

  const Mission* current = storage.current(progress);
  Log("Core flow (stand-in for the core script in script.rpf): story mode; %zu "
      "mission list entries (%d missions, %zu variants); "
      "%s; %d complete; current %s.",
      missions.missions.size(), storage.storyCount(),
      missions.missions.size() - size_t(storage.storyCount()),
      loaded ? ("progress from " + Narrow(storage.path())).c_str() : "new game",
      storage.completedCount(progress),
      current ? (current->id + " \"" + current->title + "\"").c_str()
              : "none (story complete)");
  logWeather();
  // The stand-in's own hint, through the game's help feed.
  if (current)
    commands.PRINT_HELP(
        "Press ~b~Enter~b~ to view the mission intro and ~b~M~b~ for the "
        "mission list.",
        7000);
  if (options.completeAtStart) completeCurrent();
  if (options.debugFeeds) {
    commands.SET_PLAYER_WANTED_LEVEL(commands.PLAYER_PED_ID(), 3, false);
    if (current) commands.UI_FEED_POST_MISSION_NAME(current->id, 6000);
  }
}

void CoreFlow::showCurrentMission() {
  const Mission* current = storage.current(progress);
  if (current)
    commands.PRINT_HELP("Current mission: " + current->title +
                            ". Enter shows its intro, M the mission list.",
                        7000);
  else
    commands.PRINT_HELP("Every mission in the list is complete.", 7000);
}

Progress CoreFlow::snapshot() const {
  Progress saved = progress;
  saved.clockMinutes = state.clock.minutes;
  saved.weatherEntry = state.weather.entry;
  saved.weatherElapsed = state.weather.elapsed;
  saved.player = state.player;
  return saved;
}

void CoreFlow::saveProgress() {
  progress = snapshot();
  storage.save(progress);
  Log("Progress saved to %s (%d of %d missions complete).",
      Narrow(storage.path()).c_str(), storage.completedCount(progress),
      storage.storyCount());
  commands.PRINT_HELP("Progress saved.", 3000);
}

void CoreFlow::loadProgress() {
  Progress loaded;
  if (!storage.load(loaded)) {
    commands.PRINT_HELP("No saved progress yet.", 3000);
    return;
  }
  progress = loaded;
  state.clock.minutes = progress.clockMinutes;
  state.weather.setPosition(progress.weatherEntry, progress.weatherElapsed);
  int player = commands.PLAYER_PED_ID();
  commands.SET_ENTITY_COORDS(player, progress.player.x, progress.player.y,
                             progress.player.z);
  commands.SET_ENTITY_HEADING(player, -progress.player.yaw * 180 / Pi);
  state.player.pitch = progress.player.pitch;
  Log("Progress loaded (%d of %d missions complete).",
      storage.completedCount(progress), storage.storyCount());
  commands.PRINT_HELP("Progress loaded.", 3000);
  showCurrentMission();
}

void CoreFlow::completeCurrent() {
  const Mission* current = storage.current(progress);
  if (!current) return;
  progress.completed.insert(current->id);
  Log("Mission %s \"%s\" marked complete (debug).", current->id.c_str(),
      current->title.c_str());
  missionCompleted = true;
}

void CoreFlow::logWeather() {
  int a = state.weather.current(),
      b = state.weather.blend() > 0 ? state.weather.next() : a;
  if (a == shownWeatherA && b == shownWeatherB) return;
  shownWeatherA = a;
  shownWeatherB = b;
  const auto& types = content.weather.types;
  if (a == b)
    Log("Weather %02d:%02d: %s%s", state.clock.hours(), state.clock.minute(),
        types[a].name.c_str(), state.weather.overridden() ? " (override)" : "");
  else
    Log("Weather %02d:%02d: %s turning to %s", state.clock.hours(),
        state.clock.minute(), types[a].name.c_str(), types[b].name.c_str());
}

bool CoreFlow::update(double seconds, Window& window, const Pad& pad) {
  // Read every key this flow uses, so a press never lingers into another
  // screen.
  bool escape = window.takePressed(VK_ESCAPE),
       enter = window.takePressed(VK_RETURN), list = window.takePressed('M');
  bool complete = window.takePressed('K'), quit = window.takePressed('Q'),
       help = window.takePressed(VK_F1);
  bool save = window.takePressed(VK_F5), load = window.takePressed(VK_F9),
       up = window.takePressed(VK_UP), down = window.takePressed(VK_DOWN);
  bool pageUp = window.takePressed(VK_PRIOR),
       pageDown = window.takePressed(VK_NEXT);
  if (window.takePressed(VK_F3)) debugCorner = !debugCorner;
  // Debug: exercise the HUD feeds through the commands a script would use.
  bool wanted = window.takePressed(VK_F6),
       missionName = window.takePressed(VK_F7);
  u16 pressed = pad.connected ? pad.pressed : 0;
  bool padStart = (pressed & XINPUT_GAMEPAD_START) != 0,
       padBack = (pressed & XINPUT_GAMEPAD_BACK) != 0;
  bool padA = (pressed & XINPUT_GAMEPAD_A) != 0,
       padB = (pressed & XINPUT_GAMEPAD_B) != 0,
       padY = (pressed & XINPUT_GAMEPAD_Y) != 0;
  up |= (pressed & XINPUT_GAMEPAD_DPAD_UP) != 0;
  down |= (pressed & XINPUT_GAMEPAD_DPAD_DOWN) != 0;

  switch (overlay) {
    case Overlay::None:
      if (escape || padStart)
        overlay = Overlay::Pause;
      else if (list || padBack) {
        overlay = Overlay::Missions;
        const Mission* current = storage.current(progress);
        selection = 0;
        for (size_t i = 0; i < story.size(); ++i)
          if (story[i] == current) selection = int(i);
      } else if (enter || padY) {
        intro = storage.current(progress);
        if (intro) {
          overlay = Overlay::Intro;
          introReturn = Overlay::None;
        }
      } else if (help)
        overlay = Overlay::Help;
      if (complete) completeCurrent();
      if (wanted)
        commands.SET_PLAYER_WANTED_LEVEL(
            commands.PLAYER_PED_ID(),
            (commands.GET_PLAYER_WANTED_LEVEL(commands.PLAYER_PED_ID()) + 1) %
                6,
            false);
      if (missionName) {
        if (const Mission* current = storage.current(progress))
          commands.UI_FEED_POST_MISSION_NAME(current->id, 6000);
      }
      if (save) saveProgress();
      if (load) loadProgress();
      break;
    case Overlay::Pause:
      if (quit) return false;
      if (escape || enter || padStart || padB) overlay = Overlay::None;
      break;
    case Overlay::Missions:
      if (up) --selection;
      if (down) ++selection;
      if (pageUp) selection -= 10;
      if (pageDown) selection += 10;
      selection = std::max(0, std::min(int(story.size()) - 1, selection));
      if (enter || padA) {
        intro = story[size_t(selection)];
        overlay = Overlay::Intro;
        introReturn = Overlay::Missions;
      } else if (escape || list || padB || padBack) {
        overlay = Overlay::None;
      }
      break;
    case Overlay::Intro:
      if (complete && intro == storage.current(progress)) {
        completeCurrent();
        overlay = introReturn;
      } else if (escape || enter || padA || padB) {
        overlay = introReturn;
      }
      break;
    case Overlay::Help:
      if (help || escape || padB) overlay = Overlay::None;
      break;
  }

  // The world stands still while the game is paused.
  if (overlay != Overlay::Pause) {
    double before = state.clock.minutes;
    state.clock.advance(seconds);
    double advanced = state.clock.minutes - before;
    if (advanced < 0) advanced += 1440;
    state.weather.advance(advanced);
    logWeather();
    commands.ADVANCE_HUD_TIMERS(seconds);
  }
  state.fade.update(seconds);
  return true;
}

void CoreFlow::draw(Hud& hud) const {
  const float W = hud.width(), H = hud.height();
  if (state.fade.alpha > 0)
    hud.rect(0, 0, W, H, Rgba(0, 0, 0, u8(state.fade.alpha * 255)));

  // Clock and weather, top right.
  const auto& types = content.weather.types;
  std::string weather = types[state.weather.current()].name;
  float blend = state.weather.blend();
  if (blend > 0)
    weather += Format(" to %s %d%%", types[state.weather.next()].name.c_str(),
                      int(blend * 100));
  if (debugCorner) {
    Shadowed(hud, Face::Bold, 40, W - 48, 30, White,
             Format("%02d:%02d", state.clock.hours(), state.clock.minute()),
             Align::Right);
    Shadowed(hud, Face::Body, 26, W - 48, 80, Rgba(235, 235, 235), weather,
             Align::Right);
  }

  const Mission* current = storage.current(progress);
  switch (overlay) {
    case Overlay::None:
      break;
    case Overlay::Pause: {
      hud.rect(0, 0, W, H, Rgba(0, 0, 0, 170));
      hud.text(Face::Title, 120, W / 2, 250, White, "PAUSED", Align::Center);
      hud.text(Face::Body, 32, W / 2, 420, White,
               Format("Story progress: %d of %d missions",
                      storage.completedCount(progress), storage.storyCount()),
               Align::Center);
      hud.text(Face::Body, 32, W / 2, 470, White,
               current ? "Current mission: " + chapterText(*current) +
                             " \xC2\xB7 " + current->title
                       : std::string("Story complete"),
               Align::Center);
      hud.text(Face::Body, 32, W / 2, 520, Grey,
               Format("Game time %02d:%02d \xC2\xB7 ", state.clock.hours(),
                      state.clock.minute()) +
                   weather,
               Align::Center);
      hud.text(Face::Bold, 30, W / 2, 640, Gold, "Esc  Resume          Q  Quit",
               Align::Center);
      break;
    }
    case Overlay::Missions: {
      hud.rect(0, 0, W, H, Rgba(0, 0, 0, 200));
      hud.text(Face::Title, 72, 80, 40, White, "MISSIONS");
      hud.text(Face::Body, 26, 82, 128, Grey,
               Format("%d of %d complete", storage.completedCount(progress),
                      storage.storyCount()));
      const int rows = 17;
      int first =
          std::max(0, std::min(selection - rows / 2, int(story.size()) - rows));
      for (int row = 0; row < rows && first + row < int(story.size()); ++row) {
        const Mission& mission = *story[size_t(first + row)];
        float y = 190 + row * 46.0f;
        bool selected = first + row == selection,
             done = progress.completed.count(mission.id) != 0;
        if (selected) hud.rect(70, y - 4, 820, 44, Rgba(255, 255, 255, 40));
        u32 color = done ? Grey : &mission == current ? Gold : White;
        hud.text(Face::Body, 26, 82, y + 4, Grey,
                 mission.chapter ? Format("Ch %d", mission.chapter) : "-");
        hud.text(Face::Bold, 30, 170, y, color, mission.title);
        if (done)
          hud.text(Face::Body, 24, 880, y + 6, Grey, "Complete", Align::Right);
        else if (&mission == current)
          hud.text(Face::Body, 24, 880, y + 6, Gold, "Current", Align::Right);
      }
      const Mission& chosen = *story[size_t(selection)];
      float x = 960, width = W - 80 - x;
      hud.text(Face::Bold, 30, x, 190, Gold, chapterText(chosen));
      hud.text(Face::Title, 64, x, 230, White, chosen.title);
      float line = hud.lineHeight(Face::Body, 30), y = 330;
      for (const std::string& text :
           hud.wrap(Face::Body, 30, chosen.description, width)) {
        hud.text(Face::Body, 30, x, y, White, text);
        y += line;
      }
      hud.text(Face::Body, 24, x, y + 20, Grey, chosen.id);
      hud.text(Face::Bold, 26, 80, H - 70, Gold,
               "Up/Down  Select        Enter  Intro        Esc  Close");
      break;
    }
    case Overlay::Intro: {
      if (!intro) break;
      hud.rect(0, 0, W, H, Rgba(0, 0, 0, 190));
      float panel = std::min(1240.0f, W - 120), x = (W - panel) / 2;
      hud.text(Face::Bold, 36, W / 2, 200, Gold, chapterText(*intro),
               Align::Center);
      hud.text(Face::Title, 110, W / 2, 245, White, intro->title,
               Align::Center);
      float line = hud.lineHeight(Face::Body, 36), y = 400;
      for (const std::string& text :
           hud.wrap(Face::Body, 36, intro->description, panel)) {
        hud.text(Face::Body, 36, W / 2, y, White, text, Align::Center);
        y += line;
      }
      y += 40;
      for (const std::string& text :
           hud.wrap(Face::Body, 24,
                    "The mission's own script is in the encrypted "
                    "story000_script.rpf. This intro is built from the "
                    "package's mission list and text bank.",
                    panel)) {
        hud.text(Face::Body, 24, W / 2, y, Grey, text, Align::Center);
        y += hud.lineHeight(Face::Body, 24);
      }
      (void)x;
      hud.text(Face::Bold, 28, W / 2, H - 110, Gold,
               intro == current ? "Esc  Back          K  Mark complete (debug)"
                                : "Esc  Back",
               Align::Center);
      break;
    }
    case Overlay::Help: {
      hud.rect(0, 0, W, H, Rgba(0, 0, 0, 190));
      hud.text(Face::Title, 80, 120, 80, White, "CONTROLS");
      const char* lines[] = {
          "W A S D  Move          Arrow keys  Look          E / Q  Up / down   "
          "       Shift  Faster",
          "- / +  Change the hour          [ / ]  Change the weather          "
          "C  Back to the weather cycle",
          "Enter  Mission intro          M  Mission list          K  Mark the "
          "current mission complete (debug)",
          "F5  Save          F9  Load          F12  Screenshot          Esc  "
          "Pause",
          "Debug HUD feeds: F6  Wanted level          F7  Mission name         "
          " F8  A subtitle line from the package",
          "Controller: left stick move, right stick look, triggers up/down, A "
          "faster, LB/RB weather,",
          "D-pad left/right hour, Y mission intro, View mission list, Menu "
          "pause.",
      };
      for (size_t i = 0; i < sizeof lines / sizeof lines[0]; ++i)
        hud.text(Face::Body, 30, 122, 220 + 56.0f * i, White, lines[i]);
      hud.text(Face::Bold, 26, 120, H - 80, Gold, "F1  Close");
      break;
    }
  }
}

}  // namespace rage9re

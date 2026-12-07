// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// Story progress, saved as %LOCALAPPDATA%\rage9re\progress.xml: completed
// missions, the clock, the weather cycle position and the player. The current
// mission is the first mission in list order (variants excluded) that is not
// complete.
#ifndef RAGE9RE_GAME_STORY_PROGRESS_H_
#define RAGE9RE_GAME_STORY_PROGRESS_H_
#include <set>

#include "rage9re/game/game_state.h"
#include "rage9re/rage/missions.h"

namespace rage9re {

struct Progress {
  std::set<std::string> completed;
  double clockMinutes = 11 * 60;
  int weatherEntry = 0;
  double weatherElapsed = 0;
  PlayerState player;
};

class StoryProgress {
 public:
  StoryProgress(const MissionList& missions, std::wstring path)
      : missions(missions), file(std::move(path)) {}

  bool load(Progress& progress) const;  // false when there is no save
  void save(const Progress& progress) const;
  const Mission* current(const Progress& progress) const;
  int completedCount(const Progress& progress) const;
  int storyCount() const;  // missions that are not variants
  const std::wstring& path() const { return file; }

 private:
  const MissionList& missions;
  std::wstring file;
};

}  // namespace rage9re

#endif  // RAGE9RE_GAME_STORY_PROGRESS_H_

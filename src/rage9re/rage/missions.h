// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The story's mission list from the package's own data: CMissions (common.rpf
// 0x219000; the manifest naming it is in an encrypted change set) gives the
// missions in order, the game text bank gives each title (the entry for the
// mission id) and synopsis (its replay description), and the replay grid image
// name (GRID_SML_L_CH<n>_...) gives the chapter. A later entry with the title
// of an earlier one is a variant of that mission (a start condition or an
// outcome).
#ifndef RAGE9RE_RAGE_MISSIONS_H_
#define RAGE9RE_RAGE_MISSIONS_H_
#include "rage9re/rage/archives.h"
#include "rage9re/rage/text_bank.h"

namespace rage9re {

struct Mission {
  int index = 0, chapter = 0;
  std::string id, title, descriptionLabel, description, texture;
  std::string
      variantOf;  // id of the mission this entry is a variant of, or empty
};

struct MissionList {
  std::vector<Mission> missions;
  static const u64 Offset = 0x219000;

  static MissionList Load(const Archive& common, const TextBank& text);
  const Mission* find(const std::string& id) const;
};

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_MISSIONS_H_

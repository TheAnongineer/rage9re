// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The story outline from the package's own data: the mission list (CMissions,
// common.rpf) in story order, each mission's title and replay description from
// the game text bank, the chapter from its grid image name, and the story
// pack's movie list when the census has indexed it.
#ifndef RAGE9RE_RAGE_STORY_H_
#define RAGE9RE_RAGE_STORY_H_
#include "rage9re/core/common.h"

namespace rage9re {

int RunStory(const std::wstring& package);

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_STORY_H_

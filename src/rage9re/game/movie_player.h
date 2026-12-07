// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// Movie playback for the boot flow: a movie file (MP4) played with Media
// Foundation (MFPlay) in a pane over the game window, with its sound,
// letterboxed to the window. The package's movies are Xbox Bink 2 (KB2n); RAD
// Video Tools (radvideo64.exe binkconv, beside the package) converts them to
// MP4 once, as the rage9re build did for the stinger.
#ifndef RAGE9RE_GAME_MOVIE_PLAYER_H_
#define RAGE9RE_GAME_MOVIE_PLAYER_H_
#include <functional>

#include "rage9re/game/window.h"

namespace rage9re {

enum class MovieResult { Ended, Skipped, Closed, Failed };

// Plays until the movie ends, skip() returns true (polled every few
// milliseconds) or the window closes. error is set when the result is Failed.
MovieResult PlayMovie(Window& window, const std::wstring& path,
                      const std::function<bool()>& skip, std::string& error);

// Converts a Bink movie to MP4 (1920 x 1080) with radvideo64.exe; false (and
// error) when the tool is missing, fails or times out. The output is written
// beside `target` and renamed into place.
bool ConvertBinkToMp4(const std::wstring& radVideo, const std::wstring& source,
                      const std::wstring& target, std::string& error);

}  // namespace rage9re

#endif  // RAGE9RE_GAME_MOVIE_PLAYER_H_

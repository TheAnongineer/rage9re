// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The package census: walks every archive's data area without the (encrypted)
// tables of contents, decodes each zlib stream, groups streams into files (zlib
// chains), classifies every file by content and records the names the data
// carries. The result is the engine's catalog
// (%LOCALAPPDATA%\rage9re\catalog) and a readable report (census.md,
// story000.md).
#ifndef RAGE9RE_RAGE_CENSUS_H_
#define RAGE9RE_RAGE_CENSUS_H_
#include "rage9re/core/common.h"

namespace rage9re {

// archives: base names (e.g. "common", "story000") or empty for every archive
// in the package.
int RunCensus(const std::wstring& package,
              const std::vector<std::string>& archives);

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_CENSUS_H_

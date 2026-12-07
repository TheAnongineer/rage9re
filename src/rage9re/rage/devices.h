// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// Devices backed by user-supplied extracted folders (a decrypted copy of the
// package with its original paths). RAGE addresses files through devices:
// core:/ and common:/ are both rooted in common.rpf (core:/setup2.xml,
// common:/data/...), platform:/ and update:/ in their archives, and each pack
// in its own archive. A manifest path resolves to the first existing file among
// <root>\<device folder>\<path>; anything not found falls back to the packaged
// archives. The engine never decrypts anything itself.
#ifndef RAGE9RE_RAGE_DEVICES_H_
#define RAGE9RE_RAGE_DEVICES_H_
#include <map>

#include "rage9re/core/common.h"

namespace rage9re {

class Devices {
 public:
  Devices() = default;
  explicit Devices(const std::wstring& root);

  bool enabled() const { return !folders.empty(); }
  const std::wstring& root() const { return base; }
  // A normalised manifest path ("common:/data/levels/americas/heightmap.dat")
  // to a file path, or an empty string when no supplied folder has it.
  std::wstring resolve(const std::string& path) const;
  std::vector<u8> read(const std::string& path) const;
  // Device name -> folders searched, for the boot log.
  const std::map<std::string, std::vector<std::wstring>>& mounted() const {
    return folders;
  }

 private:
  std::wstring base;
  std::map<std::string, std::vector<std::wstring>> folders;
};

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_DEVICES_H_

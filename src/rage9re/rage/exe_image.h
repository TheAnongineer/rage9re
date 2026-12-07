// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// A read-only view of a PE executable's sections by virtual address: the static
// data of the package's original executable (game_scarlett_master.exe), read as
// a file. Nothing is loaded or run; the file is mapped for reading and shared
// with other readers.
#ifndef RAGE9RE_RAGE_EXE_IMAGE_H_
#define RAGE9RE_RAGE_EXE_IMAGE_H_
#include "rage9re/core/common.h"

namespace rage9re {

class ExeImage {
 public:
  // Throws Error when the file is missing or not a PE64 image.
  explicit ExeImage(const std::wstring& path);
  ~ExeImage();
  ExeImage(const ExeImage&) = delete;
  ExeImage& operator=(const ExeImage&) = delete;

  struct Section {
    std::string name;
    u64 va = 0;    // absolute virtual address (image base + RVA)
    u64 size = 0;  // bytes present in the file
    u64 fileOffset = 0;
  };
  const std::vector<Section>& sections() const { return sections_; }
  const Section* section(const char* name) const;
  u64 imageBase() const { return base; }
  // count bytes at an absolute virtual address, or null when they are not all
  // in one section.
  const u8* at(u64 va, size_t count) const;
  template <class T>
  bool read(u64 va, T& value) const {
    const u8* p = at(va, sizeof value);
    if (p) memcpy(&value, p, sizeof value);
    return p != nullptr;
  }
  const std::wstring& path() const { return path_; }

 private:
  void close();
  std::wstring path_;
  HANDLE file = INVALID_HANDLE_VALUE, mapping = nullptr;
  const u8* view = nullptr;
  u64 fileSize = 0, base = 0;
  std::vector<Section> sections_;
};

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_EXE_IMAGE_H_

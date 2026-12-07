// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/exe_image.h"

namespace rage9re {

ExeImage::ExeImage(const std::wstring& path) : path_(path) {
  file = CreateFileW(path.c_str(), GENERIC_READ,
                     FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                     nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) throw Error("cannot open " + Narrow(path));
  LARGE_INTEGER size{};
  GetFileSizeEx(file, &size);
  fileSize = u64(size.QuadPart);
  mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
  view = mapping ? static_cast<const u8*>(
                       MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0))
                 : nullptr;
  if (!view) {
    close();
    throw Error("cannot map " + Narrow(path));
  }
  auto fail = [&](const char* why) {
    close();
    throw Error(Narrow(path) + ": " + why);
  };
  if (fileSize < 0x400 || view[0] != 'M' || view[1] != 'Z')
    fail("not a PE image");
  u32 pe = Load<u32>(view + 0x3C);
  if (u64(pe) + 0x108 > fileSize || memcmp(view + pe, "PE\0\0", 4) != 0)
    fail("not a PE image");
  u16 count = Load<u16>(view + pe + 6), optional = Load<u16>(view + pe + 20);
  if (Load<u16>(view + pe + 24) != 0x20B) fail("not a PE64 image");
  base = Load<u64>(view + pe + 24 + 24);
  u64 table = u64(pe) + 24 + optional;
  if (table + u64(count) * 40 > fileSize) fail("truncated section table");
  for (u16 i = 0; i < count; ++i) {
    const u8* s = view + table + u64(i) * 40;
    Section section;
    section.name.assign(reinterpret_cast<const char*>(s),
                        strnlen(reinterpret_cast<const char*>(s), 8));
    u32 virtualSize = Load<u32>(s + 8), rva = Load<u32>(s + 12),
        rawSize = Load<u32>(s + 16), raw = Load<u32>(s + 20);
    section.va = base + rva;
    section.size = std::min<u64>(
        std::min<u64>(virtualSize ? virtualSize : rawSize, rawSize),
        fileSize > raw ? fileSize - raw : 0);
    section.fileOffset = raw;
    sections_.push_back(section);
  }
}

ExeImage::~ExeImage() { close(); }

void ExeImage::close() {
  if (view) UnmapViewOfFile(view);
  if (mapping) CloseHandle(mapping);
  if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
  view = nullptr;
  mapping = nullptr;
  file = INVALID_HANDLE_VALUE;
}

const ExeImage::Section* ExeImage::section(const char* name) const {
  for (const Section& s : sections_)
    if (s.name == name) return &s;
  return nullptr;
}

const u8* ExeImage::at(u64 va, size_t count) const {
  for (const Section& s : sections_)
    if (va >= s.va && va + count <= s.va + s.size)
      return view + s.fileOffset + (va - s.va);
  return nullptr;
}

}  // namespace rage9re

// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// rage9re: shared definitions for the native RAGE v9 engine.
#ifndef RAGE9RE_CORE_COMMON_H_
#define RAGE9RE_CORE_COMMON_H_
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
#include <windows.h>

namespace rage9re {

using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;

// Every failure in package data or in the platform layer is reported with this
// exception; main() prints it and exits non-zero.
struct Error : std::runtime_error {
  explicit Error(const std::string& message) : std::runtime_error(message) {}
};

std::string Format(const char* format, ...);
std::string Hex(u64 value);
std::string Lower(std::string text);
std::string Trim(const std::string& text);
std::wstring Widen(const std::string& text);
std::string Narrow(const std::wstring& text);

// Writes a line to stdout (when the launcher gave the process one) and to the
// session log.
void Log(const char* format, ...);
void OpenLog(const std::wstring& path);
// True when log lines reach a console or a redirected stdout.
bool LogHasOutput();

// RAGE's one-at-a-time hash (joaat), lower-casing ASCII letters like the engine
// does for names.
u32 Joaat(const char* text, bool lowerCase = true);

template <class T>
inline T Load(const u8* at) {
  T value;
  memcpy(&value, at, sizeof value);
  return value;
}

inline u32 LoadBE32(const u8* at) {
  return u32(at[0]) << 24 | u32(at[1]) << 16 | u32(at[2]) << 8 | at[3];
}

inline u64 AlignUp(u64 value, u64 alignment) {
  return (value + alignment - 1) & ~(alignment - 1);
}

// Absolute path to the running executable's directory, without a trailing
// separator.
std::wstring ExecutableDirectory();

// Runtime asset directory, with a trailing separator. The build copies assets
// next to the executable; the other candidates allow running directly from
// common CMake output layouts.
std::wstring AssetDirectory();

// %LOCALAPPDATA%\rage9re: settings, logs, caches, and generated reports.
std::wstring UserDataDirectory();

}  // namespace rage9re

#endif  // RAGE9RE_CORE_COMMON_H_

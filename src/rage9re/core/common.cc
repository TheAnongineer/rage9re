// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/core/common.h"

#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <shlobj.h>

namespace rage9re {

namespace {
constexpr size_t kMaximumPathLength = 32768;

std::mutex logLock;
HANDLE logFile = INVALID_HANDLE_VALUE;
HANDLE output = nullptr;
bool outputChecked = false;

void WriteAll(HANDLE handle, const std::string& text) {
  const char* data = text.data();
  size_t left = text.size();
  while (left) {
    DWORD written = 0;
    if (!WriteFile(handle, data, DWORD(std::min<size_t>(left, 1 << 20)),
                   &written, nullptr) ||
        !written)
      return;
    data += written;
    left -= written;
  }
}

HANDLE StandardOutput() {
  if (outputChecked) return output;
  outputChecked = true;
  // A windows-subsystem process still inherits a redirected stdout (pipes,
  // files). When it was started from a console without redirection, write to
  // that console instead.
  HANDLE handle = GetStdHandle(STD_OUTPUT_HANDLE);
  if (handle && handle != INVALID_HANDLE_VALUE &&
      GetFileType(handle) != FILE_TYPE_UNKNOWN)
    return output = handle;
  if (AttachConsole(ATTACH_PARENT_PROCESS)) {
    handle = CreateFileW(L"CONOUT$", GENERIC_WRITE,
                         FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                         OPEN_EXISTING, 0, nullptr);
    if (handle != INVALID_HANDLE_VALUE) return output = handle;
  }
  return output = nullptr;
}

bool FileExists(const std::wstring& path) {
  return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}
}  // namespace

std::string Format(const char* format, ...) {
  va_list args;
  va_start(args, format);
  va_list copy;
  va_copy(copy, args);
  int size = vsnprintf(nullptr, 0, format, copy);
  va_end(copy);
  std::string text(size > 0 ? size_t(size) : 0, '\0');
  if (size > 0) vsnprintf(&text[0], size_t(size) + 1, format, args);
  va_end(args);
  return text;
}

std::string Hex(u64 value) {
  return Format("0x%llX", static_cast<unsigned long long>(value));
}

std::string Lower(std::string text) {
  for (char& c : text)
    if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
  return text;
}

std::string Trim(const std::string& text) {
  size_t begin = 0, end = text.size();
  while (begin < end && (text[begin] == ' ' || text[begin] == '\t' ||
                         text[begin] == '\r' || text[begin] == '\n'))
    ++begin;
  while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' ||
                         text[end - 1] == '\r' || text[end - 1] == '\n'))
    --end;
  return text.substr(begin, end - begin);
}

std::wstring Widen(const std::string& text) {
  if (text.empty()) return std::wstring();
  int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()),
                                 nullptr, 0);
  std::wstring result(size_t(size), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), &result[0],
                      size);
  return result;
}

std::string Narrow(const std::wstring& text) {
  if (text.empty()) return std::string();
  int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()),
                                 nullptr, 0, nullptr, nullptr);
  std::string result(size_t(size), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), &result[0],
                      size, nullptr, nullptr);
  return result;
}

bool LogHasOutput() {
  std::lock_guard<std::mutex> guard(logLock);
  return StandardOutput() != nullptr;
}

void OpenLog(const std::wstring& path) {
  std::lock_guard<std::mutex> guard(logLock);
  if (logFile != INVALID_HANDLE_VALUE) CloseHandle(logFile);
  logFile = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

void Log(const char* format, ...) {
  va_list args;
  va_start(args, format);
  va_list copy;
  va_copy(copy, args);
  int size = vsnprintf(nullptr, 0, format, copy);
  va_end(copy);
  std::string text(size > 0 ? size_t(size) : 0, '\0');
  if (size > 0) vsnprintf(&text[0], size_t(size) + 1, format, args);
  va_end(args);
  text += "\r\n";
  std::lock_guard<std::mutex> guard(logLock);
  if (HANDLE handle = StandardOutput()) WriteAll(handle, text);
  if (logFile != INVALID_HANDLE_VALUE) WriteAll(logFile, text);
}

u32 Joaat(const char* text, bool lowerCase) {
  u32 hash = 0;
  for (const char* p = text; *p; ++p) {
    char c = *p;
    if (lowerCase && c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    hash += u8(c);
    hash += hash << 10;
    hash ^= hash >> 6;
  }
  hash += hash << 3;
  hash ^= hash >> 11;
  hash += hash << 15;
  return hash;
}

std::wstring ExecutableDirectory() {
  std::wstring path(kMaximumPathLength, L'\0');
  DWORD length = GetModuleFileNameW(nullptr, path.data(), DWORD(path.size()));
  if (length == 0 || length >= path.size()) {
    throw Error("The executable path is unavailable");
  }
  path.resize(length);
  const size_t separator = path.find_last_of(L"\\/");
  if (separator == std::wstring::npos) {
    throw Error("The executable directory is unavailable");
  }
  return path.substr(0, separator);
}

std::wstring AssetDirectory() {
  const std::wstring executable = ExecutableDirectory();
  const std::wstring candidates[] = {
      executable + L"\\assets\\data\\",
      executable + L"\\..\\assets\\data\\",
      executable + L"\\..\\..\\assets\\data\\",
      executable + L"\\..\\..\\..\\assets\\data\\",
      executable + L"\\engine\\data\\",
  };
  for (const std::wstring& candidate : candidates) {
    if (FileExists(candidate + L"boot_screens.xml")) {
      return candidate;
    }
  }
  return candidates[0];
}

std::wstring UserDataDirectory() {
  PWSTR local = nullptr;
  if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)))
    throw Error("LOCALAPPDATA is unavailable");
  std::wstring path = std::wstring(local) + L"\\rage9re";
  CoTaskMemFree(local);
  CreateDirectoryW(path.c_str(), nullptr);
  return path;
}

}  // namespace rage9re

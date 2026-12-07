// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/devices.h"

namespace rage9re {

namespace {
bool IsDirectory(const std::wstring& path) {
  DWORD attributes = GetFileAttributesW(path.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES &&
         (attributes & FILE_ATTRIBUTE_DIRECTORY);
}

bool IsFile(const std::wstring& path) {
  DWORD attributes = GetFileAttributesW(path.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES &&
         !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}
}  // namespace

Devices::Devices(const std::wstring& root) : base(root) {
  if (!IsDirectory(root)) return;
  // Each folder directly under the root is a device or an archive: "common",
  // "common.rpf", "platform", "story000", "story000.rpf", ...
  WIN32_FIND_DATAW data;
  HANDLE find = FindFirstFileW((root + L"\\*").c_str(), &data);
  if (find == INVALID_HANDLE_VALUE) return;
  do {
    if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        data.cFileName[0] == L'.')
      continue;
    std::string name = Lower(Narrow(data.cFileName));
    if (name.size() > 4 && name.compare(name.size() - 4, 4, ".rpf") == 0)
      name.resize(name.size() - 4);
    folders[name].push_back(root + L"\\" + data.cFileName);
  } while (FindNextFileW(find, &data));
  FindClose(find);
  // core:/ and common:/ share common.rpf.
  if (folders.count("common") && !folders.count("core"))
    folders["core"] = folders["common"];
  if (folders.count("core") && !folders.count("common"))
    folders["common"] = folders["core"];
}

std::wstring Devices::resolve(const std::string& path) const {
  size_t colon = path.find(":/");
  if (colon == std::string::npos || folders.empty()) return std::wstring();
  auto found = folders.find(Lower(path.substr(0, colon)));
  if (found == folders.end()) return std::wstring();
  std::wstring relative = Widen(path.substr(colon + 2));
  std::replace(relative.begin(), relative.end(), L'/', L'\\');
  for (const std::wstring& folder : found->second) {
    std::wstring candidate = folder + L"\\" + relative;
    if (IsFile(candidate)) return candidate;
  }
  return std::wstring();
}

std::vector<u8> Devices::read(const std::string& path) const {
  std::wstring file = resolve(path);
  if (file.empty()) throw Error(path + " is not in the supplied folders.");
  HANDLE handle =
      CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE)
    throw Error("Cannot open " + Narrow(file));
  LARGE_INTEGER size{};
  GetFileSizeEx(handle, &size);
  if (size.QuadPart > (1ll << 31)) {
    CloseHandle(handle);
    throw Error(Narrow(file) + " is too large to read whole.");
  }
  std::vector<u8> bytes(size_t(size.QuadPart));
  DWORD read = 0;
  bool ok = bytes.empty() || (ReadFile(handle, bytes.data(),
                                       DWORD(bytes.size()), &read, nullptr) &&
                              read == bytes.size());
  CloseHandle(handle);
  if (!ok) throw Error("Cannot read " + Narrow(file));
  return bytes;
}

}  // namespace rage9re

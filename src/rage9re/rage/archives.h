// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// RPF9 archives. The header is "9FPR" (RPF9 read as a little-endian u32)
// followed by the data start (u32 +4) and the end of the table area (u32 +8).
// The tables of contents are encrypted, so files are located by content: almost
// every file is a chain of zlib streams that each inflate to 64 KiB (the last
// one shorter), each starting at the 16-byte-aligned end of the previous one.
#ifndef RAGE9RE_RAGE_ARCHIVES_H_
#define RAGE9RE_RAGE_ARCHIVES_H_
#include "rage9re/core/common.h"

namespace rage9re {

class Archive {
 public:
  // checkRpf9 = false opens any file (loose texture pools, for the census).
  Archive(const std::wstring& path, const std::string& name,
          bool checkRpf9 = true);
  ~Archive();
  Archive(const Archive&) = delete;
  Archive& operator=(const Archive&) = delete;

  const std::string& name() const { return label; }
  const std::wstring& path() const { return filePath; }
  u64 size() const { return length; }
  u32 dataStart() const { return body; }
  bool isRpf9() const { return rpf9; }
  // Thread-safe positioned reads.
  void read(u64 offset, void* buffer, size_t size) const;
  std::vector<u8> read(u64 offset, size_t size) const;
  // Reads up to size bytes, fewer at the end of the file.
  size_t readSome(u64 offset, void* buffer, size_t size) const;

 private:
  HANDLE file = INVALID_HANDLE_VALUE;
  u64 length = 0;
  u32 body = 0, split = 0;
  bool rpf9 = false;
  std::string label;
  std::wstring filePath;
};

class Mounts {
 public:
  // Mounts <directory>\<name>.rpf as <name>:/ and logs it.
  void mount(const std::wstring& directory, const std::string& name);
  const Archive& operator[](const std::string& name) const;
  bool has(const std::string& name) const;
  const std::vector<std::unique_ptr<Archive>>& all() const { return archives; }

 private:
  std::vector<std::unique_ptr<Archive>> archives;
};

// Reads a file stored as a zlib chain starting at offset. A file whose size is
// an exact multiple of 64 KiB is read up to maxBytes, so callers pass the
// largest size they accept.
std::vector<u8> ReadChain(const Archive& archive, u64 offset, size_t maxBytes);

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_ARCHIVES_H_

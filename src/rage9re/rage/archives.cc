// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/archives.h"

#include "rage9re/core/inflate.h"

namespace rage9re {

Archive::Archive(const std::wstring& path, const std::string& name,
                 bool checkRpf9)
    : label(name), filePath(path) {
  file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                     OPEN_EXISTING,
                     FILE_ATTRIBUTE_NORMAL | FILE_FLAG_RANDOM_ACCESS, nullptr);
  if (file == INVALID_HANDLE_VALUE)
    throw Error("Cannot open " + Narrow(path) +
                Format(" (error %lu)", GetLastError()));
  LARGE_INTEGER size{};
  if (!GetFileSizeEx(file, &size)) {
    CloseHandle(file);
    throw Error("Cannot size " + Narrow(path));
  }
  length = u64(size.QuadPart);
  if (length >= 64) {
    u8 header[64];
    read(0, header, sizeof header);
    rpf9 = Load<u32>(header) == 0x52504639;
    body = Load<u32>(header + 4);
    split = Load<u32>(header + 8);
  }
  if (checkRpf9 && (!rpf9 || split < 64 || split > body || body > length ||
                    ((split | body) & 15) != 0)) {
    CloseHandle(file);
    throw Error("Invalid RPF9 prefix in " + Narrow(path));
  }
  if (!rpf9) body = 0;
}

Archive::~Archive() {
  if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
}

size_t Archive::readSome(u64 offset, void* buffer, size_t size) const {
  if (offset >= length) return 0;
  size = size_t(std::min<u64>(size, length - offset));
  u8* out = static_cast<u8*>(buffer);
  size_t done = 0;
  while (done < size) {
    OVERLAPPED at{};
    u64 position = offset + done;
    at.Offset = DWORD(position);
    at.OffsetHigh = DWORD(position >> 32);
    DWORD chunk = DWORD(std::min<size_t>(size - done, 64u << 20)), got = 0;
    if (!ReadFile(file, out + done, chunk, &got, &at) || !got)
      throw Error(Format("Read failed in %s at 0x%llX (error %lu)",
                         label.c_str(), (unsigned long long)position,
                         GetLastError()));
    done += got;
  }
  return done;
}

void Archive::read(u64 offset, void* buffer, size_t size) const {
  if (offset > length || size > length - offset)
    throw Error(Format("Read exceeds %s at 0x%llX", label.c_str(),
                       (unsigned long long)offset));
  readSome(offset, buffer, size);
}

std::vector<u8> Archive::read(u64 offset, size_t size) const {
  std::vector<u8> bytes(size);
  if (size) read(offset, bytes.data(), size);
  return bytes;
}

void Mounts::mount(const std::wstring& directory, const std::string& name) {
  std::wstring path = directory + L"\\" + Widen(name) + L".rpf";
  archives.push_back(std::make_unique<Archive>(path, name));
  Log("Opened %s.rpf as %s:/  (%s bytes)", name.c_str(), name.c_str(),
      Format("%llu", (unsigned long long)archives.back()->size()).c_str());
}

const Archive& Mounts::operator[](const std::string& name) const {
  for (const auto& archive : archives)
    if (archive->name() == name) return *archive;
  throw Error(name + ":/ is not mounted");
}

bool Mounts::has(const std::string& name) const {
  for (const auto& archive : archives)
    if (archive->name() == name) return true;
  return false;
}

std::vector<u8> ReadChain(const Archive& archive, u64 offset, size_t maxBytes) {
  const size_t chunkBytes = 65536;
  std::vector<u8> output, raw(chunkBytes + 2048), plain(chunkBytes);
  u64 at = offset;
  for (;;) {
    size_t window = archive.readSome(at, raw.data(), raw.size());
    if (window < 8 || !IsZlibHeader(raw.data()))
      throw Error(Format("Unexpected zlib header in %s at 0x%llX",
                         archive.name().c_str(), (unsigned long long)at));
    InflateResult result =
        InflateZlib(raw.data(), window, plain.data(), chunkBytes);
    if (result.status != InflateStatus::Done)
      throw Error(Format(
          "zlib stream in %s at 0x%llX does not decode (status %d)",
          archive.name().c_str(), (unsigned long long)at, int(result.status)));
    bool last = result.produced < chunkBytes ||
                output.size() + result.produced >= maxBytes;
    output.insert(output.end(), plain.begin(), plain.begin() + result.produced);
    if (last) break;
    at = AlignUp(at + result.consumed, 16);
  }
  return output;
}

}  // namespace rage9re

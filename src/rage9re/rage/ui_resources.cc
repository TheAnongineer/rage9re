// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/ui_resources.h"

#include <fstream>
#include <sstream>

#include "rage9re/core/inflate.h"
#include "rage9re/rage/rbf.h"

namespace rage9re {

namespace {
const char* CacheVersion = "ui-resources 2";
const char* MotionRoot = "uiMotionDurations";
}  // namespace

std::wstring UiResources::cachePath(const Archive& data) const {
  return UserDataDirectory() + L"\\cache\\ui_resources_" + Widen(data.name()) +
         L".tsv";
}

void UiResources::load(const Archive& data) {
  archive = &data;
  index.clear();
  WIN32_FILE_ATTRIBUTE_DATA info{};
  GetFileAttributesExW(data.path().c_str(), GetFileExInfoStandard, &info);
  std::string stamp = Format(
      "%s\t%llu\t%08lX%08lX", CacheVersion, (unsigned long long)data.size(),
      info.ftLastWriteTime.dwHighDateTime, info.ftLastWriteTime.dwLowDateTime);

  std::ifstream in(cachePath(data));
  std::string line;
  if (in && std::getline(in, line) && line == stamp) {
    while (std::getline(in, line)) {
      std::stringstream fields(line);
      std::string offset;
      UiResourceInfo entry;
      if (!std::getline(fields, offset, '\t')) continue;
      std::getline(fields, entry.root, '\t');
      std::getline(fields, entry.id, '\t');
      std::getline(fields, entry.name, '\t');
      entry.offset = std::stoull(offset, nullptr, 16);
      index.push_back(entry);
    }
    Log("UI resources: %zu RBF0 documents in %s (cached index).", index.size(),
        data.name().c_str());
  } else {
    DWORD started = GetTickCount();
    scan(data);
    describe(data);
    CreateDirectoryW((UserDataDirectory() + L"\\cache").c_str(), nullptr);
    std::ofstream out(cachePath(data), std::ios::trunc);
    out << stamp << "\n";
    for (const UiResourceInfo& entry : index)
      out << Format("%llx", (unsigned long long)entry.offset) << '\t'
          << entry.root << '\t' << entry.id << '\t' << entry.name << "\n";
    Log("UI resources: %zu RBF0 documents found in %s in %.1f s (index "
        "cached).",
        index.size(), data.name().c_str(), (GetTickCount() - started) / 1000.0);
  }
  parsed.clear();
  parsed.resize(index.size());
}

// Every stream starts on a 16-byte boundary; a zlib header there whose first
// inflated bytes are "RBF0" is a document. Continuation chunks of longer
// documents never start with the magic.
void UiResources::scan(const Archive& data) {
  const size_t block = 64u << 20, overlap = 4096;
  std::vector<u8> buffer(block + overlap);
  u8 head[16];
  for (u64 base = 0; base < data.size(); base += block) {
    size_t got = data.readSome(base, buffer.data(), buffer.size());
    size_t limit = std::min(got, block);
    for (size_t at = 0; at + 2 <= limit; at += 16) {
      if (!IsZlibHeader(buffer.data() + at)) continue;
      InflateResult r =
          InflateZlib(buffer.data() + at, got - at, head, sizeof head);
      if (r.produced >= 4 && IsRbf(head, r.produced))
        index.push_back({base + at, "", "", ""});
      else if (r.produced >= 4 && memcmp(head, "PSIN", 4) == 0)
        index.push_back({base + at, "PSIN", "", ""});
    }
  }
}

void UiResources::describe(const Archive& data) {
  std::vector<UiResourceInfo> good;
  const u32 marker = Joaat("MOTION_DURATION_FAST");
  for (UiResourceInfo entry : index) {
    if (entry.root == "PSIN") {
      // Keep only the PSO that holds the UI motion durations.
      try {
        std::vector<u8> bytes = ReadChain(data, entry.offset, 1u << 20);
        for (size_t i = 0; i + 8 <= bytes.size(); i += 4)
          if (Load<u32>(bytes.data() + i) == marker) {
            entry.root = MotionRoot;
            good.push_back(entry);
            break;
          }
      } catch (const Error&) {
      }
      continue;
    }
    try {
      std::unique_ptr<XmlNode> root =
          ParseRbf(ReadChain(data, entry.offset, 64u << 20),
                   data.name() + " " + Hex(entry.offset));
      entry.root = root->name;
      entry.id = root->childValue("Id");
      entry.name = root->childValue("Name");
      good.push_back(entry);
    } catch (const Error& e) {
      Log("UI resource skipped: %s", e.what());
    }
  }
  index.swap(good);
}

const XmlNode* UiResources::document(size_t i) const {
  if (i >= index.size()) return nullptr;
  if (!parsed[i])
    parsed[i] = ParseRbf(ReadChain(*archive, index[i].offset, 64u << 20),
                         archive->name() + " " + Hex(index[i].offset));
  return parsed[i].get();
}

std::vector<u8> UiResources::motionTable() const {
  for (const UiResourceInfo& entry : index)
    if (entry.root == MotionRoot)
      return ReadChain(*archive, entry.offset, 1u << 20);
  return {};
}

const XmlNode* UiResources::prefab(const std::string& id) const {
  for (size_t i = 0; i < index.size(); ++i)
    if (index[i].id == id && index[i].root == "rage__fwuiPrefab")
      return document(i);
  return nullptr;
}

const XmlNode* UiResources::named(const std::string& root,
                                  const std::string& name) const {
  for (size_t i = 0; i < index.size(); ++i)
    if (index[i].root == root && index[i].name == name) return document(i);
  return nullptr;
}

const XmlNode* UiResources::first(const std::string& root) const {
  for (size_t i = 0; i < index.size(); ++i)
    if (index[i].root == root) return document(i);
  return nullptr;
}

}  // namespace rage9re

// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/game/story_progress.h"

#include "rage9re/core/xml.h"

namespace rage9re {

namespace {
float Attribute(const XmlNode* node, const char* name, float fallback) {
  if (!node) return fallback;
  const std::string* value = node->attribute(name);
  return value ? float(atof(value->c_str())) : fallback;
}
}  // namespace

bool StoryProgress::load(Progress& progress) const {
  HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ,
                              nullptr, OPEN_EXISTING, 0, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER size{};
  GetFileSizeEx(handle, &size);
  std::vector<u8> bytes(size_t(size.QuadPart));
  DWORD read = 0;
  bool ok = bytes.empty() || (ReadFile(handle, bytes.data(),
                                       DWORD(bytes.size()), &read, nullptr) &&
                              read == bytes.size());
  CloseHandle(handle);
  if (!ok) throw Error("Cannot read " + Narrow(file));
  auto root = ParseXml(bytes, Narrow(file));
  if (root->name != "StoryProgress")
    throw Error(Narrow(file) + " is not a story progress file.");
  Progress loaded;
  if (const XmlNode* completed = root->child("Completed"))
    for (const XmlNode* item : completed->all("Item"))
      if (missions.find(item->value())) loaded.completed.insert(item->value());
  loaded.clockMinutes = Attribute(root->child("Clock"), "minutes", 660);
  loaded.weatherEntry = int(Attribute(root->child("Weather"), "entry", 0));
  loaded.weatherElapsed = Attribute(root->child("Weather"), "elapsed", 0);
  const XmlNode* player = root->child("Player");
  loaded.player.x = Attribute(player, "x", loaded.player.x);
  loaded.player.y = Attribute(player, "y", loaded.player.y);
  loaded.player.z = Attribute(player, "z", loaded.player.z);
  loaded.player.yaw = Attribute(player, "yaw", loaded.player.yaw);
  loaded.player.pitch = Attribute(player, "pitch", loaded.player.pitch);
  progress = loaded;
  return true;
}

void StoryProgress::save(const Progress& progress) const {
  std::string xml =
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<StoryProgress "
      "version=\"1\">\n  <Completed>\n";
  for (const Mission& mission : missions.missions)  // in mission-list order
    if (progress.completed.count(mission.id))
      xml += "    <Item>" + mission.id + "</Item>\n";
  xml += "  </Completed>\n";
  xml += Format("  <Clock minutes=\"%.3f\" />\n", progress.clockMinutes);
  xml += Format("  <Weather entry=\"%d\" elapsed=\"%.3f\" />\n",
                progress.weatherEntry, progress.weatherElapsed);
  xml += Format(
      "  <Player x=\"%.2f\" y=\"%.2f\" z=\"%.2f\" yaw=\"%.4f\" pitch=\"%.4f\" "
      "/>\n",
      progress.player.x, progress.player.y, progress.player.z,
      progress.player.yaw, progress.player.pitch);
  xml += "</StoryProgress>\n";
  std::wstring temporary = file + L".tmp";
  HANDLE handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE)
    throw Error("Cannot write " + Narrow(temporary));
  DWORD written = 0;
  bool ok =
      WriteFile(handle, xml.data(), DWORD(xml.size()), &written, nullptr) &&
      written == xml.size();
  CloseHandle(handle);
  if (!ok ||
      !MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING))
    throw Error("Cannot write " + Narrow(file));
}

const Mission* StoryProgress::current(const Progress& progress) const {
  for (const Mission& mission : missions.missions)
    if (mission.variantOf.empty() && !progress.completed.count(mission.id))
      return &mission;
  return nullptr;
}

int StoryProgress::completedCount(const Progress& progress) const {
  int count = 0;
  for (const Mission& mission : missions.missions)
    count += mission.variantOf.empty() && progress.completed.count(mission.id);
  return count;
}

int StoryProgress::storyCount() const {
  int count = 0;
  for (const Mission& mission : missions.missions)
    count += mission.variantOf.empty();
  return count;
}

}  // namespace rage9re

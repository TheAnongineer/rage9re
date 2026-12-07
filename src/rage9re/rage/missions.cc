// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/missions.h"

#include <map>

#include "rage9re/core/xml.h"

namespace rage9re {

namespace {
// GRID_SML_L_CH<n>_<mission>: the chapter of the mission's replay grid image.
int Chapter(const std::string& texture) {
  size_t at = texture.find("_CH");
  return at == std::string::npos ? 0 : atoi(texture.c_str() + at + 3);
}
}  // namespace

MissionList MissionList::Load(const Archive& common, const TextBank& text) {
  auto document = ParseXml(ReadChain(common, Offset, 4u << 20), "CMissions");
  if (document->name != "CMissions")
    throw Error("common.rpf " + Hex(Offset) + " is " + document->name +
                ", not CMissions.");
  MissionList list;
  std::map<std::string, std::string> firstWithTitle;
  if (const XmlNode* items = document->child("Missions"))
    for (const XmlNode* item : items->all("Item")) {
      Mission mission;
      if (const XmlNode* index = item->child("UniqueMissionIndex"))
        if (const std::string* value = index->attribute("value"))
          mission.index = atoi(value->c_str());
      mission.id = item->childValue("MissionId");
      mission.descriptionLabel = item->childValue("Description");
      mission.texture = item->childValue("TextureName");
      mission.chapter = Chapter(mission.texture);
      mission.title = text.find(mission.id);
      mission.description = text.find(mission.descriptionLabel);
      if (!mission.title.empty()) {
        auto found = firstWithTitle.find(mission.title);
        if (found != firstWithTitle.end())
          mission.variantOf = found->second;
        else
          firstWithTitle[mission.title] = mission.id;
      }
      list.missions.push_back(mission);
    }
  if (list.missions.empty()) throw Error("CMissions lists no missions.");
  return list;
}

const Mission* MissionList::find(const std::string& id) const {
  for (const Mission& mission : missions)
    if (mission.id == id) return &mission;
  return nullptr;
}

}  // namespace rage9re

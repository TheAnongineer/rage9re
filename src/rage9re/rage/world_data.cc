// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/world_data.h"

#include <cmath>

namespace rage9re {

Heightmap Heightmap::Parse(const std::vector<u8>& data) {
  if (data.size() < 0x2C || memcmp(data.data(), "PAMH", 4) != 0 || data[4] != 1)
    throw Error("heightmap.dat is not a version 1 PAMH file.");
  const u8* d = data.data();
  Heightmap map;
  map.columns = Load<u16>(d + 12);
  map.rows = Load<u16>(d + 14);
  map.minX = Load<float>(d + 16);
  map.minY = Load<float>(d + 20);
  map.minZ = Load<float>(d + 24);
  map.maxX = Load<float>(d + 28);
  map.maxY = Load<float>(d + 32);
  map.maxZ = Load<float>(d + 36);
  if (!map.columns || !map.rows || !(map.maxX > map.minX) ||
      !(map.maxY > map.minY) || !(map.maxZ > map.minZ))
    throw Error("heightmap.dat has an invalid grid.");
  size_t table = 0x2C, grid = table + 8 * size_t(map.rows), cells = 0;
  if (grid > data.size())
    throw Error("heightmap.dat is shorter than its row table.");
  std::vector<int> starts(map.rows), counts(map.rows), offsets(map.rows);
  for (int row = 0; row < map.rows; ++row) {
    starts[row] = Load<u16>(d + table + 8 * row);
    counts[row] = Load<u16>(d + table + 8 * row + 2);
    offsets[row] = Load<int32_t>(d + table + 8 * row + 4);
    if (starts[row] + counts[row] > map.columns)
      throw Error(Format("heightmap.dat row %d exceeds the grid.", row));
    cells += size_t(counts[row]);
  }
  if (grid + 2 * cells > data.size())
    throw Error("heightmap.dat is shorter than its row table.");
  // Cells outside a row's stored span are the sea floor, the grid minimum.
  map.maximum.assign(size_t(map.columns) * map.rows, map.minZ);
  map.minimum.assign(size_t(map.columns) * map.rows, map.minZ);
  float scale = (map.maxZ - map.minZ) / 255.0f;
  for (int row = 0; row < map.rows; ++row) {
    if (offsets[row] < 0 || size_t(offsets[row]) + size_t(counts[row]) > cells)
      throw Error(Format("heightmap.dat row %d points outside its grid.", row));
    for (int i = 0; i < counts[row]; ++i) {
      size_t cell = size_t(row) * map.columns + starts[row] + i;
      map.maximum[cell] = map.minZ + d[grid + offsets[row] + i] * scale;
      map.minimum[cell] = map.minZ + d[grid + cells + offsets[row] + i] * scale;
    }
  }
  return map;
}

TimeData TimeData::Parse(const XmlNode& root) {
  if (root.name != "time_data") throw Error("TIME.XML lacks time_data.");
  TimeData time;
  for (const XmlNode* sample : root.all("sample")) {
    const std::string* hour = sample->attribute("hour");
    if (!hour) throw Error("TIME.XML has a sample without an hour.");
    time.hours.push_back(float(atoi(hour->c_str())));
  }
  if (time.hours.size() < 2)
    throw Error("TIME.XML has fewer than two samples.");
  for (size_t i = 1; i < time.hours.size(); ++i)
    if (time.hours[i] <= time.hours[i - 1])
      throw Error("TIME.XML hours are not increasing.");
  return time;
}

void TimeData::bracket(float hour, int& first, int& second,
                       float& blend) const {
  hour = std::fmod(std::fmod(hour, 24.0f) + 24.0f, 24.0f);
  int count = int(hours.size());
  first = count - 1;
  for (int i = 0; i < count; ++i)
    if (hours[i] <= hour) first = i;
  second = (first + 1) % count;
  float start = hours[first], end = hours[second];
  if (end <= start) end += 24;
  float at = hour < start ? hour + 24 : hour;
  blend = (at - start) / (end - start);
}

WeatherData WeatherData::Parse(const XmlNode& root) {
  if (root.name != "CContentsOfWeatherXmlFile")
    throw Error("WEATHER.XML lacks CContentsOfWeatherXmlFile.");
  WeatherData data;
  if (const XmlNode* files = root.child("WeatherTimeCycleFileNames"))
    for (const XmlNode* item : files->all("Item"))
      data.timeCycleFiles.push_back(item->value());
  if (const XmlNode* types = root.child("WeatherTypeDatas"))
    for (const XmlNode* item : types->all("Item")) {
      if (!item->child("TimeCycleName")) continue;
      WeatherType type;
      type.name = item->childValue("Name");
      type.timeCycleName = item->childValue("TimeCycleName");
      if (const XmlNode* sun = item->child("Sun"))
        if (const std::string* value = sun->attribute("value"))
          type.sun = strtof(value->c_str(), nullptr);
      data.types.push_back(type);
    }
  if (const XmlNode* cycles = root.child("WeatherCycles"))
    for (const XmlNode* item : cycles->all("Item")) {
      WeatherCycleEntry entry;
      entry.name = item->childValue("CycleName");
      if (const XmlNode* mult = item->child("TimeMult"))
        if (const std::string* value = mult->attribute("value"))
          entry.timeMult = strtof(value->c_str(), nullptr);
      if (!entry.name.empty() && entry.timeMult > 0)
        data.cycle.push_back(entry);
    }
  if (data.timeCycleFiles.empty() || data.types.empty())
    throw Error("WEATHER.XML lists no weather.");
  return data;
}

int WeatherData::typeIndex(const std::string& name) const {
  for (size_t i = 0; i < types.size(); ++i)
    if (Lower(types[i].name) == Lower(name)) return int(i);
  return -1;
}

namespace {
bool ParseFloat(const std::string& text, float& value) {
  if (text.empty()) return false;
  char* end = nullptr;
  value = strtof(text.c_str(), &end);
  return end && *end == '\0';
}
}  // namespace

Timecycle Timecycle::Parse(const XmlNode& root, size_t keyframes) {
  if (root.name != "timecycle_keyframe_data")
    throw Error("Not a timecycle keyframe file.");
  const XmlNode* cycle = root.child("cycle");
  if (!cycle) throw Error("Timecycle file has no cycle.");
  Timecycle result;
  if (const std::string* name = cycle->attribute("name")) result.name = *name;
  if (const XmlNode* high = root.child("High_Level_Vars"))
    for (const auto& variable : high->children) {
      float value;
      if (ParseFloat(variable->value(), value))
        result.highLevel[Lower(variable->name)] = value;
    }
  const XmlNode* region = nullptr;
  for (const XmlNode* candidate : cycle->all("region")) {
    const std::string* name = candidate->attribute("name");
    if (name && *name == "GLOBAL") {
      region = candidate;
      break;
    }
  }
  if (!region)
    throw Error("Timecycle " + result.name + " has no GLOBAL region.");
  for (const auto& variable : region->children) {
    std::vector<float> values;
    const std::string& text = variable->text;
    size_t i = 0;
    bool valid = true;
    while (i < text.size() && valid) {
      while (i < text.size() && (text[i] == ' ' || text[i] == '\t' ||
                                 text[i] == '\r' || text[i] == '\n'))
        ++i;
      size_t begin = i;
      while (i < text.size() && !(text[i] == ' ' || text[i] == '\t' ||
                                  text[i] == '\r' || text[i] == '\n'))
        ++i;
      if (i == begin) break;
      float value;
      valid = ParseFloat(text.substr(begin, i - begin), value);
      values.push_back(value);
    }
    if (valid && values.size() == keyframes)
      result.global[Lower(variable->name)] = values;
  }
  if (result.global.empty())
    throw Error("Timecycle " + result.name + " has no keyframe variables.");
  return result;
}

float Timecycle::sample(const std::string& variable, const TimeData& time,
                        float hour, float fallback) const {
  auto found = global.find(variable);
  if (found == global.end()) return fallback;
  int first, second;
  float blend;
  time.bracket(hour, first, second, blend);
  const std::vector<float>& values = found->second;
  return values[first] + (values[second] - values[first]) * blend;
}

float Timecycle::high(const std::string& variable, float fallback) const {
  auto found = highLevel.find(variable);
  return found == highLevel.end() ? fallback : found->second;
}

}  // namespace rage9re

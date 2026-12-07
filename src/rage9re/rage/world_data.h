// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// Level world data read by the content boot: the heightmap
// (WORLD_HEIGHTMAP_FILE), the timecycle keyframe hours (TIME_FILE), the weather
// types (WEATHER_FILE) and the per-weather timecycle keyframe files (W_*.XML).
#ifndef RAGE9RE_RAGE_WORLD_DATA_H_
#define RAGE9RE_RAGE_WORLD_DATA_H_
#include <map>

#include "rage9re/core/xml.h"

namespace rage9re {

// common:/data/levels/<level>/heightmap.dat, GTA V's layout: "PAMH", version 1,
// flags, u32, u16 columns, u16 rows, float min x/y/z, float max x/y/z, u32 data
// length, then one row record per row {u16 first column, u16 count, u32 offset}
// and two byte grids holding each cell's maximum and then minimum height,
// quantised to [min z, max z]. Rows run south to north.
struct Heightmap {
  int columns = 0, rows = 0;
  float minX = 0, minY = 0, minZ = 0, maxX = 0, maxY = 0, maxZ = 0;
  std::vector<float> maximum, minimum;  // row-major from the south-west corner

  float cellWidth() const { return (maxX - minX) / float(columns); }
  float cellHeight() const { return (maxY - minY) / float(rows); }
  static Heightmap Parse(const std::vector<u8>& data);
};

struct TimeData {
  std::vector<float> hours;
  static TimeData Parse(const XmlNode& root);
  // The two keyframes around an hour (wrapping past midnight) and the blend
  // between them.
  void bracket(float hour, int& first, int& second, float& blend) const;
};

struct WeatherType {
  std::string name, timeCycleName;
  float sun = 1;
};

// One entry of a WeatherCycles list: a weather type and how many cycle periods
// it lasts.
struct WeatherCycleEntry {
  std::string name;
  float timeMult = 1;
};

struct WeatherData {
  std::vector<std::string> timeCycleFiles;
  std::vector<WeatherType> types;
  std::vector<WeatherCycleEntry> cycle;  // WeatherCycles, in order
  int typeIndex(
      const std::string& name) const;  // -1 when no type has that name
  static WeatherData Parse(const XmlNode& root);
};

class Timecycle {
 public:
  std::string name;
  static Timecycle Parse(const XmlNode& root, size_t keyframes);
  float sample(const std::string& variable, const TimeData& time, float hour,
               float fallback) const;
  float high(const std::string& variable, float fallback) const;
  size_t variableCount() const { return global.size(); }

 private:
  std::map<std::string, float> highLevel;  // lower-case names
  std::map<std::string, std::vector<float>>
      global;  // GLOBAL region, lower-case names
};

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_WORLD_DATA_H_

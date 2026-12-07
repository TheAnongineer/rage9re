// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The content boot, following RAGE v7/v8: a pack's setup (SSetupData,
// setup2.xml) names its content file (CDataFileMgr__ContentDef, content.xml)
// and groups content change sets; each change set enables data files, and each
// data file goes to the loader for its fileType. RDR2 (RAGE v8) applies the
// groups at named points: GROUP_* at startup, then
// INIT_LEVEL_WITH_MAP_UNLOADED_PRE / INIT_LEVEL_WITH_MAP_UNLOADED while the
// level loads, then INIT_SESSION; this package's core setup uses the same
// names, plus GROUP_SCRIPT_BASIC and GROUP_GAMEMODE_STORY000 for script and
// story mode.
#ifndef RAGE9RE_RAGE_CONTENT_H_
#define RAGE9RE_RAGE_CONTENT_H_
#include <functional>
#include <map>

#include "rage9re/rage/archives.h"
#include "rage9re/rage/devices.h"
#include "rage9re/rage/world_data.h"

namespace rage9re {

class Content {
 public:
  // devices: user-supplied extracted folders searched before the packaged
  // archives (may be null).
  static std::unique_ptr<Content> Boot(
      const Mounts& mounts, const Devices* devices = nullptr,
      const std::function<void(const std::string&)>& progress = nullptr);

  // One file named by the package's startup content definition
  // (platformcrc:/data/startup, a PSIN document). `pack` marks a nested RPF9
  // archive that the startup mounts.
  struct StartupItem {
    std::string path;
    u32 hash32 = 0;
    u64 offset = 0;
    u32 stored = 0, unpacked = 0;
    bool resolved = false, pack = false;
  };

  Heightmap heightmap;
  TimeData time;
  WeatherData weather;
  std::string startupMovie;
  std::vector<StartupItem> startupContent;
  std::vector<std::string> report;

  // The session stages (INIT_SESSION, GROUP_SCRIPT_BASIC,
  // GROUP_GAMEMODE_STORY000) are applied when the session starts, after the
  // boot flow leaves, as the exe does.
  void runSession();
  // The timecycle of a weather type, read on first use and checked against its
  // cycle name.
  const Timecycle& weatherCycle(const WeatherType& type);
  // A file the content index locates, inflated (exposed for the census and
  // tools).
  std::vector<u8> file(const std::string& normalizedPath) const;
  static std::string Normalize(const std::string& path);

 private:
  struct DataFile {
    std::string path, type;
  };
  struct ChangeSet {
    std::string id;
    std::vector<DataFile> files;
  };

  Content(const Mounts& mounts, const Devices* devices)
      : mounts(mounts), devices(devices) {}
  bool located(const std::string& normalizedPath) const;
  void run(const std::function<void(const std::string&)>& progress);
  void applyStages(
      const std::vector<std::pair<std::string, std::vector<std::string>>>&
          stages,
      const std::function<void(const std::string&)>& progress);
  // Reads the package's PSIN startup definition (data/startup) and resolves the
  // paths it names through the archive's own decoded table, so no manual file
  // list is needed.
  void loadStartup();
  int load(const std::string& stage, const std::string& changeSet,
           const DataFile& file);
  bool tryReadChangeSet(const std::string& path, ChangeSet& set);
  static ChangeSet ParseChangeSet(const XmlNode& element);
  void registerSet(ChangeSet set);
  std::unique_ptr<XmlNode> xml(const std::string& key, const char* root) const;
  void log(const std::string& line);

  const Mounts& mounts;
  const Devices* devices;
  mutable int supplied = 0;  // files read from the supplied folders
  std::map<std::string, ChangeSet> changeSets;  // lower-case ids
  std::map<std::string, std::vector<std::string>>
      groups;  // lower-case setup group name -> ids
  std::map<std::string, Timecycle> timecycles;  // lower-case cycle names
  bool haveHeightmap = false, haveTime = false, haveWeather = false;
};

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_CONTENT_H_

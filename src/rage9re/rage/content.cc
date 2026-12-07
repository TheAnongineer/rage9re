// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/content.h"

#include <set>

#include "rage9re/core/inflate.h"
#include "rage9re/rage/cipher.h"
#include "rage9re/rage/toc.h"

namespace rage9re {

namespace {

const size_t MaxFileBytes = 8 << 20;

// The RPF9 tables of contents are encrypted, so manifest paths cannot be looked
// up by name. Files are located by their contents and listed by the path their
// manifest uses (common.rpf, package 1.0.2.1: normalised path -> start of its
// zlib chain). 19 core change sets and the script programs exist only in
// encrypted form; their references are reported.
const std::map<std::string, u64>& CommonFiles() {
  static const std::map<std::string, u64> index = [] {
    std::map<std::string, u64> files = {
        {"core:/setup2.xml", 0x64D000},
        {"core:/content.xml", 0x14000},
        {"core:/changesets/ccs_core_binks.meta", 0xB000},
        {"core:/changesets/ccs_core_buildingmovie_preset.meta", 0xBBA0},
        {"core:/changesets/ccs_core_credits.meta", 0xC000},
        {"core:/changesets/ccs_core_credits_movie.meta", 0xC160},
        {"core:/changesets/ccs_core_init_level_with_map_unloaded_misc.meta",
         0xC570},
        {"core:/changesets/ccs_core_language.meta", 0xD000},
        {"core:/changesets/ccs_core_rendertarget_preset.meta", 0x10A30},
        {"core:/changesets/ccs_core_stinger_binks.meta", 0x10B70},
        {"core:/changesets/ccs_core_vfx.meta", 0x12490},
        // The level's content file. No readable manifest names it (the level
        // list is in encrypted data), so it is keyed by level; its contents
        // name the americas level.
        {"level:americas", 0x129000},
        {"common:/data/levels/americas/area.meta", 0x12A000},
        {"common:/data/levels/americas/gameshapes.meta", 0x12F000},
        {"common:/data/levels/americas/interiors.meta", 0x130000},
        {"common:/data/levels/americas/ip.meta", 0x131000},
        {"common:/data/levels/americas/navmesh.meta", 0x143000},
        {"common:/data/levels/americas/props.meta", 0x1AF000},
        {"common:/data/levels/americas/terrain_island_01.meta", 0x1B0000},
        {"common:/data/levels/americas/water/content_water.meta", 0x1B1140},
        {"common:/data/anim/anim.meta", 0x61000},
        {"common:/data/anim/cinematic.meta", 0x637D0},
        {"common:/data/camera.meta", 0x67540},
        {"common:/data/common.meta", 0x69000},
        {"common:/data/effects/effects.meta", 0x77000},
        {"common:/data/timecycle/tc_files.meta", 0x31E000},
        {"common:/data/levels/americas/heightmap.dat", 0x12B000},
        {"common:/data/levels/americas/time.xml", 0x1B1000},
        {"common:/data/levels/americas/weather.xml", 0x207000},
    };
    // Timecycle keyframe files, each checked against its cycle name when read.
    const std::pair<const char*, u64> cycles[] = {
        {"calibration", 0x37E000},
        {"clouds", 0x385000},
        {"cloudscape_clear", 0x38C000},
        {"cloudscape_cloudless", 0x393000},
        {"cloudscape_hurricane", 0x39A000},
        {"cloudscape_mixed", 0x3A1000},
        {"cloudscape_mixed_heavy", 0x3A8000},
        {"cloudscape_scattered_clouds", 0x3AF000},
        {"cloudscape_thicklayer", 0x3B6000},
        {"cloudscape_thinlayer", 0x3BD000},
        {"cloudscape_tropical_storm", 0x3C4000},
        {"drizzle", 0x3CB000},
        {"fog", 0x3D2000},
        {"hail", 0x3D9000},
        {"highpressure", 0x3E0000},
        {"hurricane", 0x3E7000},
        {"misty", 0x3EE000},
        {"overcast", 0x3F5000},
        {"overcastdark", 0x3FC000},
        {"rain", 0x403000},
        {"sandstorm", 0x40A000},
        {"shower", 0x411000},
        {"sunny", 0x41C000},
        {"thunder", 0x423000},
        {"thunderstorm", 0x42A000},
    };
    for (const auto& cycle : cycles)
      files["common:/data/timecycle/w_" + std::string(cycle.first) + ".xml"] =
          cycle.second;
    return files;
  }();
  return index;
}

bool EndsWith(const std::string& text, const std::string& suffix) {
  return text.size() >= suffix.size() &&
         text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool ZlibAt(const u8* p, size_t available) {
  return available >= 2 && (p[0] & 15) == 8 && (p[0] >> 4) <= 7 &&
         ((u32(p[0]) << 8 | p[1]) % 31) == 0;
}

std::vector<u8> InflateChain(const std::vector<u8>& stored, size_t unpacked) {
  std::vector<u8> out(unpacked);
  size_t at = 0, produced = 0;
  while (produced < out.size() && at < stored.size()) {
    if (!ZlibAt(stored.data() + at, stored.size() - at))
      at = size_t(AlignUp(at, 16));
    if (at >= stored.size() || !ZlibAt(stored.data() + at, stored.size() - at))
      break;
    InflateResult r = InflateZlib(stored.data() + at, stored.size() - at,
                                  out.data() + produced, out.size() - produced);
    if (r.status != InflateStatus::Done &&
        r.status != InflateStatus::OutputFull)
      break;
    produced += r.produced;
    at += r.consumed;
    if (r.status == InflateStatus::OutputFull) break;
  }
  out.resize(produced);
  return out;
}

std::wstring ParentOf(const std::wstring& path) {
  const size_t slash = path.find_last_of(L"\\/");
  return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

// MurmurHash3 x64-128, seed 0, low 64 bits: the content table's name_hash64 of
// a mount path with its extension removed. Used to resolve the PSIN startup
// paths to archive entries.
u64 Murmur64(const std::string& text) {
  const u64 c1 = 0x87C37B91114253D5ull, c2 = 0x4CF5AD432745937Full;
  u64 h1 = 0, h2 = 0;
  const u8* data = reinterpret_cast<const u8*>(text.data());
  const size_t length = text.size(), blocks = length / 16;
  for (size_t i = 0; i < blocks; ++i) {
    u64 k1 = Load<u64>(data + i * 16), k2 = Load<u64>(data + i * 16 + 8);
    k1 *= c1;
    k1 = (k1 << 31) | (k1 >> 33);
    k1 *= c2;
    h1 ^= k1;
    h1 = (h1 << 27) | (h1 >> 37);
    h1 += h2;
    h1 = h1 * 5 + 0x52DCE729;
    k2 *= c2;
    k2 = (k2 << 33) | (k2 >> 31);
    k2 *= c1;
    h2 ^= k2;
    h2 = (h2 << 31) | (h2 >> 33);
    h2 += h1;
    h2 = h2 * 5 + 0x38495AB5;
  }
  u64 k1 = 0, k2 = 0;
  const u8* tail = data + blocks * 16;
  const size_t rest = length & 15;
  for (size_t i = 0; i < rest; ++i) {
    if (i < 8)
      k1 |= u64(tail[i]) << (8 * i);
    else
      k2 |= u64(tail[i]) << (8 * (i - 8));
  }
  if (rest > 8) {
    k2 *= c2;
    k2 = (k2 << 33) | (k2 >> 31);
    k2 *= c1;
    h2 ^= k2;
  }
  if (rest > 0) {
    k1 *= c1;
    k1 = (k1 << 31) | (k1 >> 33);
    k1 *= c2;
    h1 ^= k1;
  }
  h1 ^= length;
  h2 ^= length;
  h1 += h2;
  h2 += h1;
  auto fmix = [](u64 k) {
    k ^= k >> 33;
    k *= 0xFF51AFD7ED558CCDull;
    k ^= k >> 33;
    k *= 0xC4CEB9FE1A85EC53ull;
    k ^= k >> 33;
    return k;
  };
  h1 = fmix(h1);
  h2 = fmix(h2);
  return h1 + h2;
}

std::string WithoutExtension(std::string path) {
  const size_t dot = path.find_last_of('.'), slash = path.find_last_of('/');
  if (dot != std::string::npos && (slash == std::string::npos || dot > slash))
    path.erase(dot);
  return path;
}

// The startup definition is a PSIN document with a string table of mount paths.
void StartupPaths(const std::vector<u8>& bytes,
                  std::vector<std::string>& paths) {
  for (size_t i = 0; i < bytes.size();) {
    if (bytes[i] < 32 || bytes[i] > 126) {
      ++i;
      continue;
    }
    size_t j = i;
    while (j < bytes.size() && bytes[j] >= 32 && bytes[j] <= 126) ++j;
    std::string text(reinterpret_cast<const char*>(bytes.data() + i), j - i);
    i = j;
    if (text.rfind("$(target)/", 0) == 0 ||
        text.find(":/") != std::string::npos)
      paths.push_back(text);
  }
}

}  // namespace

void Content::loadStartup() {
  if (!mounts.has("data")) return;
  const Archive& data = mounts["data"];
  std::unique_ptr<PayloadCipher> cipher;
  try {
    cipher = PayloadCipher::Load(ParentOf(data.path()) +
                                 L"\\game_scarlett_master.exe");
  } catch (const std::exception& e) {
    log(std::string("Startup: payload cipher unavailable: ") + e.what());
    return;
  }
  std::unique_ptr<Toc> toc;
  try {
    toc = Toc::Decode(data, 0, *cipher);
  } catch (const std::exception& e) {
    log(std::string("Startup: data.rpf table not decoded: ") + e.what());
    return;
  }
  std::map<u32, const TocEntry*> byHash;
  std::map<u64, const TocEntry*> byHash64;
  for (const TocEntry& entry : toc->entries()) {
    if (entry.hash32) byHash.emplace(entry.hash32, &entry);
    if (entry.hash64) byHash64.emplace(entry.hash64, &entry);
  }
  auto definition = byHash.find(Joaat("data/startup"));
  if (definition == byHash.end()) {
    log("Startup: data/startup is not in data.rpf's table.");
    return;
  }
  const TocEntry* definition_entry = definition->second;
  std::vector<u8> stored =
      data.read(definition_entry->absolute, definition_entry->stored);
  if (definition_entry->protectedEntry)
    stored = cipher->decryptPrefix(definition_entry->protection.selector,
                                   definition_entry->protection.iv, stored,
                                   std::min<size_t>(0x800, stored.size()));
  std::vector<u8> bytes = InflateChain(stored, definition_entry->unpacked);
  if (bytes.size() < 4 || memcmp(bytes.data(), "PSIN", 4) != 0) {
    log("Startup: data/startup is not a PSIN document.");
    return;
  }
  std::vector<std::string> paths;
  StartupPaths(bytes, paths);
  size_t resolved = 0, packs = 0;
  for (std::string path : paths) {
    if (path.rfind("$(target)/", 0) == 0)
      path = path.substr(10);
    else if (size_t colon = path.find(":/"); colon != std::string::npos)
      path = path.substr(colon + 2);
    while (!path.empty() && path.front() == '/') path.erase(path.begin());
    if (path.empty()) continue;
    for (char& c : path)
      if (c == '\\') c = '/';
    StartupItem item;
    item.path = path;
    item.hash32 = Joaat(path.c_str());
    const TocEntry* member = nullptr;
    auto byPath = byHash.find(item.hash32);
    if (byPath != byHash.end()) {
      member = byPath->second;
    } else {
      auto byName = byHash64.find(Murmur64(WithoutExtension(path)));
      if (byName != byHash64.end()) member = byName->second;
    }
    if (member) {
      item.resolved = true;
      item.offset = member->absolute;
      item.stored = member->stored;
      item.unpacked = member->unpacked;
      if (!member->resource && member->stored >= 4) {
        std::vector<u8> head = data.read(member->absolute, 4);
        item.pack = head.size() == 4 && memcmp(head.data(), "9FPR", 4) == 0;
      }
      ++resolved;
      if (item.pack) ++packs;
    }
    startupContent.push_back(std::move(item));
  }
  log("Startup: murmur64(data/startup)=" + Hex(Murmur64("data/startup")) +
      ", hash64 entries " + std::to_string(byHash64.size()) + ".");
  for (const StartupItem& sample : startupContent)
    log(std::string("Startup: startup item ") + sample.path +
        (sample.resolved ? " (resolved)" : " (unresolved)") +
        (sample.pack ? " [pack]" : ""));
  for (const StartupItem& sample : startupContent)
    if (!sample.resolved) log("Startup: unresolved " + sample.path);
  log(
      Format("Startup: data/startup PSIN %zu bytes, %zu paths (%zu resolved, "
             "%zu packs).",
             bytes.size(), paths.size(), resolved, packs));
}

std::unique_ptr<Content> Content::Boot(
    const Mounts& mounts, const Devices* devices,
    const std::function<void(const std::string&)>& progress) {
  std::unique_ptr<Content> content(
      new Content(mounts, devices && devices->enabled() ? devices : nullptr));
  content->run(progress ? progress : [](const std::string&) {});
  return content;
}

void Content::run(const std::function<void(const std::string&)>& progress) {
  if (devices) {
    std::string names;
    for (const auto& device : devices->mounted())
      names += (names.empty() ? "" : ", ") + device.first + ":/";
    log("Supplied folders in " + Narrow(devices->root()) + ": " + names);
  }
  loadStartup();
  auto setup = xml("core:/setup2.xml", "SSetupData");
  if (setup->childValue("deviceName") != "core" ||
      setup->childValue("datFile") != "content.xml")
    throw Error("The core setup differs from package 1.0.2.1.");
  groups.clear();
  if (const XmlNode* list = setup->child("contentChangeSetGroups"))
    for (const XmlNode* item : list->all("Item")) {
      std::vector<std::string> ids;
      if (const XmlNode* sets = item->child("ContentChangeSets"))
        for (const XmlNode* id : sets->all("Item")) ids.push_back(id->value());
      groups[Lower(item->childValue("NameHash"))] = ids;
    }

  // Core content.xml includes its change sets by path.
  auto core = xml("core:/content.xml", "CDataFileMgr__ContentDef");
  int coreIncluded = 0, coreRead = 0;
  if (const XmlNode* included = core->child("includedChangesets"))
    for (const XmlNode* item : included->all("Item"))
      for (const XmlNode* path : item->all("loadPath")) {
        ++coreIncluded;
        ChangeSet set;
        if (tryReadChangeSet(path->text, set)) {
          registerSet(std::move(set));
          ++coreRead;
        }
      }
  log(Format("Core content.xml: %d of %d included change sets readable.",
             coreRead, coreIncluded));

  // The level's content file defines content sets inline and includes more by
  // path.
  auto level = xml("level:americas", "CDataFileMgr__ContentDef");
  int levelContentSets = 0;
  if (const XmlNode* sets = level->child("contentSets"))
    for (const XmlNode* item : sets->all("Item")) {
      registerSet(ParseChangeSet(*item));
      ++levelContentSets;
    }
  std::vector<std::string> levelSets;
  if (const XmlNode* includes = level->child("includedSets"))
    for (const XmlNode* path : includes->all("Item")) {
      ChangeSet included;
      if (tryReadChangeSet(path->text, included)) {
        levelSets.push_back(included.id);
        registerSet(std::move(included));
      } else {
        log("  level include " + path->value() + ": not located");
      }
    }
  log(Format("Level americas: %d content sets, %d included sets.",
             levelContentSets, int(levelSets.size())));

  // The level's own sets that no group names load with the level.
  std::set<std::string> grouped;
  for (const auto& group : groups)
    for (const std::string& id : group.second) grouped.insert(Lower(id));
  std::vector<std::string> levelStage = {"level_americas"};
  for (const std::string& id : levelSets)
    if (!grouped.count(Lower(id))) levelStage.push_back(id);

  auto group = [&](const char* name) {
    auto found = groups.find(Lower(name));
    return found == groups.end() ? std::vector<std::string>() : found->second;
  };
  std::vector<std::pair<std::string, std::vector<std::string>>> stages;
  for (const char* name :
       {"GROUP_EARLY", "GROUP_DEFAULT", "INIT_LEVEL_WITH_MAP_UNLOADED_PRE",
        "INIT_LEVEL_WITH_MAP_UNLOADED"})
    stages.emplace_back(name, group(name));
  stages.emplace_back("LEVEL americas", levelStage);
  applyStages(stages, progress);
  if (devices)
    log(Format("Files read from the supplied folders: %d.", supplied));
  if (!haveHeightmap || !haveTime || !haveWeather)
    throw Error(
        "The level content did not provide its heightmap, time and weather "
        "files.");
}

void Content::applyStages(
    const std::vector<std::pair<std::string, std::vector<std::string>>>& stages,
    const std::function<void(const std::string&)>& progress) {
  for (const auto& stage : stages) {
    progress(stage.first);
    int unavailable = 0, loaded = 0, registered = 0, unresolved = 0;
    for (const std::string& id : stage.second) {
      auto found = changeSets.find(Lower(id));
      if (found == changeSets.end()) {
        ++unavailable;
        continue;
      }
      for (const DataFile& file : found->second.files) {
        switch (load(stage.first, found->second.id, file)) {
          case 0:
            ++loaded;
            break;
          case 1:
            ++registered;
            break;
          default:
            ++unresolved;
            break;
        }
      }
    }
    log(
        Format("%s: %d change sets (%d not readable); data files: %d loaded, "
               "%d registered without a loader, %d not located.",
               stage.first.c_str(), int(stage.second.size()), unavailable,
               loaded, registered, unresolved));
  }
}

void Content::runSession() {
  // The exe applies these when the session starts (after the boot_flow app
  // leaves), not during the startup: stages 6..9 of its ten content stages.
  auto group = [&](const char* name) {
    auto found = groups.find(Lower(name));
    return found == groups.end() ? std::vector<std::string>() : found->second;
  };
  std::vector<std::pair<std::string, std::vector<std::string>>> stages;
  for (const char* name :
       {"INIT_SESSION", "GROUP_SCRIPT_BASIC", "GROUP_GAMEMODE_STORY000"})
    stages.emplace_back(name, group(name));
  applyStages(stages, [](const std::string&) {});
}

bool Content::located(const std::string& normalizedPath) const {
  return (devices && !devices->resolve(normalizedPath).empty()) ||
         CommonFiles().count(normalizedPath) != 0;
}

// Returns 0 when loaded, 1 when registered for a type without a loader, 2 when
// not located.
int Content::load(const std::string& stage, const std::string& changeSet,
                  const DataFile& file) {
  std::string path = Normalize(file.path);
  std::string type = !file.type.empty()
                         ? file.type
                         : (EndsWith(path, ".rpf") ? "RPF_FILE" : "UNTYPED");
  bool located = this->located(path);
  if (type == "WORLD_HEIGHTMAP_FILE") {
    if (!located) return 2;
    heightmap = Heightmap::Parse(this->file(path));
    haveHeightmap = true;
    log(
        Format("  %s: %d x %d cells of %.0f m, x %.0f..%.0f, y %.0f..%.0f, z "
               "%.0f..%.0f",
               file.path.c_str(), heightmap.columns, heightmap.rows,
               heightmap.cellWidth(), heightmap.minX, heightmap.maxX,
               heightmap.minY, heightmap.maxY, heightmap.minZ, heightmap.maxZ));
    return 0;
  }
  if (type == "TIME_FILE") {
    if (!located) return 2;
    time = TimeData::Parse(*xml(path, "time_data"));
    haveTime = true;
    std::string hours;
    for (float hour : time.hours)
      hours += Format(hours.empty() ? "%02d" : " %02d", int(hour));
    log(Format("  %s: %d keyframes (%s)", file.path.c_str(),
               int(time.hours.size()), hours.c_str()));
    return 0;
  }
  if (type == "WEATHER_FILE") {
    if (!located) return 2;
    weather = WeatherData::Parse(*xml(path, "CContentsOfWeatherXmlFile"));
    haveWeather = true;
    log(Format("  %s: %d weather types, %d timecycle files", file.path.c_str(),
               int(weather.types.size()), int(weather.timeCycleFiles.size())));
    return 0;
  }
  if (type == "BINK_FILE" && stage == "GROUP_EARLY" &&
      changeSet == "core_stinger_binks")
    startupMovie = file.path;
  return 1;
}

const Timecycle& Content::weatherCycle(const WeatherType& type) {
  std::string key = Lower(type.timeCycleName);
  auto found = timecycles.find(key);
  if (found != timecycles.end()) return found->second;
  std::string file;
  for (const std::string& path : weather.timeCycleFiles)
    if (EndsWith(Normalize(path), "/w_" + key + ".xml")) {
      file = path;
      break;
    }
  if (file.empty())
    throw Error("WEATHER.XML lists no timecycle file for " +
                type.timeCycleName + ".");
  Timecycle cycle = Timecycle::Parse(
      *xml(Normalize(file), "timecycle_keyframe_data"), time.hours.size());
  if (Lower(cycle.name) != key)
    throw Error(file + " holds cycle " + cycle.name + ", not " +
                type.timeCycleName + ".");
  return timecycles.emplace(key, std::move(cycle)).first->second;
}

bool Content::tryReadChangeSet(const std::string& path, ChangeSet& set) {
  std::string key = Normalize(path);
  if (!located(key)) return false;
  set = ParseChangeSet(*xml(key, "CDataFileMgr__ContentChangeSetDef"));
  return true;
}

Content::ChangeSet Content::ParseChangeSet(const XmlNode& element) {
  ChangeSet set;
  set.id = element.childValue("id");
  if (set.id.empty()) throw Error("A content change set has no id.");
  if (const XmlNode* list = element.child("fileList"))
    for (const XmlNode* item : list->all("Item")) {
      std::string name = item->childValue("filename");
      if (name.empty()) continue;
      set.files.push_back(DataFile{name, item->childValue("fileType")});
    }
  return set;
}

void Content::registerSet(ChangeSet set) {
  std::string key = Lower(set.id);
  if (changeSets.count(key))
    throw Error("Duplicate content change set " + set.id + ".");
  changeSets.emplace(key, std::move(set));
}

// Manifest paths use $(common) and $(root) variables, mixed case and either
// slash.
std::string Content::Normalize(const std::string& path) {
  std::string result = Trim(path);
  std::replace(result.begin(), result.end(), '\\', '/');
  std::string lower = Lower(result);
  if (lower.compare(0, 9, "$(common)") == 0)
    result = "common:" + result.substr(9);
  else if (lower.compare(0, 7, "$(root)") == 0)
    result = "core:" + result.substr(7);
  return Lower(result);
}

std::vector<u8> Content::file(const std::string& normalizedPath) const {
  if (devices && !devices->resolve(normalizedPath).empty()) {
    ++supplied;
    return devices->read(normalizedPath);
  }
  auto found = CommonFiles().find(normalizedPath);
  if (found == CommonFiles().end())
    throw Error(normalizedPath + " is not located in the package.");
  return ReadChain(mounts["common"], found->second, MaxFileBytes);
}

std::unique_ptr<XmlNode> Content::xml(const std::string& key,
                                      const char* root) const {
  auto element = ParseXml(file(key), key);
  if (element->name != root)
    throw Error(key + " is " + element->name + ", expected " + root + ".");
  return element;
}

void Content::log(const std::string& line) {
  report.push_back(line);
  Log("%s", line.c_str());
}

}  // namespace rage9re

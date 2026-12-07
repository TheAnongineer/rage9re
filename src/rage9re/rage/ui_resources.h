// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The UI framework's resources (fwui): the RBF0 documents in data.rpf. Their
// names are in the encrypted table of contents, so they are found by content: a
// scan for zlib streams that start with "RBF0" (cached in the data directory),
// then each document is indexed by its root element and its own <Id> (prefabs:
// "hud/feeds/help/help_template") or <Name> ("MV_HUD").
#ifndef RAGE9RE_RAGE_UI_RESOURCES_H_
#define RAGE9RE_RAGE_UI_RESOURCES_H_
#include "rage9re/core/xml.h"
#include "rage9re/rage/archives.h"

namespace rage9re {

struct UiResourceInfo {
  u64 offset = 0;
  std::string root, id, name;
};

class UiResources {
 public:
  // Builds the index; scans data.rpf when the cache is missing or out of date.
  void load(const Archive& data);
  size_t count() const { return index.size(); }
  const std::vector<UiResourceInfo>& all() const { return index; }

  const XmlNode* document(size_t i) const;  // parsed on first use
  const XmlNode* prefab(
      const std::string& id) const;  // rage__fwuiPrefab by <Id>
  const XmlNode* named(const std::string& root, const std::string& name) const;
  const XmlNode* first(
      const std::string& root) const;  // e.g. rage__SafeframeConfig
  // The UI motion table (a PSO naming MOTION_DURATION_* and the HUD fade
  // durations), raw bytes.
  std::vector<u8> motionTable() const;

 private:
  void scan(const Archive& data);
  void describe(const Archive& data);
  std::wstring cachePath(const Archive& data) const;

  const Archive* archive = nullptr;
  std::vector<UiResourceInfo> index;
  mutable std::vector<std::unique_ptr<XmlNode>> parsed;
};

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_UI_RESOURCES_H_

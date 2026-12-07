// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// fwui flow blocks: the UI framework's hierarchical state machines
// (rage__fwuiFlowBlock RBF0 documents). The game's menus and its startup are
// flows; the executable supplies the engine and the state types, the data
// supplies the graphs.
//   <rage__fwuiFlowBlock> ID, ExitPoints/Item/ID (and EntryPoints), FlowRoot: a
//   node tree. node: ID, State type="..." (the state type and its fields),
//   LinkMap/Item key="..." ->
//     TargetPath/pathElements/Item..., Children/Item (child nodes).
//   A target path is relative to the node that owns the link map: "^" steps to
//   the parent, a name steps to that child; a single element naming one of the
//   block's exit points leaves the block through it.
// UI documents (screens, prefabs, flow blocks) are extension-11 files in
// data.rpf's nested UI archive; the content table's name_hash32 is joaat of the
// document's path inside the UI folder without extension
// ("settings_menu/flow/settings_flow"). Some documents are stored encrypted;
// they are not decrypted here (a decrypted copy supplied with --decrypted is
// used instead).
#ifndef RAGE9RE_RAGE_UI_FLOW_H_
#define RAGE9RE_RAGE_UI_FLOW_H_
#include <map>

#include "rage9re/core/xml.h"
#include "rage9re/rage/content_table.h"

namespace rage9re {

struct FlowNode {
  std::string id;
  std::string
      type;  // state type ("StateToggleFade", "rage__StateResourceLoader", ...)
  const XmlNode* state = nullptr;  // the <State> element: the state's fields
  std::vector<std::pair<std::string, std::vector<std::string>>>
      links;  // key -> path elements
  std::vector<std::unique_ptr<FlowNode>> children;
  FlowNode* parent = nullptr;

  const FlowNode* child(const std::string& childId) const;
  const std::vector<std::string>* link(const std::string& key) const;
  std::string field(
      const char* name) const;  // a field's text or value attribute
  bool flag(const char* name, bool fallback) const;  // a boolean field
  std::string path() const;  // ids from the root, joined by '/'
};

struct FlowBlock {
  std::string id;
  std::vector<std::string> exits;
  // Entry points: an ID and the path from the root to the state the block
  // starts in.
  std::vector<std::pair<std::string, std::vector<std::string>>> entries;
  std::unique_ptr<FlowNode> root;
  std::unique_ptr<XmlNode> document;  // owns the fields the nodes point into
  bool isExit(const std::string& name) const;
  // Parses a rage__fwuiFlowBlock document; null when it is not one.
  static std::unique_ptr<FlowBlock> Parse(std::unique_ptr<XmlNode> document);
};

class UiDocuments {
 public:
  // Indexes data.rpf's UI documents through the content table; decrypted is the
  // --decrypted folder (documents there are looked up as <path>.rbf or
  // <hash>.rbf).
  UiDocuments(const ContentTable& table, const std::wstring& decrypted);
  static u32 Hash(const std::string& path);  // joaat of the lower-cased path
  bool has(u32 hash) const { return entries.count(hash) != 0; }
  // The parsed document, or null when absent or unreadable (encrypted without a
  // decrypted copy).
  std::unique_ptr<XmlNode> load(const std::string& path) const;
  std::unique_ptr<XmlNode> load(
      u32 hash, const std::string& pathForDecrypted = std::string()) const;
  // Why the last load of this hash failed ("absent", "encrypted", "not RBF0"),
  // for the log.
  std::string status(u32 hash) const;
  // Absolute data.rpf offset of a document (to match the UI resource index), 0
  // when absent.
  u64 offsetOf(u32 hash) const;
  size_t size() const { return entries.size(); }

 private:
  const ContentTable& table;
  std::wstring decrypted;
  std::map<u32, const ContentEntry*> entries;
};

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_UI_FLOW_H_

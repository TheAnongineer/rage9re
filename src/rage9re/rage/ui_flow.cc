// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/ui_flow.h"

#include <fstream>

#include "rage9re/rage/rbf.h"

namespace rage9re {

namespace {
std::unique_ptr<FlowNode> ParseNode(const XmlNode& element, FlowNode* parent) {
  auto node = std::make_unique<FlowNode>();
  node->parent = parent;
  node->id = element.childValue("ID");
  if (const XmlNode* state = element.child("State")) {
    node->state = state;
    if (const std::string* type = state->attribute("type")) node->type = *type;
  }
  if (const XmlNode* map = element.child("LinkMap"))
    for (const auto& item : map->children) {
      const std::string* key = item->attribute("key");
      if (!key) continue;
      std::vector<std::string> path;
      if (const XmlNode* target = item->child("TargetPath"))
        if (const XmlNode* elements = target->child("pathElements"))
          for (const auto& e : elements->children) path.push_back(e->value());
      node->links.push_back({*key, path});
    }
  if (const XmlNode* children = element.child("Children"))
    for (const auto& item : children->children)
      node->children.push_back(ParseNode(*item, node.get()));
  return node;
}
}  // namespace

const FlowNode* FlowNode::child(const std::string& childId) const {
  for (const auto& c : children)
    if (c->id == childId) return c.get();
  return nullptr;
}

const std::vector<std::string>* FlowNode::link(const std::string& key) const {
  for (const auto& l : links)
    if (l.first == key) return &l.second;
  return nullptr;
}

std::string FlowNode::field(const char* name) const {
  if (!state) return std::string();
  const XmlNode* f = state->child(name);
  if (!f) return std::string();
  if (const std::string* v = f->attribute("value")) return *v;
  return f->value();
}

bool FlowNode::flag(const char* name, bool fallback) const {
  std::string v = Lower(field(name));
  if (v.empty()) return fallback;
  return v == "true" || v == "1";
}

std::string FlowNode::path() const {
  std::string p = id;
  for (const FlowNode* n = parent; n; n = n->parent) p = n->id + "/" + p;
  return p;
}

bool FlowBlock::isExit(const std::string& name) const {
  return std::find(exits.begin(), exits.end(), name) != exits.end();
}

std::unique_ptr<FlowBlock> FlowBlock::Parse(std::unique_ptr<XmlNode> document) {
  if (!document || document->name != "rage__fwuiFlowBlock") return nullptr;
  auto block = std::make_unique<FlowBlock>();
  block->id = document->childValue("ID");
  if (const XmlNode* exits = document->child("ExitPoints"))
    for (const auto& e : exits->children)
      block->exits.push_back(e->childValue("ID"));
  if (const XmlNode* entries = document->child("EntryPoints"))
    for (const auto& e : entries->children) {
      std::vector<std::string> path;
      if (const XmlNode* target = e->child("TargetPath"))
        if (const XmlNode* elements = target->child("pathElements"))
          for (const auto& p : elements->children) path.push_back(p->value());
      block->entries.push_back({e->childValue("ID"), path});
    }
  const XmlNode* root = document->child("FlowRoot");
  if (!root) return nullptr;
  block->root = ParseNode(*root, nullptr);
  block->document = std::move(document);
  return block;
}

u32 UiDocuments::Hash(const std::string& path) {
  return Joaat(path.c_str(), true);
}

UiDocuments::UiDocuments(const ContentTable& table,
                         const std::wstring& decrypted)
    : table(table), decrypted(decrypted) {
  // Extension-11 files of data.rpf's nested archives that carry a path hash.
  for (const ContentEntry& e : table.entries())
    if (!e.resource && e.extension == 11 && e.hash32 &&
        Lower(table.sourceOf(e)) == "data.rpf")
      entries.emplace(e.hash32, &e);
}

u64 UiDocuments::offsetOf(u32 hash) const {
  auto it = entries.find(hash);
  return it == entries.end() ? 0 : it->second->offset;
}

std::unique_ptr<XmlNode> UiDocuments::load(const std::string& path) const {
  return load(Hash(path), path);
}

std::unique_ptr<XmlNode> UiDocuments::load(
    u32 hash, const std::string& pathForDecrypted) const {
  auto it = entries.find(hash);
  std::vector<u8> bytes;
  if (it != entries.end() && table.readFile(*it->second, bytes) &&
      IsRbf(bytes.data(), bytes.size()))
    return ParseRbf(bytes, Format("ui %08X", hash));
  // A decrypted copy supplied by the user, by path or by hash.
  if (!decrypted.empty()) {
    std::vector<std::wstring> candidates;
    if (!pathForDecrypted.empty()) {
      std::string p = pathForDecrypted;
      for (char& c : p)
        if (c == '/') c = '\\';
      candidates.push_back(decrypted + L"\\ui\\" + Widen(p) + L".rbf");
      candidates.push_back(decrypted + L"\\" + Widen(p) + L".rbf");
    }
    candidates.push_back(decrypted + L"\\ui\\" + Widen(Format("%08x", hash)) +
                         L".rbf");
    for (const std::wstring& candidate : candidates) {
      std::ifstream in(candidate, std::ios::binary);
      if (!in) continue;
      std::vector<u8> data((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
      if (IsRbf(data.data(), data.size()))
        return ParseRbf(data, Narrow(candidate));
    }
  }
  return nullptr;
}

std::string UiDocuments::status(u32 hash) const {
  auto it = entries.find(hash);
  if (it == entries.end()) return "absent";
  std::vector<u8> bytes;
  if (!table.readFile(*it->second, bytes))
    return "encrypted (stored bytes neither zlib nor raw)";
  return IsRbf(bytes.data(), bytes.size()) ? "readable" : "not RBF0";
}

}  // namespace rage9re

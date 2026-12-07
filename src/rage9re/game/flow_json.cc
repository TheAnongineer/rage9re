// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>

#include "rage9re/core/common.h"
#include "rage9re/rage/content_table.h"
#include "rage9re/rage/rbf.h"
#include "rage9re/rage/ui_flow.h"

namespace rage9re {
namespace {

std::string Json(const std::string& value) {
  std::string out = "\"";
  for (unsigned char c : value) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\b':
        out += "\\b";
        break;
      case '\f':
        out += "\\f";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (c < 0x20)
          out += Format("\\u%04x", c);
        else
          out += char(c);
    }
  }
  return out + "\"";
}

std::string Hex32(u32 value) { return Format("0x%08X", value); }

void XmlJson(std::ostream& out, const XmlNode& node, int indent) {
  std::string pad(size_t(indent) * 2, ' ');
  out << pad << "{\"name\":" << Json(node.name);
  if (!node.attributes.empty()) {
    out << ",\"attributes\":{";
    for (size_t i = 0; i < node.attributes.size(); ++i) {
      if (i) out << ",";
      out << Json(node.attributes[i].first) << ":"
          << Json(node.attributes[i].second);
    }
    out << "}";
  }
  std::string text = Trim(node.text);
  if (!text.empty()) out << ",\"text\":" << Json(text);
  if (!node.children.empty()) {
    out << ",\"children\":[\n";
    for (size_t i = 0; i < node.children.size(); ++i) {
      XmlJson(out, *node.children[i], indent + 1);
      out << (i + 1 == node.children.size() ? "\n" : ",\n");
    }
    out << pad << "]";
  }
  out << "}";
}

void ResourceJson(std::ostream& out, const std::string& name,
                  const std::string& type, const UiDocuments& documents,
                  const ContentTable& table, int indent) {
  const u32 hash = UiDocuments::Hash(name);
  const std::string pad(size_t(indent) * 2, ' ');
  out << pad << "{\"name\":" << Json(name) << ",\"type\":" << Json(type)
      << ",\"hash32\":" << Json(Hex32(hash))
      << ",\"status\":" << Json(documents.status(hash));
  const ContentEntry* found = nullptr;
  for (const ContentEntry& entry : table.entries())
    if (entry.hash32 == hash && entry.extension == 11 && !entry.resource) {
      found = &entry;
      break;
    }
  if (found) {
    out << ",\"archive\":" << found->archive << ",\"offset\":" << found->offset
        << ",\"stored\":" << found->stored
        << ",\"unpacked\":" << found->unpacked
        << ",\"extension\":" << unsigned(found->extension);
  } else {
    out << ",\"archive\":null";
  }
  out << "}";
}

void CollectResources(
    const XmlNode& state,
    std::vector<std::pair<std::string, std::string>>& resources) {
  const XmlNode* list = state.child("Resources");
  if (!list) return;
  for (const auto& item : list->children) {
    std::string name = item->childValue("Name");
    if (name.empty()) continue;
    const std::string* type = item->attribute("type");
    resources.push_back({name, type ? *type : std::string()});
  }
}

void CollectResources(
    const FlowNode& node,
    std::vector<std::pair<std::string, std::string>>& resources) {
  if (node.state) CollectResources(*node.state, resources);
  for (const auto& child : node.children) CollectResources(*child, resources);
}

void FlowNodeJson(std::ostream& out, const FlowNode& node, int indent) {
  const std::string pad(size_t(indent) * 2, ' ');
  out << pad << "{\"id\":" << Json(node.id) << ",\"type\":" << Json(node.type);
  out << ",\"path\":" << Json(node.path());
  if (node.state) {
    out << ",\"state\":\n";
    XmlJson(out, *node.state, indent + 1);
  }
  if (!node.links.empty()) {
    out << ",\"links\":{";
    for (size_t i = 0; i < node.links.size(); ++i) {
      if (i) out << ",";
      out << Json(node.links[i].first) << ":[";
      for (size_t j = 0; j < node.links[i].second.size(); ++j) {
        if (j) out << ",";
        out << Json(node.links[i].second[j]);
      }
      out << "]";
    }
    out << "}";
  }
  if (!node.children.empty()) {
    out << ",\"children\":[\n";
    for (size_t i = 0; i < node.children.size(); ++i) {
      FlowNodeJson(out, *node.children[i], indent + 1);
      out << (i + 1 == node.children.size() ? "\n" : ",\n");
    }
    out << pad << "]";
  }
  out << "}";
}

}  // namespace

int RunFlowJson(const std::wstring& package, const std::wstring& decrypted,
                const std::string& path, const std::string& output) {
  std::unique_ptr<ContentTable> table = ContentTable::Open(package);
  if (!table) {
    Log("rpf9_content_table.sqlite is not in %s.", Narrow(package).c_str());
    return 2;
  }
  UiDocuments documents(*table, decrypted);
  std::unique_ptr<XmlNode> document = documents.load(path);
  if (!document) {
    Log("flow document %s is unavailable (%s).", path.c_str(),
        documents.status(UiDocuments::Hash(path)).c_str());
    return 1;
  }
  std::unique_ptr<FlowBlock> block;
  const bool isFlow = document->name == "rage__fwuiFlowBlock";
  if (isFlow) block = FlowBlock::Parse(std::move(document));

  const u32 hash = UiDocuments::Hash(path);
  const ContentEntry* entry = nullptr;
  for (const ContentEntry& candidate : table->entries())
    if (candidate.hash32 == hash && candidate.extension == 11 &&
        !candidate.resource) {
      entry = &candidate;
      break;
    }
  std::vector<u8> bytes;
  bool readable = entry && table->readFile(*entry, bytes) &&
                  IsRbf(bytes.data(), bytes.size());
  const bool wide =
      readable && bytes.size() >= 6 && bytes[4] == 0xFB && bytes[5] == 0xFF;
  const u16 version =
      readable && bytes.size() >= 8 ? Load<u16>(bytes.data() + 6) : 0;

  std::ofstream file;
  if (!output.empty()) {
    file.open(Widen(output), std::ios::binary | std::ios::trunc);
    if (!file) {
      Log("cannot write %s.", output.c_str());
      return 1;
    }
  }
  std::ostream& out = output.empty() ? std::cout : file;
  std::vector<std::pair<std::string, std::string>> resources;
  if (block) CollectResources(*block->root, resources);

  out << "{\n";
  out << "  \"path\":" << Json(path) << ",\n";
  out << "  \"hash32\":" << Json(Hex32(hash)) << ",\n";
  out << "  \"source\":" << Json(documents.status(hash)) << ",\n";
  out << "  \"format\":{\"magic\":\"RBF0\",\"wide\":"
      << (wide ? "true" : "false") << ",\"version\":" << version
      << ",\"bytes\":" << (readable ? bytes.size() : 0) << "}";
  if (entry) {
    out << ",\n  \"entry\":{\"archive\":" << entry->archive
        << ",\"offset\":" << entry->offset << ",\"stored\":" << entry->stored
        << ",\"unpacked\":" << entry->unpacked
        << ",\"extension\":" << unsigned(entry->extension) << "}";
  } else {
    out << ",\n  \"entry\":null";
  }
  if (block) {
    out << ",\n  \"flow\":{\"id\":" << Json(block->id) << ",\"entries\":[";
    for (size_t i = 0; i < block->entries.size(); ++i) {
      if (i) out << ",";
      out << "{\"id\":" << Json(block->entries[i].first) << ",\"path\":[";
      for (size_t j = 0; j < block->entries[i].second.size(); ++j) {
        if (j) out << ",";
        out << Json(block->entries[i].second[j]);
      }
      out << "]}";
    }
    out << "],\"exits\":[";
    for (size_t i = 0; i < block->exits.size(); ++i) {
      if (i) out << ",";
      out << Json(block->exits[i]);
    }
    out << "],\n    \"root\":\n";
    FlowNodeJson(out, *block->root, 3);
    out << "\n  }";
  } else {
    out << ",\n  \"flow\":null,\n  \"document\":\n";
    XmlJson(out, *document, 2);
  }
  out << ",\n  \"resources\":[\n";
  for (size_t i = 0; i < resources.size(); ++i) {
    ResourceJson(out, resources[i].first, resources[i].second, documents,
                 *table, 2);
    out << (i + 1 == resources.size() ? "\n" : ",\n");
  }
  out << "  ]\n}\n";
  return 0;
}

}  // namespace rage9re

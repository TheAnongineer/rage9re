// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/rbf.h"

namespace rage9re {

bool IsRbf(const u8* data, size_t size) {
  return size >= 4 && memcmp(data, "RBF0", 4) == 0;
}

std::unique_ptr<XmlNode> ParseRbf(const std::vector<u8>& data,
                                  const std::string& source) {
  const u8* d = data.data();
  const size_t n = data.size();
  if (!IsRbf(d, n)) throw Error(source + " is not an RBF0 resource.");
  size_t pos = 4;
  auto fail = [&](const char* what) {
    throw Error(Format("%s: RBF0 %s at 0x%zX.", source.c_str(), what, pos));
  };
  auto need = [&](size_t bytes) {
    if (pos + bytes > n) fail("is truncated");
  };
  auto readU16 = [&]() {
    need(2);
    rage9re::u16 v = Load<rage9re::u16>(d + pos);
    pos += 2;
    return v;
  };
  const bool wide = n >= 6 && d[4] == 0xFB && d[5] == 0xFF;

  std::vector<std::string> names;
  std::unique_ptr<XmlNode> root;
  struct Open {
    XmlNode* node;
    int attributes;
  };
  std::vector<Open> stack;

  while (pos < n) {
    rage9re::u16 token = readU16();
    if (token == 0xFFFB) {
      need(2);
      pos += 2;
      continue;
    }
    if (token == 0xFFFF) {
      if (stack.empty()) fail("closes an element that is not open");
      stack.pop_back();
      continue;
    }
    if (token == 0xFFFD) {
      need(4);
      u32 length = Load<u32>(d + pos);
      pos += 4;
      need(length);
      size_t end = pos + length;
      while (end > pos && d[end - 1] == 0) --end;
      if (!stack.empty())
        stack.back().node->text.append(reinterpret_cast<const char*>(d + pos),
                                       end - pos);
      pos += length;
      continue;
    }
    size_t index = token & 0xFFF;
    int kind = token >> 12;
    if (index == names.size()) {
      size_t length = readU16();
      need(length);
      names.emplace_back(reinterpret_cast<const char*>(d + pos), length);
      pos += length;
    } else if (index > names.size()) {
      fail("uses a name before defining it");
    }
    const std::string& name = names[index];

    if (kind == 0) {
      need(6);
      int attributes = Load<rage9re::u16>(d + pos + 4);
      pos += 6;
      auto node = std::make_unique<XmlNode>();
      node->name = name;
      XmlNode* raw = node.get();
      if (stack.empty()) {
        if (root) fail("has a second root element");
        root = std::move(node);
      } else {
        stack.back().node->children.push_back(std::move(node));
      }
      stack.push_back({raw, attributes});
      continue;
    }

    std::string value;
    switch (kind) {
      case 1:
        if (wide) {
          need(8);
          value = Format("%lld", (long long)Load<int64_t>(d + pos));
          pos += 8;
        } else {
          need(4);
          value = Format("%u", Load<u32>(d + pos));
          pos += 4;
        }
        break;
      case 2:
        value = "true";
        break;
      case 3:
        value = "false";
        break;
      case 4:
        if (wide) {
          need(8);
          value = Format("%.9g", Load<double>(d + pos));
          pos += 8;
        } else {
          need(4);
          value = Format("%.9g", double(Load<float>(d + pos)));
          pos += 4;
        }
        break;
      case 5:
        need(12);
        value = Format("%g,%g,%g", double(Load<float>(d + pos)),
                       double(Load<float>(d + pos + 4)),
                       double(Load<float>(d + pos + 8)));
        pos += 12;
        break;
      case 6: {
        size_t length = readU16();
        need(length);
        value.assign(reinterpret_cast<const char*>(d + pos), length);
        pos += length;
        break;
      }
      default:
        fail("has an unknown value type");
    }
    if (stack.empty()) fail("has a value outside any element");
    Open& top = stack.back();
    if (top.attributes > 0) {
      top.node->attributes.emplace_back(name, value);
      --top.attributes;
    } else {
      auto child = std::make_unique<XmlNode>();
      child->name = name;
      child->attributes.emplace_back("value", value);
      top.node->children.push_back(std::move(child));
    }
  }
  if (!stack.empty()) fail("ends with elements still open");
  if (!root) fail("has no root element");
  return root;
}

}  // namespace rage9re

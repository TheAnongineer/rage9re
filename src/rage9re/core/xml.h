// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// A small XML reader for the package's manifests and data files (setup2.xml,
// content.xml, change sets, timecycle and weather files). Elements, attributes,
// text, comments, CDATA and the predefined/numeric entities are supported; DTDs
// are rejected.
#ifndef RAGE9RE_CORE_XML_H_
#define RAGE9RE_CORE_XML_H_
#include "rage9re/core/common.h"

namespace rage9re {

struct XmlNode {
  std::string name;
  std::vector<std::pair<std::string, std::string>> attributes;
  std::vector<std::unique_ptr<XmlNode>> children;
  std::string text;  // character data directly inside this element

  const XmlNode* child(const char* childName) const;
  std::vector<const XmlNode*> all(const char* childName) const;
  const std::string* attribute(const char* attributeName) const;
  std::string value() const { return Trim(text); }
  // child(name)->value(), or an empty string.
  std::string childValue(const char* childName) const;
};

std::unique_ptr<XmlNode> ParseXml(const std::vector<u8>& data,
                                  const std::string& source);

}  // namespace rage9re

#endif  // RAGE9RE_CORE_XML_H_

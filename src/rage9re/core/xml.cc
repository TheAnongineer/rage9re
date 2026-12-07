// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/core/xml.h"

namespace rage9re {

const XmlNode* XmlNode::child(const char* childName) const {
  for (const auto& node : children)
    if (node->name == childName) return node.get();
  return nullptr;
}

std::vector<const XmlNode*> XmlNode::all(const char* childName) const {
  std::vector<const XmlNode*> result;
  for (const auto& node : children)
    if (node->name == childName) result.push_back(node.get());
  return result;
}

const std::string* XmlNode::attribute(const char* attributeName) const {
  for (const auto& pair : attributes)
    if (pair.first == attributeName) return &pair.second;
  return nullptr;
}

std::string XmlNode::childValue(const char* childName) const {
  const XmlNode* node = child(childName);
  return node ? node->value() : std::string();
}

namespace {

class Parser {
  const char* p;
  const char* end;
  const std::string& source;

  [[noreturn]] void fail(const char* what) const {
    throw Error(source + ": XML " + what);
  }
  bool at(const char* text) const {
    size_t n = strlen(text);
    return size_t(end - p) >= n && memcmp(p, text, n) == 0;
  }
  void skipSpace() {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n'))
      ++p;
  }
  void skipPast(const char* terminator) {
    size_t n = strlen(terminator);
    while (size_t(end - p) >= n) {
      if (memcmp(p, terminator, n) == 0) {
        p += n;
        return;
      }
      ++p;
    }
    fail("is truncated");
  }
  static bool nameChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' ||
           c == ':' || u8(c) >= 0x80;
  }
  std::string name() {
    const char* begin = p;
    while (p < end && nameChar(*p)) ++p;
    if (p == begin) fail("expects a name");
    return std::string(begin, p);
  }
  void appendCodepoint(std::string& out, u32 c) {
    if (c < 0x80)
      out += char(c);
    else if (c < 0x800) {
      out += char(0xC0 | (c >> 6));
      out += char(0x80 | (c & 63));
    } else if (c < 0x10000) {
      out += char(0xE0 | (c >> 12));
      out += char(0x80 | ((c >> 6) & 63));
      out += char(0x80 | (c & 63));
    } else {
      out += char(0xF0 | (c >> 18));
      out += char(0x80 | ((c >> 12) & 63));
      out += char(0x80 | ((c >> 6) & 63));
      out += char(0x80 | (c & 63));
    }
  }
  void decodeInto(std::string& out, const char* begin, const char* finish) {
    for (const char* q = begin; q < finish; ++q) {
      if (*q != '&') {
        out += *q;
        continue;
      }
      const char* semi =
          static_cast<const char*>(memchr(q, ';', size_t(finish - q)));
      if (!semi) fail("has an unterminated entity");
      std::string entity(q + 1, semi);
      if (entity == "lt")
        out += '<';
      else if (entity == "gt")
        out += '>';
      else if (entity == "amp")
        out += '&';
      else if (entity == "quot")
        out += '"';
      else if (entity == "apos")
        out += '\'';
      else if (entity.size() > 1 && entity[0] == '#')
        appendCodepoint(
            out,
            u32(entity[1] == 'x' ? strtoul(entity.c_str() + 2, nullptr, 16)
                                 : strtoul(entity.c_str() + 1, nullptr, 10)));
      else
        fail("has an unknown entity");
      q = semi;
    }
  }
  // Skips declarations, comments and processing instructions between elements.
  void skipMisc() {
    for (;;) {
      skipSpace();
      if (at("<?"))
        skipPast("?>");
      else if (at("<!--"))
        skipPast("-->");
      else if (at("<!DOCTYPE") || at("<!ENTITY"))
        fail("declares a DTD, which is not accepted");
      else
        return;
    }
  }
  std::unique_ptr<XmlNode> element(int depth) {
    if (depth > 256) fail("nests too deeply");
    if (p >= end || *p != '<') fail("expects an element");
    ++p;
    auto node = std::make_unique<XmlNode>();
    node->name = name();
    for (;;) {
      skipSpace();
      if (p >= end) fail("is truncated");
      if (*p == '/') {
        if (!at("/>")) fail("has a malformed empty element");
        p += 2;
        return node;
      }
      if (*p == '>') {
        ++p;
        break;
      }
      std::string key = name();
      skipSpace();
      if (p >= end || *p != '=') fail("expects '=' after an attribute name");
      ++p;
      skipSpace();
      if (p >= end || (*p != '"' && *p != '\''))
        fail("expects a quoted attribute value");
      char quote = *p++;
      const char* begin = p;
      while (p < end && *p != quote) ++p;
      if (p >= end) fail("is truncated");
      std::string value;
      decodeInto(value, begin, p);
      ++p;
      node->attributes.emplace_back(std::move(key), std::move(value));
    }
    for (;;) {
      if (p >= end) fail("is truncated");
      if (*p == '<') {
        if (at("</")) {
          p += 2;
          if (name() != node->name) fail("has mismatched closing tags");
          skipSpace();
          if (p >= end || *p != '>') fail("has a malformed closing tag");
          ++p;
          return node;
        }
        if (at("<!--")) {
          skipPast("-->");
          continue;
        }
        if (at("<![CDATA[")) {
          p += 9;
          const char* begin = p;
          skipPast("]]>");
          node->text.append(begin, p - 3);
          continue;
        }
        if (at("<?")) {
          skipPast("?>");
          continue;
        }
        node->children.push_back(element(depth + 1));
        continue;
      }
      const char* begin = p;
      while (p < end && *p != '<') ++p;
      decodeInto(node->text, begin, p);
    }
  }

 public:
  Parser(const char* data, size_t size, const std::string& name)
      : p(data), end(data + size), source(name) {}
  std::unique_ptr<XmlNode> document() {
    if (at("\xEF\xBB\xBF")) p += 3;
    skipMisc();
    auto root = element(0);
    skipMisc();
    return root;
  }
};

}  // namespace

std::unique_ptr<XmlNode> ParseXml(const std::vector<u8>& data,
                                  const std::string& source) {
  // Files are stored in whole 64 KiB chunks; anything after the root element
  // must be padding.
  size_t size = data.size();
  while (size && data[size - 1] == 0) --size;
  Parser parser(reinterpret_cast<const char*>(data.data()), size, source);
  return parser.document();
}

}  // namespace rage9re

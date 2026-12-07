// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/game/ui_tool.h"

#include <algorithm>
#include <cmath>

#include "rage9re/game/ui_images.h"
#include "rage9re/rage/abc.h"
#include "rage9re/rage/content_table.h"
#include "rage9re/rage/gfx.h"
#include "rage9re/rage/style_sheet.h"
#include "rage9re/rage/text_bank.h"
#include "rage9re/rage/texture_dictionary.h"
#include "rage9re/rage/ui_flow.h"
#include "rage9re/rage/ui_resources.h"

namespace rage9re {

namespace {

std::string Escape(const std::string& text) {
  std::string out;
  for (char c : text) {
    if (c == '<')
      out += "&lt;";
    else if (c == '>')
      out += "&gt;";
    else if (c == '&')
      out += "&amp;";
    else if (c == '"')
      out += "&quot;";
    else if ((unsigned char)c < 0x20 && c != '\n' && c != '\t')
      out += Format("\\x%02X", (unsigned char)c);
    else
      out += c;
  }
  return out;
}

void Write(const XmlNode& node, int depth, std::string& out) {
  out += std::string(size_t(depth) * 2, ' ') + "<" + node.name;
  for (const auto& a : node.attributes)
    out += " " + a.first + "=\"" + Escape(a.second) + "\"";
  std::string text = Trim(node.text);
  if (node.children.empty() && text.empty()) {
    out += "/>\n";
    return;
  }
  out += ">";
  if (node.children.empty()) {
    out += Escape(text) + "</" + node.name + ">\n";
    return;
  }
  out += "\n";
  if (!text.empty())
    out += std::string(size_t(depth + 1) * 2, ' ') + Escape(text) + "\n";
  for (const auto& child : node.children) Write(*child, depth + 1, out);
  out += std::string(size_t(depth) * 2, ' ') + "</" + node.name + ">\n";
}

std::string Value(float v) {
  return std::isnan(v) ? std::string("-") : Format("%g", v);
}

}  // namespace

int RunAbcTool(const std::wstring& package, const std::string& argument) {
  Archive data(package + L"\\data.rpf", "data");
  size_t slash = argument.find('/');
  std::string movieName = argument.substr(0, slash),
              className = slash == std::string::npos
                              ? std::string()
                              : argument.substr(slash + 1);
  std::unique_ptr<gfx::Movie> movie = gfx::Movie::Load(data, movieName);
  if (movie->abc.empty()) {
    Log("Movie %s has no ActionScript 3 block.", movieName.c_str());
    return 1;
  }
  abc::File file = abc::File::Parse(movie->abc);
  if (className.empty()) {
    Log("%s: ABC %u.%u, %zu classes, %zu methods, %zu bodies, %zu strings, %zu "
        "scripts",
        movieName.c_str(), file.major, file.minor, file.instances.size(),
        file.methods.size(), file.bodies.size(), file.strings.size(),
        file.scripts.size());
    for (size_t i = 0; i < file.instances.size(); ++i)
      Log("  %-60s extends %s", file.name(file.instances[i].name).c_str(),
          file.name(file.instances[i].superName).c_str());
    return 0;
  }
  int index = file.findClass(className);
  if (index < 0) {
    Log("No class %s in %s.", className.c_str(), movieName.c_str());
    return 1;
  }
  std::string out = file.describeClass(index);
  if (!out.empty() && out.back() == '\n') out.pop_back();
  Log("%s", out.c_str());
  return 0;
}

// --ui-textures <dictionary> [dir]: writes a UI texture dictionary's textures
// as DDS files (DX10 header, mip 0) for viewing.
int RunUiTextures(const std::wstring& package, const std::string& argument) {
  size_t space = argument.find(' ');
  std::string name = argument.substr(0, space);
  std::wstring dir = space == std::string::npos
                         ? std::wstring(L".")
                         : Widen(argument.substr(space + 1));
  Archive textures(package + L"\\textures.rpf", "textures");
  for (const UiDictionaryLocation& d : UiDictionaries()) {
    if (name != d.name) continue;
    std::vector<DictionaryTexture> list =
        ReadTextureDictionary(textures, d.offset, d.parts);
    CreateDirectoryW(dir.c_str(), nullptr);
    for (const DictionaryTexture& t : list) {
      Log("%-40s %5ux%-5u format %u%s", t.name.c_str(), t.width, t.height,
          t.format, t.blocks.empty() ? " (not decoded)" : "");
      if (t.blocks.empty()) continue;
      std::vector<u8> out(4 + 124 + 20, 0);
      auto put = [&](size_t at, u32 v) { memcpy(&out[at], &v, 4); };
      memcpy(out.data(), "DDS ", 4);
      put(4, 124);
      put(8, 0x1 | 0x2 | 0x4 | 0x1000);
      put(12, t.height);
      put(16, t.width);
      put(28, 1);
      put(76, 32);
      put(80, 0x4);
      memcpy(&out[84], "DX10", 4);
      put(108, 0x1000);
      put(128, t.format);
      put(132, 3);  // 2D
      put(140, 1);
      out.insert(out.end(), t.blocks.begin(), t.blocks.end());
      std::wstring path = dir + L"\\" + Widen(t.name) + L".dds";
      HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                                CREATE_ALWAYS, 0, nullptr);
      if (file == INVALID_HANDLE_VALUE) continue;
      DWORD written = 0;
      WriteFile(file, out.data(), DWORD(out.size()), &written, nullptr);
      CloseHandle(file);
    }
    return 0;
  }
  Log("No UI dictionary %s.", name.c_str());
  return 1;
}

// --ui-text <text>: the strings of the game and settings text banks that
// contain the text (case-insensitive), with their label hashes; or the string
// of a label hash (hex).
int RunUiText(const std::wstring& package, const std::string& argument) {
  Archive data(package + L"\\data.rpf", "data");
  const char* names[2] = {"game", "settings"};
  TextBank banks[2] = {TextBank::LoadGame(data), TextBank::LoadSettings(data)};
  std::string needle = Lower(argument);
  char* end = nullptr;
  unsigned long hash = strtoul(argument.c_str(), &end, 16);
  for (int b = 0; b < 2; ++b) {
    std::vector<u32> labels = banks[b].labels();
    for (size_t i = 0; i < banks[b].size(); ++i) {
      std::string text = banks[b].text(i);
      bool hit = (end && *end == 0 && argument.size() == 8 &&
                  labels[i] == u32(hash)) ||
                 Lower(text).find(needle) != std::string::npos;
      if (hit) Log("%-8s %08X  %s", names[b], labels[i], text.c_str());
    }
  }
  return 0;
}

int RunUiTool(const std::wstring& package, const std::string& mode,
              const std::string& argument) {
  if (mode == "--ui-textures") return RunUiTextures(package, argument);
  if (mode == "--ui-text") return RunUiText(package, argument);
  Archive data(package + L"\\data.rpf", "data");
  if (mode == "--ui-style") {
    StyleSheet styles;
    styles.load(data);
    if (!styles.contains(argument)) {
      Log("Style %s is not in DEFAULT_THEME.", argument.c_str());
      return 1;
    }
    for (int level = 1; level <= 4; ++level) {
      UiTextStyle text;
      if (styles.text(argument, level, text))
        Log("level %d text: font %08X size %d tracking %g leading %g colour "
            "%08X opacity %d%s flags %02X %02X %02X %02X %02X %02X",
            level, text.font, text.size, text.tracking, text.leading,
            text.color, text.opacity, text.upperCase ? " uppercase" : "",
            text.flags[0], text.flags[1], text.flags[2], text.flags[3],
            text.flags[4], text.flags[5]);
      UiLayoutStyle layout;
      if (styles.layout(argument, level, layout))
        Log("level %d layout: margins %s %s %s %s  size %s x %s  min %s x %s  "
            "max %s x %s  align %d %d",
            level, Value(layout.left).c_str(), Value(layout.top).c_str(),
            Value(layout.right).c_str(), Value(layout.bottom).c_str(),
            Value(layout.width).c_str(), Value(layout.height).c_str(),
            Value(layout.minWidth).c_str(), Value(layout.minHeight).c_str(),
            Value(layout.maxWidth).c_str(), Value(layout.maxHeight).c_str(),
            layout.horizontal, layout.vertical);
    }
    static const std::vector<std::string> candidates = {
        "rows",
        "columns",
        "row",
        "column",
        "size",
        "type",
        "sizing",
        "sizingType",
        "padding",
        "orientation",
        "width",
        "height",
        "leftMargin",
        "topMargin",
        "rightMargin",
        "bottomMargin",
        "minWidth",
        "minHeight",
        "maxWidth",
        "maxHeight",
        "horizontalAlignment",
        "verticalAlignment",
        "LayoutParams",
        "SpecializedLayoutParams",
        "GridParams",
        "StackPanelParams",
        "rowSpan",
        "columnSpan",
        "stretchType",
        "Stretch",
        "font",
        "color",
        "opacity",
        "value",
        "fill",
        "image",
        "text",
        "radius",
        "cornerRadius",
        "border",
        "thickness",
        "stroke",
        "strokeWidth",
        "strokeColor",
        "outline",
        "outlineColor",
        "outlineThickness",
        "shadow",
        "blur",
        "effect"};
    Log("%s", styles.describe(argument, candidates).c_str());
    UiFillStyle fill;
    if (styles.fill(argument, fill)) {
      if (fill.stops.empty())
        Log("fill: colour %08X opacity %d", fill.color, fill.opacity);
      else {
        Log("fill: gradient (%g,%g) to (%g,%g), %zu stops", fill.from[0],
            fill.from[1], fill.to[0], fill.to[1], fill.stops.size());
        for (const UiGradientStop& s : fill.stops)
          Log("  %g: colour %08X opacity %d", s.position, s.color, s.opacity);
      }
    }
    return 0;
  }

  if (mode == "--ui-audit") {
    std::unique_ptr<ContentTable> table = ContentTable::Open(package);
    if (!table) {
      Log("UI audit: no content table.");
      return 1;
    }
    size_t total = 0, readable = 0, notRbf = 0, unreadable = 0;
    for (const ContentEntry& e : table->entries()) {
      if (e.resource || e.extension != 11 || !e.hash32) continue;
      if (Lower(table->sourceOf(e)) != "data.rpf") continue;
      ++total;
      std::vector<u8> bytes;
      if (!table->readFile(e, bytes)) {
        ++unreadable;
        Log("UI audit: unreadable  offset %llX hash32 %08X stored %u unpacked "
            "%u",
            (unsigned long long)e.offset, e.hash32, e.stored, e.unpacked);
        continue;
      }
      const bool rbf = bytes.size() >= 4 && bytes[0] == 'R' &&
                       bytes[1] == 'B' && bytes[2] == 'F' && bytes[3] == '0';
      if (rbf) {
        ++readable;
      } else {
        ++notRbf;
        Log("UI audit: non-RBF0    offset %llX hash32 %08X stored %u unpacked "
            "%u head %02X%02X%02X%02X",
            (unsigned long long)e.offset, e.hash32, e.stored, e.unpacked,
            bytes.empty() ? 0 : bytes[0], bytes.size() < 2 ? 0 : bytes[1],
            bytes.size() < 3 ? 0 : bytes[2], bytes.size() < 4 ? 0 : bytes[3]);
      }
    }
    Log("UI audit: %zu path-addressed extension-11 data.rpf files: %zu RBF0, "
        "%zu non-RBF0, %zu unreadable.",
        total, readable, notRbf, unreadable);
    return 0;
  }

  UiResources resources;
  resources.load(data);
  if (mode == "--ui-list") {
    for (const UiResourceInfo& r : resources.all())
      Log("%09llX  %-32s %s%s%s", (unsigned long long)r.offset, r.root.c_str(),
          r.id.c_str(), r.id.empty() || r.name.empty() ? "" : "  ",
          r.name.c_str());
    return 0;
  }
  for (size_t i = 0; i < resources.count(); ++i) {
    const UiResourceInfo& r = resources.all()[i];
    if (r.id != argument && r.name != argument &&
        Format("%llx", (unsigned long long)r.offset) != Lower(argument))
      continue;
    std::string out;
    Write(*resources.document(i), 0, out);
    if (!out.empty() && out.back() == '\n') out.pop_back();
    Log("%s", out.c_str());
    return 0;
  }
  // Path-addressed documents that are stored encrypted (the boot flow and its
  // host/splash screens) are not in the readable UI resource index; the content
  // table decrypts them.
  if (argument.find('/') != std::string::npos)
    if (std::unique_ptr<ContentTable> table = ContentTable::Open(package)) {
      UiDocuments documents(*table, std::wstring());
      if (std::unique_ptr<XmlNode> document = documents.load(argument)) {
        std::string out;
        Write(*document, 0, out);
        if (!out.empty() && out.back() == '\n') out.pop_back();
        Log("%s", out.c_str());
        return 0;
      }
      Log("UI document %s: %s.", argument.c_str(),
          documents.status(UiDocuments::Hash(argument)).c_str());
    }
  Log("No UI document has the id or name %s.", argument.c_str());
  return 1;
}

}  // namespace rage9re

// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/story.h"

#include <map>

#include "rage9re/core/xml.h"
#include "rage9re/rage/archives.h"
#include "rage9re/rage/missions.h"
#include "rage9re/rage/text_bank.h"

namespace rage9re {

namespace {

const u64 MissionsOffset = MissionList::Offset;

void WriteText(const std::wstring& path, const std::string& text) {
  HANDLE handle =
      CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE)
    throw Error("Cannot write " + Narrow(path));
  DWORD written = 0;
  bool ok =
      WriteFile(handle, text.data(), DWORD(text.size()), &written, nullptr) &&
      written == text.size();
  CloseHandle(handle);
  if (!ok) throw Error("Cannot write " + Narrow(path));
}

std::string ReadText(const std::wstring& path) {
  HANDLE handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                              nullptr, OPEN_EXISTING, 0, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return std::string();
  LARGE_INTEGER size{};
  GetFileSizeEx(handle, &size);
  std::string text(size_t(size.QuadPart), '\0');
  DWORD read = 0;
  if (!text.empty())
    ReadFile(handle, &text[0], DWORD(text.size()), &read, nullptr);
  CloseHandle(handle);
  return text;
}

std::string Cell(std::string text) {
  std::string out;
  for (char c : text) {
    if (c == '|')
      out += "\\|";
    else if (c == '\n' || c == '\r')
      out += ' ';
    else
      out += c;
  }
  return out;
}

std::string Escape(const std::string& text) {
  std::string out;
  for (char c : text) {
    if (c == '\t')
      out += "\\t";
    else if (c == '\n')
      out += "\\n";
    else if (c == '\r')
      out += "\\r";
    else
      out += c;
  }
  return out;
}

}  // namespace

int RunStory(const std::wstring& package) {
  Archive common(package + L"\\common.rpf", "common");
  Archive data(package + L"\\data.rpf", "data");
  TextBank text = TextBank::LoadGame(data);
  Log("Text bank: %zu strings.", text.size());
  const std::vector<Mission> list = MissionList::Load(common, text).missions;

  std::wstring catalog = UserDataDirectory() + L"\\catalog";
  CreateDirectoryW(catalog.c_str(), nullptr);
  int titled = 0, described = 0;
  std::string tsv =
      "index\tchapter\tmission\ttitle\tdescription\tdescription_"
      "label\ttexture\tvariant_of\n";
  std::vector<std::string> variantOf(list.size());
  for (size_t i = 0; i < list.size(); ++i) {
    const Mission& mission = list[i];
    titled += !mission.title.empty();
    described += !mission.description.empty();
    variantOf[i] = mission.variantOf;
    tsv += Format("%d\t%d\t", mission.index, mission.chapter) + mission.id +
           "\t" + Escape(mission.title) + "\t" + Escape(mission.description) +
           "\t" + mission.descriptionLabel + "\t" + mission.texture + "\t" +
           variantOf[i] + "\n";
  }
  std::string md =
      "# Story outline\n\nFrom the package's own data. The mission list "
      "(`CMissions`, common.rpf " +
      Hex(MissionsOffset) +
      ") gives the missions in order; each title is the game text bank's entry "
      "for the mission id, each synopsis is its "
      "replay description, and the chapter comes from the replay grid image "
      "(`GRID_SML_L_CH<n>_...`). The list "
      "interleaves chapters because side missions sit between story beats.\n";
  for (int chapter = 1; chapter <= 9; ++chapter) {
    std::string rows;
    int count = 0;
    for (size_t i = 0; i < list.size(); ++i) {
      const Mission& mission = list[i];
      if (mission.chapter != chapter || !variantOf[i].empty()) continue;
      rows += Format("| %d | `%s` | %s | %s |\n", mission.index,
                     mission.id.c_str(), Cell(mission.title).c_str(),
                     Cell(mission.description).c_str());
      ++count;
    }
    if (count)
      md += Format(
                "\n## Chapter %d (%d missions)\n\n| # | Mission | Title | "
                "Synopsis |\n|---:|---|---|---|\n",
                chapter, count) +
            rows;
  }
  std::string other, variants;
  for (size_t i = 0; i < list.size(); ++i) {
    const Mission& mission = list[i];
    if (!variantOf[i].empty())
      variants += Format("| %d | `%s` | `%s` | %s |\n", mission.index,
                         mission.id.c_str(), variantOf[i].c_str(),
                         Cell(mission.title).c_str());
    else if (mission.chapter < 1 || mission.chapter > 9)
      other += Format("| %d | `%s` | %s | %s |\n", mission.index,
                      mission.id.c_str(), Cell(mission.title).c_str(),
                      Cell(mission.description).c_str());
  }
  if (!other.empty())
    md +=
        "\n## Without a chapter image\n\n| # | Mission | Title | Synopsis "
        "|\n|---:|---|---|---|\n" +
        other;
  if (!variants.empty())
    md +=
        "\n## Variants\n\nStart conditions and outcomes of the missions "
        "above.\n\n| # | Entry | Variant of | Title |\n|---:|---|---|---|\n" +
        variants;

  // Movies the story pack mounts, when the census has indexed story000.rpf.
  std::string lists = ReadText(catalog + L"\\story000.lists.tsv");
  if (!lists.empty()) {
    std::vector<std::string> movies;
    size_t line = lists.find('\n');
    while (line != std::string::npos && line + 1 < lists.size()) {
      size_t next = lists.find('\n', line + 1);
      std::string row = lists.substr(
          line + 1,
          (next == std::string::npos ? lists.size() : next) - line - 1);
      size_t tab = row.rfind('\t');
      if (tab != std::string::npos &&
          Lower(row).find(".bk2") != std::string::npos)
        movies.push_back(row.substr(tab + 1));
      line = next;
    }
    if (!movies.empty()) {
      md += Format(
          "\n## Story pack movies\n\nstory000.rpf mounts %zu Bink movies:\n\n",
          movies.size());
      for (const std::string& movie : movies) md += "- `" + movie + "`\n";
    }
  }
  WriteText(catalog + L"\\story.md", md);
  WriteText(catalog + L"\\story.tsv", tsv);

  // Every string in the bank, in entry order, with its label hash.
  std::vector<u32> labels = text.labels();
  std::string dump = "index\tlabel_hash\ttext\n";
  for (size_t i = 0; i < text.size(); ++i)
    dump += Format("%zu\t%08x\t", i, labels[i]) + Escape(text.text(i)) + "\n";
  WriteText(catalog + L"\\text_american.tsv", dump);

  Log("Story: %zu mission list entries, %d titled, %d with a synopsis; written "
      "to %s (and story.tsv, text_american.tsv).",
      list.size(), titled, described, Narrow(catalog + L"\\story.md").c_str());
  return 0;
}

}  // namespace rage9re

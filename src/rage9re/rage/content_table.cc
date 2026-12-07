// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/content_table.h"

#include <fstream>
#include <map>

#include "rage9re/core/inflate.h"
#include "rage9re/core/sqlite.h"

namespace rage9re {

namespace {
const char CacheMagic[8] = {'C', 'T', 'A', 'B', 'L', 'E', '0', '1'};

u64 ParseHex(const SqliteValue& v) {
  if (v.kind == SqliteValue::Integer) return u64(v.integer);
  if (v.kind != SqliteValue::Text) return 0;
  u64 x = 0;
  for (size_t i = 0; i < v.size; ++i) {
    char c = char(v.bytes[i]);
    int d = c >= '0' && c <= '9'   ? c - '0'
            : c >= 'a' && c <= 'f' ? c - 'a' + 10
            : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                   : -1;
    if (d < 0) return 0;
    x = x << 4 | u64(d);
  }
  return x;
}

u64 StampOf(const std::wstring& path) {
  WIN32_FILE_ATTRIBUTE_DATA data{};
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data))
    return 0;
  u64 size = u64(data.nFileSizeHigh) << 32 | data.nFileSizeLow;
  u64 time = u64(data.ftLastWriteTime.dwHighDateTime) << 32 |
             data.ftLastWriteTime.dwLowDateTime;
  return size ^ (time * 0x9E3779B97F4A7C15ull);
}

bool IsZlib(const u8* p, size_t available) {
  return available >= 2 && (p[0] & 15) == 8 && (p[0] >> 4) <= 7 &&
         ((u32(p[0]) << 8 | p[1]) % 31) == 0;
}

int ColumnIndex(const std::vector<std::string>& columns, const char* name) {
  for (size_t i = 0; i < columns.size(); ++i)
    if (columns[i] == name) return int(i);
  throw Error(std::string("The content table export lacks the column ") + name);
}
}  // namespace

std::unique_ptr<ContentTable> ContentTable::Open(const std::wstring& package) {
  std::wstring path = package + L"\\rpf9_content_table.sqlite";
  if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
    return nullptr;
  std::unique_ptr<ContentTable> table(new ContentTable());
  table->package = package;
  const std::wstring executable = package + L"\\game_scarlett_master.exe";
  if (GetFileAttributesW(executable.c_str()) != INVALID_FILE_ATTRIBUTES) {
    try {
      table->cipher = PayloadCipher::Load(executable);
      Log("Content table: payload cipher loaded from "
          "game_scarlett_master.exe.");
    } catch (const std::exception& e) {
      Log("Content table: payload cipher unavailable (%s); protected members "
          "stay unreadable.",
          e.what());
    }
  }
  u64 stamp = StampOf(path);
  std::wstring cache = UserDataDirectory() + L"\\cache\\content_table.bin";
  if (!table->loadCache(cache, stamp)) {
    LARGE_INTEGER frequency, start, end;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&start);
    table->buildFromSqlite(path);
    table->sourceStamp = stamp;
    QueryPerformanceCounter(&end);
    Log("Content table: %zu entries in %zu archives read from "
        "rpf9_content_table.sqlite in %.0f ms.",
        table->all.size(), table->nested.size(),
        1000.0 * double(end.QuadPart - start.QuadPart) /
            double(frequency.QuadPart));
    CreateDirectoryW((UserDataDirectory() + L"\\cache").c_str(), nullptr);
    table->saveCache(cache);
  } else
    Log("Content table: %zu entries in %zu archives (cached index).",
        table->all.size(), table->nested.size());
  table->opened.resize(table->files.size());
  return table;
}

void ContentTable::buildFromSqlite(const std::wstring& path) {
  SqliteFile db(path);
  std::vector<std::string> archiveColumns = db.columns("archives"),
                           entryColumns = db.columns("entries");
  if (archiveColumns.empty() || entryColumns.empty())
    throw Error(
        "rpf9_content_table.sqlite lacks the archives or entries table");
  int aSource = ColumnIndex(archiveColumns, "source_rpf"),
      aParent = ColumnIndex(archiveColumns, "parent_archive_id"),
      aDepth = ColumnIndex(archiveColumns, "depth"),
      aOffset = ColumnIndex(archiveColumns, "absolute_offset"),
      aSize = ColumnIndex(archiveColumns, "stored_size");
  std::map<std::string, u16> sourceIndex;
  std::map<int64_t, u32> archiveIndex;  // archive id -> index in nested
  std::vector<std::pair<int64_t, int64_t>> parents;
  db.scan("archives", [&](int64_t rowid, const std::vector<SqliteValue>& v) {
    ContentArchive a;
    std::string source = v[aSource].text();
    for (char& c : source)
      if (c == '/') c = '\\';
    auto found = sourceIndex.find(source);
    if (found == sourceIndex.end()) {
      found = sourceIndex.emplace(source, u16(files.size())).first;
      files.push_back(source);
    }
    a.source = found->second;
    a.depth = u16(v[aDepth].integer);
    a.offset = u64(v[aOffset].integer);
    a.size = u64(v[aSize].integer);
    archiveIndex[rowid] = u32(nested.size());
    parents.push_back({rowid, v[aParent].kind == SqliteValue::Integer
                                  ? v[aParent].integer
                                  : -1});
    nested.push_back(a);
  });
  for (size_t i = 0; i < parents.size(); ++i)
    if (parents[i].second >= 0) {
      auto p = archiveIndex.find(parents[i].second);
      if (p != archiveIndex.end()) nested[i].parent = int32_t(p->second);
    }
  int eArchive = ColumnIndex(entryColumns, "archive_id"),
      eKind = ColumnIndex(entryColumns, "kind"),
      eHash32 = ColumnIndex(entryColumns, "name_hash32"),
      eHash64 = ColumnIndex(entryColumns, "name_hash64"),
      eExtension = ColumnIndex(entryColumns, "extension_id"),
      eOffset = ColumnIndex(entryColumns, "absolute_offset"),
      eStored = ColumnIndex(entryColumns, "stored_size"),
      eUnpacked = ColumnIndex(entryColumns, "unpacked_size"),
      eRecord = ColumnIndex(entryColumns, "storage_record");
  all.reserve(1 << 20);
  db.scan("entries", [&](int64_t, const std::vector<SqliteValue>& v) {
    auto a = archiveIndex.find(v[eArchive].integer);
    if (a == archiveIndex.end()) return;
    ContentEntry e;
    e.archive = u16(a->second);
    e.resource = v[eKind].text() == "resource";
    e.hash32 = u32(ParseHex(v[eHash32]));
    e.hash64 = ParseHex(v[eHash64]);
    e.extension = u8(v[eExtension].integer);
    e.offset = u64(v[eOffset].integer);
    e.stored = u32(v[eStored].integer);
    e.unpacked = u32(v[eUnpacked].integer);
    if (e.resource && v[eRecord].size >= 8) {
      e.system = Load<u32>(v[eRecord].bytes) & 0x7FFFFFF0u;
      e.graphics = Load<u32>(v[eRecord].bytes + 4) & 0xFFFFFFF0u;
    }
    all.push_back(e);
  });
  // Entries come in (archive, entry index) order; group them per archive.
  std::stable_sort(all.begin(), all.end(),
                   [](const ContentEntry& x, const ContentEntry& y) {
                     return x.archive < y.archive;
                   });
  finish();
}

void ContentTable::finish() {
  for (ContentArchive& a : nested) a.first = a.count = 0;
  for (size_t i = 0; i < all.size(); ++i) {
    ContentArchive& a = nested[all[i].archive];
    if (!a.count) a.first = u32(i);
    ++a.count;
  }
  byHash.resize(all.size());
  for (size_t i = 0; i < all.size(); ++i) byHash[i] = u32(i);
  std::sort(byHash.begin(), byHash.end(), [&](u32 x, u32 y) {
    return all[x].hash64 != all[y].hash64 ? all[x].hash64 < all[y].hash64
                                          : x < y;
  });
}

bool ContentTable::loadCache(const std::wstring& path, u64 stamp) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  char magic[8];
  u64 cachedStamp = 0, counts[3] = {};
  in.read(magic, 8);
  in.read(reinterpret_cast<char*>(&cachedStamp), 8);
  in.read(reinterpret_cast<char*>(counts), sizeof counts);
  if (!in || memcmp(magic, CacheMagic, 8) != 0 || cachedStamp != stamp ||
      counts[0] > 65535 || counts[1] > (1u << 24) || counts[2] > (1u << 28))
    return false;
  files.resize(size_t(counts[0]));
  for (std::string& f : files) {
    u32 n = 0;
    in.read(reinterpret_cast<char*>(&n), 4);
    if (!in || n > 4096) return false;
    f.resize(n);
    in.read(&f[0], n);
  }
  nested.resize(size_t(counts[1]));
  in.read(reinterpret_cast<char*>(nested.data()),
          std::streamsize(nested.size() * sizeof(ContentArchive)));
  all.resize(size_t(counts[2]));
  in.read(reinterpret_cast<char*>(all.data()),
          std::streamsize(all.size() * sizeof(ContentEntry)));
  byHash.resize(all.size());
  in.read(reinterpret_cast<char*>(byHash.data()),
          std::streamsize(byHash.size() * sizeof(u32)));
  if (!in) {
    files.clear();
    nested.clear();
    all.clear();
    byHash.clear();
    return false;
  }
  sourceStamp = stamp;
  return true;
}

void ContentTable::saveCache(const std::wstring& path) const {
  std::wstring temporary = path + L".part";
  {
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    if (!out) return;
    u64 counts[3] = {files.size(), nested.size(), all.size()};
    out.write(CacheMagic, 8);
    out.write(reinterpret_cast<const char*>(&sourceStamp), 8);
    out.write(reinterpret_cast<const char*>(counts), sizeof counts);
    for (const std::string& f : files) {
      u32 n = u32(f.size());
      out.write(reinterpret_cast<const char*>(&n), 4);
      out.write(f.data(), n);
    }
    out.write(reinterpret_cast<const char*>(nested.data()),
              std::streamsize(nested.size() * sizeof(ContentArchive)));
    out.write(reinterpret_cast<const char*>(all.data()),
              std::streamsize(all.size() * sizeof(ContentEntry)));
    out.write(reinterpret_cast<const char*>(byHash.data()),
              std::streamsize(byHash.size() * sizeof(u32)));
    if (!out) return;
  }
  MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}

const ContentEntry* ContentTable::find(u64 hash64, int extension) const {
  auto it = std::lower_bound(byHash.begin(), byHash.end(), hash64,
                             [&](u32 i, u64 h) { return all[i].hash64 < h; });
  for (; it != byHash.end() && all[*it].hash64 == hash64; ++it)
    if (extension < 0 || all[*it].extension == extension) return &all[*it];
  return nullptr;
}

const Archive& ContentTable::file(u16 source) const {
  std::lock_guard<std::mutex> lock(openLock);
  if (source >= opened.size())
    throw Error("Content table source index out of range");
  if (!opened[source])
    opened[source] = std::make_unique<Archive>(
        package + L"\\" + Widen(files[source]), files[source], false);
  return *opened[source];
}

const Toc* ContentTable::tocFor(const ContentEntry& entry) const {
  if (!cipher || entry.archive >= nested.size()) return nullptr;
  const ContentArchive& archive = nested[entry.archive];
  const std::pair<u16, u64> key(archive.source, archive.offset);
  {
    std::lock_guard<std::mutex> lock(tocLock);
    auto it = tocs.find(key);
    if (it != tocs.end()) return it->second.get();
  }
  std::unique_ptr<Toc> decoded;
  try {
    decoded = Toc::Decode(file(archive.source), archive.offset, *cipher);
  } catch (const std::exception& e) {
    Log("Content table: %s table at %llX not decoded (%s); protected members "
        "stay unreadable.",
        files[archive.source].c_str(), (unsigned long long)archive.offset,
        e.what());
    std::lock_guard<std::mutex> lock(tocLock);
    tocs[key] = nullptr;
    return nullptr;
  }
  std::lock_guard<std::mutex> lock(tocLock);
  auto& slot = tocs[key];
  if (!slot) slot = std::move(decoded);
  return slot.get();
}

bool ContentTable::decryptStored(const ContentEntry& entry,
                                 std::vector<u8>& stored) const {
  if (!cipher || stored.empty()) return false;
  const Toc* toc = tocFor(entry);
  if (!toc) return false;
  const TocEntry* member = toc->byAbsolute(entry.offset);
  if (!member) member = toc->byRelative(entry.offset);
  if (!member || !member->protectedEntry) return false;
  const size_t span = std::min<size_t>(0x800, stored.size());
  stored = cipher->decryptPrefix(member->protection.selector,
                                 member->protection.iv, stored, span);
  return true;
}

bool ContentTable::readResource(const ContentEntry& entry,
                                std::vector<u8>& system,
                                std::vector<u8>& graphics) const {
  if (!entry.resource || entry.extension == ContentExtension::Script)
    return false;
  const Archive& archive = file(nested[entry.archive].source);
  std::vector<u8> stored = archive.read(entry.offset, entry.stored);
  std::vector<u8> plain(entry.unpacked);
  // 16 zero bytes, then the system pages and then the graphics pages, each
  // segment cut into chunks (64 or 256 KiB of output) stored as zlib streams
  // that follow one another directly or on the next 16-byte boundary. A chunk
  // that does not compress is stored as is, up to the chunk size or the end of
  // its segment; such raw data can start with bytes that pass the zlib header
  // check, so a stream that fails to inflate is taken as raw. Raw data is
  // copied in 64 KiB pieces, which never run past a raw chunk (64 KiB, 256 KiB
  // or the segment's rest).
  size_t at = 16, produced = 0;
  const size_t piece = 65536;
  while (produced < plain.size() && at < stored.size()) {
    if (!IsZlib(stored.data() + at, stored.size() - at))
      at = size_t(AlignUp(at, 16));
    if (at >= stored.size()) break;
    size_t segmentEnd = produced < entry.system ? entry.system : plain.size();
    bool inflated = false;
    if (IsZlib(stored.data() + at, stored.size() - at)) {
      InflateResult r =
          InflateZlib(stored.data() + at, stored.size() - at,
                      plain.data() + produced, segmentEnd - produced);
      if (r.status == InflateStatus::Done ||
          (r.status == InflateStatus::OutputFull &&
           r.produced == segmentEnd - produced)) {
        produced += r.produced;
        at += r.consumed;
        inflated = true;
      }
    }
    if (!inflated) {
      size_t n = std::min({segmentEnd - produced, piece, stored.size() - at});
      memcpy(plain.data() + produced, stored.data() + at, n);
      produced += n;
      at += n;
    }
  }
  if (produced != plain.size() || entry.system > plain.size()) {
    Log("Content: resource at %s+%llX inflated to %zu of %u bytes.",
        files[nested[entry.archive].source].c_str(),
        (unsigned long long)entry.offset, produced, entry.unpacked);
    return false;
  }
  system.assign(plain.begin(), plain.begin() + entry.system);
  graphics.assign(plain.begin() + entry.system, plain.end());
  return true;
}

bool ContentTable::readSystemPrefix(const ContentEntry& entry, size_t bytes,
                                    std::vector<u8>& system) const {
  if (!entry.resource || entry.extension == ContentExtension::Script)
    return false;
  const Archive& archive = file(nested[entry.archive].source);
  size_t want = std::min<size_t>(bytes, entry.system);
  system.assign(want, 0);
  // The stored bytes of the system pages come first; read in growing pieces.
  size_t storedWanted =
      std::min<size_t>(entry.stored, std::max<size_t>(want / 2 + 4096, 65536));
  for (;;) {
    std::vector<u8> stored = archive.read(entry.offset, storedWanted);
    size_t at = 16, produced = 0;
    bool short_ = false;
    while (produced < want && at < stored.size()) {
      if (!IsZlib(stored.data() + at, stored.size() - at))
        at = size_t(AlignUp(at, 16));
      if (at >= stored.size()) break;
      bool inflated = false;
      if (IsZlib(stored.data() + at, stored.size() - at)) {
        InflateResult r =
            InflateZlib(stored.data() + at, stored.size() - at,
                        system.data() + produced, want - produced);
        if (r.status == InflateStatus::Done ||
            r.status == InflateStatus::OutputFull) {
          produced += r.produced;
          at += r.consumed;
          inflated = true;
          if (r.status == InflateStatus::OutputFull) break;
        } else if (r.status == InflateStatus::Truncated) {
          short_ = true;
          break;
        }
      }
      if (!inflated) {
        size_t n =
            std::min({want - produced, size_t(65536), stored.size() - at});
        memcpy(system.data() + produced, stored.data() + at, n);
        produced += n;
        at += n;
      }
    }
    if (produced >= want) return true;
    if (storedWanted >= entry.stored || (!short_ && at < stored.size())) {
      system.resize(produced);
      return produced > 0;
    }
    storedWanted = std::min<size_t>(entry.stored, storedWanted * 4);
  }
}

bool ContentTable::readFile(const ContentEntry& entry,
                            std::vector<u8>& out) const {
  if (entry.resource) return false;
  const Archive& archive = file(nested[entry.archive].source);
  std::vector<u8> stored = archive.read(entry.offset, entry.stored);
  char* trace = nullptr;
  char* dumpDir = nullptr;
  size_t traceLen = 0, dumpLen = 0;
  _dupenv_s(&trace, &traceLen, "RAGE_TRACE_CONTENT");
  _dupenv_s(&dumpDir, &dumpLen, "RAGE_DUMP_CONTENT");
  std::vector<u8> raw;
  if ((trace && *trace) || (dumpDir && *dumpDir)) raw = stored;
  bool decrypted = decryptStored(entry, stored);
  if (trace && *trace)
    Log("Content: file %llX stored %u unpacked %u decrypted %d zlib %d head "
        "%02X%02X%02X%02X %02X%02X%02X%02X.",
        (unsigned long long)entry.offset, entry.stored, entry.unpacked,
        int(decrypted), int(IsZlib(stored.data(), stored.size())), stored[0],
        stored[1], stored[2], stored[3], stored[4], stored[5], stored[6],
        stored[7]);
  if (dumpDir && *dumpDir) {
    std::string base =
        std::string(dumpDir) + "\\content_" + std::to_string(entry.offset);
    std::ofstream(base + ".stored", std::ios::binary)
        .write(reinterpret_cast<const char*>(raw.data()), raw.size());
    std::ofstream(base + ".dec", std::ios::binary)
        .write(reinterpret_cast<const char*>(stored.data()), stored.size());
  }
  free(trace);
  free(dumpDir);
  if (entry.unpacked == entry.stored || !IsZlib(stored.data(), stored.size())) {
    stored.resize(std::min<size_t>(stored.size(), entry.unpacked));
    out = std::move(stored);
    return out.size() == entry.unpacked;
  }
  out.assign(entry.unpacked, 0);
  size_t at = 0, produced = 0;
  while (produced < out.size() && at < stored.size()) {
    if (!IsZlib(stored.data() + at, stored.size() - at))
      at = size_t(AlignUp(at, 16));
    if (at >= stored.size() || !IsZlib(stored.data() + at, stored.size() - at))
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
  return produced == out.size();
}

}  // namespace rage9re

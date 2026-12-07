// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The package's content table: every entry of every RPF9 archive (nested
// archives included) with its absolute offset, stored and unpacked sizes,
// extension ID and name hashes. It comes from the user's decoded export,
// <package>\rpf9_content_table.sqlite; the engine does
// not decode archive tables itself. The first start converts the export into a
// compact index in %LOCALAPPDATA%\rage9re\cache.
//
// Name hashes: name_hash64 is MurmurHash3-x64-128 (seed 0, low 64 bits) of the
// bare asset name (a drawable "n13_w16_064_hd", no extension), the same key map
// entities store for their archetype; name_hash32 is joaat of the mount path
// where the archive has one.
//
// Extension IDs measured on this package (resources): 2 drawable, 3 fragment, 4
// drawable dictionary, 6 / 15 / 17 bounds, 11 generic metadata, 73 map data
// (CMapData), 74 map types (CMapTypes), 79 / 100 / 115 navigation, 89 script
// (encoded, not readable).
#ifndef RAGE9RE_RAGE_CONTENT_TABLE_H_
#define RAGE9RE_RAGE_CONTENT_TABLE_H_
#include <map>
#include <mutex>

#include "rage9re/rage/archives.h"
#include "rage9re/rage/toc.h"

namespace rage9re {

namespace ContentExtension {
enum : u8 {
  Drawable = 2,
  Fragment = 3,
  DrawableDictionary = 4,
  MapData = 73,
  MapTypes = 74,
  Script = 89
};
}

struct ContentEntry {
  u64 hash64 = 0;
  u64 offset = 0;  // absolute offset in the source archive file
  u32 stored = 0, unpacked = 0;
  u32 system = 0,
      graphics = 0;  // a resource's page sizes; system + graphics = unpacked
  u32 hash32 = 0;    // 0 when the entry has none
  u16 archive = 0;   // the (nested) archive holding the entry
  u8 extension = 0;
  u8 resource = 0;  // 1 resource, 0 file
};
static_assert(sizeof(ContentEntry) == 40,
              "ContentEntry is cached as raw bytes");

struct ContentArchive {
  u64 offset = 0, size = 0;  // in the source file
  u32 first = 0, count = 0;  // range in ContentTable::entries()
  int32_t parent = -1;
  u16 source = 0;  // index into ContentTable::sources()
  u16 depth = 0;
};
static_assert(sizeof(ContentArchive) == 32,
              "ContentArchive is cached as raw bytes");

class ContentTable {
 public:
  // Opens <package>\rpf9_content_table.sqlite (through the cached index when it
  // is current). Returns null when the package has no content table.
  static std::unique_ptr<ContentTable> Open(const std::wstring& package);

  const std::vector<ContentEntry>& entries() const { return all; }
  const std::vector<ContentArchive>& archives() const { return nested; }
  const std::vector<std::string>& sources() const { return files; }
  // The first entry with this 64-bit name hash (and extension, when given);
  // null when none.
  const ContentEntry* find(u64 hash64, int extension = -1) const;
  size_t indexOf(const ContentEntry& entry) const {
    return size_t(&entry - all.data());
  }
  const std::string& sourceOf(const ContentEntry& entry) const {
    return files[nested[entry.archive].source];
  }

  // A resource's inflated system and graphics pages. False (with a log line)
  // when unreadable.
  bool readResource(const ContentEntry& entry, std::vector<u8>& system,
                    std::vector<u8>& graphics) const;
  // The first `bytes` of a resource's system pages (fewer when the system pages
  // are shorter), inflating only what that needs.
  bool readSystemPrefix(const ContentEntry& entry, size_t bytes,
                        std::vector<u8>& system) const;
  // A plain file's bytes (inflated when it is stored as zlib streams).
  bool readFile(const ContentEntry& entry, std::vector<u8>& out) const;
  // Identifies the export the index was built from (its size and modification
  // time).
  u64 stamp() const { return sourceStamp; }

 private:
  ContentTable() = default;
  bool loadCache(const std::wstring& path, u64 stamp);
  void saveCache(const std::wstring& path) const;
  void buildFromSqlite(const std::wstring& path);
  void finish();
  const Archive& file(u16 source) const;
  // Decodes the source archive's TOC (cached) to find an entry's protection
  // descriptor.
  const Toc* tocFor(const ContentEntry& entry) const;
  // Applies the RAGE payload cipher to a protected member's stored bytes. The
  // game protects the first 0x800 stored bytes of the zlib-backed files (the
  // head of the stream), so that is the span decrypted here.
  bool decryptStored(const ContentEntry& entry, std::vector<u8>& stored) const;

  std::wstring package;
  std::unique_ptr<PayloadCipher> cipher;
  mutable std::map<std::pair<u16, u64>, std::unique_ptr<Toc>> tocs;
  mutable std::mutex tocLock;
  u64 sourceStamp = 0;
  std::vector<std::string> files;
  std::vector<ContentArchive> nested;
  std::vector<ContentEntry> all;
  std::vector<u32> byHash;  // indices into all, sorted by hash64
  mutable std::mutex openLock;
  mutable std::vector<std::unique_ptr<Archive>> opened;
};

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_CONTENT_TABLE_H_

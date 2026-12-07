// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// A read-only reader for SQLite 3 database files (file format:
// sqlite.org/fileformat2.html). It walks table b-trees (rowid tables) and index
// b-trees (WITHOUT ROWID tables), follows overflow pages and decodes records;
// there is no SQL. The engine reads the content table export
// (rpf9_content_table.sqlite) with it.
#ifndef RAGE9RE_CORE_SQLITE_H_
#define RAGE9RE_CORE_SQLITE_H_
#include <functional>

#include "rage9re/core/common.h"

namespace rage9re {

struct SqliteValue {
  enum Kind : u8 { Null, Integer, Real, Text, Blob };
  Kind kind = Null;
  int64_t integer = 0;
  double real = 0;
  const u8* bytes =
      nullptr;  // Text and Blob; valid while the row callback runs
  size_t size = 0;
  std::string text() const {
    return bytes ? std::string(reinterpret_cast<const char*>(bytes), size)
                 : std::string();
  }
};

class SqliteFile {
 public:
  explicit SqliteFile(const std::wstring& path);
  ~SqliteFile();
  SqliteFile(const SqliteFile&) = delete;
  SqliteFile& operator=(const SqliteFile&) = delete;

  using Row = std::function<void(int64_t rowid,
                                 const std::vector<SqliteValue>& values)>;
  // The columns of a table in record order (a WITHOUT ROWID table stores its
  // primary key columns first). Empty when the database has no such table.
  std::vector<std::string> columns(const std::string& table) const;
  // Calls row for every record of the table in key order. In a rowid table the
  // INTEGER PRIMARY KEY column reads as Null and its value is the rowid;
  // WITHOUT ROWID tables pass rowid 0. False when the database has no such
  // table.
  bool scan(const std::string& table, const Row& row) const;
  u64 size() const { return length; }

 private:
  struct Walker;
  struct Schema {
    u32 rootPage = 0;
    std::string sql;
  };
  bool schema(const std::string& table, Schema& out) const;
  const u8* page(u32 number) const;

  HANDLE file = INVALID_HANDLE_VALUE, mapping = nullptr;
  const u8* base = nullptr;
  u64 length = 0;
  u32 pageSize = 0, usable = 0, pageCount = 0;
};

}  // namespace rage9re

#endif  // RAGE9RE_CORE_SQLITE_H_

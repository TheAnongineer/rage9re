// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/core/sqlite.h"

namespace rage9re {

namespace {
u16 BE16(const u8* p) { return u16(u16(p[0]) << 8 | p[1]); }

// A varint: big-endian groups of 7 bits with the high bit set on all but the
// last byte; a ninth byte contributes all 8 of its bits.
u64 Varint(const u8*& p, const u8* end) {
  u64 value = 0;
  for (int i = 0; i < 9; ++i) {
    if (p >= end) throw Error("SQLite varint runs past its cell");
    u8 b = *p++;
    if (i == 8) return (value << 8) | b;
    value = (value << 7) | (b & 0x7F);
    if (!(b & 0x80)) return value;
  }
  return value;
}

size_t SerialSize(u64 type) {
  static const size_t fixed[12] = {0, 1, 2, 3, 4, 6, 8, 8, 0, 0, 0, 0};
  if (type < 12) return fixed[type];
  return size_t((type - (type & 1 ? 13 : 12)) / 2);
}

// Splits "CREATE TABLE name (a TYPE, b TYPE, PRIMARY KEY(a, b)) WITHOUT ROWID"
// into its column names, moving the primary key columns of a WITHOUT ROWID
// table to the front (record order).
std::vector<std::string> ColumnsOf(const std::string& sql) {
  std::vector<std::string> names, key;
  size_t open = sql.find('('), close = sql.rfind(')');
  if (open == std::string::npos || close == std::string::npos || close <= open)
    return names;
  std::string body = sql.substr(open + 1, close - open - 1);
  std::vector<std::string> pieces;
  int depth = 0;
  std::string current;
  for (char c : body) {
    if (c == '(') ++depth;
    if (c == ')') --depth;
    if (c == ',' && depth == 0) {
      pieces.push_back(current);
      current.clear();
    } else
      current += c;
  }
  pieces.push_back(current);
  for (std::string piece : pieces) {
    piece = Trim(piece);
    std::string upper = piece;
    for (char& c : upper) c = char(toupper(u8(c)));
    if (upper.compare(0, 11, "PRIMARY KEY") == 0) {
      size_t a = piece.find('('), b = piece.find(')');
      if (a != std::string::npos && b != std::string::npos) {
        std::string list = piece.substr(a + 1, b - a - 1);
        size_t at = 0;
        while (at <= list.size()) {
          size_t comma = list.find(',', at);
          if (comma == std::string::npos) comma = list.size();
          key.push_back(Trim(list.substr(at, comma - at)));
          at = comma + 1;
        }
      }
      continue;
    }
    if (upper.compare(0, 7, "FOREIGN") == 0 ||
        upper.compare(0, 6, "UNIQUE") == 0 ||
        upper.compare(0, 5, "CHECK") == 0 ||
        upper.compare(0, 10, "CONSTRAINT") == 0)
      continue;
    size_t end = piece.find_first_of(" \t\r\n");
    std::string name = piece.substr(0, end);
    if (name.size() >= 2 &&
        (name[0] == '"' || name[0] == '[' || name[0] == '`'))
      name = name.substr(1, name.size() - 2);
    names.push_back(name);
  }
  std::string upperSql = sql;
  for (char& c : upperSql) c = char(toupper(u8(c)));
  if (upperSql.find("WITHOUT ROWID") != std::string::npos && !key.empty()) {
    std::vector<std::string> ordered = key;
    for (const std::string& n : names)
      if (std::find(key.begin(), key.end(), n) == key.end())
        ordered.push_back(n);
    return ordered;
  }
  return names;
}
}  // namespace

struct SqliteFile::Walker {
  const SqliteFile& db;
  const Row& row;
  std::vector<u8> spill;
  std::vector<SqliteValue> values;

  // The whole payload of a cell: its local part, or local part plus overflow
  // chain copied out.
  const u8* payload(const u8* local, const u8* pageEnd, u64 total,
                    bool tableLeaf, size_t& size) {
    size_t U = db.usable;
    size_t X = tableLeaf ? U - 35 : ((U - 12) * 64 / 255) - 23;
    size_t M = ((U - 12) * 32 / 255) - 23;
    size_t here;
    if (total <= X)
      here = size_t(total);
    else {
      size_t K = M + size_t((total - M) % (U - 4));
      here = K <= X ? K : M;
    }
    if (local + here > pageEnd) throw Error("SQLite cell runs past its page");
    size = size_t(total);
    if (here == total) return local;
    spill.resize(size_t(total));
    memcpy(spill.data(), local, here);
    size_t copied = here;
    u32 next = LoadBE32(local + here);
    for (int guard = 0; copied < total && next; ++guard) {
      if (guard > 1 << 20) throw Error("SQLite overflow chain loops");
      const u8* p = db.page(next);
      size_t take = std::min(size_t(total) - copied, U - 4);
      memcpy(spill.data() + copied, p + 4, take);
      copied += take;
      next = LoadBE32(p);
    }
    if (copied != total) throw Error("SQLite overflow chain ends early");
    return spill.data();
  }

  void record(const u8* data, size_t size, int64_t rowid) {
    const u8* p = data;
    const u8* end = data + size;
    u64 headerSize = Varint(p, end);
    if (headerSize > size) throw Error("SQLite record header is too large");
    const u8* headerEnd = data + headerSize;
    const u8* body = headerEnd;
    values.clear();
    while (p < headerEnd) {
      u64 type = Varint(p, headerEnd);
      size_t n = SerialSize(type);
      if (body + n > end) throw Error("SQLite record runs past its payload");
      SqliteValue v;
      if (type == 0)
        v.kind = SqliteValue::Null;
      else if (type <= 6) {
        v.kind = SqliteValue::Integer;
        int64_t x = (body[0] & 0x80) ? -1 : 0;
        for (size_t i = 0; i < n; ++i) x = int64_t(u64(x) << 8 | body[i]);
        v.integer = x;
      } else if (type == 7) {
        v.kind = SqliteValue::Real;
        u64 bits = 0;
        for (int i = 0; i < 8; ++i) bits = bits << 8 | body[i];
        memcpy(&v.real, &bits, 8);
      } else if (type == 8 || type == 9) {
        v.kind = SqliteValue::Integer;
        v.integer = type == 9;
      } else if (type >= 12) {
        v.kind = (type & 1) ? SqliteValue::Text : SqliteValue::Blob;
        v.bytes = body;
        v.size = n;
      }
      body += n;
      values.push_back(v);
    }
    row(rowid, values);
  }

  void walk(u32 number, int depth) {
    if (depth > 40) throw Error("SQLite b-tree is too deep");
    const u8* p = db.page(number);
    const u8* pageEnd = p + db.pageSize;
    const u8* h = p + (number == 1 ? 100 : 0);
    u8 type = h[0];
    bool interior = type == 2 || type == 5;
    if (type != 2 && type != 5 && type != 10 && type != 13)
      throw Error(Format("SQLite page %u has b-tree type %u", number, type));
    u16 cells = BE16(h + 3);
    const u8* pointers = h + (interior ? 12 : 8);
    for (u16 i = 0; i < cells; ++i) {
      u16 at = BE16(pointers + 2 * i);
      if (at >= db.pageSize)
        throw Error("SQLite cell pointer is outside its page");
      const u8* c = p + at;
      if (type == 13) {  // table leaf: payload size, rowid, payload
        u64 total = Varint(c, pageEnd);
        int64_t rowid = int64_t(Varint(c, pageEnd));
        size_t size;
        const u8* data = payload(c, pageEnd, total, true, size);
        record(data, size, rowid);
      } else if (type == 5) {  // table interior: left child, rowid
        walk(LoadBE32(c), depth + 1);
      } else if (type == 10) {  // index leaf: payload size, payload
        u64 total = Varint(c, pageEnd);
        size_t size;
        const u8* data = payload(c, pageEnd, total, false, size);
        record(data, size, 0);
      } else {  // index interior: left child, then a key that is itself a
                // record
        walk(LoadBE32(c), depth + 1);
        c += 4;
        u64 total = Varint(c, pageEnd);
        size_t size;
        const u8* data = payload(c, pageEnd, total, false, size);
        record(data, size, 0);
      }
    }
    if (interior) walk(LoadBE32(h + 8), depth + 1);
  }
};

SqliteFile::SqliteFile(const std::wstring& path) {
  file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                     OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS, nullptr);
  if (file == INVALID_HANDLE_VALUE) throw Error("Cannot open " + Narrow(path));
  LARGE_INTEGER size{};
  GetFileSizeEx(file, &size);
  length = u64(size.QuadPart);
  if (length < 100)
    throw Error(Narrow(path) + " is too small for an SQLite database");
  mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
  if (!mapping) throw Error("Cannot map " + Narrow(path));
  base = static_cast<const u8*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
  if (!base) throw Error("Cannot map a view of " + Narrow(path));
  if (memcmp(base, "SQLite format 3", 16) != 0)
    throw Error(Narrow(path) + " is not an SQLite 3 database");
  pageSize = BE16(base + 16);
  if (pageSize == 1) pageSize = 65536;
  if (pageSize < 512 || (pageSize & (pageSize - 1)))
    throw Error(Narrow(path) + " has an invalid page size");
  usable = pageSize - base[20];
  pageCount = u32(length / pageSize);
}

SqliteFile::~SqliteFile() {
  if (base) UnmapViewOfFile(base);
  if (mapping) CloseHandle(mapping);
  if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
}

const u8* SqliteFile::page(u32 number) const {
  if (number == 0 || number > pageCount)
    throw Error(Format("SQLite page %u is outside the file", number));
  return base + u64(number - 1) * pageSize;
}

bool SqliteFile::schema(const std::string& table, Schema& out) const {
  // sqlite_master (page 1): type, name, tbl_name, rootpage, sql.
  bool found = false;
  Row row = [&](int64_t, const std::vector<SqliteValue>& v) {
    if (found || v.size() < 5) return;
    if (v[0].text() == "table" && v[1].text() == table) {
      out.rootPage = u32(v[3].integer);
      out.sql = v[4].text();
      found = true;
    }
  };
  Walker walker{*this, row, {}, {}};
  walker.walk(1, 0);
  return found;
}

std::vector<std::string> SqliteFile::columns(const std::string& table) const {
  Schema s;
  if (!schema(table, s)) return {};
  return ColumnsOf(s.sql);
}

bool SqliteFile::scan(const std::string& table, const Row& row) const {
  Schema s;
  if (!schema(table, s) || !s.rootPage) return false;
  Walker walker{*this, row, {}, {}};
  walker.walk(s.rootPage, 0);
  return true;
}

}  // namespace rage9re

// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/census.h"

#include <atomic>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#include "rage9re/core/inflate.h"
#include "rage9re/core/xml.h"
#include "rage9re/rage/archives.h"

// The scan follows the layout facts of the rpf9 extractor (rpf9_extract\src):
// RPF9 headers sit on 4 KiB sectors, a resource begins 16 bytes into a sector
// behind 16 zero bytes and continues across adjacent zlib streams, chained
// files continue while each stream inflates to 64 KiB, media files carry their
// own lengths, and an archive's encrypted trailer is the last data it stores.

namespace rage9re {

namespace {

const u64 SegmentBytes = 256ull << 20;
const size_t ReadBlock = 64u << 20;
const size_t PlainCapacity = 128u << 20;
const size_t HeadBytes = 48;
const u64 Sector = 0x1000;
const u64 ResourceHeader = 16;

enum class Kind : u8 { Zlib, Media, Rsc8, Rpf9, Stored };

struct Item {
  u64 offset = 0;
  u64 stored =
      0;         // bytes the item occupies (zlib: through the Adler-32 trailer)
  u32 size = 0;  // inflated bytes (zlib)
  Kind kind = Kind::Zlib;
  bool behind =
      false;  // zlib: starts 16 bytes into a sector, behind 16 zero bytes
  u8 headSize = 0;
  u8 head[HeadBytes]{};
  u32 detail[12]{};   // RPF9 header fields, RSC8 header words, 0DRP struct
                      // record
  std::string label;  // media extension or RSC8 name
  std::string note;   // media description
  std::vector<std::string> names;
  u64 end() const { return offset + stored; }
};

struct Segment {
  std::vector<Item> items;
  u64 zeroBytes = 0, nonzeroBytes = 0, oversize = 0;
};

// Positioned buffered reads; a reload starts at the requested position.
class Reader {
 public:
  explicit Reader(const Archive& archive) : archive(archive) {}
  const u8* at(u64 position, size_t need, size_t& available) {
    if (position < start || position + need > start + length) {
      size_t want = std::max(need, ReadBlock);
      if (buffer.size() < want) buffer.resize(want);
      length = archive.readSome(position, buffer.data(), want);
      start = position;
    }
    available = size_t(start + length - position);
    return buffer.data() + (position - start);
  }

 private:
  const Archive& archive;
  std::vector<u8> buffer;
  u64 start = 0, length = 0;
};

u32 BE32(const u8* p) { return LoadBE32(p); }

// --- RPF9 headers
// -------------------------------------------------------------------------
// 9FPR, u32 +4 length (end of the two record tables, the data start), u32 +8
// split (end of the first table), u32 +0x0C trailer size, u64 +0x10 id, u32
// +0x24 file count; both tables hold 16-byte records and are encrypted.
struct Header {
  u64 at = 0, length = 0, split = 0, trailer = 0, id = 0;
  u32 files = 0, unknown20 = 0, unknown28 = 0, unknown2c = 0;
};

bool ParseHeader(const u8* h, u64 at, u64 fileSize, Header& header) {
  if (memcmp(h, "9FPR", 4) != 0) return false;
  u64 length = Load<u32>(h + 4), split = Load<u32>(h + 8);
  if (split < 0x40 || length < split || (split - 0x40) % 16 ||
      (length - split) % 16 || at + length > fileSize)
    return false;
  header.at = at;
  header.length = length;
  header.split = split;
  header.trailer = Load<u32>(h + 0x0C);
  header.id = Load<u64>(h + 0x10);
  header.unknown20 = Load<u32>(h + 0x20);
  header.files = Load<u32>(h + 0x24);
  header.unknown28 = Load<u32>(h + 0x28);
  header.unknown2c = Load<u32>(h + 0x2C);
  return true;
}

void StoreHeader(const Header& header, Item& item) {
  item.kind = Kind::Rpf9;
  item.offset = header.at;
  item.stored = header.length;
  item.detail[0] = u32(header.length);
  item.detail[1] = u32(header.split);
  item.detail[2] = u32(header.trailer);
  item.detail[3] = u32(header.id);
  item.detail[4] = u32(header.id >> 32);
  item.detail[5] = header.files;
  item.detail[6] = header.unknown20;
  item.detail[7] = header.unknown28;
  item.detail[8] = header.unknown2c;
}

Header LoadHeader(const Item& item) {
  Header header;
  header.at = item.offset;
  header.length = item.detail[0];
  header.split = item.detail[1];
  header.trailer = item.detail[2];
  header.id = u64(item.detail[4]) << 32 | item.detail[3];
  header.files = item.detail[5];
  header.unknown20 = item.detail[6];
  header.unknown28 = item.detail[7];
  header.unknown2c = item.detail[8];
  return header;
}

// --- Media with their own lengths
// ---------------------------------------------------------
bool Media(Item& item, u64 at, u64 length, const char* extension,
           const std::string& note) {
  item.kind = Kind::Media;
  item.offset = at;
  item.stored = length;
  item.label = extension;
  item.note = note;
  return true;
}

bool ProbeBink(Reader& reader, u64 p, u64 fileEnd, Item& item) {
  size_t available;
  const u8* d = reader.at(p, 0x2C, available);
  if (available < 0x2C) return false;
  const char* extension = memcmp(d, "BIK", 3) == 0   ? "bik"
                          : memcmp(d, "KB2", 3) == 0 ? "bk2"
                                                     : nullptr;
  if (!extension || d[3] < 'a' || d[3] > 'z') return false;
  u64 length = u64(Load<u32>(d + 4)) + 8;
  u32 frames = Load<u32>(d + 8), width = Load<u32>(d + 0x14),
      height = Load<u32>(d + 0x18);
  u32 num = Load<u32>(d + 0x1C), den = Load<u32>(d + 0x20),
      tracks = Load<u32>(d + 0x28);
  if (length < 0x2C || p + length > fileEnd || !frames || frames > (1u << 20) ||
      !width || width > 8192 || !height || height > 8192 || !num ||
      num > 1000 || !den || den > 1000 || tracks > 16)
    return false;
  return Media(item, p, length, extension,
               Format("%u frames %ux%u %u/%u fps %u audio", frames, width,
                      height, num, den, tracks));
}

bool ProbeRiff(Reader& reader, u64 p, u64 fileEnd, Item& item) {
  size_t available;
  const u8* d = reader.at(p, 36, available);
  if (available < 36 || memcmp(d, "RIFF", 4) != 0) return false;
  u64 length = u64(Load<u32>(d + 4)) + 8;
  if (length < 16 || p + length > fileEnd) return false;
  if (memcmp(d + 8, "WAVE", 4) == 0 && memcmp(d + 12, "fmt ", 4) == 0)
    return Media(
        item, p, length, "wav",
        Format("%u ch, %u Hz, %u-bit, format 0x%04x", Load<u16>(d + 22),
               Load<u32>(d + 24), Load<u16>(d + 34), Load<u16>(d + 20)));
  if (memcmp(d + 8, "AVI ", 4) == 0 && memcmp(d + 12, "LIST", 4) == 0)
    return Media(item, p, length, "avi", "");
  if (memcmp(d + 8, "WEBP", 4) == 0) return Media(item, p, length, "webp", "");
  return false;
}

bool ProbeOgg(Reader& reader, u64 p, u64 fileEnd, Item& item) {
  u64 length = 0;
  int pages = 0;
  bool ended = false;
  std::string codec = "unknown codec";
  for (;;) {
    u64 position = p + length;
    if (position + 27 > fileEnd) break;
    size_t available;
    const u8* page =
        reader.at(position, size_t(std::min<u64>(27 + 255, fileEnd - position)),
                  available);
    if (available < 27 || memcmp(page, "OggS\0", 5) != 0) break;
    u8 flags = page[5];
    size_t segments = page[26];
    if (available < 27 + segments) break;
    u64 payload = 0;
    for (size_t s = 0; s < segments; ++s) payload += page[27 + s];
    u64 size = 27 + segments + payload;
    if (position + size > fileEnd) break;
    if (pages == 0) {
      if (!(flags & 0x02)) return false;
      static const std::pair<const char*, const char*> codecs[] = {
          {"\x01vorbis", "Vorbis"},
          {"OpusHead", "Opus"},
          {"\x7f"
           "FLAC",
           "FLAC"},
          {"\x80theora", "Theora"},
          {"Speex   ", "Speex"}};
      const u8* body = reader.at(position + 27 + segments, 8, available);
      for (const auto& entry : codecs)
        if (available >= strlen(entry.first) &&
            memcmp(body, entry.first, strlen(entry.first)) == 0)
          codec = entry.second;
    } else if (ended && (flags & 0x02)) {
      break;
    }
    length += size;
    ++pages;
    ended |= (flags & 0x04) != 0;
  }
  if (!ended) return false;
  return Media(item, p, length, "ogg",
               Format("%s, %d pages", codec.c_str(), pages));
}

bool ProbePng(Reader& reader, u64 p, u64 fileEnd, Item& item) {
  size_t available;
  const u8* d = reader.at(p, 24, available);
  if (available < 24 || memcmp(d, "\x89PNG\r\n\x1a\n", 8) != 0 ||
      memcmp(d + 8, "\0\0\0\x0dIHDR", 8) != 0)
    return false;
  std::string note = Format("%ux%u", BE32(d + 16), BE32(d + 20));
  u64 length = 8;
  for (int chunks = 0; chunks < 100000; ++chunks) {
    if (p + length + 8 > fileEnd) return false;
    const u8* chunk = reader.at(p + length, 8, available);
    if (available < 8) return false;
    bool last = memcmp(chunk + 4, "IEND", 4) == 0;
    length += u64(BE32(chunk)) + 12;
    if (last)
      return p + length <= fileEnd && Media(item, p, length, "png", note);
  }
  return false;
}

bool ProbeAmr(Reader& reader, u64 p, u64 fileEnd, Item& item) {
  static const size_t narrow[16] = {13, 14, 16, 18, 20, 21, 27, 32,
                                    6,  0,  0,  0,  0,  0,  0,  1};
  static const size_t wide[16] = {18, 24, 33, 37, 41, 47, 51, 59,
                                  61, 6,  0,  0,  0,  0,  1,  1};
  size_t available;
  const u8* d =
      reader.at(p, size_t(std::min<u64>(8u << 20, fileEnd - p)), available);
  const char* extension;
  const size_t* sizes;
  size_t length;
  if (available >= 9 && memcmp(d, "#!AMR-WB\n", 9) == 0) {
    extension = "awb";
    sizes = wide;
    length = 9;
  } else if (available >= 6 && memcmp(d, "#!AMR\n", 6) == 0) {
    extension = "amr";
    sizes = narrow;
    length = 6;
  } else {
    return false;
  }
  size_t frames = 0;
  while (length < available) {
    u8 head = d[length];
    size_t size = sizes[(head >> 3) & 15];
    if (!size || (head & 0x83) || length + size > available) break;
    length += size;
    ++frames;
  }
  if (frames < 8) return false;
  return Media(item, p, length, extension,
               Format("%zu frames, %zu s", frames, frames / 50));
}

bool ProbeAwc(Reader& reader, u64 p, u64 fileEnd, Item& item) {
  static const u32 knownFlags[] = {0xff020001, 0xff210001, 0xff250001,
                                   0xff610001};
  size_t available;
  const u8* d = reader.at(p, 16, available);
  if (available < 16 || memcmp(d, "ADAT", 4) != 0) return false;
  u32 flags = Load<u32>(d + 4);
  size_t streams = Load<u32>(d + 8), headerLength = Load<u32>(d + 12);
  if (std::find(std::begin(knownFlags), std::end(knownFlags), flags) ==
      std::end(knownFlags))
    return false;
  if (headerLength < 16 || headerLength > (64u << 20) ||
      p + headerLength > fileEnd || streams > (1u << 20))
    return false;
  const u8* h = reader.at(p, headerLength, available);
  if (available < headerLength) return false;
  auto has = [&](u32 flag) { return (flags & flag) != 0; };
  size_t firstTags = 16 + (has(0x400000) ? 4 : 0);
  size_t table = firstTags + (has(0x10000) ? 2 * streams : 0);
  size_t ids = table + (has(0x200000) ? 4 * (streams + 1) : 0);
  size_t tags = ids + 4 * streams;
  if (tags > headerLength) return false;
  size_t count = 0;
  for (size_t s = 0; s < streams; ++s) {
    if (has(0x10000)) {
      if (firstTags + 2 * s + 2 > headerLength ||
          Load<u16>(h + firstTags + 2 * s) != count)
        return false;
    }
    count += Load<u32>(h + ids + 4 * s) >> 29;
  }
  if (tags + 8 * count != headerLength) return false;
  u64 length = headerLength;
  bool hasData = false;
  for (size_t t = 0; t < count; ++t) {
    u64 tag = Load<u64>(h + tags + 8 * t);
    u64 kind = tag >> 56, size = (tag >> 28) & 0xfffffff, at = tag & 0xfffffff;
    if ((size > 0 && at < headerLength) || p + at + size > fileEnd)
      return false;
    length = std::max(length, at + size);
    hasData |= kind == 0x55 && size > 0;
  }
  if (streams && !hasData) return false;
  return Media(item, p, length, "awc",
               Format("%zu streams, flags 0x%x", streams, flags));
}

bool ProbeMedia(Reader& reader, u64 p, u64 fileEnd, Item& item) {
  size_t available;
  const u8* d = reader.at(p, 16, available);
  if (available < 16) return false;
  switch (d[0]) {
    case 'B':
    case 'K':
      return ProbeBink(reader, p, fileEnd, item);
    case 'R':
      return ProbeRiff(reader, p, fileEnd, item);
    case 'O':
      return ProbeOgg(reader, p, fileEnd, item);
    case 0x89:
      return ProbePng(reader, p, fileEnd, item);
    case '#':
      return ProbeAmr(reader, p, fileEnd, item);
    case 'A':
      return ProbeAwc(reader, p, fileEnd, item);
    default:
      return false;
  }
}

bool NameChar(u8 c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '_' || c == '-';
}

// Resource names carried in the data: "<name>.#dr" (drawable), ".#ft"
// (fragment), ".#dd" (drawable dictionary), ".#td" (texture dictionary) and
// similar two-letter types.
void ScanNames(const u8* data, size_t size, std::vector<std::string>& names) {
  std::set<std::string> found;
  for (size_t i = 1; i + 3 < size; ++i) {
    if (data[i] != '#' || data[i - 1] != '.') continue;
    u8 a = data[i + 1], b = data[i + 2];
    if (a < 'a' || a > 'z' || b < 'a' || b > 'z' || NameChar(data[i + 3]) ||
        data[i + 3] == '.')
      continue;
    size_t begin = i - 1;
    while (begin > 0 && i - 1 - begin < 96 && NameChar(data[begin - 1]))
      --begin;
    if (i - 1 - begin < 2) continue;
    found.insert(std::string(reinterpret_cast<const char*>(data + begin),
                             i + 3 - begin));
    if (found.size() >= 4096) break;
  }
  names.assign(found.begin(), found.end());
}

// --- The scan of one segment
// -----------------------------------------------------------------
void ScanSegment(const Archive& archive, u64 begin, u64 end, Segment& out,
                 std::vector<u8>& plain, std::atomic<u64>& progress) {
  Reader reader(archive);
  const u64 fileEnd = archive.size();
  u64 p = AlignUp(begin, 16), reported = p;
  u64 runStart = 0, runEnd = 0, lastZero = ~0ull;
  bool runOpen = false;
  // Non-zero bytes that no recognised item explains are kept as runs; between
  // two items they form one stored file, or a structure (an archive's trailer).
  auto closeRun = [&]() {
    if (!runOpen) return;
    Item item;
    item.kind = Kind::Stored;
    item.offset = runStart;
    item.stored = runEnd - runStart;
    out.items.push_back(std::move(item));
    runOpen = false;
  };
  auto unit = [&](const u8* q, u64 at, size_t n) {
    bool zero = n == 16 ? (Load<u64>(q) == 0 && Load<u64>(q + 8) == 0)
                        : std::all_of(q, q + n, [](u8 b) { return b == 0; });
    if (zero) {
      out.zeroBytes += n;
      lastZero = at;
      return;
    }
    out.nonzeroBytes += n;
    if (runOpen && runEnd == at) {
      runEnd = at + n;
      return;
    }
    closeRun();
    runOpen = true;
    runStart = at;
    runEnd = at + n;
  };
  auto push = [&](Item&& item) {
    closeRun();
    out.items.push_back(std::move(item));
  };
  auto tryZlib = [&]() {
    size_t need = 1u << 20;
    for (;;) {
      size_t available;
      const u8* input =
          reader.at(p, size_t(std::min<u64>(need, fileEnd - p)), available);
      InflateResult result =
          InflateZlib(input, available, plain.data(), plain.size());
      if (result.status == InflateStatus::Done) {
        Item item;
        item.kind = Kind::Zlib;
        item.offset = p;
        item.stored = result.consumed;
        item.size = u32(result.produced);
        item.behind = p % Sector == ResourceHeader && lastZero == p - 16;
        item.headSize = u8(std::min<size_t>(HeadBytes, result.produced));
        memcpy(item.head, plain.data(), item.headSize);
        // A self-describing resource: "0DRP" at +0x10, root count u32 at +0x20
        // and the struct table pointer at +0x28 (records of 32 bytes; the first
        // u32 is a type hash).
        if (result.produced >= 0x30 &&
            memcmp(plain.data() + 0x10, "0DRP", 4) == 0) {
          u64 table = Load<u64>(plain.data() + 0x28);
          if (table >= 0x50000000 &&
              table - 0x50000000 + 32 <= result.produced) {
            const u8* record = plain.data() + (table - 0x50000000);
            for (int k = 0; k < 8; ++k)
              item.detail[k] = Load<u32>(record + 4 * k);
          }
        }
        ScanNames(plain.data(), result.produced, item.names);
        u64 next = AlignUp(p + result.consumed, 16);
        push(std::move(item));
        p = next;
        return true;
      }
      if (result.status == InflateStatus::Truncated &&
          p + available < fileEnd && need < (512u << 20)) {
        need = std::max<size_t>(need * 4, available * 2);
        continue;
      }
      if (result.status == InflateStatus::OutputFull) ++out.oversize;
      return false;
    }
  };

  while (p < end && p < fileEnd) {
    if (p - reported >= (8u << 20)) {
      progress += p - reported;
      reported = p;
    }
    size_t available = 0;
    const u8* d = reader.at(p, 64, available);
    if (available < 64) {  // the last bytes of the file
      for (size_t k = 0; k < available; k += 16)
        unit(d + k, p + k, std::min<size_t>(16, available - k));
      p += available;
      break;
    }
    // Skip unremarkable 16-byte units quickly.
    size_t i = 0;
    bool candidate = false;
    while (p + i < end && i + 64 <= available) {
      const u8* q = d + i;
      u8 b = q[0];
      if (((b & 15) == 8 && IsZlibHeader(q)) || b == 'K' || b == 'R' ||
          b == '9' || b == 'A' || b == 'B' || b == 'O' || b == 0x89 ||
          b == '#') {
        candidate = true;
        break;
      }
      unit(q, p + i, 16);
      i += 16;
    }
    p += i;
    if (!candidate) continue;
    d += i;

    if (IsZlibHeader(d) && tryZlib()) continue;
    Item item;
    if (ProbeMedia(reader, p, fileEnd, item)) {
      u64 next = AlignUp(p + item.stored, 16);
      push(std::move(item));
      p = next;
      continue;
    }
    d = reader.at(p, 64, available);
    Header header;
    if (p % Sector == 0 && ParseHeader(d, p, fileEnd, header)) {
      StoreHeader(header, item);
      push(std::move(item));
      p += header.length;  // the encrypted record tables
      continue;
    }
    if (memcmp(d, "RSC8", 4) == 0) {
      item.kind = Kind::Rsc8;
      item.offset = p;
      item.stored = 16;
      for (int k = 0; k < 8; ++k) item.detail[k] = Load<u32>(d + 4 + 4 * k);
      const u8* name = reader.at(p + 0x30, 160, available);
      size_t limit = std::min<size_t>(available, 160), n = 0;
      while (n < limit && name[n] >= 0x20 && name[n] < 0x7F) ++n;
      if (n >= 2 && n < limit && name[n] == 0)
        item.label.assign(reinterpret_cast<const char*>(name), n);
      push(std::move(item));
      d = reader.at(p, 16, available);
    }
    unit(d, p, 16);
    p += 16;
  }
  closeRun();
  progress += (p > reported ? p - reported : 0);
}

// --- Files, archives and classification
// ------------------------------------------------------
struct FileRecord {
  u64 offset = 0, stored = 0, size = 0;
  u32 parts = 0;
  bool resource = false;
  std::string kind, detail;
  std::set<std::string> names;
};

struct ArchiveInfo {
  Header header;
  u64 bodyStart = 0, trailerStart = 0, trailerEnd = 0;
  u64 found = 0;
  std::map<std::string, u64> contents;
};

// The inflated content that starts a new file even where a chain or resource
// could continue (the extractor's signature check).
bool Signature(const Item& item) {
  const u8* h = item.head;
  size_t n = item.headSize;
  auto starts = [&](const char* magic, size_t length) {
    return n >= length && memcmp(h, magic, length) == 0;
  };
  return starts("PSIN", 4) || starts("<?xml", 5) ||
         starts("\xEF\xBB\xBF<?xml", 8) || starts("KB2", 3) ||
         starts("BIK", 3) || starts("RIFF", 4) || starts("OggS", 4) ||
         starts("\x89PNG", 4) || starts("#!AMR", 5) || starts("ADAT", 4);
}

std::string Classify(const Item& item, std::string& detail) {
  const u8* h = item.head;
  size_t n = item.headSize;
  auto starts = [&](const char* magic) {
    return n >= strlen(magic) && memcmp(h, magic, strlen(magic)) == 0;
  };
  if (starts("<?xml") || (n && h[0] == '<') ||
      (n >= 3 && h[0] == 0xEF && h[1] == 0xBB && h[2] == 0xBF))
    return "xml";
  if (n >= 0x15 && memcmp(h + 0x10, "0DRP", 4) == 0) {
    detail = Format("v%u roots=%u type=%08x", h[0x14],
                    n >= 0x24 ? Load<u32>(h + 0x20) : 0, item.detail[0]);
    return "0drp";
  }
  for (const char* magic : {"PSIN", "RBF0", "PAMH", "MHIU", "RDS5", "SPS1"})
    if (starts(magic)) return Lower(magic);
  if (n >= 16 && Load<u64>(h) == 0) {
    u64 pointer = Load<u64>(h + 8);
    if (pointer >= 0x50000000 && pointer < 0x70000000) return "pgbase";
    return "zero-prefix";
  }
  if (n >= 4 && h[0] == 0x42 && h[1] == 0x40 && h[2] == 0 && h[3] == 0)
    return "page-4240";
  if (n >= 4 && h[0] == 0x63 && h[1] == 0x30 && h[2] == 0 && h[3] == 0)
    return "page-6330";
  if (n >= 4 && Load<u32>(h) == 0x80808080) return "page-8080";
  size_t printable = 0;
  for (size_t i = 0; i < n; ++i)
    printable += (h[i] >= 0x20 && h[i] < 0x7F) || h[i] == '\r' ||
                 h[i] == '\n' || h[i] == '\t';
  if (n >= 16 && printable == n) return "text";
  return n >= 4 ? Format("bin-%02x%02x%02x%02x", h[0], h[1], h[2], h[3])
                : "bin";
}

std::string Tsv(std::string text) {
  for (char& c : text)
    if (c == '\t' || c == '\r' || c == '\n') c = ' ';
  return text;
}

class TextFile {
 public:
  explicit TextFile(const std::wstring& path) {
    handle = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
      throw Error("Cannot write " + Narrow(path));
  }
  ~TextFile() {
    flush();
    CloseHandle(handle);
  }
  void write(const std::string& text) {
    pending += text;
    if (pending.size() > (1u << 20)) flush();
  }
  void flush() {
    DWORD written = 0;
    if (!pending.empty())
      WriteFile(handle, pending.data(), DWORD(pending.size()), &written,
                nullptr);
    pending.clear();
  }

 private:
  HANDLE handle;
  std::string pending;
};

void Collect(const XmlNode& node, const char* name,
             std::vector<std::string>& values) {
  if (node.name == name) values.push_back(node.value());
  for (const auto& child : node.children) Collect(*child, name, values);
}

std::string Size(u64 bytes) {
  if (bytes >= (1ull << 30))
    return Format("%.2f GiB", double(bytes) / double(1ull << 30));
  if (bytes >= (1ull << 20))
    return Format("%.1f MiB", double(bytes) / double(1ull << 20));
  if (bytes >= 1024) return Format("%.1f KiB", double(bytes) / 1024.0);
  return Format("%llu B", (unsigned long long)bytes);
}

struct ArchiveEntry {
  std::string name;
  std::wstring path;
};

std::vector<ArchiveEntry> FindArchives(const std::wstring& package) {
  std::vector<ArchiveEntry> list;
  auto scan = [&](const std::wstring& directory) {
    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW((directory + L"\\*.rpf").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
      std::wstring file = data.cFileName;
      list.push_back({Lower(Narrow(file.substr(0, file.size() - 4))),
                      directory + L"\\" + file});
    } while (FindNextFileW(find, &data));
    FindClose(find);
  };
  scan(package);
  WIN32_FIND_DATAW data;
  HANDLE find = FindFirstFileW((package + L"\\pack\\*").c_str(), &data);
  if (find != INVALID_HANDLE_VALUE) {
    do {
      if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
          data.cFileName[0] != L'.')
        scan(package + L"\\pack\\" + data.cFileName);
    } while (FindNextFileW(find, &data));
    FindClose(find);
  }
  return list;
}

// Subtracts the structure ranges (sorted) from a stored span.
void Subtract(const Item& stored,
              const std::vector<std::pair<u64, u64>>& structure,
              std::vector<Item>& out) {
  u64 at = stored.offset, end = stored.end();
  auto first = std::lower_bound(
      structure.begin(), structure.end(), std::make_pair(at, u64(0)),
      [](const std::pair<u64, u64>& a, const std::pair<u64, u64>& b) {
        return a.second <= b.first;
      });
  for (auto range = first; range != structure.end() && range->first < end;
       ++range) {
    if (range->second <= at) continue;
    if (range->first > at) {
      Item piece = stored;
      piece.offset = at;
      piece.stored = range->first - at;
      out.push_back(piece);
    }
    at = std::max(at, range->second);
  }
  if (at < end) {
    Item piece = stored;
    piece.offset = at;
    piece.stored = end - at;
    out.push_back(piece);
  }
}

void CensusArchive(const ArchiveEntry& entry, const std::wstring& catalog) {
  Archive archive(entry.path, entry.name, false);
  u64 begin = archive.isRpf9() ? archive.dataStart() : 0;
  u64 total = archive.size();
  size_t segments = size_t((total - begin + SegmentBytes - 1) / SegmentBytes);
  // The package sits on a hard disk; two readers keep it streaming without much
  // seeking.
  unsigned workers =
      std::max(1u, std::min(2u, std::thread::hardware_concurrency()));
  workers = unsigned(std::min<size_t>(workers, std::max<size_t>(1, segments)));
  Log("Census %s: %s, data from %s, %zu segments, %u workers",
      entry.name.c_str(), Size(total).c_str(), Hex(begin).c_str(), segments,
      workers);
  LARGE_INTEGER frequency, started, now;
  QueryPerformanceFrequency(&frequency);
  QueryPerformanceCounter(&started);

  std::vector<Segment> results(segments);
  std::atomic<size_t> nextSegment(0);
  std::atomic<u64> progress(0);
  std::mutex failure;
  std::string error;
  std::vector<std::thread> threads;
  for (unsigned w = 0; w < workers; ++w)
    threads.emplace_back([&]() {
      std::vector<u8> plain(PlainCapacity);
      for (;;) {
        size_t index = nextSegment++;
        if (index >= segments) return;
        try {
          u64 segmentBegin = begin + u64(index) * SegmentBytes;
          ScanSegment(archive, segmentBegin,
                      std::min(total, segmentBegin + SegmentBytes),
                      results[index], plain, progress);
        } catch (const std::exception& e) {
          std::lock_guard<std::mutex> guard(failure);
          error = e.what();
        }
      }
    });
  std::thread reporter;
  std::atomic<bool> finished(false);
  if (total > (2ull << 30))
    reporter = std::thread([&]() {
      int ticks = 0;
      while (!finished) {
        Sleep(250);
        if (++ticks % 40) continue;
        Log("  %s: %.0f%%", entry.name.c_str(),
            100.0 * double(progress) / double(total - begin));
      }
    });
  for (auto& thread : threads) thread.join();
  finished = true;
  if (reporter.joinable()) reporter.join();
  if (!error.empty()) throw Error(entry.name + ": " + error);

  // Merge the segments. A scan may run past its segment's end (an item that
  // straddles the boundary); whatever the next segment found inside that item
  // belongs to it.
  std::vector<Item> items;
  u64 covered = begin, zeroBytes = 0, nonzeroBytes = 0, oversize = 0,
      internalZeros = 0;
  for (Segment& segment : results) {
    zeroBytes += segment.zeroBytes;
    nonzeroBytes += segment.nonzeroBytes;
    oversize += segment.oversize;
    for (Item& item : segment.items) {
      if (item.kind == Kind::Stored) {
        if (item.end() <= covered) continue;
        if (item.offset < covered) {
          item.stored = item.end() - covered;
          item.offset = covered;
        }
        if (!items.empty() &&
            items.back().kind ==
                Kind::Stored) {  // runs in one gap form one span
          internalZeros +=
              item.offset - std::min(item.offset, items.back().end());
          items.back().stored = item.end() - items.back().offset;
          continue;
        }
        items.push_back(std::move(item));
        continue;
      }
      if (item.offset < covered) continue;
      if (item.kind != Kind::Rsc8) covered = item.end();
      items.push_back(std::move(item));
    }
    segment.items.clear();
    segment.items.shrink_to_fit();
  }

  // Archives: the file's own header and every nested header. An archive's
  // trailer is the last non-zero data before its limit that no file explains
  // (the next nested header, or for the last one, the outer trailer).
  std::vector<ArchiveInfo> archives;
  {
    std::vector<u8> first = archive.read(0, size_t(std::min<u64>(64, total)));
    ArchiveInfo outer;
    if (first.size() >= 64 && ParseHeader(first.data(), 0, total, outer.header))
      archives.push_back(outer);
  }
  for (const Item& item : items)
    if (item.kind == Kind::Rpf9) {
      ArchiveInfo nested;
      nested.header = LoadHeader(item);
      archives.push_back(nested);
    }
  auto place = [&](ArchiveInfo& info, u64 limit) {
    u64 start = info.header.at + info.header.length;
    limit = std::max(limit, start);
    u64 end = start;
    auto after = std::lower_bound(
        items.begin(), items.end(), limit,
        [](const Item& item, u64 value) { return item.offset < value; });
    for (auto it = after; it != items.begin();) {
      --it;
      if (it->end() <= start) break;
      if (it->kind != Kind::Stored) continue;
      end = std::min(AlignUp(it->end(), 16), limit);
      break;
    }
    info.bodyStart = start;
    info.trailerEnd = end;
    info.trailerStart = std::max(
        start, end >= info.header.trailer ? end - info.header.trailer : 0);
  };
  if (!archives.empty()) {
    place(archives[0], total);
    for (size_t i = 1; i < archives.size(); ++i)
      place(archives[i], i + 1 < archives.size() ? archives[i + 1].header.at
                                                 : archives[0].trailerStart);
  }
  std::vector<std::pair<u64, u64>> structure;
  for (const ArchiveInfo& info : archives) {
    structure.emplace_back(info.header.at, info.header.at + info.header.length);
    if (info.trailerEnd > info.trailerStart)
      structure.emplace_back(info.trailerStart, info.trailerEnd);
  }
  std::sort(structure.begin(), structure.end());
  auto owner = [&](u64 at) -> ArchiveInfo* {
    for (size_t i = archives.size(); i-- > 0;)
      if (at >= archives[i].bodyStart && at < archives[i].trailerStart)
        return &archives[i];
    return archives.empty() ? nullptr : &archives[0];
  };

  // Files: zlib streams joined into chains and resources, media, and stored
  // spans (minus the archive structure). RSC8 headers name the stored span that
  // starts with them.
  std::map<u64, std::string> rsc8Names;
  for (const Item& item : items)
    if (item.kind == Kind::Rsc8)
      rsc8Names[item.offset] =
          item.label.empty() ? "RSC8" : "RSC8 " + item.label;
  std::vector<FileRecord> files;
  u64 streams = 0, zlibBytes = 0, inflated = 0, mediaBytes = 0, storedBytes = 0,
      structureBytes = 0;
  std::map<std::string, std::pair<u64, u64>>
      media;  // extension -> files, bytes
  std::vector<const Item*> mediaItems, rsc8Items, nestedItems;
  const Item* previous = nullptr;
  for (const Item& item : items) {
    if (item.kind != Kind::Zlib) previous = nullptr;
    if (item.kind == Kind::Rsc8) {
      rsc8Items.push_back(&item);
      continue;
    }
    if (item.kind == Kind::Rpf9) {
      nestedItems.push_back(&item);
      continue;
    }
    if (item.kind == Kind::Media) {
      mediaItems.push_back(&item);
      mediaBytes += item.stored;
      media[item.label].first++;
      media[item.label].second += item.stored;
      FileRecord file;
      file.offset = item.offset;
      file.stored = file.size = item.stored;
      file.parts = 1;
      file.kind = "media-" + item.label;
      file.detail = item.note;
      files.push_back(file);
      continue;
    }
    if (item.kind == Kind::Stored) {
      std::vector<Item> pieces;
      Subtract(item, structure, pieces);
      for (const Item& piece : pieces) {
        FileRecord file;
        file.offset = piece.offset;
        file.stored = file.size = piece.stored;
        file.parts = 1;
        file.kind = "stored";
        auto name = rsc8Names.find(piece.offset);
        if (name != rsc8Names.end()) file.detail = name->second;
        storedBytes += piece.stored;
        files.push_back(file);
      }
      continue;
    }
    ++streams;
    zlibBytes += item.stored;
    inflated += item.size;
    FileRecord* current = files.empty() ? nullptr : &files.back();
    bool adjacent = previous && item.offset == AlignUp(previous->end(), 16);
    bool continues = adjacent && current &&
                     (current->resource || previous->size == 65536) &&
                     !item.behind && !Signature(item);
    if (!continues) {
      FileRecord file;
      file.offset = item.offset;
      file.resource = item.behind && !Signature(item);
      file.kind = Classify(item, file.detail);
      files.push_back(file);
      current = &files.back();
    }
    current->stored = item.end() - current->offset;
    current->size += item.size;
    ++current->parts;
    for (const std::string& name : item.names)
      if (current->names.size() < 20000) current->names.insert(name);
    previous = &item;
  }
  for (const auto& range : structure)
    structureBytes += range.second - range.first;
  for (const FileRecord& file : files)
    if (ArchiveInfo* info = owner(file.offset)) {
      info->found++;
      info->contents[file.resource ? "resource"
                     : file.kind.compare(0, 6, "media-") == 0
                         ? file.kind.substr(6)
                     : file.kind == "stored" ? "stored"
                                             : "zlib"]++;
    }
  for (size_t i = 1; i < archives.size(); ++i)
    if (ArchiveInfo* info = owner(archives[i].header.at)) {
      info->found++;
      info->contents["rpf"]++;
    }

  // XML documents: read whole, keep a copy, and record roots, ids and the files
  // they list.
  std::wstring xmlDirectory = catalog + L"\\xml\\" + Widen(entry.name);
  std::map<std::string, int> roots;
  std::vector<std::pair<std::string, std::vector<std::string>>> fileLists;
  int xmlSaved = 0;
  for (FileRecord& file : files) {
    if (file.kind != "xml" || file.size > (32u << 20)) continue;
    if (!xmlSaved++) {
      CreateDirectoryW((catalog + L"\\xml").c_str(), nullptr);
      CreateDirectoryW(xmlDirectory.c_str(), nullptr);
    }
    std::vector<u8> data;
    try {
      data = ReadChain(archive, file.offset, size_t(file.size));
    } catch (const std::exception&) {
      file.detail = "unreadable chain";
      continue;
    }
    std::string root = "fragment";
    try {
      auto document = ParseXml(data, entry.name + Hex(file.offset));
      root = document->name;
      std::string id = document->childValue("id");
      if (id.empty()) id = document->childValue("Name");
      file.detail = root + (id.empty() ? "" : " id=" + id);
      std::vector<std::string> listed;
      Collect(*document, "filename", listed);
      if (!listed.empty())
        fileLists.emplace_back(file.detail + " @" + Hex(file.offset), listed);
    } catch (const std::exception&) {
      file.detail = "fragment";
    }
    roots[root]++;
    while (!data.empty() && data.back() == 0) data.pop_back();
    TextFile copy(xmlDirectory + L"\\" +
                  Widen(Format("%010llx_%s.xml",
                               (unsigned long long)file.offset, root.c_str())));
    copy.write(std::string(data.begin(), data.end()));
  }

  // Catalog files.
  std::wstring base = catalog + L"\\" + Widen(entry.name);
  std::map<std::string, std::pair<u64, u64>> classes;
  std::map<std::string, std::set<std::string>> namesByType;
  std::map<u32, u64> resourceTypes;
  u64 resources = 0;
  {
    TextFile out(base + L".files.tsv");
    out.write(
        "offset\tarchive\tstored\tsize\tparts\tclass\tresource\tdetail\tnames"
        "\n");
    TextFile names(base + L".names.tsv");
    names.write("offset\tname\n");
    for (const FileRecord& file : files) {
      classes[file.kind].first++;
      classes[file.kind].second += file.size;
      resources += file.resource;
      if (file.kind == "0drp") {
        size_t at = file.detail.find("type=");
        resourceTypes[at == std::string::npos
                          ? 0
                          : u32(strtoul(file.detail.c_str() + at + 5, nullptr,
                                        16))]++;
      }
      std::string list;
      int shown = 0;
      for (const std::string& name : file.names) {
        names.write(Format("%llx\t", (unsigned long long)file.offset) + name +
                    "\n");
        size_t dot = name.rfind(".#");
        namesByType[dot == std::string::npos ? "?" : name.substr(dot + 2)]
            .insert(name.substr(0, dot));
        if (shown++ < 8) list += (list.empty() ? "" : ";") + name;
      }
      ArchiveInfo* info = owner(file.offset);
      out.write(Format("%llx\t%llx\t%llu\t%llu\t%u\t",
                       (unsigned long long)file.offset,
                       (unsigned long long)(info ? info->header.at : 0),
                       (unsigned long long)file.stored,
                       (unsigned long long)file.size, file.parts) +
                file.kind + (file.resource ? "\tyes\t" : "\t\t") +
                Tsv(file.detail) + "\t" + Tsv(list) + "\n");
    }
    TextFile raw(base + L".raw.tsv");
    raw.write("offset\tkind\tbytes\tdetail\n");
    for (const Item* item : mediaItems)
      raw.write(Format("%llx\t%s\t%llu\t", (unsigned long long)item->offset,
                       item->label.c_str(), (unsigned long long)item->stored) +
                Tsv(item->note) + "\n");
    for (const Item* item : rsc8Items)
      raw.write(Format("%llx\trsc8\t16\t%08x %08x %08x %08x ",
                       (unsigned long long)item->offset, item->detail[0],
                       item->detail[1], item->detail[2], item->detail[3]) +
                Tsv(item->label) + "\n");
    TextFile list(base + L".archives.tsv");
    list.write(
        "offset\tlength\tsplit\trecords\ttrailer\tid\tfiles\tfound\tmatch\tbody"
        "\ttrailer_range\tunknown20\tunknown28\tunknown2c\tcontents\n");
    for (const ArchiveInfo& info : archives) {
      const Header& h = info.header;
      std::string contents;
      for (const auto& kind : info.contents)
        contents += Format("%s%llu %s", contents.empty() ? "" : ", ",
                           (unsigned long long)kind.second, kind.first.c_str());
      list.write(Format("%llx\t%llx\t%llx\t%llu+%llu\t%llx\t%016llx\t%u\t%"
                        "llu\t%s\t%llx..%llx\t%llx..%llx\t%08x\t%08x\t%08x\t",
                        (unsigned long long)h.at, (unsigned long long)h.length,
                        (unsigned long long)h.split,
                        (unsigned long long)((h.split - 0x40) / 16),
                        (unsigned long long)((h.length - h.split) / 16),
                        (unsigned long long)h.trailer, (unsigned long long)h.id,
                        h.files, (unsigned long long)info.found,
                        info.found == h.files ? "yes" : "no",
                        (unsigned long long)info.bodyStart,
                        (unsigned long long)info.trailerStart,
                        (unsigned long long)info.trailerStart,
                        (unsigned long long)info.trailerEnd, h.unknown20,
                        h.unknown28, h.unknown2c) +
                 contents + "\n");
    }
    if (!fileLists.empty()) {
      TextFile lists(base + L".lists.tsv");
      lists.write("document\tindex\tfilename\n");
      for (const auto& entryList : fileLists)
        for (size_t i = 0; i < entryList.second.size(); ++i)
          lists.write(Tsv(entryList.first) + Format("\t%zu\t", i) +
                      Tsv(entryList.second[i]) + "\n");
    }
  }

  // Summary.
  QueryPerformanceCounter(&now);
  double seconds =
      double(now.QuadPart - started.QuadPart) / double(frequency.QuadPart);
  size_t matched = 0;
  for (const ArchiveInfo& info : archives)
    matched += info.found == info.header.files;
  u64 padding = std::min(zeroBytes - std::min(zeroBytes, internalZeros), total);
  u64 explained = std::min<u64>(
      total, structureBytes + zlibBytes + mediaBytes + storedBytes + padding);
  std::string md = Format("## %s.rpf\n\n", entry.name.c_str());
  md += "| | |\n|---|---|\n";
  md += "| File | `" + Narrow(entry.path) + "` |\n";
  md += Format("| Size | %s (data area from %s) |\n", Size(total).c_str(),
               Hex(begin).c_str());
  md += Format(
      "| Files | %zu (%llu resources); %llu zlib streams inflating to %s |\n",
      files.size(), (unsigned long long)resources, (unsigned long long)streams,
      Size(inflated).c_str());
  md += Format(
      "| Archives | %zu (1 + %zu nested); the file count in the header matches "
      "what was found for %zu |\n",
      archives.size(), archives.empty() ? 0 : archives.size() - 1, matched);
  if (!archives.empty())
    md +=
        Format("| Outer archive | header lists %u files, %llu found |\n",
               archives[0].header.files, (unsigned long long)archives[0].found);
  std::string mediaText;
  for (const auto& kind : media)
    mediaText += Format("%s%llu %s (%s)", mediaText.empty() ? "" : ", ",
                        (unsigned long long)kind.second.first,
                        kind.first.c_str(), Size(kind.second.second).c_str());
  md += "| Media | " + (mediaText.empty() ? std::string("none") : mediaText) +
        " |\n";
  md += Format("| RSC8 headers | %zu |\n", rsc8Items.size());
  if (oversize)
    md += Format(
        "| Oversize streams | %llu zlib streams inflate past %s and were not "
        "indexed |\n",
        (unsigned long long)oversize, Size(PlainCapacity).c_str());
  md += Format("| Census time | %.0f s |\n\n", seconds);
  md += "| Coverage | Bytes | Share |\n|---|---:|---:|\n";
  const std::pair<const char*, u64> rows[] = {
      {"structure (headers, encrypted tables, trailers)", structureBytes},
      {"zlib", zlibBytes},
      {"media", mediaBytes},
      {"stored (unexplained non-zero spans)", storedBytes},
      {"padding", padding},
      {"other", total - explained}};
  for (const auto& row : rows)
    md += Format("| %s | %s | %.1f%% |\n", row.first, Size(row.second).c_str(),
                 100.0 * double(row.second) / double(std::max<u64>(1, total)));
  md += "\n| Class | Files | Size |\n|---|---:|---:|\n";
  std::vector<std::pair<std::string, std::pair<u64, u64>>> sortedClasses(
      classes.begin(), classes.end());
  std::sort(sortedClasses.begin(), sortedClasses.end(),
            [](const auto& a, const auto& b) {
              return a.second.first > b.second.first;
            });
  for (size_t i = 0; i < sortedClasses.size() && i < 24; ++i)
    md += Format("| %s | %llu | %s |\n", sortedClasses[i].first.c_str(),
                 (unsigned long long)sortedClasses[i].second.first,
                 Size(sortedClasses[i].second.second).c_str());
  if (!roots.empty()) {
    std::vector<std::pair<std::string, int>> sortedRoots(roots.begin(),
                                                         roots.end());
    std::sort(sortedRoots.begin(), sortedRoots.end(),
              [](const auto& a, const auto& b) { return a.second > b.second; });
    md += "\nXML roots: ";
    for (size_t i = 0; i < sortedRoots.size() && i < 40; ++i)
      md += Format("%s`%s` %d", i ? ", " : "", sortedRoots[i].first.c_str(),
                   sortedRoots[i].second);
    md += "\n";
  }
  if (!resourceTypes.empty()) {
    std::vector<std::pair<u32, u64>> sortedTypes(resourceTypes.begin(),
                                                 resourceTypes.end());
    std::sort(sortedTypes.begin(), sortedTypes.end(),
              [](const auto& a, const auto& b) { return a.second > b.second; });
    md += "\n0DRP root types (first struct hash): ";
    for (size_t i = 0; i < sortedTypes.size() && i < 16; ++i)
      md += Format("%s`%08x` %llu", i ? ", " : "", sortedTypes[i].first,
                   (unsigned long long)sortedTypes[i].second);
    md += "\n";
  }
  if (!namesByType.empty()) {
    md += "\nResource names in the data: ";
    bool first = true;
    for (const auto& type : namesByType) {
      md += Format("%s.#%s %zu", first ? "" : ", ", type.first.c_str(),
                   type.second.size());
      first = false;
    }
    md += "\n";
  }
  if (!fileLists.empty()) {
    size_t listed = 0;
    for (const auto& entryList : fileLists) listed += entryList.second.size();
    md += Format(
        "\nFile lists: %zu documents name %zu files (see %s.lists.tsv).\n",
        fileLists.size(), listed, entry.name.c_str());
  }
  md += "\n";
  TextFile summary(base + L".summary.md");
  summary.write(md);
  Log("  %s: %zu files (%llu resources), %zu archives (%zu with matching file "
      "counts), %s stored, %s structure, %.0f s",
      entry.name.c_str(), files.size(), (unsigned long long)resources,
      archives.size(), matched, Size(storedBytes).c_str(),
      Size(structureBytes).c_str(), seconds);
}

}  // namespace

int RunCensus(const std::wstring& package,
              const std::vector<std::string>& wanted) {
  std::wstring catalog = UserDataDirectory() + L"\\catalog";
  CreateDirectoryW(catalog.c_str(), nullptr);
  std::vector<ArchiveEntry> archives = FindArchives(package);
  std::sort(archives.begin(), archives.end(),
            [](const ArchiveEntry& a, const ArchiveEntry& b) {
              WIN32_FILE_ATTRIBUTE_DATA x{}, y{};
              GetFileAttributesExW(a.path.c_str(), GetFileExInfoStandard, &x);
              GetFileAttributesExW(b.path.c_str(), GetFileExInfoStandard, &y);
              u64 sx = u64(x.nFileSizeHigh) << 32 | x.nFileSizeLow,
                  sy = u64(y.nFileSizeHigh) << 32 | y.nFileSizeLow;
              return sx < sy;
            });
  int done = 0;
  for (const ArchiveEntry& entry : archives) {
    if (!wanted.empty() &&
        std::find(wanted.begin(), wanted.end(), entry.name) == wanted.end())
      continue;
    CensusArchive(entry, catalog);
    ++done;
  }
  if (!done) throw Error("No archive matched the census request.");

  // census.md collects every archive summary written so far, smallest archive
  // first.
  TextFile report(catalog + L"\\census.md");
  report.write(
      "# Package census\n\nGenerated by `rage9re.exe --census`. The RPF9 "
      "tables of contents are encrypted, so files "
      "are found by content: every zlib stream is decoded and checked, chains "
      "of 64 KiB streams and multi-stream resources "
      "are joined into files, media files are measured from their own headers, "
      "and the non-zero spans nothing explains are "
      "kept as stored files. Each archive header's file count is compared with "
      "what was found. Per-archive catalogs sit next "
      "to this report (`*.files.tsv`, `*.archives.tsv`, `*.names.tsv`, "
      "`*.raw.tsv`, `*.lists.tsv`, `xml\\`).\n\n");
  for (const ArchiveEntry& entry : archives) {
    HANDLE handle = CreateFileW(
        (catalog + L"\\" + Widen(entry.name) + L".summary.md").c_str(),
        GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
      report.write(
          Format("## %s.rpf\n\nNot surveyed yet.\n\n", entry.name.c_str()));
      continue;
    }
    LARGE_INTEGER size{};
    GetFileSizeEx(handle, &size);
    std::string text(size_t(size.QuadPart), '\0');
    DWORD read = 0;
    ReadFile(handle, &text[0], DWORD(text.size()), &read, nullptr);
    CloseHandle(handle);
    report.write(text);
  }
  Log("Census written to %s", Narrow(catalog + L"\\census.md").c_str());
  return 0;
}

}  // namespace rage9re

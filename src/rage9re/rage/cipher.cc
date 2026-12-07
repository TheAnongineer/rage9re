// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/cipher.h"

#include <cstring>
#include <fstream>

namespace rage9re {
namespace {

constexpr u32 kTables17In = 0x6040F30, kTables17Mix = 0x6041F30;
constexpr u32 kTables16In = 0x6036F30, kTables16Mix = 0x6037F30;

inline u32 Byte(u32 word, int k) { return (word >> (8 * k)) & 0xFF; }

struct PeImage {
  std::vector<u8> data;
  u64 imageBase = 0;
  struct Section {
    u32 va, vsize, raw, rawSize;
  };
  std::vector<Section> sections;

  const u8* at(u32 rva, size_t n = 1) const {
    for (const Section& s : sections) {
      if (rva >= s.va && size_t(rva - s.va) + n <= s.rawSize &&
          rva - s.va < s.vsize)
        return data.data() + s.raw + (rva - s.va);
    }
    return nullptr;
  }
  bool imageRange(u64 va) const {
    if (va < imageBase) return false;
    const u64 rva = va - imageBase;
    for (const Section& s : sections)
      if (rva >= s.va && rva - s.va < s.vsize) return true;
    return false;
  }
};

PeImage LoadPe(const std::wstring& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) throw Error("cannot open " + Narrow(path));
  PeImage image;
  file.seekg(0, std::ios::end);
  image.data.resize(size_t(file.tellg()));
  file.seekg(0, std::ios::beg);
  file.read(reinterpret_cast<char*>(image.data.data()),
            std::streamsize(image.data.size()));
  const u8* d = image.data.data();
  if (image.data.size() < 0x40 || d[0] != 'M' || d[1] != 'Z')
    throw Error("not a PE file");
  const u32 pe = Load<u32>(d + 0x3C);
  if (pe + 0x108 > image.data.size() || memcmp(d + pe, "PE\0\0", 4) != 0)
    throw Error("bad PE header");
  const u16 count = Load<u16>(d + pe + 6);
  const u16 optionalSize = Load<u16>(d + pe + 20);
  const u8* optional = d + pe + 24;
  image.imageBase = Load<u16>(optional) == 0x20B
                        ? Load<u64>(optional + 0x18)
                        : u64(Load<u32>(optional + 0x1C));
  const u32 table = pe + 24 + optionalSize;
  if (table + size_t(count) * 40 > image.data.size())
    throw Error("bad PE section table");
  for (u16 i = 0; i < count; ++i) {
    const u8* s = d + table + i * 40;
    PeImage::Section section{Load<u32>(s + 12), Load<u32>(s + 8),
                             Load<u32>(s + 20), Load<u32>(s + 16)};
    if (section.rawSize) image.sections.push_back(section);
  }
  return image;
}

PayloadCipher::Tables LoadTables(const PeImage& image, u32 inRva, u32 mixRva) {
  PayloadCipher::Tables tables;
  tables.in.resize(16 * 256);
  tables.mix.resize(16 * 256);
  const u8* in = image.at(inRva, tables.in.size());
  const u8* mix = image.at(mixRva, tables.mix.size() * 4);
  if (!in || !mix)
    throw Error("cipher tables are outside game_scarlett_master.exe");
  memcpy(tables.in.data(), in, tables.in.size());
  for (size_t i = 0; i < tables.mix.size(); ++i)
    tables.mix[i] = Load<u32>(mix + i * 4);
  return tables;
}

}  // namespace

std::unique_ptr<PayloadCipher> PayloadCipher::Load(
    const std::wstring& executablePath) {
  PeImage image = LoadPe(executablePath);
  std::unique_ptr<PayloadCipher> cipher(new PayloadCipher());
  cipher->tables17_ = LoadTables(image, kTables17In, kTables17Mix);
  cipher->tables16_ = LoadTables(image, kTables16In, kTables16Mix);

  for (const auto& section : image.sections) {
    if (section.rawSize < 0x18) continue;
    const u8* base = image.data.data() + section.raw;
    for (size_t off = 0; off + 0x18 <= section.rawSize; off += 8) {
      const u64 key = rage9re::Load<u64>(base + off);
      if ((key & 0xFFFFFFFFull) != 0x02000000ull) continue;
      const u32 selector = u32(key >> 32);
      if (selector < 0x10000000u || selector > 0x10010000u) continue;
      const u64 blob = rage9re::Load<u64>(base + off + 8);
      const u64 size = rage9re::Load<u64>(base + off + 16);
      if (size != 0x10F4 || !image.imageRange(blob)) continue;

      const u8* source = image.at(u32(blob - image.imageBase), 0x10F4);
      if (!source) continue;
      Context context;
      for (int i = 0; i < 56; ++i)
        context.round[i] = rage9re::Load<u32>(source + 4 + i * 4);
      context.out.assign(source + 0xF4, source + 0x10F4);
      cipher->contexts_[selector] = std::move(context);
    }
  }
  if (cipher->contexts_.empty())
    throw Error("cipher registry not found in game_scarlett_master.exe");
  cipher->image_ = std::move(image.data);
  return cipher;
}

const PayloadCipher::Context& PayloadCipher::context(u32 selector) const {
  auto it = contexts_.find(selector);
  if (it == contexts_.end())
    throw Error("no cipher key for selector " + Hex(selector));
  return it->second;
}

void PayloadCipher::encrypt17(const Context& ctx, const u8 in[16],
                              u8 out[16]) const {
  const Tables& t = tables17_;
  u32 w[4];
  for (int j = 0; j < 4; ++j) {
    w[j] = (u32(t.in[(4 * j + 0) * 256 + in[4 * j + 0]]) << 24) |
           (u32(t.in[(4 * j + 1) * 256 + in[4 * j + 1]]) << 16) |
           (u32(t.in[(4 * j + 2) * 256 + in[4 * j + 2]]) << 8) |
           u32(t.in[(4 * j + 3) * 256 + in[4 * j + 3]]);
    w[j] ^= ctx.round[j];
  }
  u32 rk = 4;
  for (int round = 0; round < 13; ++round) {
    u32 n[4];
    for (int j = 0; j < 4; ++j) {
      u32 v = 0;
      for (int s = 0; s < 4; ++s) {
        const int low = (s - j) & 3;
        const int k = 3 - low;
        v ^= t.mix[(4 * s + low) * 256 + Byte(w[s], k)];
      }
      n[j] = v ^ ctx.round[rk + j];
    }
    memcpy(w, n, sizeof w);
    rk += 4;
  }
  static const int order[16] = {0, 5,  10, 15, 4,  9, 14, 3,
                                8, 13, 2,  7,  12, 1, 6,  11};
  for (int j = 0; j < 16; ++j) {
    const int t0 = order[j];
    out[j] = ctx.out[j * 256 + Byte(w[t0 / 4], 3 - (t0 % 4))];
  }
}

void PayloadCipher::decrypt16(const Context& ctx, const u8 in[16],
                              u8 out[16]) const {
  const Tables& t = tables16_;
  u32 w[4];
  for (int j = 0; j < 4; ++j) {
    w[j] = (u32(t.in[(4 * j + 0) * 256 + in[4 * j + 0]]) << 24) |
           (u32(t.in[(4 * j + 1) * 256 + in[4 * j + 1]]) << 16) |
           (u32(t.in[(4 * j + 2) * 256 + in[4 * j + 2]]) << 8) |
           u32(t.in[(4 * j + 3) * 256 + in[4 * j + 3]]);
    w[j] ^= ctx.round[j];
  }
  u32 rk = 4;
  for (int round = 0; round < 13; ++round) {
    const u32 a = w[0], b = w[1], c = w[2], d = w[3];
    w[0] = t.mix[0 * 256 + Byte(a, 3)] ^ t.mix[7 * 256 + Byte(b, 0)] ^
           t.mix[10 * 256 + Byte(c, 1)] ^ t.mix[13 * 256 + Byte(d, 2)] ^
           ctx.round[rk + 0];
    w[1] = t.mix[1 * 256 + Byte(a, 2)] ^ t.mix[4 * 256 + Byte(b, 3)] ^
           t.mix[11 * 256 + Byte(c, 0)] ^ t.mix[14 * 256 + Byte(d, 1)] ^
           ctx.round[rk + 1];
    w[2] = t.mix[2 * 256 + Byte(a, 1)] ^ t.mix[5 * 256 + Byte(b, 2)] ^
           t.mix[8 * 256 + Byte(c, 3)] ^ t.mix[15 * 256 + Byte(d, 0)] ^
           ctx.round[rk + 2];
    w[3] = t.mix[3 * 256 + Byte(a, 0)] ^ t.mix[6 * 256 + Byte(b, 1)] ^
           t.mix[9 * 256 + Byte(c, 2)] ^ t.mix[12 * 256 + Byte(d, 3)] ^
           ctx.round[rk + 3];
    rk += 4;
  }
  struct Term {
    int word, k;
  };
  static const Term map[16] = {{0, 3}, {3, 2}, {2, 1}, {1, 0}, {1, 3}, {0, 2},
                               {3, 1}, {2, 0}, {2, 3}, {1, 2}, {0, 1}, {3, 0},
                               {3, 3}, {2, 2}, {1, 1}, {0, 0}};
  for (int j = 0; j < 16; ++j)
    out[j] = ctx.out[j * 256 + Byte(w[map[j].word], map[j].k)];
}

void PayloadCipher::keystreamBlock(u32 selector, const u8 counter[16],
                                   u8 out[16]) const {
  encrypt17(context(selector), counter, out);
}

std::vector<u8> PayloadCipher::decryptPrefix(u32 selector, const u8 iv[16],
                                             const std::vector<u8>& stored,
                                             size_t protectedBytes) const {
  std::vector<u8> out = stored;
  const Context& ctx = context(selector);
  const size_t limit = std::min(protectedBytes, stored.size()) & ~size_t(15);
  u8 ctr[16];
  memcpy(ctr, iv, 16);
  u8 ks[16];
  for (size_t i = 0; i + 16 <= limit; i += 16) {
    encrypt17(ctx, ctr, ks);
    for (int k = 0; k < 16; ++k) out[i + k] ^= ks[k];
    for (int p = 15; p >= 0; --p) {
      if (++ctr[p]) break;
    }
  }
  return out;
}

}  // namespace rage9re

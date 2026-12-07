// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/core/inflate.h"

namespace rage9re {
namespace {

constexpr int FastBits = 10;

// LSB-first bit reader with a 64-bit window. Past the end of the input it
// shifts in zero bytes and counts them, so a stream that needs more input than
// it has is detected at the end.
struct Bits {
  const u8* start;
  const u8* p;
  const u8* end;
  u64 buffer = 0;
  int available = 0;
  size_t padding = 0;

  Bits(const u8* data, size_t size) : start(data), p(data), end(data + size) {}

  void refill() {
    if (end - p >= 8) {
      buffer |= Load<u64>(p) << available;
      p += (63 - available) >> 3;
      available |= 56;
      return;
    }
    while (available <= 56) {
      u64 byte = 0;
      if (p < end)
        byte = *p++;
      else
        ++padding;
      buffer |= byte << available;
      available += 8;
    }
  }
  u32 peek(int count) const { return u32(buffer & ((u64(1) << count) - 1)); }
  void drop(int count) {
    buffer >>= count;
    available -= count;
  }
  u32 get(int count) {
    if (available < count) refill();
    u32 value = peek(count);
    drop(count);
    return value;
  }
  // Bits taken from the stream so far, rounded up to whole bytes.
  size_t consumedBytes() const {
    size_t fetched = size_t(p - start) + padding;
    return (fetched * 8 - size_t(available) + 7) / 8;
  }
  bool overrun() const { return consumedBytes() > size_t(end - start); }
};

struct Huffman {
  u16 fast[1 << FastBits];  // (symbol << 4) | length; 0 when the code is longer
                            // than FastBits
  u16 count[16];
  u16 symbol[320];

  // Returns false for an over-subscribed code. Incomplete codes are accepted;
  // reading a missing code is reported by decode().
  bool build(const u8* lengths, int n) {
    memset(count, 0, sizeof count);
    for (int i = 0; i < n; ++i) count[lengths[i]]++;
    memset(fast, 0, sizeof fast);
    if (count[0] == n) return true;
    int left = 1;
    for (int length = 1; length <= 15; ++length) {
      left = (left << 1) - count[length];
      if (left < 0) return false;
    }
    u16 offsets[16];
    offsets[1] = 0;
    for (int length = 1; length < 15; ++length)
      offsets[length + 1] = u16(offsets[length] + count[length]);
    for (int i = 0; i < n; ++i)
      if (lengths[i]) symbol[offsets[lengths[i]]++] = u16(i);
    u32 code = 0;
    int index = 0;
    for (int length = 1; length <= 15; ++length) {
      for (int k = 0; k < count[length]; ++k, ++code) {
        u16 value = symbol[index++];
        if (length > FastBits) continue;
        u32 reversed = 0;
        for (int b = 0; b < length; ++b)
          reversed |= ((code >> b) & 1) << (length - 1 - b);
        for (u32 fill = reversed; fill < (1u << FastBits); fill += 1u << length)
          fast[fill] = u16(value << 4 | length);
      }
      code <<= 1;
    }
    return true;
  }

  int decode(Bits& bits) const {
    if (bits.available < 15) bits.refill();
    u32 entry = fast[bits.peek(FastBits)];
    if (entry) {
      bits.drop(int(entry & 15));
      return int(entry >> 4);
    }
    u32 window = bits.peek(15);
    int code = 0, first = 0, index = 0;
    for (int length = 1; length <= 15; ++length) {
      code |= int((window >> (length - 1)) & 1);
      int n = count[length];
      if (code - first < n) {
        bits.drop(length);
        return symbol[index + code - first];
      }
      index += n;
      first = (first + n) << 1;
      code <<= 1;
    }
    return -1;
  }
};

const u16 lengthBase[29] = {3,  4,  5,  6,   7,   8,   9,   10,  11, 13,
                            15, 17, 19, 23,  27,  31,  35,  43,  51, 59,
                            67, 83, 99, 115, 131, 163, 195, 227, 258};
const u8 lengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                            2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const u16 distanceBase[30] = {1,    2,    3,    4,     5,     7,    9,    13,
                              17,   25,   33,   49,    65,    97,   129,  193,
                              257,  385,  513,  769,   1025,  1537, 2049, 3073,
                              4097, 6145, 8193, 12289, 16385, 24577};
const u8 distanceExtra[30] = {0, 0, 0,  0,  1,  1,  2,  2,  3,  3,
                              4, 4, 5,  5,  6,  6,  7,  7,  8,  8,
                              9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

struct FixedCodes {
  Huffman literals, distances;
  FixedCodes() {
    u8 lengths[288];
    for (int i = 0; i < 144; ++i) lengths[i] = 8;
    for (int i = 144; i < 256; ++i) lengths[i] = 9;
    for (int i = 256; i < 280; ++i) lengths[i] = 7;
    for (int i = 280; i < 288; ++i) lengths[i] = 8;
    literals.build(lengths, 288);
    for (int i = 0; i < 30; ++i) lengths[i] = 5;
    distances.build(lengths, 30);
  }
};

const FixedCodes& Fixed() {
  static const FixedCodes codes;
  return codes;
}

}  // namespace

InflateResult InflateRaw(const u8* input, size_t inputSize, u8* output,
                         size_t capacity) {
  Bits bits(input, inputSize);
  size_t position = 0;
  auto result = [&](InflateStatus status) {
    if (status == InflateStatus::Done && bits.overrun())
      status = InflateStatus::Truncated;
    return InflateResult{status, std::min(bits.consumedBytes(), inputSize),
                         position};
  };
  std::unique_ptr<Huffman[]> dynamic;
  bool last = false;
  do {
    last = bits.get(1) != 0;
    u32 type = bits.get(2);
    const Huffman* literals = nullptr;
    const Huffman* distances = nullptr;
    if (type == 0) {
      bits.drop(bits.available & 7);
      u32 length = bits.get(16), inverse = bits.get(16);
      if ((length ^ 0xFFFF) != inverse) return result(InflateStatus::Corrupt);
      if (position + length > capacity)
        return result(InflateStatus::OutputFull);
      for (u32 i = 0; i < length; ++i) output[position++] = u8(bits.get(8));
      if (bits.padding > 9) return result(InflateStatus::Truncated);
      continue;
    } else if (type == 1) {
      literals = &Fixed().literals;
      distances = &Fixed().distances;
    } else if (type == 2) {
      if (!dynamic) dynamic.reset(new Huffman[3]);
      static const u8 order[19] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                   11, 4,  12, 3, 13, 2, 14, 1, 15};
      int literalCount = int(bits.get(5)) + 257,
          distanceCount = int(bits.get(5)) + 1,
          codeCount = int(bits.get(4)) + 4;
      if (literalCount > 286 || distanceCount > 30)
        return result(InflateStatus::Corrupt);
      u8 lengths[320] = {};
      for (int i = 0; i < codeCount; ++i) lengths[order[i]] = u8(bits.get(3));
      Huffman& codeLengths = dynamic[2];
      if (!codeLengths.build(lengths, 19))
        return result(InflateStatus::Corrupt);
      memset(lengths, 0, sizeof lengths);
      int total = literalCount + distanceCount, index = 0;
      while (index < total) {
        int symbol = codeLengths.decode(bits);
        if (symbol < 0) return result(InflateStatus::Corrupt);
        if (symbol < 16) {
          lengths[index++] = u8(symbol);
          continue;
        }
        int repeat = 0;
        u8 value = 0;
        if (symbol == 16) {
          if (index == 0) return result(InflateStatus::Corrupt);
          value = lengths[index - 1];
          repeat = 3 + int(bits.get(2));
        } else if (symbol == 17) {
          repeat = 3 + int(bits.get(3));
        } else {
          repeat = 11 + int(bits.get(7));
        }
        if (index + repeat > total) return result(InflateStatus::Corrupt);
        while (repeat--) lengths[index++] = value;
      }
      if (bits.padding > 9) return result(InflateStatus::Truncated);
      if (!lengths[256] || !dynamic[0].build(lengths, literalCount) ||
          !dynamic[1].build(lengths + literalCount, distanceCount))
        return result(InflateStatus::Corrupt);
      literals = &dynamic[0];
      distances = &dynamic[1];
    } else {
      return result(InflateStatus::Corrupt);
    }
    for (;;) {
      int symbol = literals->decode(bits);
      if (symbol < 256) {
        if (symbol < 0) return result(InflateStatus::Corrupt);
        if (position >= capacity) return result(InflateStatus::OutputFull);
        output[position++] = u8(symbol);
        continue;
      }
      if (symbol == 256) break;
      symbol -= 257;
      if (symbol >= 29) return result(InflateStatus::Corrupt);
      size_t length = lengthBase[symbol] + bits.get(lengthExtra[symbol]);
      int code = distances->decode(bits);
      if (code < 0 || code >= 30) return result(InflateStatus::Corrupt);
      size_t distance = distanceBase[code] + bits.get(distanceExtra[code]);
      if (distance > position) return result(InflateStatus::Corrupt);
      if (position + length > capacity)
        return result(InflateStatus::OutputFull);
      const u8* from = output + position - distance;
      u8* to = output + position;
      for (size_t i = 0; i < length; ++i) to[i] = from[i];
      position += length;
      if (bits.padding > 9) return result(InflateStatus::Truncated);
    }
  } while (!last);
  return result(InflateStatus::Done);
}

bool IsZlibHeader(const u8* at) {
  return (at[0] & 15) == 8 && at[0] <= 0x78 &&
         (at[0] * 256 + at[1]) % 31 == 0 && (at[1] & 32) == 0;
}

InflateResult InflateZlib(const u8* input, size_t inputSize, u8* output,
                          size_t capacity) {
  if (inputSize < 6 || !IsZlibHeader(input))
    return InflateResult{InflateStatus::Corrupt, 0, 0};
  InflateResult raw = InflateRaw(input + 2, inputSize - 2, output, capacity);
  raw.consumed += 2;
  if (raw.status != InflateStatus::Done) return raw;
  if (raw.consumed + 4 > inputSize)
    return InflateResult{InflateStatus::Truncated, raw.consumed, raw.produced};
  if (LoadBE32(input + raw.consumed) != Adler32(output, raw.produced))
    return InflateResult{InflateStatus::Corrupt, raw.consumed, raw.produced};
  raw.consumed += 4;
  return raw;
}

u32 Adler32(const u8* data, size_t size, u32 start) {
  u32 a = start & 0xFFFF, b = start >> 16;
  while (size) {
    size_t block = std::min<size_t>(size, 5552);
    size -= block;
    for (size_t i = 0; i < block; ++i) {
      a += data[i];
      b += a;
    }
    data += block;
    a %= 65521;
    b %= 65521;
  }
  return b << 16 | a;
}

}  // namespace rage9re

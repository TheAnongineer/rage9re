// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/text_bank.h"

#include "rage9re/core/inflate.h"

namespace rage9re {

namespace {
const u64 VirtualBase = 0x50000000;
const size_t GroupBytes = 272;
}  // namespace

std::vector<u8> ReadStream(const Archive& archive, u64 offset,
                           size_t maxOutput) {
  std::vector<u8> output(maxOutput);
  size_t window = 1u << 20;
  for (;;) {
    std::vector<u8> input(window);
    size_t available = archive.readSome(offset, input.data(), window);
    InflateResult result =
        InflateZlib(input.data(), available, output.data(), output.size());
    if (result.status == InflateStatus::Done) {
      output.resize(result.produced);
      return output;
    }
    if (result.status != InflateStatus::Truncated || available < window)
      throw Error(
          Format("zlib stream in %s at 0x%llX does not decode (status %d)",
                 archive.name().c_str(), (unsigned long long)offset,
                 int(result.status)));
    window *= 4;
  }
}

TextBank TextBank::LoadGame(const Archive& data) {
  return TextBank(ReadStream(data, 0x19BE010, 8u << 20));
}
TextBank TextBank::LoadAt(const Archive& data, u64 offset) {
  return TextBank(ReadStream(data, offset, 8u << 20));
}
TextBank TextBank::LoadSettings(const Archive& data) {
  return TextBank(ReadChain(data, 0x1B83010, 1u << 20));
}

TextBank::TextBank(std::vector<u8> resource) : data(std::move(resource)) {
  if (data.size() < 0x50) throw Error("Text bank is too short.");
  size_t count = Load<u16>(data.data() + 0x4C);
  if (count < 4) throw Error("Text bank has too few blocks.");
  u64 list = pointer(Load<u64>(data.data() + 0x38), 16 * count);
  blockStart.resize(count);
  blockSize.resize(count);
  for (size_t block = 0; block < count; ++block) {
    const u8* record = data.data() + list + 16 * block;
    blockSize[block] = Load<u32>(record + 4);
    blockStart[block] = pointer(Load<u64>(record + 8), blockSize[block]);
  }
  entries = size_t(blockSize[0] / 16);
  if (blockSize[2] % GroupBytes)
    throw Error("Text bank hash table is misaligned.");
  for (u64 group = blockStart[2]; group < blockStart[2] + blockSize[2];
       group += GroupBytes)
    for (int slot = 0; slot < 16; ++slot) {
      if (data[group + slot] & 0x80) continue;
      const u8* at = data.data() + group + 16 + 16 * slot;
      u32 low = Load<u32>(at + 8), high = Load<u32>(at + 12);
      u64 index = u64(high) << 8 | (low >> 24);
      // The low byte is a per-entry flag, not a check value: the American bank
      // has only 1, the French global bank also 7 (254 labels, ordinary
      // strings). A slot whose index is outside the entries is skipped rather
      // than failing the whole bank.
      if (index >= entries) continue;
      indexOfLabel[Load<u32>(at)] = size_t(index);
    }
}

u64 TextBank::pointer(u64 value, u64 length) const {
  if (value < VirtualBase || length > data.size() ||
      value - VirtualBase > data.size() - length)
    throw Error("Text bank pointer " + Hex(value) + " is out of range.");
  return value - VirtualBase;
}

std::string TextBank::text(size_t index) const {
  if (index >= entries) throw Error("Text entry index out of range.");
  u64 entry = Load<u64>(data.data() + blockStart[0] + 16 * index + 8);
  size_t block = size_t(entry & 0xFFFFF);
  u64 offset = entry >> 20;
  if (block < 4 || block > blockStart.size() || offset >= blockSize[block - 1])
    throw Error("Text entry points outside its page.");
  --block;
  const u8* begin = data.data() + blockStart[block] + offset;
  const u8* end = static_cast<const u8*>(
      memchr(begin, 0, size_t(blockSize[block] - offset)));
  if (!end) throw Error("Text entry is not terminated.");
  return std::string(reinterpret_cast<const char*>(begin), size_t(end - begin));
}

std::string TextBank::find(const std::string& label) const {
  auto found = indexOfLabel.find(Joaat(label.c_str()));
  return found == indexOfLabel.end() ? std::string() : text(found->second);
}

std::string TextBank::find(u32 labelHash) const {
  auto found = indexOfLabel.find(labelHash);
  return found == indexOfLabel.end() ? std::string() : text(found->second);
}

std::vector<u32> TextBank::labels() const {
  std::vector<u32> result(entries, 0);
  for (const auto& pair : indexOfLabel) result[pair.second] = pair.first;
  return result;
}

}  // namespace rage9re

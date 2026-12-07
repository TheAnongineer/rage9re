// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The RAGE RPF9 payload cipher, used by the game to protect selected archive
// members.
//
// Key material and substitution tables live in game_scarlett_master.exe, not in
// the package:
//   * a registry of 0x18-byte records in .rdata: {u64 key, u64 blob, u64 size =
//   0x10F4}, where
//     key = (selector << 32) | 0x02000000; each blob is a serialized key
//     schedule;
//   * fixed table sets in .rdata for the two algorithms (16 and 17).
// A serialized blob is: u32 magic, 60 little-endian round words, 16*256 byte
// tables. The block routines read 56 round words from the context start and the
// 16 output tables from +0xF0.
//
// Files are protected in a counter (CTR-like) mode: the keystream for stored
// block i is Algorithm17Encrypt(IV + i) (128-bit big-endian counter), and only
// a prefix of the stored payload is keystreamed. The engine reproduces that
// here so it never needs decrypted copies.
#ifndef RAGE9RE_RAGE_CIPHER_H_
#define RAGE9RE_RAGE_CIPHER_H_

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "rage9re/core/common.h"

namespace rage9re {

class PayloadCipher {
 public:
  struct Context {
    u32 round[56];
    std::vector<u8> out;  // 16 * 256 output tables (context + 0xF0 in the game)
  };
  struct Tables {
    std::vector<u8> in;    // 16 * 256 substitution tables
    std::vector<u32> mix;  // 16 * 256 mixing words
  };

  // Reads game_scarlett_master.exe for the registry and tables. Throws Error
  // when the file is absent or does not carry the expected registry.
  static std::unique_ptr<PayloadCipher> Load(
      const std::wstring& executablePath);

  bool hasSelector(u32 selector) const {
    return contexts_.count(selector) != 0;
  }

  // XORs the protected prefix [0, protectedBytes) with the algorithm-17
  // keystream and returns the whole payload (the unprotected tail is copied
  // unchanged). The length is rounded down to 16 bytes.
  std::vector<u8> decryptPrefix(u32 selector, const u8 iv[16],
                                const std::vector<u8>& stored,
                                size_t protectedBytes) const;

  // One algorithm-17 keystream block for a context (exposed for tests).
  void keystreamBlock(u32 selector, const u8 counter[16], u8 out[16]) const;

  // Raw block operations (exposed for the TOC decoder, which uses algorithm 16
  // in CBC mode).
  void encrypt17(const Context& ctx, const u8 in[16], u8 out[16]) const;
  void decrypt16(const Context& ctx, const u8 in[16], u8 out[16]) const;
  const Context& context(u32 selector) const;

 private:
  PayloadCipher() = default;

  std::vector<u8> image_;
  std::map<u32, Context> contexts_;
  Tables tables17_, tables16_;
};

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_CIPHER_H_

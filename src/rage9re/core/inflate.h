// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// DEFLATE (RFC 1951) and zlib (RFC 1950) decoding. The package stores almost
// everything as zlib streams; the decoder reports exactly where a stream ends,
// which is how files are found without the (encrypted) RPF9 tables of contents.
#ifndef RAGE9RE_CORE_INFLATE_H_
#define RAGE9RE_CORE_INFLATE_H_
#include "rage9re/core/common.h"

namespace rage9re {

enum class InflateStatus { Done, OutputFull, Corrupt, Truncated };

struct InflateResult {
  InflateStatus status;
  size_t consumed;  // input bytes used, including the zlib header and Adler-32
                    // trailer
  size_t produced;  // bytes written to the output
};

InflateResult InflateRaw(const u8* input, size_t inputSize, u8* output,
                         size_t capacity);
InflateResult InflateZlib(const u8* input, size_t inputSize, u8* output,
                          size_t capacity);
bool IsZlibHeader(const u8* at);
u32 Adler32(const u8* data, size_t size, u32 start = 1);

}  // namespace rage9re

#endif  // RAGE9RE_CORE_INFLATE_H_

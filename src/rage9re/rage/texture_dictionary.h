// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// pgDictionary<grcTexture> resources (gen9): the first zlib stream is the
// virtual segment (pointers based 0x50000000), the following streams the
// physical segment (0x60000000). The texture table pointer sits at 0x30 and the
// count (u16) at 0x38. Each texture keeps its pixel pointer at 0x18, its name
// pointer at 0x30 (after 8 zero bytes when present), its width and height (u16)
// at 0x38, its DXGI format at 0x3F and its mip count at 0x42. Mip 0 comes first
// and uses Xbox 4 KiB tiles of 16 block rows: 32 blocks across for 8-byte
// blocks, 16 for 16-byte blocks, with the block order inside a tile given in
// Untile().
#ifndef RAGE9RE_RAGE_TEXTURE_DICTIONARY_H_
#define RAGE9RE_RAGE_TEXTURE_DICTIONARY_H_
#include "rage9re/rage/archives.h"

namespace rage9re {

struct DictionaryTexture {
  std::string name;
  u32 width = 0, height = 0;
  u32 format = 0;          // DXGI: 71 BC1, 77 BC3, 98 BC7
  std::vector<u8> blocks;  // mip 0, linear block rows
};

// Reads the dictionary whose first zlib stream is at offset and spans `parts`
// streams. Textures in formats other than BC1, BC3 and BC7 are listed without
// blocks.
std::vector<DictionaryTexture> ReadTextureDictionary(const Archive& archive,
                                                     u64 offset, int parts);

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_TEXTURE_DICTIONARY_H_

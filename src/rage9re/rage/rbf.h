// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// RBF0, RAGE's binary XML. The UI framework (fwui) stores its screens, prefabs,
// movie views, flow blocks and animation graphs in data.rpf this way (format
// first described by PercyStar's decode_rbf0, corrected against the package's
// own files):
//   "RBF0", then u16 tokens. 0xFFFB: header + u16 version (1). 0xFFFF: end of
//   element. 0xFFFD: text, u32 length + bytes (NUL-terminated). Otherwise the
//   low 12 bits are a name index and the high 4 bits a value type; an index one
//   past the names seen so far introduces a new name (u16 length + bytes). Type
//   0 is an element: u32 (0) + u16 attribute count. That many following scalar
//   records are its attributes; later scalar records are child values, read
//   here as <name value="..."/>. Scalars: 1 integer, 2 true, 3 false (no bytes;
//   the meaning follows from DefaultToVisible on a debug-only label and fade-in
//   graphs that set Visible before raising Alpha), 4 real, 5 vec3 (3 x f32), 6
//   string (u16 length). With the version-1 header integers and reals are i64
//   and f64; older files without the header use u32 and f32.
#ifndef RAGE9RE_RAGE_RBF_H_
#define RAGE9RE_RAGE_RBF_H_
#include "rage9re/core/xml.h"

namespace rage9re {

bool IsRbf(const u8* data, size_t size);
std::unique_ptr<XmlNode> ParseRbf(const std::vector<u8>& data,
                                  const std::string& source);

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_RBF_H_

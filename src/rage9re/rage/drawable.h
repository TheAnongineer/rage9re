// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// RAGE v9 drawables (extension 2) and fragments (extension 3, whose drawable is
// at system +0x18), decoded from a resource's system and graphics pages.
// Pointers are 0x5... (system) and 0x6... (graphics) | offset. Layout
// (PercyStar model3d.rs, checked on this package):
//   drawable +0x10 shader group, +0x30 / +0x40 bounds min / max, +0x50.. +0x68
//   LOD slots
//     (high, medium, low, very low): LOD -> {models*, u16 count}; model ->
//     +0x08 geometries*, +0x10 u16 count, +0x20 u16 shader index per geometry,
//     +0x34 render mask (bit 0 = main pass)
//   geometry (tag 0x1601 at +0x60): +0x40 meshlet link, +0x58 vertex buffer
//   words, +0x68 vertex
//     buffer (graphics); meshlet link -> record: +0x08 words, +0x18 meshlet
//     buffer (graphics)
//   meshlet buffer: u32 meshlet count (low 16 bits), u32 triangles, u32 vertex
//   references, then
//     16 bytes per meshlet (u16 first reference +4, u16 first triangle +6), one
//     u32 per triangle (three 7-bit references), one u16 vertex index per
//     reference
//   vertex buffer: 16 attribute descriptors (low 7 bits format, offset above
//   them), streams after
//     them. Slot 0 position: format 66 = 8-byte quantised (origin +96, scale
//     +112, axis order +108) or 99 = 3 floats; slot 1 RGBA8 colour; slot 2 the
//     tangent frame, whose low 20 bits are an octahedral normal (two 10-bit
//     UNORM values); slot 3 UV0, format 40 = two i16 / 8192 or 66 = two floats.
//     Measured: the octahedral normal agrees with the triangles' face normals
//     (mean dot 0.96), with counter-clockwise winding.
//   shader: +0x00 name hash, +0x10 texture slots*, +0x20 parameter table* (+1
//   count, entries of
//     {u32 parameter hash, u32 slot * 4} from +8), +0x3C pass (2 alpha, 4
//     decal, 8 cut-out); texture slot -> record with 0x980 at +0x10 and +0x30
//     -> {.., u64 texture key at +8}.
#ifndef RAGE9RE_RAGE_DRAWABLE_H_
#define RAGE9RE_RAGE_DRAWABLE_H_
#include "rage9re/core/common.h"

namespace rage9re {

struct DrawableVertex {
  float position[3];
  float normal[3];
  float uv[2];
  u32 color;
};

struct DrawableGeometry {
  std::vector<DrawableVertex> vertices;
  std::vector<u32> indices;
  u16 shader = 0;
};

struct DrawableShader {
  u32 name = 0;
  u8 pass = 0;  // 0 opaque, 2 alpha, 4 decal, 8 cut-out
  std::vector<std::pair<u32, u64>>
      textures;  // parameter hash, texture key (TTPF pool id)
};

namespace ShaderParameter {
// DiffuseTexAlternative: the exe's material builder (FUN_14325d710) fills its
// diffuse role from diffuseTex and, when a shader lacks it, from this
// parameter.
enum : u32 {
  DiffuseTex = 0xC8E8C282,
  DiffuseTexAlternative = 0xC19F6B45,
  TintPaletteTex = 0x2C8D7182,
  EmissiveTex = 0x8E0D63EE,
  DirtDiffuseTex = 0x7485DAFB
};
}  // namespace ShaderParameter

// A drawable dictionary (extension 4): u32 name hashes* at +0x20 with a u16
// count at +0x28, drawables* at +0x30 with a u16 count at +0x38. The hashes are
// joaat of the member names, which are the archetype names of the LOD entities
// that use them.
struct DrawableDictionaryMember {
  u32 name = 0;
  size_t base = 0;  // system offset of the member drawable
};
// The members of a dictionary root (the first bytes of its system pages suffice
// for the names, all of them for the bases). Empty when the resource is not a
// dictionary.
std::vector<DrawableDictionaryMember> DrawableDictionaryMembers(
    const std::vector<u8>& system);

struct Drawable {
  std::vector<DrawableGeometry> geometries;
  std::vector<DrawableShader> shaders;
  float boundsMin[3]{}, boundsMax[3]{};
  int lod = 0;  // the LOD slot decoded
  size_t triangles() const;
  // Decodes the most detailed populated LOD at or after wantLod. False when the
  // resource has no meshlet geometry.
  static bool Decode(const std::vector<u8>& system,
                     const std::vector<u8>& graphics, Drawable& out,
                     int wantLod = 0);
  // The drawable at a system offset (a member of a drawable dictionary).
  static bool DecodeAt(const std::vector<u8>& system,
                       const std::vector<u8>& graphics, size_t base,
                       Drawable& out, int wantLod = 0);
};

}  // namespace rage9re

#endif  // RAGE9RE_RAGE_DRAWABLE_H_

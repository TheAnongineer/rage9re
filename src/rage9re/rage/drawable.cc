// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/drawable.h"

#include <cmath>

namespace rage9re {

namespace {
const u64 GeometryTag = 0x1601;

struct Pages {
  const std::vector<u8>& v;  // system
  const std::vector<u8>& p;  // graphics
  bool has(size_t at, size_t n) const {
    return at != SIZE_MAX && at + n <= v.size();
  }
  u16 u16At(size_t at) const {
    return has(at, 2) ? Load<u16>(v.data() + at) : 0;
  }
  u32 u32At(size_t at) const {
    return has(at, 4) ? Load<u32>(v.data() + at) : 0;
  }
  u64 u64At(size_t at) const {
    return has(at, 8) ? Load<u64>(v.data() + at) : 0;
  }
  u8 u8At(size_t at) const { return has(at, 1) ? v[at] : 0; }
  // A system pointer read at `at`, as an offset; SIZE_MAX when it is not one.
  size_t sys(size_t at) const {
    u64 q = u64At(at);
    return (q >> 28) == 5 ? size_t(q & 0x0FFFFFFF) : SIZE_MAX;
  }
  size_t gfx(size_t at) const {
    u64 q = u64At(at);
    return (q >> 28) == 6 ? size_t(q & 0x0FFFFFFF) : SIZE_MAX;
  }
};

struct GeometryRef {
  size_t vertexBuffer = 0, vertexBytes = 0, meshlets = 0;
  u16 shader = 0;
};

// The geometries of one LOD of the drawable at base; empty when the slot is
// unused.
std::vector<GeometryRef> LodGeometries(const Pages& m, size_t base, int lod) {
  std::vector<GeometryRef> out;
  size_t slot = m.sys(base + 0x50 + size_t(lod) * 8);
  if (!m.has(slot, 0x10)) return out;
  size_t models = m.sys(slot);
  u16 modelCount = m.u16At(slot + 8);
  if (!m.has(models, size_t(modelCount) * 8) || modelCount > 256) return out;
  // Models without the main-pass bit (shadow or other auxiliary passes) are
  // skipped when the LOD has main-pass models.
  bool anyMain = false;
  for (u16 i = 0; i < modelCount; ++i) {
    size_t model = m.sys(models + size_t(i) * 8);
    if (m.has(model, 0x38) && (m.u8At(model + 0x34) & 1)) anyMain = true;
  }
  for (u16 i = 0; i < modelCount; ++i) {
    size_t model = m.sys(models + size_t(i) * 8);
    if (!m.has(model, 0x38)) continue;
    if (anyMain && !(m.u8At(model + 0x34) & 1)) continue;
    size_t geometries = m.sys(model + 0x08);
    u16 count = m.u16At(model + 0x10);
    size_t shaderMap = m.sys(model + 0x20);
    if (!m.has(geometries, size_t(count) * 8) || count > 1024) continue;
    for (u16 g = 0; g < count; ++g) {
      size_t geometry = m.sys(geometries + size_t(g) * 8);
      if (!m.has(geometry, 0x70) || m.u64At(geometry + 0x60) != GeometryTag)
        continue;
      GeometryRef r;
      r.vertexBuffer = m.gfx(geometry + 0x68);
      r.vertexBytes = size_t(m.u32At(geometry + 0x58)) * 4;
      size_t link = m.sys(geometry + 0x40);
      size_t record = m.has(link, 8) ? m.sys(link) : SIZE_MAX;
      if (!m.has(record, 0x20)) continue;
      r.meshlets = m.gfx(record + 0x18);
      r.shader = m.has(shaderMap, size_t(count) * 2)
                     ? m.u16At(shaderMap + size_t(g) * 2)
                     : g;
      if (r.vertexBuffer == SIZE_MAX || r.meshlets == SIZE_MAX ||
          r.vertexBuffer + r.vertexBytes > m.p.size())
        continue;
      out.push_back(r);
    }
  }
  return out;
}

void Octahedral(float a, float b, float* n) {
  float z = 1 - std::fabs(a) - std::fabs(b);
  if (z < 0) {
    float fa = (1 - std::fabs(b)) * (a >= 0 ? 1.0f : -1.0f),
          fb = (1 - std::fabs(a)) * (b >= 0 ? 1.0f : -1.0f);
    a = fa;
    b = fb;
  }
  float length = std::sqrt(a * a + b * b + z * z);
  if (length < 1e-6f) {
    n[0] = n[1] = 0;
    n[2] = 1;
    return;
  }
  n[0] = a / length;
  n[1] = b / length;
  n[2] = z / length;
}

bool DecodeGeometry(const std::vector<u8>& p, const GeometryRef& r,
                    DrawableGeometry& out) {
  const u8* vb = p.data() + r.vertexBuffer;
  size_t vbSize = r.vertexBytes;
  if (vbSize < 128) return false;
  u32 d[16];
  for (int i = 0; i < 16; ++i) d[i] = Load<u32>(vb + i * 4);
  u32 format = d[0] & 127;
  size_t start = d[0] >> 7, stride;
  if (format == 66 && start >= 128)
    stride = 8;
  else if (format == 99 && start >= 64)
    stride = 12;
  else
    return false;
  size_t end = vbSize;
  for (u32 x : d)
    if (x && (x >> 7) > start) end = std::min(end, size_t(x >> 7));
  size_t count = (end - start) / stride;
  if (count < 3 || count > 65536) return false;

  float origin[3], scale[3];
  u32 axis = 2;
  if (format == 66) {
    memcpy(origin, vb + 96, 12);
    memcpy(scale, vb + 112, 12);
    axis = Load<u32>(vb + 108);
  }
  std::vector<DrawableVertex> vertices(count);
  for (size_t i = 0; i < count; ++i) {
    DrawableVertex& v = vertices[i];
    const u8* a = vb + start + i * stride;
    if (format == 66) {
      float q[3] = {float(u32(a[1]) | u32(a[2]) << 8 | u32(a[3]) << 16),
                    float(u32(a[0]) | u32(a[4]) << 8 | u32(a[5]) << 16),
                    float(u32(a[6]) | u32(a[7]) << 8)};
      float s[3] = {origin[0] + q[0] * scale[0], origin[1] + q[1] * scale[1],
                    origin[2] + q[2] * scale[2]};
      if (axis == 0)
        v.position[0] = s[2], v.position[1] = s[1], v.position[2] = s[0];
      else if (axis == 1)
        v.position[0] = s[1], v.position[1] = s[2], v.position[2] = s[0];
      else
        v.position[0] = s[0], v.position[1] = s[1], v.position[2] = s[2];
    } else
      memcpy(v.position, a, 12);
    if (!std::isfinite(v.position[0]) || !std::isfinite(v.position[1]) ||
        !std::isfinite(v.position[2]))
      return false;
    v.normal[0] = v.normal[1] = 0;
    v.normal[2] = 1;
    v.uv[0] = v.uv[1] = 0;
    v.color = 0xFFFFFFFFu;
  }
  // Slot 2: tangent frame (octahedral normal in its low 20 bits).
  if ((d[2] & 127) == 33) {
    size_t s = d[2] >> 7;
    if (s + count * 4 <= vbSize)
      for (size_t i = 0; i < count; ++i) {
        u32 w = Load<u32>(vb + s + i * 4);
        Octahedral(float(w & 1023) / 1023.0f * 2 - 1,
                   float((w >> 10) & 1023) / 1023.0f * 2 - 1,
                   vertices[i].normal);
      }
  }
  // Slot 3: UV0.
  u32 uvFormat = d[3] & 127;
  size_t uvStart = d[3] >> 7;
  if (uvFormat == 40 && uvStart >= 64 && uvStart + count * 4 <= vbSize) {
    for (size_t i = 0; i < count; ++i) {
      vertices[i].uv[0] = float(Load<int16_t>(vb + uvStart + i * 4)) / 8192.0f;
      vertices[i].uv[1] =
          float(Load<int16_t>(vb + uvStart + i * 4 + 2)) / 8192.0f;
    }
  } else if (uvFormat == 66 && uvStart >= 64 && uvStart + count * 8 <= vbSize) {
    for (size_t i = 0; i < count; ++i) {
      memcpy(vertices[i].uv, vb + uvStart + i * 8, 8);
      if (!std::isfinite(vertices[i].uv[0]) ||
          !std::isfinite(vertices[i].uv[1]))
        vertices[i].uv[0] = vertices[i].uv[1] = 0;
    }
  }

  // Meshlets.
  size_t mb = r.meshlets;
  if (mb + 12 > p.size()) return false;
  u32 meshlets = Load<u32>(p.data() + mb) & 0xFFFF,
      triangles = Load<u32>(p.data() + mb + 4),
      references = Load<u32>(p.data() + mb + 8);
  if (!meshlets || !triangles || !references) return false;
  size_t triangleBase = mb + 12 + size_t(meshlets) * 16,
         remapBase = triangleBase + size_t(triangles) * 4;
  if (remapBase + size_t(references) * 2 > p.size()) return false;
  out.indices.clear();
  out.indices.reserve(size_t(triangles) * 3);
  size_t used = 0;
  for (u32 mi = 0; mi < meshlets; ++mi) {
    const u8* m = p.data() + mb + 12 + size_t(mi) * 16;
    u32 firstReference = Load<u16>(m + 4), firstTriangle = Load<u16>(m + 6);
    u32 endTriangle = mi + 1 < meshlets ? Load<u16>(m + 16 + 6) : triangles;
    for (u32 t = firstTriangle; t < std::min(endTriangle, triangles); ++t) {
      u32 w = Load<u32>(p.data() + triangleBase + size_t(t) * 4);
      u32 refs[3] = {firstReference + (w & 127),
                     firstReference + ((w >> 7) & 127),
                     firstReference + ((w >> 14) & 127)};
      if (refs[0] >= references || refs[1] >= references ||
          refs[2] >= references)
        continue;
      u32 i0 = Load<u16>(p.data() + remapBase + size_t(refs[0]) * 2),
          i1 = Load<u16>(p.data() + remapBase + size_t(refs[1]) * 2),
          i2 = Load<u16>(p.data() + remapBase + size_t(refs[2]) * 2);
      if (i0 >= count || i1 >= count || i2 >= count || i0 == i1 || i1 == i2 ||
          i0 == i2)
        continue;
      out.indices.push_back(i0);
      out.indices.push_back(i1);
      out.indices.push_back(i2);
      used = std::max({used, size_t(i0) + 1, size_t(i1) + 1, size_t(i2) + 1});
    }
  }
  if (out.indices.empty()) return false;
  vertices.resize(used);
  out.vertices = std::move(vertices);
  out.shader = r.shader;
  return true;
}

std::vector<DrawableShader> Shaders(const Pages& m, size_t base) {
  std::vector<DrawableShader> out;
  size_t group = m.sys(base + 0x10);
  if (!m.has(group, 0x20)) return out;
  size_t list = m.sys(group + 0x10);
  u16 count = m.u16At(group + 0x18);
  if (!count || count > 1024 || !m.has(list, size_t(count) * 8)) return out;
  out.resize(count);
  for (u16 i = 0; i < count; ++i) {
    size_t shader = m.sys(list + size_t(i) * 8);
    if (!m.has(shader, 0x40)) continue;
    DrawableShader& s = out[i];
    s.name = m.u32At(shader);
    s.pass = m.u8At(shader + 0x3C);
    size_t slots = m.sys(shader + 0x10), table = m.sys(shader + 0x20);
    if (!m.has(table, 8) || slots == SIZE_MAX) continue;
    u32 parameters = std::min<u32>(m.u8At(table + 1), 64);
    for (u32 k = 0; k < parameters; ++k) {
      size_t entry = table + 8 + size_t(k) * 8;
      if (!m.has(entry, 8)) break;
      u32 hash = m.u32At(entry), slot = m.u32At(entry + 4) / 4;
      size_t texture = m.sys(slots + size_t(slot) * 8);
      if (!m.has(texture, 0x38) || m.u64At(texture + 0x10) != 0x980) continue;
      size_t reference = m.sys(texture + 0x30);
      if (!m.has(reference, 16)) continue;
      u64 key = m.u64At(reference + 8);
      if (key) s.textures.push_back({hash, key});
    }
  }
  return out;
}
}  // namespace

size_t Drawable::triangles() const {
  size_t n = 0;
  for (const DrawableGeometry& g : geometries) n += g.indices.size() / 3;
  return n;
}

std::vector<DrawableDictionaryMember> DrawableDictionaryMembers(
    const std::vector<u8>& system) {
  std::vector<DrawableDictionaryMember> out;
  static const std::vector<u8> none;
  Pages m{system, none};
  if (system.size() < 0x40) return out;
  size_t hashes = m.sys(0x20), drawables = m.sys(0x30);
  u16 count = m.u16At(0x28);
  if (!count || count != m.u16At(0x38) || !m.has(hashes, size_t(count) * 4))
    return out;
  out.resize(count);
  for (u16 i = 0; i < count; ++i) {
    out[i].name = m.u32At(hashes + size_t(i) * 4);
    out[i].base = m.has(drawables, size_t(count) * 8)
                      ? m.sys(drawables + size_t(i) * 8)
                      : SIZE_MAX;
  }
  return out;
}

bool Drawable::Decode(const std::vector<u8>& system,
                      const std::vector<u8>& graphics, Drawable& out,
                      int wantLod) {
  Pages m{system, graphics};
  out = Drawable();
  if (system.size() < 0x80) return false;
  // A plain drawable is the resource root; a fragment keeps its drawable at
  // +0x18.
  if (DecodeAt(system, graphics, 0, out, wantLod)) return true;
  size_t fragment = m.sys(0x18);
  return m.has(fragment, 0x80) &&
         DecodeAt(system, graphics, fragment, out, wantLod);
}

bool Drawable::DecodeAt(const std::vector<u8>& system,
                        const std::vector<u8>& graphics, size_t base,
                        Drawable& out, int wantLod) {
  Pages m{system, graphics};
  out = Drawable();
  if (!m.has(base, 0x80)) return false;
  {
    int lods[4] = {wantLod, 0, 1, 2};
    for (int lod : lods) {
      if (lod < 0 || lod > 3) continue;
      std::vector<GeometryRef> refs = LodGeometries(m, base, lod);
      if (refs.empty()) continue;
      for (const GeometryRef& r : refs) {
        DrawableGeometry g;
        if (DecodeGeometry(graphics, r, g))
          out.geometries.push_back(std::move(g));
      }
      if (out.geometries.empty()) continue;
      out.lod = lod;
      out.shaders = Shaders(m, base);
      if (m.has(base + 0x30, 0x1C)) {
        memcpy(out.boundsMin, system.data() + base + 0x30, 12);
        memcpy(out.boundsMax, system.data() + base + 0x40, 12);
      }
      return true;
    }
  }
  return false;
}

}  // namespace rage9re

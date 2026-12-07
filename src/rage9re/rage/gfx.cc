// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/gfx.h"

#include <cmath>

namespace rage9re {
namespace gfx {

Matrix Matrix::operator*(const Matrix& m) const {
  Matrix r;
  r.a = a * m.a + c * m.b;
  r.b = b * m.a + d * m.b;
  r.c = a * m.c + c * m.d;
  r.d = b * m.c + d * m.d;
  r.tx = a * m.tx + c * m.ty + tx;
  r.ty = b * m.tx + d * m.ty + ty;
  return r;
}

Matrix Matrix::inverse() const {
  float det = a * d - b * c;
  Matrix r;
  if (std::fabs(det) < 1e-12f) return r;
  float inv = 1 / det;
  r.a = d * inv;
  r.b = -b * inv;
  r.c = -c * inv;
  r.d = a * inv;
  r.tx = -(r.a * tx + r.c * ty);
  r.ty = -(r.b * tx + r.d * ty);
  return r;
}

float Matrix::scale() const { return std::sqrt(std::fabs(a * d - b * c)); }

ColorTransform ColorTransform::operator*(const ColorTransform& child) const {
  // Apply the child first, then this: c' = (c * child.mul + child.add) * mul +
  // add.
  ColorTransform r;
  for (int i = 0; i < 4; ++i) {
    r.mul[i] = child.mul[i] * mul[i];
    r.add[i] = child.add[i] * mul[i] + add[i];
  }
  return r;
}

namespace {

class Reader {
 public:
  Reader(const std::vector<u8>& data, size_t position, size_t end)
      : data(data), position(position), end(end) {}

  size_t tell() const { return position; }
  size_t remaining() const { return end > position ? end - position : 0; }
  void seek(size_t at) {
    position = at;
    bit = 0;
  }
  void align() {
    if (bit) {
      bit = 0;
      ++position;
    }
  }
  void skip(size_t count) {
    align();
    if (position + count > end) throw Error("A GFx record runs past its tag.");
    position += count;
  }
  u32 ub(int count) {
    u32 value = 0;
    for (int i = 0; i < count; ++i) {
      if (position >= end) throw Error("A GFx record runs past its tag.");
      value = (value << 1) | ((data[position] >> (7 - bit)) & 1);
      if (++bit == 8) {
        bit = 0;
        ++position;
      }
    }
    return value;
  }
  int32_t sb(int count) {
    u32 value = ub(count);
    if (count > 0 && (value & (1u << (count - 1))))
      return int32_t(value) - int32_t(1u << count);
    return int32_t(value);
  }
  u8 u8_() {
    align();
    if (position + 1 > end) throw Error("A GFx record runs past its tag.");
    return data[position++];
  }
  u16 u16_() {
    align();
    if (position + 2 > end) throw Error("A GFx record runs past its tag.");
    u16 v = Load<u16>(&data[position]);
    position += 2;
    return v;
  }
  u32 u32_() {
    align();
    if (position + 4 > end) throw Error("A GFx record runs past its tag.");
    u32 v = Load<u32>(&data[position]);
    position += 4;
    return v;
  }
  std::string string() {
    align();
    size_t start = position;
    while (position < end && data[position]) ++position;
    std::string text(reinterpret_cast<const char*>(&data[start]),
                     position - start);
    if (position < end) ++position;
    return text;
  }
  void rect(float out[4]) {
    align();
    int n = int(ub(5));
    for (int i = 0; i < 4; ++i) out[i] = sb(n) / 20.0f;
    align();
  }
  Matrix matrix() {
    align();
    Matrix m;
    if (ub(1)) {
      int n = int(ub(5));
      m.a = sb(n) / 65536.0f;
      m.d = sb(n) / 65536.0f;
    }
    if (ub(1)) {
      int n = int(ub(5));
      m.b = sb(n) / 65536.0f;
      m.c = sb(n) / 65536.0f;
    }
    int n = int(ub(5));
    m.tx = sb(n) / 20.0f;
    m.ty = sb(n) / 20.0f;
    align();
    return m;
  }
  ColorTransform colorTransform(bool alpha) {
    align();
    ColorTransform t;
    bool add = ub(1) != 0, mul = ub(1) != 0;
    int n = int(ub(4));
    int channels = alpha ? 4 : 3;
    if (mul)
      for (int i = 0; i < channels; ++i) t.mul[i] = sb(n) / 256.0f;
    if (add)
      for (int i = 0; i < channels; ++i) t.add[i] = sb(n) / 255.0f;
    align();
    return t;
  }
  void color(float out[4], bool alpha) {
    out[0] = u8_() / 255.0f;
    out[1] = u8_() / 255.0f;
    out[2] = u8_() / 255.0f;
    out[3] = alpha ? u8_() / 255.0f : 1.0f;
  }

 private:
  const std::vector<u8>& data;
  size_t position, end;
  int bit = 0;
};

struct TagHeader {
  u16 code;
  size_t start, end;
};

bool NextTag(const std::vector<u8>& data, size_t& position, size_t limit,
             TagHeader& tag) {
  if (position + 2 > limit) return false;
  u16 header = Load<u16>(&data[position]);
  u32 length = header & 0x3F;
  position += 2;
  if (length == 0x3F) {
    if (position + 4 > limit) return false;
    length = Load<u32>(&data[position]);
    position += 4;
  }
  if (position + length > limit) return false;
  tag = {u16(header >> 6), position, position + length};
  position += length;
  return true;
}

// One shape record, with absolute coordinates for edges.
struct Event {
  enum Kind : u8 { Style, Move, Line } kind;
  int fill0 = -1, fill1 = -1,
      line = -1;  // -1 unchanged; otherwise the new index (0 none)
  bool newStyles = false;
  Edge edge;
  Point to;
};

class Parser {
 public:
  Movie& movie;
  explicit Parser(Movie& movie) : movie(movie) {}

  void gradient(Reader& r, FillStyle& fill, bool alpha, bool focal) {
    u8 header = r.u8_();
    int count = header & 15;
    for (int i = 0; i < count; ++i) {
      GradientStop stop;
      stop.ratio = r.u8_() / 255.0f;
      r.color(stop.color, alpha);
      fill.stops.push_back(stop);
    }
    if (focal) r.u16_();
    addRamp(fill);
  }

  void addRamp(FillStyle& fill) {
    fill.rampRow = int(movie.ramps.size());
    movie.ramps.push_back(fill.stops);
  }

  FillStyle fillStyle(Reader& r, int version) {
    FillStyle fill;
    bool alpha = version >= 3;
    u8 type = r.u8_();
    if (type == 0x00) {
      fill.kind = FillStyle::Solid;
      r.color(fill.color, alpha);
    } else if (type == 0x10 || type == 0x12 || type == 0x13) {
      fill.kind = type == 0x10 ? FillStyle::Linear : FillStyle::Radial;
      fill.matrix = gradientMatrix(r.matrix());
      gradient(r, fill, alpha, type == 0x13);
    } else if (type >= 0x40 && type <= 0x43) {
      fill.kind = FillStyle::Bitmap;
      fill.bitmap = r.u16_();
      fill.matrix = r.matrix();
    } else {
      throw Error(Format("Unknown GFx fill style 0x%02x", type));
    }
    return fill;
  }

  // Gradient matrices map the +-16384 gradient square in twips; keep the square
  // in gradient units and convert the output to pixels.
  static Matrix gradientMatrix(Matrix m) {
    m.a /= 20;
    m.b /= 20;
    m.c /= 20;
    m.d /= 20;
    return m;
  }

  void fillStyles(Reader& r, int version, std::vector<FillStyle>& out) {
    size_t count = r.u8_();
    if (count == 0xFF && version >= 2) count = r.u16_();
    for (size_t i = 0; i < count; ++i) out.push_back(fillStyle(r, version));
  }

  void lineStyles(Reader& r, int version, std::vector<LineStyle>& out) {
    size_t count = r.u8_();
    if (count == 0xFF && version >= 2) count = r.u16_();
    for (size_t i = 0; i < count; ++i) {
      LineStyle line;
      line.width = r.u16_() / 20.0f;
      if (version == 4) {
        r.align();
        r.ub(2);  // start cap
        u32 join = r.ub(2);
        bool hasFill = r.ub(1) != 0;
        r.ub(1);  // no horizontal scale
        r.ub(1);  // no vertical scale
        r.ub(1);  // pixel hinting
        r.ub(5);
        r.ub(1);  // no close
        r.ub(2);  // end cap
        r.align();
        if (join == 2) r.u16_();  // miter limit
        if (hasFill) {
          line.hasFill = true;
          line.fill = fillStyle(r, version);
          if (line.fill.kind == FillStyle::Solid)
            memcpy(line.color, line.fill.color, sizeof line.color);
          else if (!line.fill.stops.empty())
            memcpy(line.color, line.fill.stops[0].color, sizeof line.color);
        } else {
          r.color(line.color, true);
        }
      } else {
        r.color(line.color, version >= 3);
      }
      out.push_back(line);
    }
  }

  // SHAPERECORDs until the end record. New style arrays (DefineShape2+) are
  // appended to the given lists; style indices in events are made absolute
  // (index into the lists, plus one).
  std::vector<Event> records(Reader& r, int version,
                             std::vector<FillStyle>* fills,
                             std::vector<LineStyle>* lines) {
    std::vector<Event> events;
    r.align();
    int fillBits = int(r.ub(4)), lineBits = int(r.ub(4));
    int fillBase = 0, lineBase = 0;
    int32_t x = 0, y = 0;
    for (int guard = 0; guard < 4000000; ++guard) {
      if (r.ub(1) == 0) {
        u32 flags = r.ub(5);
        if (flags == 0) break;
        Event style;
        style.kind = Event::Style;
        if (flags & 1) {
          int n = int(r.ub(5));
          x = r.sb(n);
          y = r.sb(n);
          Event move;
          move.kind = Event::Move;
          move.to = {x / 20.0f, y / 20.0f};
          events.push_back(move);
        }
        if (flags & 2) {
          u32 v = r.ub(fillBits);
          style.fill0 = v ? int(v) + fillBase : 0;
        }
        if (flags & 4) {
          u32 v = r.ub(fillBits);
          style.fill1 = v ? int(v) + fillBase : 0;
        }
        if (flags & 8) {
          u32 v = r.ub(lineBits);
          style.line = v ? int(v) + lineBase : 0;
        }
        if (flags & 16) {
          if (!fills || !lines)
            throw Error("A GFx morph shape defines new styles.");
          fillBase = int(fills->size());
          lineBase = int(lines->size());
          fillStyles(r, version, *fills);
          lineStyles(r, version, *lines);
          r.align();
          fillBits = int(r.ub(4));
          lineBits = int(r.ub(4));
          style.newStyles = true;
        }
        if (flags & 30) events.push_back(style);
      } else if (r.ub(1) == 1) {
        int n = int(r.ub(4)) + 2;
        int32_t dx = 0, dy = 0;
        if (r.ub(1)) {
          dx = r.sb(n);
          dy = r.sb(n);
        } else if (r.ub(1)) {
          dy = r.sb(n);
        } else {
          dx = r.sb(n);
        }
        Event line;
        line.kind = Event::Line;
        line.edge.from = {x / 20.0f, y / 20.0f};
        x += dx;
        y += dy;
        line.edge.to = {x / 20.0f, y / 20.0f};
        line.edge.control = {(line.edge.from.x + line.edge.to.x) / 2,
                             (line.edge.from.y + line.edge.to.y) / 2};
        events.push_back(line);
      } else {
        int n = int(r.ub(4)) + 2;
        int32_t cx = x + r.sb(n), cy = y + r.sb(n);
        int32_t ax = cx + r.sb(n), ay = cy + r.sb(n);
        Event curve;
        curve.kind = Event::Line;
        curve.edge.curve = true;
        curve.edge.from = {x / 20.0f, y / 20.0f};
        curve.edge.control = {cx / 20.0f, cy / 20.0f};
        curve.edge.to = {ax / 20.0f, ay / 20.0f};
        x = ax;
        y = ay;
        events.push_back(curve);
      }
    }
    return events;
  }

  // Turns events into paths of edges that share a style.
  static void buildPaths(const std::vector<Event>& events, Shape& shape) {
    int fill0 = 0, fill1 = 0, line = 0;
    shape.paths.push_back(Path());
    for (const Event& e : events) {
      if (e.kind == Event::Line) {
        shape.paths.back().edges.push_back(e.edge);
        continue;
      }
      if (e.kind == Event::Style) {
        if (e.newStyles) fill0 = fill1 = line = 0;
        if (e.fill0 >= 0) fill0 = e.fill0;
        if (e.fill1 >= 0) fill1 = e.fill1;
        if (e.line >= 0) line = e.line;
      }
      if (!shape.paths.back().edges.empty()) shape.paths.push_back(Path());
      Path& path = shape.paths.back();
      path.fill0 = fill0;
      path.fill1 = fill1;
      path.line = line;
    }
    if (shape.paths.back().edges.empty()) shape.paths.pop_back();
  }

  Shape shape(Reader& r, int version) {
    Shape s;
    r.rect(s.bounds);
    if (version == 4) {
      float edgeBounds[4];
      r.rect(edgeBounds);
      r.u8_();
    }
    fillStyles(r, version, s.fills);
    lineStyles(r, version, s.lines);
    buildPaths(records(r, version, &s.fills, &s.lines), s);
    return s;
  }

  FillStyle morphFill(Reader& r, FillStyle& end) {
    FillStyle start;
    u8 type = r.u8_();
    if (type == 0x00) {
      r.color(start.color, true);
      r.color(end.color, true);
    } else if (type == 0x10 || type == 0x12 || type == 0x13) {
      start.kind = end.kind =
          type == 0x10 ? FillStyle::Linear : FillStyle::Radial;
      start.matrix = gradientMatrix(r.matrix());
      end.matrix = gradientMatrix(r.matrix());
      u8 header = r.u8_();
      int count = header & 15;
      for (int i = 0; i < count; ++i) {
        GradientStop a, b;
        a.ratio = r.u8_() / 255.0f;
        r.color(a.color, true);
        b.ratio = r.u8_() / 255.0f;
        r.color(b.color, true);
        start.stops.push_back(a);
        end.stops.push_back(b);
      }
      addRamp(start);
      addRamp(end);
    } else if (type >= 0x40 && type <= 0x43) {
      start.kind = end.kind = FillStyle::Bitmap;
      start.bitmap = end.bitmap = r.u16_();
      start.matrix = r.matrix();
      end.matrix = r.matrix();
    } else {
      throw Error(Format("Unknown GFx morph fill style 0x%02x", type));
    }
    return start;
  }

  MorphShape morph(Reader& r, int version, size_t tagEnd) {
    MorphShape m;
    r.rect(m.start.bounds);
    r.rect(m.end.bounds);
    if (version == 2) {
      float edges[4];
      r.rect(edges);
      r.rect(edges);
      r.u8_();
    }
    u32 offset = r.u32_();
    size_t endEdges = r.tell() + offset;
    size_t count = r.u8_();
    if (count == 0xFF) count = r.u16_();
    for (size_t i = 0; i < count; ++i) {
      FillStyle end;
      m.start.fills.push_back(morphFill(r, end));
      m.end.fills.push_back(end);
    }
    count = r.u8_();
    if (count == 0xFF) count = r.u16_();
    for (size_t i = 0; i < count; ++i) {
      LineStyle a, b;
      a.width = r.u16_() / 20.0f;
      b.width = r.u16_() / 20.0f;
      if (version == 2) {
        r.align();
        r.ub(2);
        u32 join = r.ub(2);
        bool hasFill = r.ub(1) != 0;
        r.ub(3);
        r.ub(5);
        r.ub(1);
        r.ub(2);
        r.align();
        if (join == 2) r.u16_();
        if (hasFill) {
          a.hasFill = b.hasFill = true;
          a.fill = morphFill(r, b.fill);
          const float* ca =
              a.fill.kind == FillStyle::Solid
                  ? a.fill.color
                  : (a.fill.stops.empty() ? a.color : a.fill.stops[0].color);
          const float* cb =
              b.fill.kind == FillStyle::Solid
                  ? b.fill.color
                  : (b.fill.stops.empty() ? b.color : b.fill.stops[0].color);
          memcpy(a.color, ca, sizeof a.color);
          memcpy(b.color, cb, sizeof b.color);
        } else {
          r.color(a.color, true);
          r.color(b.color, true);
        }
      } else {
        r.color(a.color, true);
        r.color(b.color, true);
      }
      m.start.lines.push_back(a);
      m.end.lines.push_back(b);
    }
    std::vector<Event> startEvents =
        records(r, version == 2 ? 4 : 3, nullptr, nullptr);
    std::vector<Event> endEvents;
    if (endEdges < tagEnd) {
      r.seek(endEdges);
      endEvents = records(r, version == 2 ? 4 : 3, nullptr, nullptr);
    }
    // Pair the end records with the start records: moves with moves, edges with
    // edges.
    std::vector<Event> paired;
    size_t j = 0;
    auto nextOf = [&](Event::Kind kind) -> const Event* {
      while (j < endEvents.size()) {
        const Event& e = endEvents[j++];
        if (e.kind == kind) return &e;
        if (kind == Event::Move &&
            e.kind == Event::Line) {  // a move the end shape does not repeat
          --j;
          return nullptr;
        }
      }
      return nullptr;
    };
    Point pen;
    for (const Event& e : startEvents) {
      Event copy = e;
      if (e.kind == Event::Move) {
        if (const Event* end = nextOf(Event::Move)) copy.to = end->to;
        pen = copy.to;
      } else if (e.kind == Event::Line) {
        if (const Event* end = nextOf(Event::Line))
          copy.edge = end->edge;
        else
          copy.edge = e.edge;
        if (e.edge.curve && !copy.edge.curve) copy.edge.curve = true;
      }
      paired.push_back(copy);
    }
    buildPaths(startEvents, m.start);
    buildPaths(paired, m.end);
    if (m.end.paths.size() != m.start.paths.size()) m.end.paths = m.start.paths;
    for (size_t p = 0; p < m.start.paths.size(); ++p)
      if (m.end.paths[p].edges.size() != m.start.paths[p].edges.size())
        m.end.paths[p] = m.start.paths[p];
    return m;
  }

  // FILTERLIST inside PlaceObject3: a count, then each filter id and its
  // payload.
  static void skipFilters(Reader& r) {
    int count = int(r.u8_());
    for (int i = 0; i < count; ++i) {
      u8 id = r.u8_();
      switch (id) {
        case 0:
          r.skip(26);
          break;  // drop shadow
        case 1:
          r.skip(9);
          break;  // blur
        case 2:
          r.skip(18);
          break;  // glow
        case 3:
          r.skip(31);
          break;   // bevel
        case 4:    // gradient glow
        case 7: {  // gradient bevel
          size_t colors = r.u8_();
          r.skip(colors * 5 + 23);
          break;
        }
        case 5: {  // convolution
          size_t across = r.u8_(), down = r.u8_();
          r.skip(14 + across * down * 4);
          break;
        }
        case 6:
          r.skip(80);
          break;  // colour matrix
        default:
          throw Error(Format("Unknown GFx filter %u", id));
      }
    }
  }

  // PlaceObject2 (26), PlaceObject3 (70), RemoveObject2 (28) or RemoveObject
  // (5).
  static PlaceCommand place(u16 code, Reader& r) {
    PlaceCommand command;
    if (code == 28 || code == 5) {
      command.kind = PlaceCommand::Remove;
      if (code == 5) r.u16_();
      command.depth = r.u16_();
      return command;
    }
    u8 flags = r.u8_();
    u8 flags2 = code == 70 ? r.u8_() : 0;
    command.depth = r.u16_();
    if (code == 70 && (flags2 & 0x08)) command.className = r.string();
    command.move = (flags & 0x01) != 0;
    if (flags & 0x02) {
      command.hasCharacter = true;
      command.character = r.u16_();
    }
    if (flags & 0x04) {
      command.hasMatrix = true;
      command.matrix = r.matrix();
    }
    if (flags & 0x08) {
      command.hasColor = true;
      command.color = r.colorTransform(true);
    }
    if (flags & 0x10) {
      command.hasRatio = true;
      command.ratio = r.u16_();
    }
    if (flags & 0x20) command.name = r.string();
    if (flags & 0x40) {
      command.hasClip = true;
      command.clipDepth = r.u16_();
    }
    if (code == 70) {
      if (flags2 & 0x01) {
        command.hasFilters = true;
        skipFilters(r);
      }
      if (flags2 & 0x02) {
        command.hasBlend = true;
        command.blendMode = r.u8_();
      }
      if (flags2 & 0x04) {
        command.hasCache = true;
        command.cacheAsBitmap = r.u8_() != 0;
      }
      if (flags2 & 0x10) command.hasImage = true;
      // GFx does not write a Visible byte in the shipped movies even when the
      // flag is set, so consume it only when the tag actually carries one.
      if ((flags2 & 0x20) && r.remaining()) {
        command.hasVisible = true;
        command.visible = r.u8_() != 0;
      }
      if ((flags2 & 0x40) && r.remaining() >= 4)
        r.skip(4);  // opaque background colour
    }
    return command;
  }

  std::vector<PlaceCommand> sprite(const std::vector<u8>& data, size_t position,
                                   size_t end, Sprite& out) {
    std::vector<PlaceCommand> frame;
    TagHeader tag;
    while (NextTag(data, position, end, tag)) {
      if (tag.code == 0) break;
      ++movie.tagCounts[tag.code];
      Reader r(data, tag.start, tag.end);
      switch (tag.code) {
        case 1:  // ShowFrame
          out.frames.push_back(std::move(frame));
          frame.clear();
          break;
        case 43:  // FrameLabel
          out.labels[r.string()] = int(out.frames.size());
          break;
        case 26:
        case 70:
        case 28:
        case 5:
          frame.push_back(place(tag.code, r));
          break;
        default:
          break;
      }
    }
    return frame;
  }
};

void SampleRamp(const std::vector<GradientStop>& stops, float t, float out[4]) {
  if (stops.empty()) {
    out[0] = out[1] = out[2] = 0;
    out[3] = 1;
    return;
  }
  if (t <= stops.front().ratio) {
    memcpy(out, stops.front().color, 4 * sizeof(float));
    return;
  }
  for (size_t i = 1; i < stops.size(); ++i)
    if (t <= stops[i].ratio) {
      const GradientStop &a = stops[i - 1], &b = stops[i];
      float span = std::max(1e-6f, b.ratio - a.ratio), k = (t - a.ratio) / span;
      for (int c = 0; c < 4; ++c)
        out[c] = a.color[c] + (b.color[c] - a.color[c]) * k;
      return;
    }
  memcpy(out, stops.back().color, 4 * sizeof(float));
}

}  // namespace

Shape MorphShape::at(float t) const {
  Shape s = start;
  auto mix = [t](float a, float b) { return a + (b - a) * t; };
  for (int i = 0; i < 4; ++i) s.bounds[i] = mix(start.bounds[i], end.bounds[i]);
  for (size_t f = 0; f < s.fills.size() && f < end.fills.size(); ++f) {
    FillStyle& out = s.fills[f];
    const FillStyle& b = end.fills[f];
    for (int c = 0; c < 4; ++c)
      out.color[c] = mix(start.fills[f].color[c], b.color[c]);
    out.rampRowEnd = b.rampRow;
    out.rampMix = t;
    const Matrix &ma = start.fills[f].matrix, &mb = b.matrix;
    out.matrix = {mix(ma.a, mb.a), mix(ma.b, mb.b),   mix(ma.c, mb.c),
                  mix(ma.d, mb.d), mix(ma.tx, mb.tx), mix(ma.ty, mb.ty)};
  }
  for (size_t l = 0; l < s.lines.size() && l < end.lines.size(); ++l) {
    s.lines[l].width = mix(start.lines[l].width, end.lines[l].width);
    for (int c = 0; c < 4; ++c)
      s.lines[l].color[c] = mix(start.lines[l].color[c], end.lines[l].color[c]);
  }
  for (size_t p = 0; p < s.paths.size() && p < end.paths.size(); ++p)
    for (size_t e = 0;
         e < s.paths[p].edges.size() && e < end.paths[p].edges.size(); ++e) {
      Edge& out = s.paths[p].edges[e];
      const Edge &a = start.paths[p].edges[e], &b = end.paths[p].edges[e];
      out.from = {mix(a.from.x, b.from.x), mix(a.from.y, b.from.y)};
      out.control = {mix(a.control.x, b.control.x),
                     mix(a.control.y, b.control.y)};
      out.to = {mix(a.to.x, b.to.x), mix(a.to.y, b.to.y)};
    }
  return s;
}

std::unique_ptr<Movie> Movie::Parse(std::vector<u8> data) {
  if (data.size() < 16 || data[1] != 'F' ||
      (data[0] != 'G' && data[0] != 'F') || (data[2] != 'X' && data[2] != 'W'))
    throw Error("Not an uncompressed GFx movie.");
  std::unique_ptr<Movie> movie(new Movie());
  Parser parser(*movie);
  Reader header(data, 8, data.size());
  float stage[4];
  header.rect(stage);
  movie->width = stage[1] - stage[0];
  movie->height = stage[3] - stage[2];
  size_t position = header.tell();
  movie->frameRate =
      std::max(1.0f, data[position + 1] + data[position] / 256.0f);
  position += 4;
  std::vector<PlaceCommand> rootFrame;
  TagHeader tag;
  while (NextTag(data, position, data.size(), tag)) {
    if (tag.code == 0) break;
    ++movie->tagCounts[tag.code];
    Reader r(data, tag.start, tag.end);
    try {
      switch (tag.code) {
        case 2:
        case 22:
        case 32:
        case 83: {
          u16 id = r.u16_();
          int version = tag.code == 2    ? 1
                        : tag.code == 22 ? 2
                        : tag.code == 32 ? 3
                                         : 4;
          movie->characters[id] = {Character::ShapeKind,
                                   int(movie->shapes.size())};
          movie->shapes.push_back(parser.shape(r, version));
          break;
        }
        case 46:
        case 84: {
          u16 id = r.u16_();
          movie->characters[id] = {Character::MorphKind,
                                   int(movie->morphs.size())};
          movie->morphs.push_back(
              parser.morph(r, tag.code == 84 ? 2 : 1, tag.end));
          break;
        }
        case 39: {
          u16 id = r.u16_();
          r.u16_();  // frame count
          Sprite sprite;
          std::vector<PlaceCommand> rest =
              parser.sprite(data, r.tell(), tag.end, sprite);
          if (!rest.empty()) sprite.frames.push_back(rest);
          movie->characters[id] = {Character::SpriteKind,
                                   int(movie->sprites.size())};
          movie->sprites.push_back(std::move(sprite));
          break;
        }
        case 1001:
        case 1009: {  // DefineExternalImage(2): u32 id, u16 format, u16 width,
                      // u16 height, export name, file name
          u16 id = r.u16_();
          r.u16_();
          r.u16_();
          ImageInfo image;
          image.width = r.u16_();
          image.height = r.u16_();
          u8 exportLength = r.u8_();
          for (u8 i = 0; i < exportLength; ++i) r.u8_();
          u8 fileLength = r.u8_();
          for (u8 i = 0; i < fileLength; ++i) image.name += char(r.u8_());
          image.name = Lower(image.name);
          if (image.name.size() > 4 &&
              image.name.compare(image.name.size() - 4, 4, ".dds") == 0)
            image.name.resize(image.name.size() - 4);
          movie->characters[id] = {Character::ImageKind,
                                   int(movie->images.size())};
          movie->images.push_back(image);
          break;
        }
        case 6:
        case 20:
        case 21:
        case 35:
        case 36:
        case 90: {  // embedded bitmaps: registered by id, drawn as placeholders
          u16 id = r.u16_();
          movie->characters[id] = {Character::ImageKind,
                                   int(movie->images.size())};
          ImageInfo image;
          image.name = Format("embedded_%u", id);
          movie->images.push_back(image);
          break;
        }
        case 82: {  // DoABC: u32 flags, name, then the ABC file
          r.u32_();
          r.string();
          movie->abc.assign(data.begin() + r.tell(), data.begin() + tag.end);
          break;
        }
        case 56:
        case 76: {  // ExportAssets / SymbolClass
          u16 count = r.u16_();
          for (u16 i = 0; i < count; ++i) {
            u16 id = r.u16_();
            movie->symbols[r.string()] = id;
          }
          break;
        }
        case 1000: {  // ExporterInfo: version, [flags], bitmap format, prefix,
                      // movie name
          u16 version = r.u16_();
          if (version >= 0x10A) r.u32_();
          r.u16_();
          u8 prefix = r.u8_();
          for (u8 i = 0; i < prefix; ++i) r.u8_();
          u8 length = r.u8_();
          std::string name;
          for (u8 i = 0; i < length; ++i) name += char(r.u8_());
          if (!name.empty()) movie->name = name;
          break;
        }
        case 1:
          movie->root.frames.push_back(std::move(rootFrame));
          rootFrame.clear();
          break;
        case 5:
        case 26:
        case 28:
        case 70:
          rootFrame.push_back(Parser::place(tag.code, r));
          break;
        case 43:
          movie->root.labels[r.string()] = int(movie->root.frames.size());
          break;
        default:
          break;
      }
    } catch (const Error& error) {
      Log("GFx tag %u at 0x%zx skipped: %s", tag.code, tag.start, error.what());
    }
  }
  if (!rootFrame.empty()) movie->root.frames.push_back(std::move(rootFrame));
  return movie;
}

std::vector<u8> Movie::rampAtlas() const {
  std::vector<u8> atlas(std::max<size_t>(1, ramps.size()) * 256 * 4, 0);
  for (size_t row = 0; row < ramps.size(); ++row)
    for (int x = 0; x < 256; ++x) {
      float color[4];
      SampleRamp(ramps[row], x / 255.0f, color);
      u8* texel = &atlas[(row * 256 + x) * 4];
      for (int c = 0; c < 4; ++c)
        texel[c] = u8(std::max(0.0f, std::min(1.0f, color[c])) * 255 + 0.5f);
    }
  return atlas;
}

int Movie::find(const std::string& symbol) const {
  auto exact = symbols.find(symbol);
  if (exact != symbols.end()) return exact->second;
  for (const auto& entry : symbols) {
    size_t dot = entry.first.rfind('.');
    std::string tail =
        dot == std::string::npos ? entry.first : entry.first.substr(dot + 1);
    if (tail == symbol) return entry.second;
  }
  return -1;
}

int Movie::bitmapImageIndex(u16 character) const {
  if (!character || images.empty()) return -1;
  auto found = characters.find(character);
  if (found != characters.end() && found->second.kind == Character::ImageKind)
    return found->second.index;
  // Some fills reference a shared alias id (the first image's character + 2)
  // that no tag defines; Scaleform resolves it through the image group, so use
  // the nearest defined image character at or below the id, then the first
  // image.
  int bestId = -1, bestIndex = -1, firstId = -1, firstIndex = -1;
  for (const auto& entry : characters) {
    if (entry.second.kind != Character::ImageKind) continue;
    int id = int(entry.first), index = entry.second.index;
    if (firstId < 0 || id < firstId) {
      firstId = id;
      firstIndex = index;
    }
    if (id <= int(character) && id > bestId) {
      bestId = id;
      bestIndex = index;
    }
  }
  if (bestIndex >= 0) return bestIndex;
  return firstIndex;
}

std::unique_ptr<Movie> Movie::Load(const Archive& data,
                                   const std::string& name) {
  for (const auto& entry : Movies())
    if (entry.first == name) {
      std::unique_ptr<Movie> movie =
          Parse(ReadChain(data, entry.second, 32u << 20));
      if (movie->name.empty()) movie->name = name;
      return movie;
    }
  throw Error("No UI movie named " + name + " is known in data.rpf.");
}

const std::vector<DictionaryLocation>& MovieDictionaries() {
  static const std::vector<DictionaryLocation> table = {
      {"controller_test", 0xB89D010, 3},
      {"drone_overlay", 0xB8A1010, 3},
      {"phone", 0xB8A3010, 2},
      {"loading_screen_00", 0xB9AE010, 3},
      {"loading_screen_01", 0xBCFA010, 2},
      {"loading_screen_02", 0xBF3E010, 2},
      {"loading_screen_03", 0xC22C010, 3},
      {"loading_screen_04", 0xC5F3010, 3},
      {"loading_screen_05", 0xC8A7010, 3},
      {"loading_screen_06", 0xCAC4010, 2},
      {"loading_screen_07", 0xCCF4010, 3},
      {"loading_screen_08", 0xCFA4010, 3},
      {"loading_screen_09", 0xD20F010, 3},
      {"loading_screen_10", 0xD4F3010, 2},
      {"loading_screen_11", 0xD70E010, 2},
      {"loading_screen_12", 0xD969010, 3},
      {"loading_screen_13", 0xDB97010, 2},
      {"loading_screen_14", 0xDD6D010, 2},
      {"loading_screen_15", 0xE057010, 2},
      {"loading_screen_16", 0xE2DF010, 2},
      {"loading_screen_17", 0xE59A010, 2},
      {"loading_screen_18", 0xE813010, 3},
      {"loading_screen_19", 0xEACD010, 3},
      {"loading_screen_20", 0xEDA9010, 2},
      {"loading_screen_21", 0xF00D010, 2},
      {"loading_screen_22", 0xF220010, 3},
      {"loading_screen_23", 0xF522010, 2},
      {"loading_screen_24", 0xF8AD010, 2},
      {"loading_screen_25", 0xFB21010, 2},
      {"loading_screen_26", 0xFD18010, 2},
      {"loading_screen_27", 0xFEE4010, 2},
      {"loading_screen_28", 0x1015F010, 2},
      {"loading_screen_29", 0x103A8010, 3},
      {"loading_screen_30", 0x10634010, 2},
      {"loading_screen_31", 0x10882010, 2},
      {"loading_screen_32", 0x10AB7010, 2},
      {"loading_screen_33", 0x10D4A010, 2},
      {"loading_screen_34", 0x1102B010, 2},
      {"loading_screen_35", 0x11214010, 3},
      {"loading_screen_36", 0x114A4010, 3},
      {"loading_screen_spinner", 0x116E4010, 2},
      {"generic_movie", 0x11758010, 2},
      {"hud", 0x1175A010, 3},
      {"map_scripted_movie", 0x1176A010, 2},
      {"blip", 0x11812010, 3},
      {"credits", 0x11816010, 2},
      {"analog_instruments", 0x11B15010, 3},
      {"generic_instruments", 0x11B2D010, 3},
      {"vit_aircraft_set_1", 0x11B4D010, 3},
      {"vit_aircraft_set_2", 0x11B54010, 2},
      {"vit_aircraft_set_3", 0x11B5C010, 3},
      {"vit_aircraft_set_4", 0x11B60010, 2},
      {"vit_boat_generic_instruments", 0x11B68010, 3},
      {"vit_buzzard", 0x11B73010, 3},
      {"vit_decades_30s", 0x11B7A010, 2},
      {"vit_decades_50s", 0x11B7B010, 2},
      {"vit_decades_60s", 0x11B7D010, 2},
      {"vit_decades_70s", 0x11B7E010, 2},
      {"vit_decades_90s_10s_set_1", 0x11B7F010, 2},
      {"vit_decades_90s_10s_set_2", 0x11B80010, 2},
      {"vit_high_end_cars_set_1", 0x11B81010, 3},
      {"vit_high_end_cars_set_2", 0x11BB5010, 3},
      {"vit_high_end_cars_set_3", 0x11BBD010, 3},
      {"vit_high_end_cars_set_4", 0x11BDE010, 3},
      {"vit_high_end_cars_set_5", 0x11BEC010, 3},
      {"vit_high_end_cars_set_6", 0x11BF3010, 3},
      {"vit_montagne", 0x11C02010, 3},
      {"vit_motorcycle_digital_analog", 0x11C4F010, 3},
      {"vit_motorcycle_lcd", 0x11C55010, 3},
      {"vit_motorcycle_lcd_horizontal", 0x11C72010, 3},
      {"vit_motorcycle_tft", 0x11C85010, 2},
      {"vit_schutzen", 0x11C9A010, 3},
      {"vit_trucks_set_1", 0x11CA6010, 2},
      {"vit_trucks_set_2", 0x11CA7010, 2},
      {"vit_tulip", 0x11CA8010, 3},
  };
  return table;
}

const std::vector<std::pair<std::string, u64>>& Movies() {
  static const std::vector<std::pair<std::string, u64>> table = [] {
    std::vector<std::pair<std::string, u64>> list = {
        {"hud", 0x11786000},
        {"minimap", 0xB8AB000},
        {"blip", 0x11AED000},
        {"generic_movie", 0x1176F000},
        {"input_icons", 0x117D7000},
        {"phone", 0xB8AD000},
        {"map_scripted_movie", 0x117DA000},
        {"credits", 0x11B10000},
        {"controller_test", 0xB8A6000},
        {"decoration_text", 0xB8A9040},
        {"drone_overlay", 0xB8AA000},
        {"square", 0xA3FD000},
        {"loading_screen_spinner", 0x11755000},
        {"analog_instruments", 0x11CB2000},
        {"default_instruments", 0x11CB4000},
        {"generic_instruments", 0x11CB7000},
        {"gfxfontlib_efigs", 0xADF3000},
        {"gfxfontlib_jefigs", 0xB2F2000},
        {"gfxfontlib_japanese", 0xAE83000},
        {"gfxfontlib_korean", 0xB761000},
        {"gfxfontlib_chinese_simplified", 0xA3FF000},
        {"gfxfontlib_chinese_traditional", 0xA983000},
        {"vit_aircraft_set_1", 0x11CBC000},
        {"vit_aircraft_set_2", 0x11CBE000},
        {"vit_aircraft_set_3", 0x11CC0000},
        {"vit_aircraft_set_4", 0x11CC2000},
        {"vit_boat_generic_instruments", 0x11CC4000},
        {"vit_buzzard", 0x11CC6000},
        {"vit_decades_30s", 0x11CC8000},
        {"vit_decades_50s", 0x11CCA000},
        {"vit_decades_60s", 0x11CCD000},
        {"vit_decades_70s", 0x11CD0000},
        {"vit_decades_90s_10s_set_1", 0x11CD3000},
        {"vit_decades_90s_10s_set_2", 0x11CD4000},
        {"vit_ganado", 0x11CD5000},
        {"vit_high_end_cars_set_1", 0x11CD7000},
        {"vit_high_end_cars_set_2", 0x11CDA000},
        {"vit_high_end_cars_set_3", 0x11CDC000},
        {"vit_high_end_cars_set_4", 0x11CE0000},
        {"vit_high_end_cars_set_5", 0x11CE4000},
        {"vit_high_end_cars_set_6", 0x11CE6000},
        {"vit_montagne", 0x11CEE000},
        {"vit_motorcycle_digital_analog", 0x11CF1000},
        {"vit_motorcycle_lcd", 0x11CF2000},
        {"vit_motorcycle_lcd_horizontal", 0x11CF9000},
        {"vit_motorcycle_tft", 0x11D02000},
        {"vit_schutzen", 0x11D06000},
        {"vit_trucks_set_1", 0x11D09000},
        {"vit_trucks_set_2", 0x11D0B000},
        {"vit_tulip", 0x11D0E000},
    };
    const u64 loading[37] = {
        0x116E5000, 0x116ED000, 0x116EF000, 0x116F3000, 0x116F5000, 0x116F9000,
        0x116FB000, 0x116FF000, 0x11701000, 0x11704000, 0x11708000, 0x1170B000,
        0x1170D000, 0x1170F000, 0x11713000, 0x11715000, 0x11717000, 0x11719000,
        0x1171C000, 0x1171F000, 0x11721000, 0x11725000, 0x11727000, 0x1172B000,
        0x11734000, 0x11738000, 0x1173A000, 0x1173C000, 0x1173E000, 0x11742000,
        0x11744000, 0x11746000, 0x11748000, 0x1174A000, 0x1174C000, 0x1174F000,
        0x11753000};
    for (int i = 0; i < 37; ++i)
      list.emplace_back(Format("loading_screen_%02d", i), loading[i]);
    return list;
  }();
  return table;
}

}  // namespace gfx
}  // namespace rage9re

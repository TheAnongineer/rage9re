// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/rage/abc.h"

#include <cmath>

namespace rage9re {
namespace abc {

namespace {

class Reader {
 public:
  explicit Reader(const std::vector<u8>& data) : data(data) {}
  bool done() const { return at >= data.size(); }
  size_t tell() const { return at; }
  u8 u8_() {
    need(1);
    return data[at++];
  }
  u16 u16_() {
    need(2);
    u16 v = Load<u16>(data.data() + at);
    at += 2;
    return v;
  }
  double d64() {
    need(8);
    double v = Load<double>(data.data() + at);
    at += 8;
    return v;
  }
  // Variable-length unsigned (up to 5 bytes, 7 bits each).
  u32 u30() {
    u32 value = 0;
    for (int shift = 0; shift < 35; shift += 7) {
      u8 b = u8_();
      value |= u32(b & 0x7F) << shift;
      if (!(b & 0x80)) break;
    }
    return value;
  }
  int32_t s32() { return int32_t(u30()); }
  std::string utf8(u32 length) {
    need(length);
    std::string s(reinterpret_cast<const char*>(data.data() + at), length);
    at += length;
    return s;
  }
  std::vector<u8> bytes(u32 length) {
    need(length);
    std::vector<u8> v(data.begin() + at, data.begin() + at + length);
    at += length;
    return v;
  }

 private:
  void need(size_t n) {
    if (at + n > data.size())
      throw Error(Format("ABC data ends early (at 0x%zX).", at));
  }
  const std::vector<u8>& data;
  size_t at = 0;
};

std::vector<Trait> ReadTraits(Reader& r) {
  std::vector<Trait> traits(r.u30());
  for (Trait& t : traits) {
    t.name = r.u30();
    u8 kind = r.u8_();
    t.kind = kind & 0x0F;
    t.attributes = kind >> 4;
    switch (t.kind) {
      case Slot:
      case Const:
        t.slotId = r.u30();
        t.typeName = r.u30();
        t.valueIndex = r.u30();
        if (t.valueIndex) t.valueKind = r.u8_();
        break;
      case MethodTrait:
      case Getter:
      case Setter:
        t.dispId = r.u30();
        t.method = r.u30();
        break;
      case ClassTrait:
        t.slotId = r.u30();
        t.classIndex = r.u30();
        break;
      case FunctionTrait:
        t.slotId = r.u30();
        t.function = r.u30();
        break;
      default:
        throw Error(Format("ABC trait kind %u is unknown.", t.kind));
    }
    if (t.attributes & 0x4) {
      t.metadata.resize(r.u30());
      for (u32& m : t.metadata) m = r.u30();
    }
  }
  return traits;
}

// Operand formats: m multiname, u u30, s s24 branch, b u8, S string, I int, U
// uint, D double, M method, C class, a argument count, N namespace; L
// lookupswitch and G debug are special.
struct OpInfo {
  const char* name;
  const char* operands;
};

const OpInfo* Op(u8 code) {
  static OpInfo table[256];
  static bool ready = false;
  if (!ready) {
    auto set = [](u8 c, const char* n, const char* o) { table[c] = {n, o}; };
    set(0x01, "bkpt", "");
    set(0x02, "nop", "");
    set(0x03, "throw", "");
    set(0x04, "getsuper", "m");
    set(0x05, "setsuper", "m");
    set(0x06, "dxns", "S");
    set(0x07, "dxnslate", "");
    set(0x08, "kill", "u");
    set(0x09, "label", "");
    set(0x0C, "ifnlt", "s");
    set(0x0D, "ifnle", "s");
    set(0x0E, "ifngt", "s");
    set(0x0F, "ifnge", "s");
    set(0x10, "jump", "s");
    set(0x11, "iftrue", "s");
    set(0x12, "iffalse", "s");
    set(0x13, "ifeq", "s");
    set(0x14, "ifne", "s");
    set(0x15, "iflt", "s");
    set(0x16, "ifle", "s");
    set(0x17, "ifgt", "s");
    set(0x18, "ifge", "s");
    set(0x19, "ifstricteq", "s");
    set(0x1A, "ifstrictne", "s");
    set(0x1B, "lookupswitch", "L");
    set(0x1C, "pushwith", "");
    set(0x1D, "popscope", "");
    set(0x1E, "nextname", "");
    set(0x1F, "hasnext", "");
    set(0x20, "pushnull", "");
    set(0x21, "pushundefined", "");
    set(0x23, "nextvalue", "");
    set(0x24, "pushbyte", "b");
    set(0x25, "pushshort", "u");
    set(0x26, "pushtrue", "");
    set(0x27, "pushfalse", "");
    set(0x28, "pushnan", "");
    set(0x29, "pop", "");
    set(0x2A, "dup", "");
    set(0x2B, "swap", "");
    set(0x2C, "pushstring", "S");
    set(0x2D, "pushint", "I");
    set(0x2E, "pushuint", "U");
    set(0x2F, "pushdouble", "D");
    set(0x30, "pushscope", "");
    set(0x31, "pushnamespace", "N");
    set(0x32, "hasnext2", "uu");
    set(0x35, "li8", "");
    set(0x36, "li16", "");
    set(0x37, "li32", "");
    set(0x38, "lf32", "");
    set(0x39, "lf64", "");
    set(0x3A, "si8", "");
    set(0x3B, "si16", "");
    set(0x3C, "si32", "");
    set(0x3D, "sf32", "");
    set(0x3E, "sf64", "");
    set(0x40, "newfunction", "M");
    set(0x41, "call", "a");
    set(0x42, "construct", "a");
    set(0x43, "callmethod", "ua");
    set(0x44, "callstatic", "Ma");
    set(0x45, "callsuper", "ma");
    set(0x46, "callproperty", "ma");
    set(0x47, "returnvoid", "");
    set(0x48, "returnvalue", "");
    set(0x49, "constructsuper", "a");
    set(0x4A, "constructprop", "ma");
    set(0x4C, "callproplex", "ma");
    set(0x4E, "callsupervoid", "ma");
    set(0x4F, "callpropvoid", "ma");
    set(0x50, "sxi1", "");
    set(0x51, "sxi8", "");
    set(0x52, "sxi16", "");
    set(0x53, "applytype", "a");
    set(0x55, "newobject", "a");
    set(0x56, "newarray", "a");
    set(0x57, "newactivation", "");
    set(0x58, "newclass", "C");
    set(0x59, "getdescendants", "m");
    set(0x5A, "newcatch", "u");
    set(0x5D, "findpropstrict", "m");
    set(0x5E, "findproperty", "m");
    set(0x5F, "finddef", "m");
    set(0x60, "getlex", "m");
    set(0x61, "setproperty", "m");
    set(0x62, "getlocal", "u");
    set(0x63, "setlocal", "u");
    set(0x64, "getglobalscope", "");
    set(0x65, "getscopeobject", "b");
    set(0x66, "getproperty", "m");
    set(0x67, "getouterscope", "u");
    set(0x68, "initproperty", "m");
    set(0x6A, "deleteproperty", "m");
    set(0x6C, "getslot", "u");
    set(0x6D, "setslot", "u");
    set(0x6E, "getglobalslot", "u");
    set(0x6F, "setglobalslot", "u");
    set(0x70, "convert_s", "");
    set(0x71, "esc_xelem", "");
    set(0x72, "esc_xattr", "");
    set(0x73, "convert_i", "");
    set(0x74, "convert_u", "");
    set(0x75, "convert_d", "");
    set(0x76, "convert_b", "");
    set(0x77, "convert_o", "");
    set(0x78, "checkfilter", "");
    set(0x80, "coerce", "m");
    set(0x81, "coerce_b", "");
    set(0x82, "coerce_a", "");
    set(0x83, "coerce_i", "");
    set(0x84, "coerce_d", "");
    set(0x85, "coerce_s", "");
    set(0x86, "astype", "m");
    set(0x87, "astypelate", "");
    set(0x88, "coerce_u", "");
    set(0x89, "coerce_o", "");
    set(0x90, "negate", "");
    set(0x91, "increment", "");
    set(0x92, "inclocal", "u");
    set(0x93, "decrement", "");
    set(0x94, "declocal", "u");
    set(0x95, "typeof", "");
    set(0x96, "not", "");
    set(0x97, "bitnot", "");
    set(0xA0, "add", "");
    set(0xA1, "subtract", "");
    set(0xA2, "multiply", "");
    set(0xA3, "divide", "");
    set(0xA4, "modulo", "");
    set(0xA5, "lshift", "");
    set(0xA6, "rshift", "");
    set(0xA7, "urshift", "");
    set(0xA8, "bitand", "");
    set(0xA9, "bitor", "");
    set(0xAA, "bitxor", "");
    set(0xAB, "equals", "");
    set(0xAC, "strictequals", "");
    set(0xAD, "lessthan", "");
    set(0xAE, "lessequals", "");
    set(0xAF, "greaterthan", "");
    set(0xB0, "greaterequals", "");
    set(0xB1, "instanceof", "");
    set(0xB2, "istype", "m");
    set(0xB3, "istypelate", "");
    set(0xB4, "in", "");
    set(0xC0, "increment_i", "");
    set(0xC1, "decrement_i", "");
    set(0xC2, "inclocal_i", "u");
    set(0xC3, "declocal_i", "u");
    set(0xC4, "negate_i", "");
    set(0xC5, "add_i", "");
    set(0xC6, "subtract_i", "");
    set(0xC7, "multiply_i", "");
    set(0xD0, "getlocal0", "");
    set(0xD1, "getlocal1", "");
    set(0xD2, "getlocal2", "");
    set(0xD3, "getlocal3", "");
    set(0xD4, "setlocal0", "");
    set(0xD5, "setlocal1", "");
    set(0xD6, "setlocal2", "");
    set(0xD7, "setlocal3", "");
    set(0xEF, "debug", "G");
    set(0xF0, "debugline", "u");
    set(0xF1, "debugfile", "S");
    set(0xF2, "bkptline", "u");
    set(0xF3, "timestamp", "");
    ready = true;
  }
  return table[code].name ? &table[code] : nullptr;
}

std::string Quote(const std::string& s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    if (c == '\n')
      out += "\\n";
    else
      out += c;
  }
  return out + "\"";
}

}  // namespace

File File::Parse(const std::vector<u8>& data) {
  File f;
  Reader r(data);
  f.minor = r.u16_();
  f.major = r.u16_();
  u32 n = r.u30();
  f.ints.assign(1, 0);
  for (u32 i = 1; i < n; ++i) f.ints.push_back(r.s32());
  n = r.u30();
  f.uints.assign(1, 0);
  for (u32 i = 1; i < n; ++i) f.uints.push_back(r.u30());
  n = r.u30();
  f.doubles.assign(1, std::nan(""));
  for (u32 i = 1; i < n; ++i) f.doubles.push_back(r.d64());
  n = r.u30();
  f.strings.assign(1, std::string());
  for (u32 i = 1; i < n; ++i) f.strings.push_back(r.utf8(r.u30()));
  n = r.u30();
  f.namespaces.assign(1, Namespace());
  for (u32 i = 1; i < n; ++i) {
    Namespace ns;
    ns.kind = r.u8_();
    ns.name = r.u30();
    f.namespaces.push_back(ns);
  }
  n = r.u30();
  f.nsSets.assign(1, {});
  for (u32 i = 1; i < n; ++i) {
    std::vector<u32> set(r.u30());
    for (u32& s : set) s = r.u30();
    f.nsSets.push_back(set);
  }
  n = r.u30();
  f.multinames.assign(1, Multiname());
  for (u32 i = 1; i < n; ++i) {
    Multiname m;
    m.kind = r.u8_();
    switch (m.kind) {
      case 0x07:
      case 0x0D:
        m.ns = r.u30();
        m.name = r.u30();
        break;
      case 0x0F:
      case 0x10:
        m.name = r.u30();
        break;
      case 0x11:
      case 0x12:
        break;
      case 0x09:
      case 0x0E:
        m.name = r.u30();
        m.nsSet = r.u30();
        break;
      case 0x1B:
      case 0x1C:
        m.nsSet = r.u30();
        break;
      case 0x1D:
        m.qname = r.u30();
        m.params.resize(r.u30());
        for (u32& p : m.params) p = r.u30();
        break;
      default:
        throw Error(Format("ABC multiname kind 0x%02X is unknown.", m.kind));
    }
    f.multinames.push_back(m);
  }
  f.methods.resize(r.u30());
  for (Method& m : f.methods) {
    u32 params = r.u30();
    m.returnType = r.u30();
    m.paramTypes.resize(params);
    for (u32& p : m.paramTypes) p = r.u30();
    m.name = r.u30();
    m.flags = r.u8_();
    if (m.flags & 0x08) {
      m.optional.resize(r.u30());
      for (auto& o : m.optional) {
        o.first = r.u30();
        o.second = r.u8_();
      }
    }
    if (m.flags & 0x80) {
      m.paramNames.resize(params);
      for (u32& p : m.paramNames) p = r.u30();
    }
  }
  n = r.u30();  // metadata: name, then item_count keys and item_count values
  for (u32 i = 0; i < n; ++i) {
    r.u30();
    u32 items = r.u30();
    for (u32 k = 0; k < items * 2; ++k) r.u30();
  }
  n = r.u30();
  f.instances.resize(n);
  for (Instance& c : f.instances) {
    c.name = r.u30();
    c.superName = r.u30();
    c.flags = r.u8_();
    if (c.flags & 0x08) c.protectedNs = r.u30();
    c.interfaces.resize(r.u30());
    for (u32& x : c.interfaces) x = r.u30();
    c.iinit = r.u30();
    c.traits = ReadTraits(r);
  }
  f.classes.resize(n);
  for (ClassInfo& c : f.classes) {
    c.cinit = r.u30();
    c.traits = ReadTraits(r);
  }
  f.scripts.resize(r.u30());
  for (Script& s : f.scripts) {
    s.init = r.u30();
    s.traits = ReadTraits(r);
  }
  f.bodies.resize(r.u30());
  for (size_t i = 0; i < f.bodies.size(); ++i) {
    Body& b = f.bodies[i];
    b.method = r.u30();
    b.maxStack = r.u30();
    b.localCount = r.u30();
    b.initScopeDepth = r.u30();
    b.maxScopeDepth = r.u30();
    b.code = r.bytes(r.u30());
    b.exceptions.resize(r.u30());
    for (ExceptionInfo& e : b.exceptions) {
      e.from = r.u30();
      e.to = r.u30();
      e.target = r.u30();
      e.type = r.u30();
      e.varName = r.u30();
    }
    b.traits = ReadTraits(r);
    if (b.method < f.methods.size()) f.methods[b.method].body = int(i);
  }
  return f;
}

std::string File::string(u32 index) const {
  return index < strings.size() ? strings[index] : Format("<string %u>", index);
}

std::string File::namespaceName(u32 index) const {
  return index && index < namespaces.size() ? string(namespaces[index].name)
                                            : std::string();
}

std::string File::localName(u32 index) const {
  if (index == 0) return "*";
  if (index >= multinames.size()) return Format("<multiname %u>", index);
  const Multiname& m = multinames[index];
  if (m.kind == 0x1D) {
    std::string out = localName(m.qname) + ".<";
    for (size_t i = 0; i < m.params.size(); ++i)
      out += (i ? "," : "") + name(m.params[i]);
    return out + ">";
  }
  if (m.kind == 0x11 || m.kind == 0x12 || m.kind == 0x1B || m.kind == 0x1C)
    return "[runtime]";
  return string(m.name);
}

std::string File::name(u32 index) const {
  if (index == 0 || index >= multinames.size()) return localName(index);
  const Multiname& m = multinames[index];
  if (m.kind == 0x07 || m.kind == 0x0D) {
    std::string ns = namespaceName(m.ns);
    return ns.empty() ? string(m.name) : ns + "::" + string(m.name);
  }
  return localName(index);
}

std::string File::constant(u8 kind, u32 index) const {
  switch (kind) {
    case 0x00:
      return "undefined";
    case 0x01:
      return Quote(string(index));
    case 0x03:
      return index < ints.size() ? Format("%d", ints[index]) : "?";
    case 0x04:
      return index < uints.size() ? Format("%u", uints[index]) : "?";
    case 0x06:
      return index < doubles.size() ? Format("%.17g", doubles[index]) : "?";
    case 0x0A:
      return "false";
    case 0x0B:
      return "true";
    case 0x0C:
      return "null";
    case 0x08:
    case 0x16:
    case 0x17:
    case 0x18:
    case 0x19:
    case 0x1A:
    case 0x05:
      return "namespace " + namespaceName(index);
    default:
      return Format("<constant kind 0x%02X>", kind);
  }
}

bool File::number(u8 kind, u32 index, double& out) const {
  if (kind == 0x03 && index < ints.size())
    out = ints[index];
  else if (kind == 0x04 && index < uints.size())
    out = uints[index];
  else if (kind == 0x06 && index < doubles.size())
    out = doubles[index];
  else
    return false;
  return true;
}

int File::findClass(const std::string& wanted) const {
  std::string normalized = wanted;
  size_t dot = normalized.rfind('.');
  if (normalized.find("::") == std::string::npos && dot != std::string::npos)
    normalized = normalized.substr(0, dot) + "::" + normalized.substr(dot + 1);
  for (size_t i = 0; i < instances.size(); ++i)
    if (name(instances[i].name) == normalized) return int(i);
  for (size_t i = 0; i < instances.size(); ++i)
    if (localName(instances[i].name) == wanted) return int(i);
  return -1;
}

const Trait* File::trait(const std::vector<Trait>& traits,
                         const std::string& wanted) const {
  for (const Trait& t : traits)
    if (localName(t.name) == wanted) return &t;
  return nullptr;
}

std::string File::disassemble(const Body& body) const {
  std::string out;
  const std::vector<u8>& code = body.code;
  Reader r(code);
  auto s24 = [&]() {
    u32 v = r.u8_() | u32(r.u8_()) << 8 | u32(r.u8_()) << 16;
    return int32_t(v << 8) >> 8;
  };
  while (!r.done()) {
    size_t at = r.tell();
    u8 opcode = r.u8_();
    const OpInfo* op = Op(opcode);
    if (!op) {
      out += Format("  %04zX  <opcode 0x%02X>\n", at, opcode);
      break;
    }
    std::string line = Format("  %04zX  %-16s", at, op->name);
    for (const char* k = op->operands; *k; ++k) {
      switch (*k) {
        case 'm':
          line += " " + name(r.u30());
          break;
        case 'u':
          line += Format(" %u", r.u30());
          break;
        case 'a':
          line += Format(" (%u args)", r.u30());
          break;
        case 'b':
          line += Format(" %d", int(int8_t(r.u8_())));
          break;
        case 'S':
          line += " " + Quote(string(r.u30()));
          break;
        case 'I': {
          u32 i = r.u30();
          line += " " +
                  (i < ints.size() ? Format("%d", ints[i]) : std::string("?"));
          break;
        }
        case 'U': {
          u32 i = r.u30();
          line += " " + (i < uints.size() ? Format("%u", uints[i])
                                          : std::string("?"));
          break;
        }
        case 'D': {
          u32 i = r.u30();
          line += " " + (i < doubles.size() ? Format("%g", doubles[i])
                                            : std::string("?"));
          break;
        }
        case 'M':
          line += Format(" method %u", r.u30());
          break;
        case 'C':
          line += Format(" class %u", r.u30());
          break;
        case 'N':
          line += " " + namespaceName(r.u30());
          break;
        case 's': {
          int32_t off = s24();
          line += Format(" -> %04zX", size_t(int64_t(r.tell()) + off));
          break;
        }
        case 'L': {
          int32_t base = int32_t(at);
          int32_t def = s24();
          u32 cases = r.u30();
          line += Format(" default %04X", base + def);
          for (u32 c = 0; c <= cases; ++c)
            line += Format(" %04X", base + s24());
          break;
        }
        case 'G': {
          r.u8_();
          u32 nameIndex = r.u30();
          r.u8_();
          r.u30();
          line += " " + string(nameIndex);
          break;
        }
      }
    }
    out += line + "\n";
  }
  return out;
}

std::string File::describeClass(int index) const {
  if (index < 0 || size_t(index) >= instances.size()) return "no such class\n";
  const Instance& in = instances[size_t(index)];
  const ClassInfo& cl = classes[size_t(index)];
  static const char* kinds[] = {"var",   "method",   "get",  "set",
                                "class", "function", "const"};
  std::string out =
      "class " + name(in.name) + " extends " + name(in.superName) + "\n";
  auto traits = [&](const std::vector<Trait>& list, const char* prefix) {
    for (const Trait& t : list) {
      std::string line =
          Format("  %s%s %s", prefix, t.kind < 7 ? kinds[t.kind] : "?",
                 name(t.name).c_str());
      if (t.kind == Slot || t.kind == Const) {
        line += " : " + name(t.typeName);
        if (t.valueIndex) line += " = " + constant(t.valueKind, t.valueIndex);
      } else if (t.kind == MethodTrait || t.kind == Getter ||
                 t.kind == Setter) {
        line += Format(" (method %u)", t.method);
      }
      out += line + "\n";
    }
  };
  traits(cl.traits, "static ");
  traits(in.traits, "");
  auto method = [&](const char* label, u32 m) {
    if (m >= methods.size() || methods[m].body < 0) return;
    out += Format("%s (method %u):\n", label, m) +
           disassemble(bodies[size_t(methods[m].body)]);
  };
  method("static initialiser", cl.cinit);
  method("constructor", in.iinit);
  for (const Trait& t : in.traits)
    if (t.kind == MethodTrait || t.kind == Getter || t.kind == Setter)
      method((std::string(kinds[t.kind]) + " " + localName(t.name)).c_str(),
             t.method);
  for (const Trait& t : cl.traits)
    if (t.kind == MethodTrait || t.kind == Getter || t.kind == Setter)
      method(("static " + std::string(kinds[t.kind]) + " " + localName(t.name))
                 .c_str(),
             t.method);
  return out;
}

}  // namespace abc
}  // namespace rage9re

// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/scaleform/avm2.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <functional>

namespace rage9re {
namespace avm2 {

using NativeCall =
    std::function<Value(Vm&, const Value&, const std::vector<Value>&)>;

// A class object is also an Object: its properties hold the static traits and
// accessors.
struct Class : Object {
  const abc::File* file = nullptr;
  int index = -1;
  std::shared_ptr<Class> base;
  std::vector<std::shared_ptr<Class>> interfaces;
  bool native = false;
  bool initialized = false, initializing = false;
  int cinit = -1, iinit = -1;
  std::vector<std::shared_ptr<Object>> closureScope;
  Class() { kind = ObjectKind::ClassKind; }
};

// A function is an Object so it can be stored, closed over and passed as a
// frame script.
struct Function : Object {
  const abc::File* file = nullptr;
  int method = -1;
  std::shared_ptr<Class> owner;
  std::vector<std::shared_ptr<Object>> closureScope;
  NativeCall native;
  std::string debugName;
  Function() { kind = ObjectKind::FunctionKind; }
};

namespace {

constexpr size_t kMaxSteps = 2000000;
constexpr int kMaxDepth = 64;
constexpr size_t kMaxFailures = 100;
constexpr size_t kMaxTraces = 200;

struct VmError : Error {
  explicit VmError(const std::string& message) : Error(message) {}
};

std::string LocalName(const std::string& qualified) {
  size_t at = qualified.rfind("::");
  return at == std::string::npos ? qualified : qualified.substr(at + 2);
}

bool IsNumeric(const Value& v) {
  return v.kind == ValueKind::Integer || v.kind == ValueKind::Uint ||
         v.kind == ValueKind::Number;
}

std::string ToStringValue(const Value& v);

double ParseNumber(const std::string& text) {
  if (text.empty()) return 0;
  const char* begin = text.c_str();
  char* end = nullptr;
  double value = std::strtod(begin, &end);
  if (end == begin) {
    bool onlySpace = true;
    for (char c : text)
      if (!std::isspace(static_cast<unsigned char>(c))) onlySpace = false;
    return onlySpace ? 0 : std::nan("");
  }
  while (*end && std::isspace(static_cast<unsigned char>(*end))) ++end;
  return *end ? std::nan("") : value;
}

double ToNumber(const Value& v) {
  switch (v.kind) {
    case ValueKind::Undefined:
      return std::nan("");
    case ValueKind::Null:
      return 0;
    case ValueKind::Boolean:
      return v.boolean ? 1 : 0;
    case ValueKind::Integer:
      return double(v.integer);
    case ValueKind::Uint:
      return double(v.uinteger);
    case ValueKind::Number:
      return v.number;
    case ValueKind::String:
      return ParseNumber(v.string);
    case ValueKind::Object:
      return std::nan("");
  }
  return std::nan("");
}

int32_t ToInt32(const Value& v) {
  double d = ToNumber(v);
  if (!std::isfinite(d)) return 0;
  double m = std::fmod(d, 4294967296.0);
  if (m < 0) m += 4294967296.0;
  if (m >= 4294967296.0) m -= 4294967296.0;
  return int32_t(uint32_t(m));
}

uint32_t ToUint32(const Value& v) {
  double d = ToNumber(v);
  if (!std::isfinite(d)) return 0;
  double m = std::fmod(d, 4294967296.0);
  if (m < 0) m += 4294967296.0;
  if (m >= 4294967296.0) m -= 4294967296.0;
  return uint32_t(m);
}

bool ToBoolean(const Value& v) {
  switch (v.kind) {
    case ValueKind::Undefined:
    case ValueKind::Null:
      return false;
    case ValueKind::Boolean:
      return v.boolean;
    case ValueKind::Integer:
      return v.integer != 0;
    case ValueKind::Uint:
      return v.uinteger != 0;
    case ValueKind::Number:
      return v.number != 0 && !std::isnan(v.number);
    case ValueKind::String:
      return !v.string.empty();
    case ValueKind::Object:
      return true;
  }
  return false;
}

std::string ToStringValue(const Value& v) {
  switch (v.kind) {
    case ValueKind::Undefined:
      return "undefined";
    case ValueKind::Null:
      return "null";
    case ValueKind::Boolean:
      return v.boolean ? "true" : "false";
    case ValueKind::Integer:
      return Format("%d", v.integer);
    case ValueKind::Uint:
      return Format("%u", v.uinteger);
    case ValueKind::Number:
      if (std::isnan(v.number)) return "NaN";
      if (std::isinf(v.number)) return v.number < 0 ? "-Infinity" : "Infinity";
      return Format("%.15g", v.number);
    case ValueKind::String:
      return v.string;
    case ValueKind::Object:
      if (!v.object) return "null";
      return v.object->name.empty() ? "[object Object]"
                                    : "[object " + v.object->name + "]";
  }
  return "undefined";
}

bool StrictEquals(const Value& a, const Value& b) {
  if (IsNumeric(a) && IsNumeric(b)) {
    double x = ToNumber(a), y = ToNumber(b);
    return x == y;
  }
  if (a.kind != b.kind) return false;
  switch (a.kind) {
    case ValueKind::Undefined:
    case ValueKind::Null:
      return true;
    case ValueKind::Boolean:
      return a.boolean == b.boolean;
    case ValueKind::String:
      return a.string == b.string;
    case ValueKind::Object:
      return a.object == b.object;
    default:
      return false;
  }
}

bool LooseEquals(const Value& a, const Value& b) {
  bool an = a.isNull() || a.isUndefined(), bn = b.isNull() || b.isUndefined();
  if (an || bn) return an && bn;
  if (a.kind == b.kind) {
    if (a.kind == ValueKind::String) return a.string == b.string;
    if (a.kind == ValueKind::Boolean) return a.boolean == b.boolean;
    if (a.kind == ValueKind::Object) return a.object == b.object;
    return ToNumber(a) == ToNumber(b);
  }
  if (a.kind == ValueKind::Object && b.kind == ValueKind::Object)
    return a.object == b.object;
  if (a.kind == ValueKind::Object || b.kind == ValueKind::Object) return false;
  if (IsNumeric(a) || IsNumeric(b)) return ToNumber(a) == ToNumber(b);
  return ToStringValue(a) == ToStringValue(b);
}

bool Inherits(const std::shared_ptr<Class>& cls, const char* qualified) {
  for (auto c = cls; c; c = c->base)
    if (c->native && c->name == qualified) return true;
  return false;
}

std::shared_ptr<Class> AsClass(const Value& value) {
  if (value.isObject() && value.object->kind == ObjectKind::ClassKind)
    return std::static_pointer_cast<Class>(value.object);
  return nullptr;
}

std::shared_ptr<Function> AsFunction(const Value& value) {
  if (value.isObject() && value.object->kind == ObjectKind::FunctionKind)
    return std::static_pointer_cast<Function>(value.object);
  return nullptr;
}

const char* KindName(ObjectKind kind) {
  switch (kind) {
    case ObjectKind::Plain:
      return "object";
    case ObjectKind::Array:
      return "array";
    case ObjectKind::ClassKind:
      return "class";
    case ObjectKind::FunctionKind:
      return "function";
    case ObjectKind::Display:
      return "display";
    case ObjectKind::Rectangle:
      return "rectangle";
  }
  return "object";
}

std::vector<Value> PopArguments(std::vector<Value>& stack, size_t count) {
  std::vector<Value> args(count);
  for (size_t i = 0; i < count; ++i) {
    args[count - 1 - i] = stack.back();
    stack.pop_back();
  }
  return args;
}

const char* OpLabel(u8 op) {
  switch (op) {
    case 0x01:
      return "bkpt";
    case 0x02:
      return "nop";
    case 0x03:
      return "throw";
    case 0x06:
      return "dxns";
    case 0x07:
      return "dxnslate";
    case 0x08:
      return "kill";
    case 0x09:
      return "label";
    case 0x0C:
      return "ifnlt";
    case 0x0D:
      return "ifnle";
    case 0x0E:
      return "ifngt";
    case 0x0F:
      return "ifnge";
    case 0x10:
      return "jump";
    case 0x11:
      return "iftrue";
    case 0x12:
      return "iffalse";
    case 0x13:
      return "ifeq";
    case 0x14:
      return "ifne";
    case 0x15:
      return "iflt";
    case 0x16:
      return "ifle";
    case 0x17:
      return "ifgt";
    case 0x18:
      return "ifge";
    case 0x19:
      return "ifstricteq";
    case 0x1A:
      return "ifstrictne";
    case 0x1B:
      return "lookupswitch";
    case 0x1D:
      return "popscope";
    case 0x20:
      return "pushnull";
    case 0x21:
      return "pushundefined";
    case 0x24:
      return "pushbyte";
    case 0x25:
      return "pushshort";
    case 0x26:
      return "pushtrue";
    case 0x27:
      return "pushfalse";
    case 0x28:
      return "pushnan";
    case 0x29:
      return "pop";
    case 0x2A:
      return "dup";
    case 0x2B:
      return "swap";
    case 0x2C:
      return "pushstring";
    case 0x2D:
      return "pushint";
    case 0x2E:
      return "pushuint";
    case 0x2F:
      return "pushdouble";
    case 0x30:
      return "pushscope";
    case 0x31:
      return "pushnamespace";
    case 0x32:
      return "hasnext2";
    case 0x40:
      return "newfunction";
    case 0x41:
      return "call";
    case 0x42:
      return "construct";
    case 0x46:
      return "callproperty";
    case 0x47:
      return "returnvoid";
    case 0x48:
      return "returnvalue";
    case 0x49:
      return "constructsuper";
    case 0x4A:
      return "constructprop";
    case 0x4F:
      return "callpropvoid";
    case 0x50:
      return "sxi1";
    case 0x51:
      return "sxi8";
    case 0x52:
      return "sxi16";
    case 0x55:
      return "newobject";
    case 0x56:
      return "newarray";
    case 0x57:
      return "newactivation";
    case 0x58:
      return "newclass";
    case 0x5D:
      return "findpropstrict";
    case 0x5E:
      return "findproperty";
    case 0x5F:
      return "finddef";
    case 0x60:
      return "getlex";
    case 0x61:
      return "setproperty";
    case 0x62:
      return "getlocal";
    case 0x63:
      return "setlocal";
    case 0x64:
      return "getglobalscope";
    case 0x65:
      return "getscopeobject";
    case 0x66:
      return "getproperty";
    case 0x67:
      return "getouterscope";
    case 0x68:
      return "initproperty";
    case 0x6A:
      return "deleteproperty";
    case 0x6C:
      return "getslot";
    case 0x6D:
      return "setslot";
    case 0x70:
      return "convert_s";
    case 0x71:
      return "esc_xelem";
    case 0x72:
      return "esc_xattr";
    case 0x73:
      return "convert_i";
    case 0x74:
      return "convert_u";
    case 0x75:
      return "convert_d";
    case 0x76:
      return "convert_b";
    case 0x77:
      return "convert_o";
    case 0x80:
      return "coerce";
    case 0x81:
      return "coerce_b";
    case 0x82:
      return "coerce_a";
    case 0x83:
      return "coerce_i";
    case 0x84:
      return "coerce_d";
    case 0x85:
      return "coerce_s";
    case 0x86:
      return "astype";
    case 0x87:
      return "astypelate";
    case 0x88:
      return "coerce_u";
    case 0x89:
      return "coerce_o";
    case 0x90:
      return "negate";
    case 0x91:
      return "increment";
    case 0x92:
      return "inclocal";
    case 0x93:
      return "decrement";
    case 0x94:
      return "declocal";
    case 0x95:
      return "typeof";
    case 0x96:
      return "not";
    case 0x97:
      return "bitnot";
    case 0xA0:
      return "add";
    case 0xA1:
      return "subtract";
    case 0xA2:
      return "multiply";
    case 0xA3:
      return "divide";
    case 0xA4:
      return "modulo";
    case 0xA5:
      return "lshift";
    case 0xA6:
      return "rshift";
    case 0xA7:
      return "urshift";
    case 0xA8:
      return "bitand";
    case 0xA9:
      return "bitor";
    case 0xAA:
      return "bitxor";
    case 0xAB:
      return "equals";
    case 0xAC:
      return "strictequals";
    case 0xAD:
      return "lessthan";
    case 0xAE:
      return "lessequals";
    case 0xAF:
      return "greaterthan";
    case 0xB0:
      return "greaterequals";
    case 0xB1:
      return "instanceof";
    case 0xB2:
      return "istype";
    case 0xB3:
      return "istypelate";
    case 0xB4:
      return "in";
    case 0xC0:
      return "increment_i";
    case 0xC1:
      return "decrement_i";
    case 0xC2:
      return "inclocal_i";
    case 0xC3:
      return "declocal_i";
    case 0xC4:
      return "negate_i";
    case 0xC5:
      return "add_i";
    case 0xC6:
      return "subtract_i";
    case 0xC7:
      return "multiply_i";
    case 0xD0:
      return "getlocal0";
    case 0xD1:
      return "getlocal1";
    case 0xD2:
      return "getlocal2";
    case 0xD3:
      return "getlocal3";
    case 0xD4:
      return "setlocal0";
    case 0xD5:
      return "setlocal1";
    case 0xD6:
      return "setlocal2";
    case 0xD7:
      return "setlocal3";
    case 0xEF:
      return "debug";
    case 0xF0:
      return "debugline";
    case 0xF1:
      return "debugfile";
    case 0xF2:
      return "bkptline";
    case 0xF3:
      return "timestamp";
    default:
      return nullptr;
  }
}

}  // namespace

struct Vm::Impl {
  Vm* self = nullptr;
  const abc::File& file;
  std::shared_ptr<Object> global;
  std::map<std::string, Value> qualified;
  std::vector<std::shared_ptr<Class>> classes;
  RunReport report;
  int depth = 0;
  size_t steps = 0;

  std::shared_ptr<Class> objectClass, classClass, functionClass;
  std::shared_ptr<Class> spriteClass, movieClipClass, rectangleClass,
      externalInterfaceClass;

  Impl(Vm* vm, const abc::File& f) : self(vm), file(f) {
    classes.resize(file.instances.size());
    global = std::make_shared<Object>();
    global->name = "global";
    Bootstrap();
    PreinstallScriptTraits();
  }

  void Trace(const std::string& text) {
    if (report.traces.size() < kMaxTraces) report.traces.push_back(text);
  }

  void Fail(const std::string& text) {
    if (report.failures.size() < kMaxFailures) report.failures.push_back(text);
  }

  // ---- linking ---------------------------------------------------------

  Value MakeNative(const std::string& name, NativeCall call) {
    auto function = std::make_shared<Function>();
    function->file = &file;
    function->native = std::move(call);
    function->debugName = name;
    function->name = name;
    return Value::Of(function);
  }

  std::shared_ptr<Class> NewNativeClass(const std::string& name,
                                        std::shared_ptr<Class> base,
                                        bool aliasLocal) {
    auto cls = std::make_shared<Class>();
    cls->file = &file;
    cls->name = name;
    cls->base = std::move(base);
    cls->native = true;
    cls->initialized = true;
    Value value = Value::Of(cls);
    qualified[name] = value;
    if (aliasLocal) global->properties[LocalName(name)] = value;
    return cls;
  }

  void Bootstrap() {
    objectClass = NewNativeClass("Object", nullptr, true);
    classClass = NewNativeClass("Class", objectClass, true);
    functionClass = NewNativeClass("Function", objectClass, true);
    auto eventDispatcher =
        NewNativeClass("flash.events::EventDispatcher", objectClass, true);
    auto displayObject =
        NewNativeClass("flash.display::DisplayObject", eventDispatcher, true);
    auto interactive =
        NewNativeClass("flash.display::InteractiveObject", displayObject, true);
    auto container = NewNativeClass("flash.display::DisplayObjectContainer",
                                    interactive, true);
    auto shape = NewNativeClass("flash.display::Shape", displayObject, true);
    auto loader = NewNativeClass("flash.display::Loader", container, true);
    auto vector = NewNativeClass("__AS3__.vec::Vector", objectClass, true);
    auto stringClass = NewNativeClass("String", objectClass, true);
    auto numberClass = NewNativeClass("Number", objectClass, true);
    auto intClass = NewNativeClass("int", objectClass, true);
    auto uintClass = NewNativeClass("uint", objectClass, true);
    auto booleanClass = NewNativeClass("Boolean", objectClass, true);
    (void)shape;
    (void)loader;
    (void)vector;
    (void)stringClass;
    (void)numberClass;
    (void)intClass;
    (void)uintClass;
    (void)booleanClass;
    spriteClass = NewNativeClass("flash.display::Sprite", container, true);
    movieClipClass =
        NewNativeClass("flash.display::MovieClip", spriteClass, true);
    rectangleClass = NewNativeClass("flash.geom::Rectangle", objectClass, true);
    externalInterfaceClass =
        NewNativeClass("flash.external::ExternalInterface", objectClass, false);

    externalInterfaceClass->properties["call"] =
        MakeNative("flash.external::ExternalInterface.call",
                   [this](Vm&, const Value&, const std::vector<Value>& args) {
                     std::string text = "external call(";
                     for (size_t i = 0; i < args.size(); ++i) {
                       if (i) text += ", ";
                       text += ToStringValue(args[i]);
                     }
                     Trace(text + ")");
                     return Value::Null();
                   });
    externalInterfaceClass->properties["addCallback"] = MakeNative(
        "flash.external::ExternalInterface.addCallback",
        [this](Vm&, const Value&, const std::vector<Value>& args) {
          Trace(Format("external addCallback(%s)",
                       args.empty() ? "" : ToStringValue(args[0]).c_str()));
          return Value::Boolean(true);
        });
  }

  Value ConstantValue(u8 kind, u32 index) {
    switch (kind) {
      case 0x00:
        return Value::Undefined();
      case 0x01:
        return Value::Str(file.string(index));
      case 0x03:
        return Value::Int(index < file.ints.size() ? file.ints[index] : 0);
      case 0x04:
        return Value::Uint(index < file.uints.size() ? file.uints[index] : 0);
      case 0x06:
        return Value::Number(index < file.doubles.size() ? file.doubles[index]
                                                         : std::nan(""));
      case 0x0A:
        return Value::Boolean(false);
      case 0x0B:
        return Value::Boolean(true);
      case 0x0C:
        return Value::Null();
      case 0x05:
      case 0x08:
      case 0x16:
      case 0x17:
      case 0x18:
      case 0x19:
      case 0x1A:
        return Value::Str(file.namespaceName(index));
      default:
        Fail(Format("constant kind 0x%02X is unsupported", kind));
        return Value::Undefined();
    }
  }

  Value DefaultValue(const abc::Trait& trait) {
    return trait.valueIndex ? ConstantValue(trait.valueKind, trait.valueIndex)
                            : Value::Undefined();
  }

  Value MakeAbcFunction(int method,
                        const std::vector<std::shared_ptr<Object>>& scope,
                        std::shared_ptr<Class> owner, const std::string& name) {
    auto function = std::make_shared<Function>();
    function->file = &file;
    function->method = method;
    function->owner = std::move(owner);
    function->closureScope = scope;
    function->debugName = name;
    function->name = name;
    return Value::Of(function);
  }

  void PreinstallScriptTraits() {
    for (const abc::Script& script : file.scripts) {
      for (const abc::Trait& trait : script.traits) {
        std::string local = file.localName(trait.name);
        std::string name = file.name(trait.name);
        Value value;
        switch (trait.kind) {
          case abc::MethodTrait:
          case abc::FunctionTrait:
          case abc::Getter:
          case abc::Setter:
            value = MakeAbcFunction(int(trait.method), {}, nullptr, name);
            break;
          case abc::ClassTrait:
            value = Value::Undefined();
            break;
          default:
            value = DefaultValue(trait);
            break;
        }
        global->properties[local] = value;
        qualified[name] = value;
      }
    }
  }

  std::shared_ptr<Class> LinkClass(
      u32 index, const Value& baseValue,
      const std::vector<std::shared_ptr<Object>>& scope) {
    if (index >= file.instances.size())
      throw VmError(Format("newclass index %u is out of range", index));
    if (classes[index]) return classes[index];
    auto cls = std::make_shared<Class>();
    cls->file = &file;
    cls->index = int(index);
    cls->name = file.name(file.instances[index].name);
    cls->base = AsClass(baseValue);
    if (!cls->base)
      throw VmError("newclass base for " + cls->name + " is not a class");
    cls->cinit = int(file.classes[index].cinit);
    cls->iinit = int(file.instances[index].iinit);
    cls->closureScope = scope;
    cls->closureScope.push_back(cls);

    for (u32 interfaceName : file.instances[index].interfaces) {
      std::string name = file.name(interfaceName);
      auto found = qualified.find(name);
      if (found != qualified.end()) {
        if (auto iface = AsClass(found->second))
          cls->interfaces.push_back(iface);
      } else {
        Fail("class interface " + name + " is unresolved");
      }
    }

    for (const abc::Trait& trait : file.classes[index].traits) {
      std::string local = file.localName(trait.name);
      std::string name = cls->name + "." + local;
      switch (trait.kind) {
        case abc::Slot:
        case abc::Const:
          cls->properties[local] = DefaultValue(trait);
          break;
        case abc::MethodTrait:
          cls->properties[local] =
              MakeAbcFunction(int(trait.method), cls->closureScope, cls, name);
          break;
        case abc::Getter: {
          Accessor& accessor = cls->accessors[local];
          accessor.getter =
              MakeAbcFunction(int(trait.method), cls->closureScope, cls, name);
          accessor.hasGetter = true;
          break;
        }
        case abc::Setter: {
          Accessor& accessor = cls->accessors[local];
          accessor.setter =
              MakeAbcFunction(int(trait.method), cls->closureScope, cls, name);
          accessor.hasSetter = true;
          break;
        }
        case abc::ClassTrait:
        case abc::FunctionTrait:
          cls->properties[local] = Value::Undefined();
          Fail("static trait kind " + Format("%u", trait.kind) + " on " +
               cls->name + " is not linked (placeholder only)");
          break;
      }
    }
    classes[index] = cls;
    return cls;
  }

  void EnsureInitialized(const std::shared_ptr<Class>& cls) {
    if (!cls || cls->native || cls->initialized || cls->initializing) return;
    cls->initializing = true;
    try {
      if (cls->cinit >= 0)
        RunMethod(cls->cinit, Value::Of(cls), {}, cls->closureScope, cls);
      cls->initialized = true;
      ++report.classesInitialized;
    } catch (...) {
      cls->initializing = false;
      throw;
    }
    cls->initializing = false;
  }

  // ---- property and scope resolution -----------------------------------

  Value FindPropertyOwner(const std::vector<std::shared_ptr<Object>>& scope,
                          u32 multiname, bool strict) {
    std::string local = file.localName(multiname);
    std::string name = file.name(multiname);
    for (auto it = scope.rbegin(); it != scope.rend(); ++it) {
      const auto& object = *it;
      if (!object) continue;
      if (object->properties.count(local) || object->accessors.count(local))
        return Value::Of(object);
    }
    if (global->properties.count(local) || global->accessors.count(local))
      return Value::Of(global);
    auto found = qualified.find(name);
    if (found != qualified.end()) {
      global->properties[local] = found->second;
      return Value::Of(global);
    }
    if (strict)
      throw VmError("ReferenceError: property " + name + " is not defined");
    return Value::Of(global);
  }

  Value GetLex(const std::vector<std::shared_ptr<Object>>& scope,
               u32 multiname) {
    std::string local = file.localName(multiname);
    std::string name = file.name(multiname);
    auto exact = qualified.find(name);
    if (exact != qualified.end()) return exact->second;
    for (auto it = scope.rbegin(); it != scope.rend(); ++it) {
      const auto& object = *it;
      if (!object) continue;
      auto accessor = object->accessors.find(local);
      if (accessor != object->accessors.end() && accessor->second.hasGetter)
        return CallFunction(accessor->second.getter, Value::Of(object), {});
      auto property = object->properties.find(local);
      if (property != object->properties.end()) return property->second;
    }
    auto property = global->properties.find(local);
    if (property != global->properties.end()) return property->second;
    throw VmError("ReferenceError: getlex " + name + " is not defined");
  }

  Value GetProperty(const Value& receiver, u32 multiname) {
    if (!receiver.isObject())
      throw VmError("property " + file.name(multiname) + " read from " +
                    ToStringValue(receiver));
    std::string local = file.localName(multiname);
    auto object = receiver.object;
    if (object->kind == ObjectKind::ClassKind)
      EnsureInitialized(AsClass(receiver));

    for (auto current = object; current;) {
      auto accessor = current->accessors.find(local);
      if (accessor != current->accessors.end() && accessor->second.hasGetter)
        return CallFunction(accessor->second.getter, receiver, {});
      auto property = current->properties.find(local);
      if (property != current->properties.end()) return property->second;
      if (current->kind == ObjectKind::ClassKind)
        current = AsClass(Value::Of(current))->base;
      else
        break;
    }

    if (object->kind == ObjectKind::Array) {
      if (local == "length")
        return Value::Uint(uint32_t(object->elements.size()));
      if (local == "concat")
        return MakeNative(
            "Array.concat",
            [this](Vm&, const Value& self, const std::vector<Value>& args) {
              auto out = std::make_shared<Object>();
              out->kind = ObjectKind::Array;
              if (self.isObject())
                for (const Value& element : self.object->elements)
                  out->elements.push_back(element);
              for (const Value& arg : args) {
                if (arg.isObject() && arg.object->kind == ObjectKind::Array)
                  for (const Value& element : arg.object->elements)
                    out->elements.push_back(element);
                else
                  out->elements.push_back(arg);
              }
              return Value::Of(out);
            });
      if (local == "push")
        return MakeNative("Array.push", [this](Vm&, const Value& self,
                                               const std::vector<Value>& args) {
          if (!self.isObject()) return Value::Uint(0);
          for (const Value& arg : args) self.object->elements.push_back(arg);
          return Value::Uint(uint32_t(self.object->elements.size()));
        });
    }
    if (object->kind == ObjectKind::FunctionKind) {
      if (local == "apply")
        return MakeNative(
            "Function.apply",
            [this](Vm&, const Value& target, const std::vector<Value>& args) {
              std::vector<Value> callArgs;
              if (args.size() >= 2 && args[1].isObject() &&
                  args[1].object->kind == ObjectKind::Array)
                callArgs = args[1].object->elements;
              return CallFunction(target,
                                  args.empty() ? Value::Undefined() : args[0],
                                  callArgs);
            });
      if (local == "call")
        return MakeNative(
            "Function.call",
            [this](Vm&, const Value& target, const std::vector<Value>& args) {
              std::vector<Value> callArgs;
              for (size_t i = 1; i < args.size(); ++i)
                callArgs.push_back(args[i]);
              Value thisArg = args.empty() ? Value::Undefined() : args[0];
              return CallFunction(target, thisArg, callArgs);
            });
    }
    throw VmError(
        "property " + file.name(multiname) + " is not defined on " +
        (object->name.empty() ? std::string("object") : object->name));
  }

  void SetProperty(const Value& receiver, u32 multiname, const Value& value,
                   bool initializing) {
    if (!receiver.isObject())
      throw VmError("property " + file.name(multiname) + " written to " +
                    ToStringValue(receiver));
    auto object = receiver.object;
    if (object->kind == ObjectKind::ClassKind)
      EnsureInitialized(AsClass(receiver));
    std::string local = file.localName(multiname);
    std::string name = file.name(multiname);
    if (!initializing) {
      auto accessor = object->accessors.find(local);
      if (accessor != object->accessors.end() && accessor->second.hasSetter) {
        CallFunction(accessor->second.setter, receiver, {value});
        return;
      }
    }
    object->properties[local] = value;
    if (object == global) qualified[name] = value;
  }

  // ---- calls and construction ------------------------------------------

  Value CallFunction(const Value& functionValue, const Value& receiver,
                     const std::vector<Value>& args) {
    auto function = AsFunction(functionValue);
    if (!function)
      throw VmError("call of non-function " + ToStringValue(functionValue));
    if (function->native) {
      ++report.nativeCalls;
      ++report.nativeCallsByName[function->debugName];
      Trace("native " + function->debugName);
      return function->native(*self, receiver, args);
    }
    if (function->method < 0)
      throw VmError("function " + function->debugName + " has no body");
    return RunMethod(function->method, receiver, args, function->closureScope,
                     function->owner);
  }

  void InstallNativeMembers(const std::shared_ptr<Object>& object,
                            const std::shared_ptr<Class>& cls) {
    if (Inherits(cls, "flash.display::DisplayObjectContainer") ||
        Inherits(cls, "flash.display::Sprite")) {
      object->properties["addChild"] = MakeNative(
          "DisplayObjectContainer.addChild",
          [this](Vm&, const Value& self, const std::vector<Value>& args) {
            if (self.isObject() && !args.empty() && args[0].isObject())
              self.object->children.push_back(args[0].object);
            Trace("addChild");
            return Value::Undefined();
          });
    }
    if (Inherits(cls, "flash.display::MovieClip")) {
      object->properties["stop"] =
          MakeNative("MovieClip.stop",
                     [this](Vm&, const Value&, const std::vector<Value>&) {
                       Trace("MovieClip.stop");
                       return Value::Undefined();
                     });
      object->properties["addFrameScript"] = MakeNative(
          "MovieClip.addFrameScript",
          [this](Vm&, const Value& self, const std::vector<Value>& args) {
            if (self.isObject() && args.size() >= 2) {
              int frame = ToInt32(args[0]);
              self.object->frameScripts[frame] = args[1];
              Trace(Format("addFrameScript(%d)", frame));
            }
            return Value::Undefined();
          });
      object->properties["totalFrames"] = Value::Int(1);
    }
  }

  void InstallInstanceTraits(const std::shared_ptr<Object>& object,
                             const std::shared_ptr<Class>& cls) {
    for (auto current = cls; current; current = current->base) {
      if (current->native) break;
      if (current->index < 0 || size_t(current->index) >= file.instances.size())
        continue;
      for (const abc::Trait& trait :
           file.instances[size_t(current->index)].traits) {
        std::string local = file.localName(trait.name);
        std::string name = current->name + "." + local;
        switch (trait.kind) {
          case abc::Slot:
          case abc::Const:
            object->properties[local] = DefaultValue(trait);
            break;
          case abc::MethodTrait:
            object->properties[local] = MakeAbcFunction(
                int(trait.method), current->closureScope, current, name);
            break;
          case abc::Getter: {
            Accessor& accessor = object->accessors[local];
            accessor.getter = MakeAbcFunction(
                int(trait.method), current->closureScope, current, name);
            accessor.hasGetter = true;
            break;
          }
          case abc::Setter: {
            Accessor& accessor = object->accessors[local];
            accessor.setter = MakeAbcFunction(
                int(trait.method), current->closureScope, current, name);
            accessor.hasSetter = true;
            break;
          }
          default:
            Fail("instance trait kind " + Format("%u", trait.kind) + " on " +
                 current->name + " is not installed");
            break;
        }
      }
    }
  }

  void ApplyNativeConstructor(const std::shared_ptr<Class>& cls,
                              const std::shared_ptr<Object>& object,
                              const std::vector<Value>& args) {
    if (cls->name == "flash.geom::Rectangle") {
      object->kind = ObjectKind::Rectangle;
      const char* names[] = {"x", "y", "width", "height"};
      for (size_t i = 0; i < 4; ++i)
        object->properties[names[i]] =
            Value::Number(i < args.size() ? ToNumber(args[i]) : 0);
    }
  }

  Value ConstructInstance(const std::shared_ptr<Class>& cls,
                          const std::vector<Value>& args) {
    EnsureInitialized(cls);
    auto object = std::make_shared<Object>();
    object->instanceClass = cls;
    object->name = cls->name;
    if (Inherits(cls, "flash.display::DisplayObjectContainer") ||
        Inherits(cls, "flash.display::Sprite") ||
        Inherits(cls, "flash.display::MovieClip"))
      object->kind = ObjectKind::Display;
    InstallInstanceTraits(object, cls);
    InstallNativeMembers(object, cls);
    if (cls->native) {
      ApplyNativeConstructor(cls, object, args);
      return Value::Of(object);
    }
    if (cls->iinit >= 0)
      RunMethod(cls->iinit, Value::Of(object), args, cls->closureScope, cls);
    else if (cls->base)
      RunConstructor(cls->base, Value::Of(object), args);
    return Value::Of(object);
  }

  void RunConstructor(const std::shared_ptr<Class>& cls, const Value& receiver,
                      const std::vector<Value>& args) {
    if (!cls) throw VmError("constructsuper without a base class");
    EnsureInitialized(cls);
    if (cls->native) {
      if (receiver.isObject())
        ApplyNativeConstructor(cls, receiver.object, args);
      return;
    }
    if (cls->iinit >= 0) {
      RunMethod(cls->iinit, receiver, args, cls->closureScope, cls);
      return;
    }
    if (cls->base) RunConstructor(cls->base, receiver, args);
  }

  // ---- execution --------------------------------------------------------

  Value RunMethod(int methodIndex, const Value& receiver,
                  const std::vector<Value>& args,
                  const std::vector<std::shared_ptr<Object>>& closureScope,
                  std::shared_ptr<Class> ownerClass) {
    if (methodIndex < 0 || size_t(methodIndex) >= file.methods.size())
      throw VmError(Format("method index %d is out of range", methodIndex));
    const abc::Method& method = file.methods[size_t(methodIndex)];
    if (method.body < 0 || size_t(method.body) >= file.bodies.size())
      throw VmError(Format("method %d has no body", methodIndex));
    if (depth >= kMaxDepth) throw VmError("AVM2 call depth exceeded");
    ++depth;
    struct DepthGuard {
      int& depth;
      explicit DepthGuard(int& d) : depth(d) {}
      ~DepthGuard() { --depth; }
    } guard(depth);

    ++report.methods;
    const abc::Body& body = file.bodies[size_t(method.body)];
    const std::vector<u8>& code = body.code;

    size_t paramCount = method.paramTypes.size();
    bool hasRest = (method.flags & 0x04) != 0;
    size_t required = 1 + paramCount + (hasRest ? 1 : 0);
    size_t localCount = std::max<size_t>(body.localCount, required);
    std::vector<Value> locals(localCount, Value::Undefined());
    locals[0] = receiver;
    size_t optionalCount = method.optional.size();
    size_t firstOptional =
        paramCount >= optionalCount ? paramCount - optionalCount : 0;
    for (size_t p = 0; p < paramCount; ++p) {
      if (p < args.size()) {
        locals[1 + p] = args[p];
      } else if (p >= firstOptional &&
                 p - firstOptional < method.optional.size()) {
        const auto& optional = method.optional[p - firstOptional];
        locals[1 + p] = ConstantValue(optional.second, optional.first);
      }
    }
    if (hasRest) {
      auto rest = std::make_shared<Object>();
      rest->kind = ObjectKind::Array;
      for (size_t p = paramCount; p < args.size(); ++p)
        rest->elements.push_back(args[p]);
      locals[1 + paramCount] = Value::Of(rest);
    }

    std::vector<Value> stack;
    stack.reserve(size_t(body.maxStack) + 8);
    std::vector<std::shared_ptr<Object>> scope = closureScope;
    size_t pc = 0;

    auto readU8 = [&]() -> u8 {
      if (pc >= code.size())
        throw VmError(Format("method %d body %d: code ends early", methodIndex,
                             method.body));
      return code[pc++];
    };
    auto readU30 = [&]() -> u32 {
      u32 value = 0;
      for (int shift = 0; shift < 35; shift += 7) {
        u8 b = readU8();
        value |= u32(b & 0x7F) << shift;
        if (!(b & 0x80)) break;
      }
      return value;
    };
    auto readS24 = [&]() -> int32_t {
      u32 value = u32(readU8()) | (u32(readU8()) << 8) | (u32(readU8()) << 16);
      return int32_t(value << 8) >> 8;
    };
    auto pop = [&]() -> Value {
      if (stack.empty()) throw VmError("operand stack underflow");
      Value value = std::move(stack.back());
      stack.pop_back();
      return value;
    };
    auto push = [&](Value value) { stack.push_back(std::move(value)); };

    while (pc < code.size()) {
      size_t at = pc;
      u8 op = code[pc++];
      ++report.instructions;
      if (const char* label = OpLabel(op))
        ++report.opcodes[label];
      else
        ++report.opcodes[Format("opcode_0x%02X", op)];
      switch (op) {
        case 0x01:  // bkpt
        case 0x02:  // nop
        case 0x07:  // dxnslate
        case 0x09:  // label
          break;
        case 0x03: {  // throw
          Value value = pop();
          throw VmError("ActionScript throw: " + ToStringValue(value));
        }
        case 0x06:
          readU30();
          break;      // dxns
        case 0x08: {  // kill
          u32 index = readU30();
          if (index < locals.size()) locals[index] = Value::Undefined();
          break;
        }
        case 0x0C:
        case 0x0D:
        case 0x0E:
        case 0x0F:
        case 0x13:
        case 0x14:
        case 0x15:
        case 0x16:
        case 0x17:
        case 0x18:
        case 0x19:
        case 0x1A: {
          int32_t offset = readS24();
          Value b = pop();
          Value a = pop();
          double x = ToNumber(a), y = ToNumber(b);
          bool take = false;
          switch (op) {
            case 0x0C:
              take = !(x < y);
              break;
            case 0x0D:
              take = !(x <= y);
              break;
            case 0x0E:
              take = !(x > y);
              break;
            case 0x0F:
              take = !(x >= y);
              break;
            case 0x13:
              take = LooseEquals(a, b);
              break;
            case 0x14:
              take = !LooseEquals(a, b);
              break;
            case 0x15:
              take = x < y;
              break;
            case 0x16:
              take = x <= y;
              break;
            case 0x17:
              take = x > y;
              break;
            case 0x18:
              take = x >= y;
              break;
            case 0x19:
              take = StrictEquals(a, b);
              break;
            case 0x1A:
              take = !StrictEquals(a, b);
              break;
          }
          if (take) {
            int64_t target = int64_t(pc) + offset;
            if (target < 0 || size_t(target) > code.size())
              throw VmError("branch target is out of range");
            pc = size_t(target);
          }
          break;
        }
        case 0x10: {  // jump
          int32_t offset = readS24();
          int64_t target = int64_t(pc) + offset;
          if (target < 0 || size_t(target) > code.size())
            throw VmError("branch target is out of range");
          pc = size_t(target);
          break;
        }
        case 0x11:
        case 0x12: {  // iftrue / iffalse
          int32_t offset = readS24();
          bool take = ToBoolean(pop());
          if (op == 0x12) take = !take;
          if (take) {
            int64_t target = int64_t(pc) + offset;
            if (target < 0 || size_t(target) > code.size())
              throw VmError("branch target is out of range");
            pc = size_t(target);
          }
          break;
        }
        case 0x1B: {  // lookupswitch
          readS24();
          u32 count = readU30();
          for (u32 i = 0; i <= count; ++i) readS24();
          throw VmError("unimplemented opcode lookupswitch (0x1B)");
        }
        case 0x1D:  // popscope
          if (!scope.empty()) scope.pop_back();
          break;
        case 0x20:
          push(Value::Null());
          break;
        case 0x21:
          push(Value::Undefined());
          break;
        case 0x24:
          push(Value::Int(int32_t(int8_t(readU8()))));
          break;
        case 0x25:
          push(Value::Int(int32_t(readU30())));
          break;
        case 0x26:
          push(Value::Boolean(true));
          break;
        case 0x27:
          push(Value::Boolean(false));
          break;
        case 0x28:
          push(Value::Number(std::nan("")));
          break;
        case 0x29:
          pop();
          break;
        case 0x2A: {
          Value value = pop();
          push(value);
          push(value);
          break;
        }
        case 0x2B: {
          Value b = pop();
          Value a = pop();
          push(b);
          push(a);
          break;
        }
        case 0x2C:
          push(Value::Str(file.string(readU30())));
          break;
        case 0x2D: {
          u32 index = readU30();
          push(Value::Int(index < file.ints.size() ? file.ints[index] : 0));
          break;
        }
        case 0x2E: {
          u32 index = readU30();
          push(Value::Uint(index < file.uints.size() ? file.uints[index] : 0));
          break;
        }
        case 0x2F: {
          u32 index = readU30();
          push(Value::Number(index < file.doubles.size() ? file.doubles[index]
                                                         : std::nan("")));
          break;
        }
        case 0x30: {  // pushscope
          Value value = pop();
          if (!value.isObject()) throw VmError("pushscope of a non-object");
          scope.push_back(value.object);
          break;
        }
        case 0x31:
          push(Value::Str(file.namespaceName(readU30())));
          break;
        case 0x32: {
          readU30();
          readU30();
          throw VmError("unimplemented opcode hasnext2 (0x32)");
        }
        case 0x40: {  // newfunction
          u32 method_index = readU30();
          push(MakeAbcFunction(int(method_index), scope, nullptr,
                               "newfunction"));
          break;
        }
        case 0x41: {  // call
          u32 argc = readU30();
          std::vector<Value> callArgs = PopArguments(stack, argc);
          Value function = pop();
          push(CallFunction(function, Value::Undefined(), callArgs));
          break;
        }
        case 0x42: {  // construct
          u32 argc = readU30();
          std::vector<Value> callArgs = PopArguments(stack, argc);
          Value classValue = pop();
          auto cls = AsClass(classValue);
          if (!cls) throw VmError("construct of a non-class");
          push(ConstructInstance(cls, callArgs));
          break;
        }
        case 0x46:
        case 0x4F: {  // callproperty / callpropvoid
          u32 multiname = readU30();
          u32 argc = readU30();
          std::vector<Value> callArgs = PopArguments(stack, argc);
          Value receiverValue = pop();
          Value function = GetProperty(receiverValue, multiname);
          Value result = CallFunction(function, receiverValue, callArgs);
          if (op == 0x46) push(result);
          break;
        }
        case 0x47:
          return Value::Undefined();  // returnvoid
        case 0x48:
          return pop();  // returnvalue
        case 0x49: {     // constructsuper
          u32 argc = readU30();
          std::vector<Value> callArgs = PopArguments(stack, argc);
          Value receiverValue = pop();
          if (!ownerClass || !ownerClass->base)
            throw VmError("constructsuper without a base class");
          RunConstructor(ownerClass->base, receiverValue, callArgs);
          break;
        }
        case 0x4A: {  // constructprop
          u32 multiname = readU30();
          u32 argc = readU30();
          std::vector<Value> callArgs = PopArguments(stack, argc);
          Value receiverValue = pop();
          auto cls = AsClass(GetProperty(receiverValue, multiname));
          if (!cls) throw VmError("constructprop target is not a class");
          push(ConstructInstance(cls, callArgs));
          break;
        }
        case 0x50:
          push(Value::Int((ToInt32(pop()) << 31) >> 31));
          break;
        case 0x51:
          push(Value::Int(int32_t(int8_t(ToInt32(pop())))));
          break;
        case 0x52:
          push(Value::Int(int32_t(int16_t(ToInt32(pop())))));
          break;
        case 0x53: {  // applytype
          u32 argc = readU30();
          for (u32 i = 0; i < argc; ++i) pop();
          Value base = pop();
          if (!AsClass(base)) throw VmError("applytype target is not a class");
          push(base);
          break;
        }
        case 0x55: {  // newobject
          u32 count = readU30();
          auto object = std::make_shared<Object>();
          for (u32 i = 0; i < count; ++i) {
            Value value = pop();
            Value key = pop();
            object->properties[ToStringValue(key)] = value;
          }
          push(Value::Of(object));
          break;
        }
        case 0x56: {  // newarray
          u32 count = readU30();
          auto array = std::make_shared<Object>();
          array->kind = ObjectKind::Array;
          array->elements.resize(count);
          for (u32 i = 0; i < count; ++i)
            array->elements[count - 1 - i] = pop();
          push(Value::Of(array));
          break;
        }
        case 0x57:
          throw VmError("unimplemented opcode newactivation (0x57)");
        case 0x58: {  // newclass
          u32 index = readU30();
          Value baseValue = pop();
          push(Value::Of(LinkClass(index, baseValue, scope)));
          break;
        }
        case 0x5D:
        case 0x5E: {  // findpropstrict / findproperty
          u32 multiname = readU30();
          push(FindPropertyOwner(scope, multiname, op == 0x5D));
          break;
        }
        case 0x5F: {  // finddef
          u32 multiname = readU30();
          push(FindPropertyOwner(scope, multiname, false));
          break;
        }
        case 0x60:
          push(GetLex(scope, readU30()));
          break;      // getlex
        case 0x61: {  // setproperty
          u32 multiname = readU30();
          Value value = pop();
          Value receiverValue = pop();
          SetProperty(receiverValue, multiname, value, false);
          break;
        }
        case 0x62: {
          u32 index = readU30();
          push(index < locals.size() ? locals[index] : Value::Undefined());
          break;
        }
        case 0x63: {
          u32 index = readU30();
          Value value = pop();
          if (index >= locals.size())
            locals.resize(index + 1, Value::Undefined());
          locals[index] = value;
          break;
        }
        case 0x64:
          push(Value::Of(global));
          break;  // getglobalscope
        case 0x65: {
          u8 index = readU8();
          push(index < scope.size() ? Value::Of(scope[index])
                                    : Value::Undefined());
          break;
        }
        case 0x66: {
          u32 multiname = readU30();
          Value receiverValue = pop();
          push(GetProperty(receiverValue, multiname));
          break;
        }
        case 0x67:
          throw VmError("unimplemented opcode getouterscope (0x67)");
        case 0x68: {  // initproperty
          u32 multiname = readU30();
          Value value = pop();
          Value receiverValue = pop();
          SetProperty(receiverValue, multiname, value, true);
          break;
        }
        case 0x6A: {  // deleteproperty
          u32 multiname = readU30();
          Value receiverValue = pop();
          if (receiverValue.isObject())
            receiverValue.object->properties.erase(file.localName(multiname));
          push(Value::Boolean(true));
          break;
        }
        case 0x6C:
          throw VmError("unimplemented opcode getslot (0x6C)");
        case 0x6D:
          throw VmError("unimplemented opcode setslot (0x6D)");
        case 0x70:
          push(Value::Str(ToStringValue(pop())));
          break;
        case 0x71:
        case 0x72:
          pop();
          break;  // esc_xelem / esc_xattr
        case 0x73:
          push(Value::Int(ToInt32(pop())));
          break;
        case 0x74:
          push(Value::Uint(ToUint32(pop())));
          break;
        case 0x75:
          push(Value::Number(ToNumber(pop())));
          break;
        case 0x76:
          push(Value::Boolean(ToBoolean(pop())));
          break;
        case 0x77:
          pop();
          break;  // convert_o
        case 0x80: {
          readU30();
          break;
        }  // coerce
        case 0x81:
          push(Value::Boolean(ToBoolean(pop())));
          break;
        case 0x82:
          break;  // coerce_a
        case 0x83:
          push(Value::Int(ToInt32(pop())));
          break;
        case 0x84:
          push(Value::Number(ToNumber(pop())));
          break;
        case 0x85:
          push(Value::Str(ToStringValue(pop())));
          break;
        case 0x86: {
          readU30();
          break;
        }  // astype
        case 0x87:
          break;  // astypelate
        case 0x88:
          push(Value::Uint(ToUint32(pop())));
          break;
        case 0x89:
          break;  // coerce_o
        case 0x90:
          push(Value::Number(-ToNumber(pop())));
          break;
        case 0x91:
          push(Value::Number(ToNumber(pop()) + 1));
          break;
        case 0x92: {
          u32 index = readU30();
          if (index < locals.size())
            locals[index] = Value::Number(ToNumber(locals[index]) + 1);
          break;
        }
        case 0x93:
          push(Value::Number(ToNumber(pop()) - 1));
          break;
        case 0x94: {
          u32 index = readU30();
          if (index < locals.size())
            locals[index] = Value::Number(ToNumber(locals[index]) - 1);
          break;
        }
        case 0x95: {
          Value v = pop();
          const char* t = v.isUndefined()                ? "undefined"
                          : v.isNull()                   ? "object"
                          : v.kind == ValueKind::Object  ? "object"
                          : v.kind == ValueKind::String  ? "string"
                          : v.kind == ValueKind::Boolean ? "boolean"
                          : v.kind == ValueKind::Object  ? "object"
                                                         : "number";
          push(Value::Str(t));
          break;
        }
        case 0x96:
          push(Value::Boolean(!ToBoolean(pop())));
          break;
        case 0x97:
          push(Value::Int(~ToInt32(pop())));
          break;
        case 0xA0: {
          Value b = pop();
          Value a = pop();
          if (a.kind == ValueKind::String || b.kind == ValueKind::String)
            push(Value::Str(ToStringValue(a) + ToStringValue(b)));
          else
            push(Value::Number(ToNumber(a) + ToNumber(b)));
          break;
        }
        case 0xA1: {
          Value b = pop();
          Value a = pop();
          push(Value::Number(ToNumber(a) - ToNumber(b)));
          break;
        }
        case 0xA2: {
          Value b = pop();
          Value a = pop();
          push(Value::Number(ToNumber(a) * ToNumber(b)));
          break;
        }
        case 0xA3: {
          Value b = pop();
          Value a = pop();
          push(Value::Number(ToNumber(a) / ToNumber(b)));
          break;
        }
        case 0xA4: {
          Value b = pop();
          Value a = pop();
          push(Value::Number(std::fmod(ToNumber(a), ToNumber(b))));
          break;
        }
        case 0xA5: {
          Value b = pop();
          Value a = pop();
          push(Value::Int(ToInt32(a) << (ToUint32(b) & 31)));
          break;
        }
        case 0xA6: {
          Value b = pop();
          Value a = pop();
          push(Value::Int(ToInt32(a) >> (ToUint32(b) & 31)));
          break;
        }
        case 0xA7: {
          Value b = pop();
          Value a = pop();
          push(Value::Uint(ToUint32(a) >> (ToUint32(b) & 31)));
          break;
        }
        case 0xA8: {
          Value b = pop();
          Value a = pop();
          push(Value::Int(ToInt32(a) & ToInt32(b)));
          break;
        }
        case 0xA9: {
          Value b = pop();
          Value a = pop();
          push(Value::Int(ToInt32(a) | ToInt32(b)));
          break;
        }
        case 0xAA: {
          Value b = pop();
          Value a = pop();
          push(Value::Int(ToInt32(a) ^ ToInt32(b)));
          break;
        }
        case 0xAB: {
          Value b = pop();
          Value a = pop();
          push(Value::Boolean(LooseEquals(a, b)));
          break;
        }
        case 0xAC: {
          Value b = pop();
          Value a = pop();
          push(Value::Boolean(StrictEquals(a, b)));
          break;
        }
        case 0xAD: {
          Value b = pop();
          Value a = pop();
          push(Value::Boolean(ToNumber(a) < ToNumber(b)));
          break;
        }
        case 0xAE: {
          Value b = pop();
          Value a = pop();
          push(Value::Boolean(ToNumber(a) <= ToNumber(b)));
          break;
        }
        case 0xAF: {
          Value b = pop();
          Value a = pop();
          push(Value::Boolean(ToNumber(a) > ToNumber(b)));
          break;
        }
        case 0xB0: {
          Value b = pop();
          Value a = pop();
          push(Value::Boolean(ToNumber(a) >= ToNumber(b)));
          break;
        }
        case 0xB1:
        case 0xB2:
        case 0xB3:
        case 0xB4:
          throw VmError(
              Format("unimplemented opcode 0x%02X (instanceof/istype/in)", op));
        case 0xC0:
          push(Value::Int(ToInt32(pop()) + 1));
          break;
        case 0xC1:
          push(Value::Int(ToInt32(pop()) - 1));
          break;
        case 0xC2: {
          u32 index = readU30();
          if (index < locals.size())
            locals[index] = Value::Int(ToInt32(locals[index]) + 1);
          break;
        }
        case 0xC3: {
          u32 index = readU30();
          if (index < locals.size())
            locals[index] = Value::Int(ToInt32(locals[index]) - 1);
          break;
        }
        case 0xC4:
          push(Value::Int(-ToInt32(pop())));
          break;
        case 0xC5: {
          Value b = pop();
          Value a = pop();
          push(Value::Int(ToInt32(a) + ToInt32(b)));
          break;
        }
        case 0xC6: {
          Value b = pop();
          Value a = pop();
          push(Value::Int(ToInt32(a) - ToInt32(b)));
          break;
        }
        case 0xC7: {
          Value b = pop();
          Value a = pop();
          push(Value::Int(ToInt32(a) * ToInt32(b)));
          break;
        }
        case 0xD0:
          push(locals.size() > 0 ? locals[0] : Value::Undefined());
          break;
        case 0xD1:
          push(locals.size() > 1 ? locals[1] : Value::Undefined());
          break;
        case 0xD2:
          push(locals.size() > 2 ? locals[2] : Value::Undefined());
          break;
        case 0xD3:
          push(locals.size() > 3 ? locals[3] : Value::Undefined());
          break;
        case 0xD4: {
          Value v = pop();
          if (locals.size() < 1) locals.resize(1, Value::Undefined());
          locals[0] = v;
          break;
        }
        case 0xD5: {
          Value v = pop();
          if (locals.size() < 2) locals.resize(2, Value::Undefined());
          locals[1] = v;
          break;
        }
        case 0xD6: {
          Value v = pop();
          if (locals.size() < 3) locals.resize(3, Value::Undefined());
          locals[2] = v;
          break;
        }
        case 0xD7: {
          Value v = pop();
          if (locals.size() < 4) locals.resize(4, Value::Undefined());
          locals[3] = v;
          break;
        }
        case 0xEF: {
          readU8();
          readU30();
          readU8();
          readU30();
          break;
        }  // debug
        case 0xF0:
          readU30();
          break;  // debugline
        case 0xF1:
          readU30();
          break;  // debugfile
        case 0xF2:
          readU30();
          break;  // bkptline
        case 0xF3:
          break;  // timestamp
        default:
          throw VmError(
              Format("method %d body %d pc %zX: unimplemented opcode 0x%02X",
                     methodIndex, method.body, at, op));
      }
      ++steps;
      if (steps > kMaxSteps) throw VmError("AVM2 instruction budget exceeded");
    }
    return Value::Undefined();
  }

  // ---- public entry points ---------------------------------------------

  void LoadScripts() {
    for (size_t i = 0; i < file.scripts.size(); ++i) {
      ++report.scripts;
      try {
        RunMethod(int(file.scripts[i].init), Value::Of(global), {},
                  std::vector<std::shared_ptr<Object>>{global}, nullptr);
      } catch (const Error& error) {
        Fail(Format("script %zu: %s", i, error.what()));
      }
    }
  }

  size_t InitializeAllClasses() {
    size_t started = 0;
    for (size_t i = 0; i < classes.size(); ++i) {
      if (!classes[i]) continue;
      try {
        EnsureInitialized(classes[i]);
        ++started;
      } catch (const Error& error) {
        Fail(Format("class %zu (%s): %s", i, classes[i]->name.c_str(),
                    error.what()));
      }
    }
    return started;
  }

  Value ConstructByIndex(int index, const std::vector<Value>& args) {
    if (index < 0 || size_t(index) >= classes.size() || !classes[size_t(index)])
      throw VmError(Format("class index %d is not linked", index));
    return ConstructInstance(classes[size_t(index)], args);
  }

  Value ConstructByName(const std::string& name,
                        const std::vector<Value>& args) {
    auto found = qualified.find(name);
    if (found != qualified.end()) {
      if (auto cls = AsClass(found->second))
        return ConstructInstance(cls, args);
    }
    for (const auto& cls : classes) {
      if (cls && LocalName(cls->name) == name)
        return ConstructInstance(cls, args);
    }
    throw VmError("no class named " + name);
  }

  size_t RunFrames(const Value& value, int level,
                   std::vector<const Object*>& seen) {
    if (!value.isObject() || level > 16) return 0;
    const Object* raw = value.object.get();
    if (std::find(seen.begin(), seen.end(), raw) != seen.end()) return 0;
    seen.push_back(raw);
    size_t count = 0;
    for (const auto& script : value.object->frameScripts) {
      try {
        CallFunction(script.second, value, {});
        ++count;
        ++report.frameCallbacks;
      } catch (const Error& error) {
        Fail(Format("frame script %d: %s", script.first, error.what()));
      }
    }
    for (const auto& child : value.object->children)
      count += RunFrames(Value::Of(child), level + 1, seen);
    return count;
  }

  std::string DescribeValue(const Value& value) const {
    if (!value.isObject()) return ToStringValue(value);
    const Object& object = *value.object;
    return Format("%s [%s] children=%zu frameScripts=%zu",
                  object.name.empty() ? "<anonymous>" : object.name.c_str(),
                  KindName(object.kind), object.children.size(),
                  object.frameScripts.size());
  }
};

// ---- Vm public API -------------------------------------------------------

Vm::Vm(const abc::File& file) : impl(new Impl(this, file)) {}

Vm::~Vm() = default;

bool Vm::LoadScripts() {
  try {
    impl->LoadScripts();
  } catch (const Error& error) {
    impl->Fail(std::string("script loading failed: ") + error.what());
  }
  return impl->report.ok();
}

size_t Vm::InitializeAllClasses() { return impl->InitializeAllClasses(); }

bool Vm::InitializeClass(int index) {
  if (index < 0 || size_t(index) >= impl->classes.size() ||
      !impl->classes[size_t(index)])
    return false;
  try {
    impl->EnsureInitialized(impl->classes[size_t(index)]);
    return true;
  } catch (const Error& error) {
    impl->Fail(Format("class %d: %s", index, error.what()));
    return false;
  }
}

Value Vm::ConstructClass(int index, const std::vector<Value>& args) {
  try {
    return impl->ConstructByIndex(index, args);
  } catch (const Error& error) {
    impl->Fail(Format("construct class %d: %s", index, error.what()));
    return Value::Undefined();
  }
}

Value Vm::Construct(const std::string& className,
                    const std::vector<Value>& args) {
  try {
    return impl->ConstructByName(className, args);
  } catch (const Error& error) {
    impl->Fail("construct " + className + ": " + error.what());
    return Value::Undefined();
  }
}

bool Vm::CallValue(const Value& function, const Value& self,
                   const std::vector<Value>& args, Value* result) {
  try {
    Value value = impl->CallFunction(function, self, args);
    if (result) *result = value;
    return true;
  } catch (const Error& error) {
    impl->Fail(std::string("call: ") + error.what());
    return false;
  }
}

size_t Vm::RunFrameScripts(const Value& root) {
  try {
    std::vector<const Object*> seen;
    return impl->RunFrames(root, 0, seen);
  } catch (const Error& error) {
    impl->Fail(std::string("frame scripts: ") + error.what());
    return 0;
  }
}

Value Vm::FindGlobal(const std::string& name) const {
  auto found = impl->qualified.find(name);
  if (found != impl->qualified.end()) return found->second;
  auto local = impl->global->properties.find(name);
  return local != impl->global->properties.end() ? local->second
                                                 : Value::Undefined();
}

std::string Vm::Describe(const Value& value) const {
  return impl->DescribeValue(value);
}

const RunReport& Vm::report() const { return impl->report; }

}  // namespace avm2
}  // namespace rage9re

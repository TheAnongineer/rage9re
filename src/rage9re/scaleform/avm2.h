// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// AVM2 (ActionScript 3) execution core: values, objects, classes, functions,
// scopes, call frames and a bytecode dispatcher over rage::abc::Body. This is
// the smallest layer that can run the movie's own ABC; it is not a complete
// AVM2. Unsupported opcodes, properties and native calls are reported through
// RunReport instead of being ignored.
#ifndef RAGE9RE_SCALEFORM_AVM2_H_
#define RAGE9RE_SCALEFORM_AVM2_H_
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "rage9re/core/common.h"
#include "rage9re/rage/abc.h"

namespace rage9re {
namespace avm2 {

struct Class;
struct Object;
class Vm;

enum class ValueKind : u8 {
  Undefined,
  Null,
  Boolean,
  Integer,
  Uint,
  Number,
  String,
  Object
};

struct Value {
  ValueKind kind = ValueKind::Undefined;
  bool boolean = false;
  int32_t integer = 0;
  uint32_t uinteger = 0;
  double number = 0;
  std::string string;
  std::shared_ptr<Object> object;

  static Value Undefined() { return Value(); }
  static Value Null() {
    Value v;
    v.kind = ValueKind::Null;
    return v;
  }
  static Value Boolean(bool b) {
    Value v;
    v.kind = ValueKind::Boolean;
    v.boolean = b;
    return v;
  }
  static Value Int(int32_t i) {
    Value v;
    v.kind = ValueKind::Integer;
    v.integer = i;
    return v;
  }
  static Value Uint(uint32_t u) {
    Value v;
    v.kind = ValueKind::Uint;
    v.uinteger = u;
    return v;
  }
  static Value Number(double d) {
    Value v;
    v.kind = ValueKind::Number;
    v.number = d;
    return v;
  }
  static Value Str(std::string s) {
    Value v;
    v.kind = ValueKind::String;
    v.string = std::move(s);
    return v;
  }
  static Value Of(std::shared_ptr<Object> o) {
    Value v;
    v.kind = ValueKind::Object;
    v.object = std::move(o);
    return v;
  }

  bool isObject() const {
    return kind == ValueKind::Object && object != nullptr;
  }
  bool isUndefined() const { return kind == ValueKind::Undefined; }
  bool isNull() const { return kind == ValueKind::Null; }
};

struct Accessor {
  Value getter, setter;
  bool hasGetter = false, hasSetter = false;
};

enum class ObjectKind : u8 {
  Plain,
  Array,
  ClassKind,
  FunctionKind,
  Display,
  Rectangle
};

struct Object {
  ObjectKind kind = ObjectKind::Plain;
  std::string name;                         // declared class or debug name
  std::shared_ptr<Class> instanceClass;     // class of an instance
  std::map<std::string, Value> properties;  // keyed by local name
  std::map<std::string, Accessor> accessors;
  std::vector<Value> elements;                    // Array
  std::vector<std::shared_ptr<Object>> children;  // display list
  std::map<int, Value> frameScripts;
  int totalFrames = 1;
};

// Observable results of one VM run. Every unsupported path adds a failure;
// native work is counted and traced so stubs cannot pass silently.
struct RunReport {
  size_t scripts = 0;
  size_t classesInitialized = 0;
  size_t methods = 0;
  size_t instructions = 0;
  size_t nativeCalls = 0;
  size_t frameCallbacks = 0;
  std::map<std::string, size_t> opcodes;
  std::map<std::string, size_t> nativeCallsByName;
  std::vector<std::string> failures;
  std::vector<std::string> traces;
  bool ok() const { return failures.empty(); }
};

class Vm {
 public:
  explicit Vm(const abc::File& file);
  ~Vm();
  Vm(const Vm&) = delete;
  Vm& operator=(const Vm&) = delete;

  // Links native classes, installs script traits and runs every script
  // initializer in file order.
  bool LoadScripts();
  // Runs each ABC class initializer (cinit) in declaration order; returns how
  // many were started.
  size_t InitializeAllClasses();
  bool InitializeClass(int index);
  // Constructs an instance of file.instances[index], running base constructors
  // and iinit.
  Value ConstructClass(int index, const std::vector<Value>& args);
  Value Construct(const std::string& className, const std::vector<Value>& args);
  // Calls a value (ABC or native function) with the given receiver and
  // arguments.
  bool CallValue(const Value& function, const Value& self,
                 const std::vector<Value>& args, Value* result);
  // Invokes frame scripts (addFrameScript callbacks) stored on this object and
  // its display children.
  size_t RunFrameScripts(const Value& root);
  Value FindGlobal(const std::string& name) const;
  std::string Describe(const Value& value) const;
  const RunReport& report() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl;
};

}  // namespace avm2
}  // namespace rage9re

#endif  // RAGE9RE_SCALEFORM_AVM2_H_

// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// ActionScript 3 bytecode (ABC, the DoABC block of a GFx movie): the AVM2 file
// format, read into constant pools, methods, classes with their traits, scripts
// and method bodies, with a disassembler. This is the first stage of running
// the movies' own code; the interpreter builds on it. Format: Adobe's
// "ActionScript Virtual Machine 2 Overview" (major version 46).
#ifndef RAGE9RE_RAGE_ABC_H_
#define RAGE9RE_RAGE_ABC_H_
#include "rage9re/core/common.h"

namespace rage9re {
namespace abc {

enum TraitKind : u8 {
  Slot = 0,
  MethodTrait = 1,
  Getter = 2,
  Setter = 3,
  ClassTrait = 4,
  FunctionTrait = 5,
  Const = 6
};

struct Namespace {
  u8 kind = 0;
  u32 name = 0;  // string index
};

struct Multiname {
  u8 kind = 0;
  u32 ns = 0, name = 0, nsSet = 0,
      qname = 0;  // qname/params: TypeName (Vector.<T>)
  std::vector<u32> params;
};

struct Trait {
  u32 name = 0;  // multiname
  u8 kind = 0, attributes = 0;
  u32 slotId = 0, typeName = 0, valueIndex = 0;
  u8 valueKind = 0;
  u32 dispId = 0, method = 0, classIndex = 0, function = 0;
  std::vector<u32> metadata;
};

struct Method {
  std::vector<u32> paramTypes;
  u32 returnType = 0, name = 0;
  u8 flags = 0;
  std::vector<std::pair<u32, u8>> optional;  // default values (index, kind)
  std::vector<u32> paramNames;
  int body = -1;
};

struct ExceptionInfo {
  u32 from = 0, to = 0, target = 0, type = 0, varName = 0;
};

struct Body {
  u32 method = 0, maxStack = 0, localCount = 0, initScopeDepth = 0,
      maxScopeDepth = 0;
  std::vector<u8> code;
  std::vector<ExceptionInfo> exceptions;
  std::vector<Trait> traits;
};

struct Instance {
  u32 name = 0, superName = 0;
  u8 flags = 0;
  u32 protectedNs = 0;
  std::vector<u32> interfaces;
  u32 iinit = 0;
  std::vector<Trait> traits;
};

struct ClassInfo {
  u32 cinit = 0;
  std::vector<Trait> traits;
};

struct Script {
  u32 init = 0;
  std::vector<Trait> traits;
};

class File {
 public:
  static File Parse(const std::vector<u8>& data);

  u16 minor = 0, major = 0;
  std::vector<int32_t> ints;  // index 0 is the implicit entry
  std::vector<u32> uints;
  std::vector<double> doubles;
  std::vector<std::string> strings;
  std::vector<Namespace> namespaces;
  std::vector<std::vector<u32>> nsSets;
  std::vector<Multiname> multinames;
  std::vector<Method> methods;
  std::vector<Instance>
      instances;  // instances[i] and classes[i] describe class i
  std::vector<ClassInfo> classes;
  std::vector<Script> scripts;
  std::vector<Body> bodies;

  std::string string(u32 index) const;
  std::string namespaceName(u32 index) const;
  // "package::Name" for qualified names, "Name" otherwise; "*" for the
  // any-name.
  std::string name(u32 multiname) const;
  std::string localName(u32 multiname) const;
  // A trait's or optional parameter's constant value as text (strings quoted).
  std::string constant(u8 kind, u32 index) const;
  // A numeric constant; false when the value is not a number.
  bool number(u8 kind, u32 index, double& out) const;
  // A class by "package::Name", "package.Name" or "Name"; -1 when absent.
  int findClass(const std::string& name) const;
  // A trait by local name in a list; nullptr when absent.
  const Trait* trait(const std::vector<Trait>& traits,
                     const std::string& localName) const;
  std::string disassemble(const Body& body) const;
  std::string describeClass(int index) const;
};

}  // namespace abc
}  // namespace rage9re

#endif  // RAGE9RE_RAGE_ABC_H_

// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// Inspection of the UI framework data: --ui-list (every RBF0 document),
// --ui-dump <id or name> (one document as XML) and --ui-style <name> (what the
// style sheet holds for a style).
#ifndef RAGE9RE_GAME_UI_TOOL_H_
#define RAGE9RE_GAME_UI_TOOL_H_
#include "rage9re/core/common.h"

namespace rage9re {

int RunUiTool(const std::wstring& package, const std::string& mode,
              const std::string& argument);
// --abc <movie>[/<class>]: a GFx movie's ActionScript 3 classes, or one class
// with its traits and disassembled methods.
int RunAbcTool(const std::wstring& package, const std::string& argument);
// --world-index and --content <name|key> (world_tool.cc): the placed-world
// pipeline from the content table export.
int RunWorldTool(const std::wstring& package, const std::string& mode,
                 const std::string& argument);
u64 NameHash64(const std::string& name);
// --flow <path>[:input,...] (flow_tool.cc): runs a UI flow block headless.
int RunFlowTool(const std::wstring& package, const std::wstring& decrypted,
                const std::string& argument);
// --flow-json <path> (flow_json.cc): decodes a flow document and its resource
// references as JSON.
int RunFlowJson(const std::wstring& package, const std::wstring& decrypted,
                const std::string& path,
                const std::string& output = std::string());

}  // namespace rage9re

#endif  // RAGE9RE_GAME_UI_TOOL_H_

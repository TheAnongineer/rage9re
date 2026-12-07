// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// --flow <path>[:input,input,...]: runs a UI flow block from the package
// headless, printing every state entered and left. Each scripted input
// ("accept", "back", or a link key) is given when the flow has settled (no
// state change for a few ticks). --flow list prints every flow block the
// content table can read, with its document hash.
#include <map>

#include "rage9re/game/flow_runtime.h"
#include "rage9re/rage/content_table.h"

namespace rage9re {

namespace {
class HeadlessEnvironment : public FlowEnvironment {
 public:
  explicit HeadlessEnvironment(const UiDocuments& documents)
      : documents(documents) {}
  const FlowBlock* flowBlock(const std::string& path) override {
    auto found = cache.find(path);
    if (found != cache.end()) return found->second.get();
    std::string source;
    std::unique_ptr<FlowBlock> block =
        LoadFlowBlock(&documents, path, AssetDirectory(), source);
    log("flow: block " + path + ": " +
        (block ? source : "cannot read (" + source + ")"));
    return (cache[path] = std::move(block)).get();
  }
  std::string engineScreen(const std::string& screen) override {
    Log("  engine screen %s -> next", screen.c_str());
    return "next";
  }
  void log(const std::string& line) override { Log("%s", line.c_str()); }
  void showScene(const FlowNode&, const XmlNode& state) override {
    Log("  scene %s (in %s)", Field(state, "SceneName").c_str(),
        Field(state, "ParentPath").c_str());
  }
  void fade(float seconds, bool) override { Log("  fade %.2f s", seconds); }
  void scriptEvent(const std::string& channel, const std::string& type,
                   const std::string& parameter) override {
    Log("  script event %s %s %s", channel.c_str(), type.c_str(),
        parameter.c_str());
  }
  void codeEvent(const std::string& channel, const std::string& data) override {
    Log("  code event %s %s", channel.c_str(), data.c_str());
  }
  void showDialog(const FlowNode&, const XmlNode& state) override {
    Log("  dialog %s / %s",
        (Field(state, "Heading") + Field(state, "TitleHash")).c_str(),
        (Field(state, "Body") + Field(state, "BodyHash")).c_str());
  }
  void showCalibration(const std::string& type, const FlowNode&) override {
    Log("  calibration %s", type.c_str());
  }
  void settings(const std::string& type, const XmlNode&) override {
    Log("  settings %s", type.c_str());
  }
  bool question(const std::string& type, const XmlNode&) override {
    Log("  question %s -> no", type.c_str());
    return false;
  }

 private:
  static std::string Field(const XmlNode& state, const char* name) {
    const XmlNode* f = state.child(name);
    if (!f) return std::string();
    if (const std::string* v = f->attribute("value")) return *v;
    return f->value();
  }
  const UiDocuments& documents;
  std::map<std::string, std::unique_ptr<FlowBlock>> cache;
};
}  // namespace

int RunFlowTool(const std::wstring& package, const std::wstring& decrypted,
                const std::string& argument) {
  std::unique_ptr<ContentTable> table = ContentTable::Open(package);
  if (!table) {
    Log("rpf9_content_table.sqlite is not in %s.", Narrow(package).c_str());
    return 2;
  }
  UiDocuments documents(*table, decrypted);
  Log("UI documents: %zu path-addressed files in data.rpf.", documents.size());
  std::string path = argument, inputs;
  size_t colon = argument.find(':');
  if (colon != std::string::npos) {
    path = argument.substr(0, colon);
    inputs = argument.substr(colon + 1);
  }
  HeadlessEnvironment env(documents);
  const FlowBlock* block = env.flowBlock(path);
  if (!block) return 1;
  FlowRuntime runtime(env, *block);
  std::vector<std::string> script;
  for (size_t at = 0; at < inputs.size();) {
    size_t comma = inputs.find(',', at);
    if (comma == std::string::npos) comma = inputs.size();
    if (comma > at) script.push_back(inputs.substr(at, comma - at));
    at = comma + 1;
  }
  std::string last = runtime.describe();
  Log("active: %s", last.c_str());
  int quiet = 0;
  size_t next = 0;
  for (int tick = 0; tick < 2000 && !runtime.finished(); ++tick) {
    runtime.update(0.1f);
    std::string now = runtime.describe();
    if (now != last) {
      Log("active: %s [%s]", now.c_str(),
          runtime.leaf() ? runtime.leaf()->type.c_str() : "");
      last = now;
      quiet = 0;
      continue;
    }
    if (++quiet < 5) continue;
    if (next >= script.size()) break;
    Log("input: %s", script[next].c_str());
    runtime.input(script[next++]);
    quiet = 0;
  }
  Log(runtime.finished() ? "flow left through '%s'" : "flow settled at %s",
      runtime.finished() ? runtime.exitPoint().c_str() : last.c_str());
  return 0;
}

}  // namespace rage9re

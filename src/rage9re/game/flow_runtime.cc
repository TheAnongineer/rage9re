// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/game/flow_runtime.h"

namespace rage9re {

namespace {
const XmlNode& EmptyState() {
  static XmlNode empty;
  return empty;
}

std::string Field(const XmlNode& state, const char* name) {
  const XmlNode* f = state.child(name);
  if (!f) return std::string();
  if (const std::string* v = f->attribute("value")) return *v;
  return f->value();
}

float Number(const XmlNode& state, const char* name, float fallback) {
  std::string v = Field(state, name);
  return v.empty() ? fallback : float(atof(v.c_str()));
}

bool Flag(const XmlNode& state, const char* name, bool fallback) {
  std::string v = Lower(Field(state, name));
  return v.empty() ? fallback : (v == "true" || v == "1");
}

std::string Plain(std::string type) {
  if (type.compare(0, 6, "rage__") == 0) type = type.substr(6);
  return type;
}

// [data] States whose work is a side effect: they continue through "next" once
// entered.
class PassThrough : public FlowState {
 public:
  void enter(FlowContext& c) override { c.request("next"); }
};

// [data] A UI scene (a UIScreen document) on screen while the state is active;
// its input (button links, back) becomes link requests.
class SceneHost : public FlowState {
 public:
  // A host scene with an explicit "next" link continues into its content once
  // shown (the store host into the store screen, the settings host into the
  // settings flow).
  void enter(FlowContext& c) override {
    c.env.showScene(c.node, c.state);
    remaining = -1;
    pending.clear();
    if (c.node.link("next")) {
      c.request("next");
    } else if (c.env.autoAdvance() ||
               Field(c.state, "SceneName").find("splash") !=
                   std::string::npos) {
      // Non-interactive splash (or a test run): follow the scene's forward link
      // after a moment. Every other full-screen scene waits for the player
      // (input() below).
      bool found = false;
      for (const char* name : {"to_next_screen", "next", "continue", "accept",
                               "done", "profile_selected", "yes", "start"}) {
        if (found) break;
        for (const auto& link : c.node.links)
          if (link.first == name) {
            pending = name;
            found = true;
            break;
          }
      }
      if (pending.empty())
        pending = c.node.links.empty() ? "to_next_screen"
                                       : c.node.links.front().first;
      remaining = 2.0f;
    }
  }
  void update(FlowContext& c, float dt, bool leaf) override {
    if (remaining < 0 || !leaf) return;
    remaining -= dt;
    if (remaining <= 0 && c.runtime.handles(c.node, pending))
      c.request(pending);
  }
  void exit(FlowContext& c) override { c.env.hideScene(c.node, c.state); }
  // A scene's own links are its buttons: accept follows "accept"/"next", back
  // follows "back".
  bool input(FlowContext& c, const std::string& key) override {
    auto request = [&](const std::string& name) {
      if (c.runtime.selfLoop(c.node, name)) return false;
      if (!c.runtime.handles(c.node, name)) return false;
      c.request(name);
      return true;
    };
    if (key == "accept") {
      for (const char* name : {"accept", "next", "to_next_screen", "continue",
                               "yes", "select", "done", "start"})
        if (request(name)) return true;
      // The scene's own button links: accept the first one the runtime can
      // follow.
      for (const auto& link : c.node.links)
        if (request(link.first)) return true;
      return false;
    }
    if (key == "back" &&
        (request("back") || request("exit") || request("cancel")))
      return true;
    return request(key);
  }

 private:
  float remaining = -1;
  std::string pending;
};

// [data] Fades the screen over Duration; continues when the fade completes
// (TransitionWhenFadeCompletes) or at once.
// [data] StatePlayAnimation: plays its Animation (sdr_next_animation:
// boot_flow_exit, the screen's Alpha 100 -> 0) on the screen on display, then
// continues through "next" when it has played.
class PlayAnimation : public FlowState {
 public:
  void enter(FlowContext& c) override {
    remaining = c.env.playAnimation(Field(c.state, "Animation"));
    done = false;
  }
  void update(FlowContext& c, float dt, bool leaf) override {
    if (done) return;
    remaining -= dt;
    if (remaining <= 0 && leaf) {
      done = true;
      c.request("next");
    }
  }
  bool ready() const override { return remaining <= 0; }

 private:
  float remaining = 0;
  bool done = false;
};

class ToggleFade : public FlowState {
 public:
  void enter(FlowContext& c) override {
    remaining = Number(c.state, "Duration", 0.4f);
    c.env.fade(remaining, Flag(c.state, "FadeAboveTopDraw", false));
    if (!Flag(c.state, "TransitionWhenFadeCompletes", true)) {
      c.request("next");
      remaining = -1;
    }
  }
  void update(FlowContext& c, float dt, bool) override {
    if (remaining < 0) return;
    remaining -= dt;
    if (remaining <= 0) {
      remaining = -1;
      c.request("next");
    }
  }
  bool ready() const override { return remaining < 0; }

 private:
  float remaining = -1;
};

// [data] Waits a UI motion duration (DurationId), then "next".
class TimerDelay : public FlowState {
 public:
  void enter(FlowContext& c) override {
    remaining = c.env.duration(Field(c.state, "DurationId"));
  }
  void update(FlowContext& c, float dt, bool) override {
    if (remaining < 0) return;
    remaining -= dt;
    if (remaining <= 0) {
      remaining = -1;
      c.request("next");
    }
  }
  bool ready() const override { return remaining < 0; }

 private:
  float remaining = -1;
};

// [data] Sends a script event on a channel, then "next".
class ScriptEvent : public FlowState {
 public:
  void enter(FlowContext& c) override {
    const XmlNode* e = c.state.child("Event");
    c.env.scriptEvent(Field(c.state, "Channel"),
                      e ? e->childValue("Type") : std::string(),
                      e ? e->childValue("HashParameter") : std::string());
    c.request("next");
  }
};

// [data] Sends a code event (EventChannel, EventData/data), then "next".
class CodeEvent : public FlowState {
 public:
  void enter(FlowContext& c) override {
    const XmlNode* d = c.state.child("EventData");
    c.env.codeEvent(Field(c.state, "EventChannel"),
                    d ? d->childValue("data") : std::string());
    c.request("next");
  }
};

// [data] Wraps an inner state (InnerState) and sends a code event when it is
// entered or exited (ActionMode ACTION_ON_ENTERING / ACTION_ON_EXITING). Other
// decorators wrap without an event.
class Decorator : public FlowState {
 public:
  Decorator(const XmlNode& state, FlowEnvironment& env) {
    inner = state.child("InnerState");
    if (inner)
      if (const std::string* type = inner->attribute("type"))
        innerState = CreateFlowState(*type, *inner, env);
  }
  void enter(FlowContext& c) override {
    if (Field(c.state, "ActionMode") == "ACTION_ON_ENTERING") send(c);
    if (innerState) {
      FlowContext ic{c.env, c.runtime, c.node, *inner};
      innerState->enter(ic);
    }
  }
  void update(FlowContext& c, float dt, bool leaf) override {
    if (!innerState) return;
    FlowContext ic{c.env, c.runtime, c.node, *inner};
    innerState->update(ic, dt, leaf);
  }
  void exit(FlowContext& c) override {
    if (innerState) {
      FlowContext ic{c.env, c.runtime, c.node, *inner};
      innerState->exit(ic);
    }
    if (Field(c.state, "ActionMode") == "ACTION_ON_EXITING") send(c);
  }
  bool input(FlowContext& c, const std::string& key) override {
    if (!innerState) return false;
    FlowContext ic{c.env, c.runtime, c.node, *inner};
    return innerState->input(ic, key);
  }
  FlowRuntime* nested() override {
    return innerState ? innerState->nested() : nullptr;
  }
  bool ready() const override { return !innerState || innerState->ready(); }

 private:
  void send(FlowContext& c) {
    const XmlNode* d = c.state.child("EventData");
    if (c.state.child("EventChannel"))
      c.env.codeEvent(Field(c.state, "EventChannel"),
                      d ? d->childValue("data") : std::string());
  }
  const XmlNode* inner = nullptr;
  std::unique_ptr<FlowState> innerState;
};

// A native state that decides where to go: it decides once it is the active
// leaf. A transition can pass through it to one of its children
// (account_picker_wrapper's "next" targets
// is_warm_boot/initial_interaction_screen); deciding on entry would then pull
// the flow away from the target.
class Decision : public FlowState {
 public:
  void enter(FlowContext&) override { decided = false; }
  void update(FlowContext& c, float, bool leaf) override {
    if (decided || !leaf) return;
    decided = true;
    std::string key = decide(c);
    if (!key.empty()) c.request(key);
  }

 protected:
  virtual std::string decide(FlowContext& c) = 0;

 private:
  bool decided = false;
};

// [data] A yes/no decision answered by the game, followed through "yes" or
// "no".
class Question : public Decision {
 public:
  explicit Question(std::string type) : type(std::move(type)) {}

 protected:
  std::string decide(FlowContext& c) override {
    return c.env.question(type, c.state) ? "yes" : "no";
  }

 private:
  std::string type;
};

// [exe] StateLanguageSelect: "language_selected" when a supported language is
// set, "next" for the picker (see BootScreens::languageSelect).
class LanguageSelect : public Decision {
 protected:
  std::string decide(FlowContext& c) override {
    return c.env.languageSelect(c.state);
  }
};

// [exe] StateAccountPicker: its update turns "next" into "next_iis"
// (FUN_1427ED280), the account picker screen; "next" when the flow has no such
// link.
class AccountPicker : public Decision {
 protected:
  std::string decide(FlowContext& c) override {
    std::string key = c.env.accountPicker(c.state);
    return c.runtime.handles(c.node, key) ? key : std::string("next");
  }
};

// [exe] StateHUDAdjustments: "next" enters its screen; the pages are the
// screen's business.
class HUDAdjustments : public Decision {
 protected:
  std::string decide(FlowContext& c) override {
    return c.env.hudAdjustments(c.state);
  }
};

// [data] rage__StateAppLauncher: launches an app by AppID (EntryPoint optional)
// and leaves through "exit" when the app closes. An app with a launcher flow
// (FlowEnvironment::appFlow) runs here as a nested flow from EntryPoint
// (settings_launcher_flow's FromBootFlow); otherwise the environment runs the
// app and sends "exit" itself, or declines and the launcher leaves at once.
// Like the decision states, it launches once it is the leaf.
class AppLauncher : public FlowState {
 public:
  void enter(FlowContext&) override {
    started = false;
    child.reset();
  }
  void update(FlowContext& c, float dt, bool leaf) override {
    if (!started) {
      if (!leaf) return;
      started = true;
      app = Field(c.state, "AppID");
      std::string entry = Field(c.state, "EntryPoint"),
                  path = c.env.appFlow(app);
      if (const FlowBlock* block =
              path.empty() ? nullptr : c.env.flowBlock(path)) {
        c.env.appActive(app, true);
        child = std::make_unique<FlowRuntime>(c.env, *block, entry,
                                              c.runtime.level() + 1);
        return;
      }
      if (c.env.launchApp(app, entry)) return;
      c.env.log("flow: app " + app +
                " is not available here; leaving through exit");
      c.request("exit");
      return;
    }
    if (!child) return;
    child->update(dt);
    if (child->finished()) {
      close(c);
      c.request("exit");
    }
  }
  void exit(FlowContext& c) override { close(c); }
  FlowRuntime* nested() override { return child.get(); }

 private:
  void close(FlowContext& c) {
    if (!child) return;
    child.reset();
    c.env.appActive(app, false);
  }
  bool started = false;
  std::string app;
  std::unique_ptr<FlowRuntime> child;
};

class Dialog : public FlowState {
 public:
  void enter(FlowContext& c) override { c.env.showDialog(c.node, c.state); }
  void exit(FlowContext& c) override { c.env.hideDialog(c.node); }
  bool input(FlowContext& c, const std::string& key) override {
    if (key == "accept")
      c.request(c.runtime.handles(c.node, "yes") ? "yes" : "next");
    else if (key == "back")
      c.request(c.runtime.handles(c.node, "no") ? "no" : "back");
    else
      return false;
    return true;
  }
};

// [data] A calibration screen (SDR, HDR, safe zone); accept continues, back
// goes back.
class Calibration : public FlowState {
 public:
  explicit Calibration(std::string type) : type(std::move(type)) {}
  void enter(FlowContext& c) override {
    c.env.showCalibration(type, c.node);
    // A wrapper (sdr_screen_wrapper) hosts its screen as a child state:
    // continue into it at once instead of waiting on an empty screen for input.
    if (!c.node.children.empty()) c.request("next");
  }
  void exit(FlowContext& c) override { c.env.hideCalibration(type); }
  bool input(FlowContext& c, const std::string& key) override {
    if (key == "accept") {
      for (const char* name : {"next", "to_next_screen", "continue", "accept"})
        if (c.runtime.handles(c.node, name)) {
          c.request(name);
          return true;
        }
      return false;
    }
    if (key == "back") {
      c.request("back");
      return true;
    }
    return false;
  }

 private:
  std::string type;
};

// [data] A settings operation (save, apply, restore, refresh), then "next".
class SettingsOperation : public FlowState {
 public:
  explicit SettingsOperation(std::string type) : type(std::move(type)) {}
  void enter(FlowContext& c) override {
    c.env.settings(type, c.state);
    c.request("next");
  }

 private:
  std::string type;
};

// [data] Runs another flow block (Name, a document path) from EntryPoint; its
// exit becomes this state's link request.
class FlowblockHost : public FlowState {
 public:
  void enter(FlowContext& c) override {
    mode = Field(c.state, "HostingMode");
    if (mode != "ACTION_ON_EXITING") start(c);
  }
  void update(FlowContext& c, float dt, bool) override {
    if (!child) return;
    child->update(dt);
    if (child->finished()) {
      std::string exit = child->exitPoint();
      child.reset();
      finished = true;
      // A hosted flow ends the host; an entering flow lets the transition
      // continue.
      if (mode != "ACTION_ON_ENTERING")
        c.request(exit.empty() ? "exit" : exit);
      else
        c.request("next");
    }
  }
  void exit(FlowContext& c) override {
    child.reset();
    if (mode == "ACTION_ON_EXITING" && start(c)) {
      // Leaving runs the flow to its end before the host is gone (pre/postamble
      // flows).
      for (int i = 0; i < 256 && child && !child->finished(); ++i)
        child->update(0.1f);
      child.reset();
    }
  }
  FlowRuntime* nested() override {
    return mode.empty() || mode == "ACTION_ON_ENTERING" ? child.get() : nullptr;
  }
  bool ready() const override {
    return mode != "ACTION_ON_ENTERING" || finished;
  }

 private:
  bool start(FlowContext& c) {
    std::string name = Field(c.state, "Name");
    const FlowBlock* block = c.env.flowBlock(name);
    if (!block) {
      c.env.log("flow: block " + name + " is unavailable");
      finished = true;
      if (mode.empty()) c.request("exit");
      return false;
    }
    child = std::make_unique<FlowRuntime>(
        c.env, *block, Field(c.state, "EntryPoint"), c.runtime.level() + 1);
    return true;
  }
  std::string mode;
  bool finished = false;
  std::unique_ptr<FlowRuntime> child;
};

// States that only hold a place (the activity sentinel marks an activity as
// running).
class Passive : public FlowState {};

// Requests one named link once it is the leaf (used where the engine has a
// policy for a game choice).
class RequestLink : public Decision {
 public:
  explicit RequestLink(std::string key) : key(std::move(key)) {}

 protected:
  std::string decide(FlowContext&) override { return key; }

 private:
  std::string key;
};

// [reconstructed] Not a game state type: a screen the engine draws (Screen
// names it), for reconstructed flows standing in for encrypted ones. The
// screen's result is the link requested; a result this node has no link for
// shows the screen again (back on the first screen).
class EngineScreen : public FlowState {
 public:
  void enter(FlowContext& c) override {
    std::string screen = Field(c.state, "Screen");
    for (int attempt = 0; attempt < 64; ++attempt) {
      std::string link = c.env.engineScreen(screen);
      if (link.empty()) return;  // closing
      if (c.runtime.handles(c.node, link)) {
        c.request(link);
        return;
      }
    }
  }
};
}  // namespace

std::unique_ptr<FlowState> CreateFlowState(const std::string& fullType,
                                           const XmlNode& state,
                                           FlowEnvironment& env) {
  if (fullType.compare(0, 15, "reconstructed__") == 0) {
    if (fullType == "reconstructed__StateEngineScreen")
      return std::make_unique<EngineScreen>();
    return std::make_unique<Question>(
        fullType);  // reconstructed__StateIs* / StateShould*: the game answers
  }
  std::string type = Plain(fullType);
  if (state.child("InnerState")) return std::make_unique<Decorator>(state, env);
  if (type == "StateUIObjectStreamedSceneHost")
    return std::make_unique<SceneHost>();
  if (type == "StateAccountPicker") return std::make_unique<AccountPicker>();
  if (type == "StateAppLauncher") return std::make_unique<AppLauncher>();
  if (type == "StateFlowblockHost") return std::make_unique<FlowblockHost>();
  if (type == "StateLanguageSelect") return std::make_unique<LanguageSelect>();
  if (type == "StateHUDAdjustments") return std::make_unique<HUDAdjustments>();
  if (type == "StateToggleFade") return std::make_unique<ToggleFade>();
  if (type == "StatePlayAnimation") return std::make_unique<PlayAnimation>();
  if (type == "StateTimerDelay") return std::make_unique<TimerDelay>();
  if (type == "StateDispatchScriptEvent")
    return std::make_unique<ScriptEvent>();
  if (type == "StateDispatchCodeEvent") return std::make_unique<CodeEvent>();
  if (type == "StateActivitySentinel") return std::make_unique<Passive>();
  if (type == "StateGenericWarningScreen" || type == "StateModalDialogue" ||
      type == "StateSettingsWarningScreen")
    return std::make_unique<Dialog>();
  if (type == "StateSDRCalibration" || type == "StateHDRCalibration" ||
      type == "StateSafeZoneCalibration")
    return std::make_unique<Calibration>(type);
  if (type == "StateResourceLoader" ||
      type == "StateNonBlockingResourceLoader" ||
      type == "StateSetFeedbackContext" ||
      type == "StateLiveStreamController" || type == "StateSetAudioScene" ||
      type == "StatePauseRenderPhase" || type == "StateEnablePlayerPedInput" ||
      type == "StateDisablePlayerPedInput" || type == "StateDisableAllInputs" ||
      type == "StateDisableBackInput")
    return std::make_unique<PassThrough>();
  if (type.compare(0, 12, "StateRestore") == 0 ||
      type.compare(0, 10, "StateApply") == 0 || type == "StateSaveSettings" ||
      type == "StateRefreshAllSettingsItems")
    return std::make_unique<SettingsOperation>(type);
  static const char* questions[] = {
      "StateIs",         "StateHas",   "StateShould", "StateSettingsRequire",
      "StateHDREnabled", "StateCheck", "StateVerify", "PauseModeDecision"};
  for (const char* q : questions)
    if (type.compare(0, strlen(q), q) == 0)
      return std::make_unique<Question>(type);
  return nullptr;
}

void FlowContext::request(const std::string& key) const {
  runtime.request(node, key);
}

FlowRuntime::FlowRuntime(FlowEnvironment& env, const FlowBlock& block,
                         const std::string& entryPoint, int depth)
    : env(env), flow(block), depth(depth) {
  env.log(Format("flow: %*sstart %s%s", depth * 2, "", block.id.c_str(),
                 entryPoint.empty() ? "" : (" at " + entryPoint).c_str()));
  std::string start = entryPoint.empty() ? "default" : entryPoint;
  for (const auto& entry : block.entries)
    if (entry.first == start) {
      std::vector<const FlowNode*> path = {block.root.get()};
      for (const std::string& id : entry.second) {
        const FlowNode* next = path.back()->child(id);
        if (!next) break;
        path.push_back(next);
      }
      follow(path);
      return;
    }
  follow({block.root.get()});
  if (!entryPoint.empty())
    request(*block.root, entryPoint);  // an entry given as a root link
}

FlowRuntime::~FlowRuntime() {
  while (!active.empty()) exitTop();
}

FlowContext FlowRuntime::context(Active& a) {
  return FlowContext{env, *this, *a.node,
                     a.node->state ? *a.node->state : EmptyState()};
}

void FlowRuntime::enterNode(const FlowNode* node) {
  Active a{node, nullptr};
  if (node->state) {
    a.state = CreateFlowState(node->type, *node->state, env);
    if (!a.state) {
      env.log("flow: state type " + node->type + " (" + node->id +
              ") is not implemented; continuing through next");
      a.state = std::make_unique<PassThrough>();
    }
  } else
    a.state = std::make_unique<Passive>();
  active.push_back(std::move(a));
  env.log(Format("flow: %*senter %s [%s]", depth * 2, "", node->path().c_str(),
                 node->type.c_str()));
  FlowContext c = context(active.back());
  active.back().state->enter(c);
}

void FlowRuntime::exitTop() {
  Active& a = active.back();
  FlowContext c = context(a);
  a.state->exit(c);
  env.log(Format("flow: %*sexit %s", depth * 2, "", a.node->path().c_str()));
  active.pop_back();
}

void FlowRuntime::request(const FlowNode& from, const std::string& key) {
  env.log(Format("request %s from %s", key.c_str(), from.id.c_str()));
  pending.push_back({&from, key});
}

bool FlowRuntime::resolve(const FlowNode* from, const std::string& key,
                          const FlowNode*& target, std::string& exit) const {
  for (const FlowNode* owner = from; owner; owner = owner->parent) {
    const std::vector<std::string>* path = owner->link(key);
    if (!path) continue;
    if (path->size() == 1 && flow.isExit((*path)[0]) &&
        !owner->child((*path)[0])) {
      exit = (*path)[0];
      return true;
    }
    const FlowNode* t = owner;
    for (const std::string& element : *path) {
      t = element == "^" ? t->parent : t->child(element);
      if (!t) return false;
    }
    target = t;
    return true;
  }
  if (flow.isExit(key)) {
    exit = key;
    return true;
  }
  return false;
}

void FlowRuntime::transition(const FlowNode* target) {
  std::vector<const FlowNode*> path;
  for (const FlowNode* n = target; n; n = n->parent)
    path.insert(path.begin(), n);
  follow(path);
}

void FlowRuntime::follow(const std::vector<const FlowNode*>& path) {
  size_t common = 0;
  while (common < active.size() && common < path.size() &&
         active[common].node == path[common])
    ++common;
  if (common == path.size() && common == active.size() && common) {
    // A transition that resolves back to the state already active would exit
    // and re-enter it (and lose whatever was on screen); ignore it instead.
    env.log("flow: " + path.back()->path() +
            " is already active; transition ignored");
    return;
  }
  while (active.size() > common) exitTop();
  entering.assign(path.begin() + std::ptrdiff_t(common), path.end());
  continueEntering();
}

void FlowRuntime::continueEntering() {
  while (!entering.empty() &&
         (active.empty() || active.back().state->ready())) {
    const FlowNode* node = entering.front();
    entering.erase(entering.begin());
    enterNode(node);
  }
}

void FlowRuntime::update(float dt) {
  if (done) return;
  for (size_t i = 0; i < active.size(); ++i) {
    FlowContext c = context(active[i]);
    active[i].state->update(c, dt, i + 1 == active.size());
  }
  continueEntering();
  for (int guard = 0; !pending.empty() && !done && guard < 64; ++guard) {
    auto request = pending.front();
    pending.erase(pending.begin());
    bool live = false;
    for (const Active& a : active) live |= a.node == request.first;
    if (!live) continue;
    if (request.second == "next") {
      // Continuing is the transition path's business while one is being
      // entered, and only the leaf continues.
      if (!entering.empty() || request.first != active.back().node) continue;
      if (!request.first->link("next")) {
        if (!request.first->children.empty())
          transition(request.first->children.front().get());
        continue;
      }
    }
    const FlowNode* target = nullptr;
    std::string exit;
    if (!resolve(request.first, request.second, target, exit)) {
      env.log(Format("flow: %*s%s requested '%s', which no link handles",
                     depth * 2, "", request.first->path().c_str(),
                     request.second.c_str()));
      continue;
    }
    if (target == request.first) {
      env.log(
          Format("flow: %*s%s requested '%s', which targets itself; skipped",
                 depth * 2, "", request.first->path().c_str(),
                 request.second.c_str()));
      continue;
    }
    if (!exit.empty()) {
      env.log(Format("flow: %*sleave %s through %s", depth * 2, "",
                     flow.id.c_str(), exit.c_str()));
      while (!active.empty()) exitTop();
      done = true;
      exitId = exit;
      break;
    }
    transition(target);
    // States entered by this transition may request at once (pass-through
    // states).
    for (size_t i = 0; i < active.size(); ++i) {
      FlowContext c = context(active[i]);
      active[i].state->update(c, 0, i + 1 == active.size());
    }
    continueEntering();
  }
}

void FlowRuntime::input(const std::string& key) {
  if (active.empty()) return;
  Active& leafState = active.back();
  if (FlowRuntime* inner = leafState.state->nested()) {
    inner->input(key);
    return;
  }
  FlowContext c = context(leafState);
  if (!leafState.state->input(c, key)) request(*leafState.node, key);
}

std::string FlowRuntime::describe() const {
  std::string s = flow.id + ":";
  for (size_t i = 0; i < active.size(); ++i)
    s += (i ? "/" : "") + active[i].node->id;
  if (!active.empty())
    if (FlowRuntime* inner = active.back().state->nested())
      s += " > " + inner->describe();
  return s;
}

std::unique_ptr<FlowBlock> LoadFlowBlock(const UiDocuments* documents,
                                         const std::string& path,
                                         const std::wstring& engineData,
                                         std::string& source) {
  std::string status = documents ? documents->status(UiDocuments::Hash(path))
                                 : "not looked up (no content table)";
  if (std::unique_ptr<FlowBlock> block =
          documents ? FlowBlock::Parse(documents->load(path)) : nullptr) {
    source = status == "readable"
                 ? "package"
                 : "decrypted copy (the package's is " + status + ")";
    return block;
  }
  std::string name = path.substr(path.find_last_of('/') + 1);
  std::wstring file = engineData + Widen(name) + L".xml";
  HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ,
                              nullptr, OPEN_EXISTING, 0, nullptr);
  if (handle == INVALID_HANDLE_VALUE) {
    source = status;
    return nullptr;
  }
  LARGE_INTEGER size{};
  GetFileSizeEx(handle, &size);
  std::vector<u8> bytes(size_t(size.QuadPart));
  DWORD got = 0;
  ReadFile(handle, bytes.data(), DWORD(bytes.size()), &got, nullptr);
  CloseHandle(handle);
  std::unique_ptr<FlowBlock> block =
      FlowBlock::Parse(ParseXml(bytes, Narrow(file)));
  source = block ? "reconstruction " + Narrow(file) +
                       " (the package's copy is " + status + ")"
                 : "unreadable reconstruction " + Narrow(file);
  return block;
}

}  // namespace rage9re

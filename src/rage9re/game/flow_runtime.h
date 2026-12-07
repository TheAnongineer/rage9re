// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The fwui flow engine: runs a FlowBlock (rage/UiFlow.h) as a hierarchical
// state machine.
//   - The active states form a path from the block's root to a leaf. A state
//   stays active while
//     any descendant is active (a scene host stays on screen while its child
//     states run).
//   - A state requests a link by key ("next", "back", "yes", "no", a screen's
//   own keys...). The
//     key is looked up in the requesting node's LinkMap, then its ancestors';
//     the target path is resolved relative to the node that owns the map ("^" =
//     parent, a name = that child). A target that names one of the block's exit
//     points leaves the block.
//   - A transition exits the active states below the common ancestor (leaf
//   first) and enters the
//     states from there down to the target one at a time: each must be ready
//     (its fade finished, its resources loaded, its entering flow done) before
//     the next is entered. Targeting an active ancestor resumes it.
//   - "next" from the leaf follows its own "next" link, else enters its first
//   child (loaders,
//     fades and hosts chain this way). Entry points are explicit paths from the
//     root.
//   - rage__StateFlowblockHost runs another flow block (by path) as a nested
//   runtime; when it
//     leaves through an exit point, the host requests that exit's key.
//     HostingMode ACTION_ON_ENTERING runs the nested flow while the host is
//     entered (then continues), ACTION_ON_EXITING runs it when the host is
//     left.
// Executable reference: the game's top-level application state machine
// (FUN_1453ebfe0) ticks the UI framework from its main-loop state; the state
// classes are registered by the joaat of their names (parser records in .data,
// e.g. StateToggleFade at 0x146917358). Behaviour of each state type here:
// "data" = derived from the type's fields and the links flows give it; "exe" =
// read from the executable's implementation.
#ifndef RAGE9RE_GAME_FLOW_RUNTIME_H_
#define RAGE9RE_GAME_FLOW_RUNTIME_H_
#include <functional>
#include <map>

#include "rage9re/rage/ui_flow.h"

namespace rage9re {

// What the flow engine asks of the game: showing scenes, fades, events,
// dialogs, settings.
class FlowEnvironment {
 public:
  virtual ~FlowEnvironment() = default;
  // Nested flow blocks by path (cached by the environment); null when
  // unavailable.
  virtual const FlowBlock* flowBlock(const std::string& path) = 0;
  virtual void log(const std::string& line) { Log("%s", line.c_str()); }
  // Test aid (--boot-auto): full-screen scenes advance by themselves. Off by
  // default, so real screens wait for the player.
  virtual bool autoAdvance() { return false; }
  virtual void showScene(const FlowNode&, const XmlNode& /*state*/) {}
  virtual void hideScene(const FlowNode&, const XmlNode& /*state*/) {}
  virtual void fade(float /*seconds*/, bool /*aboveTop*/) {}
  virtual void scriptEvent(const std::string& /*channel*/,
                           const std::string& /*type*/,
                           const std::string& /*parameter*/) {}
  virtual void codeEvent(const std::string& /*channel*/,
                         const std::string& /*data*/) {}
  virtual float duration(const std::string& /*durationId*/) { return 0.3f; }
  // StatePlayAnimation: plays an animation node graph (Animation, a document
  // path such as boot_flow_new/animations/boot_flow_exit) on the screen on
  // display; returns its length in seconds (0 when it cannot be played).
  virtual float playAnimation(const std::string& /*path*/) { return 0; }
  // A yes/no state's answer (StateIsNetworkGameInProgress, StateHDREnabled,
  // ...).
  virtual bool question(const std::string& /*type*/, const XmlNode& /*state*/) {
    return false;
  }
  // StateLanguageSelect: the link to follow ("next" shows the picker;
  // "language_selected" continues with the saved language; "failed" is the
  // error path).
  virtual std::string languageSelect(const XmlNode& /*state*/) {
    return "next";
  }
  // StateAccountPicker: the link it requests on entry. The exe's state stays on
  // screen every boot (narration toggle, "profile_selected" on confirmation);
  // "next" enters its screen path.
  virtual std::string accountPicker(const XmlNode& /*state*/) { return "next"; }
  // StateHUDAdjustments: "next" shows the navigation/text-size/subtitles
  // screen. The exe's state has no skip test; it leaves with "back" or
  // "to_next_screen" from its pages.
  virtual std::string hudAdjustments(const XmlNode& /*state*/) {
    return "next";
  }
  // rage__StateAppLauncher: the document path of an app's launcher flow (AppID
  // settings_menu: settings_menu/settings_launcher_flow), "" when the app has
  // none here. The launcher runs it as a nested flow from its EntryPoint and
  // leaves through "exit" when it ends; appActive reports the app opening and
  // closing (rage__StateIsAppActive).
  virtual std::string appFlow(const std::string& /*appId*/) {
    return std::string();
  }
  virtual void appActive(const std::string& /*appId*/, bool /*active*/) {}
  // An app without a launcher flow: true when the environment runs it (AppID,
  // EntryPoint) and sends "exit" to the launcher when it closes; false leaves
  // through "exit" at once.
  virtual bool launchApp(const std::string& /*appId*/,
                         const std::string& /*entryPoint*/) {
    return false;
  }
  // Dialog states (warning screens, modal dialogues): show / hide.
  virtual void showDialog(const FlowNode&, const XmlNode& /*state*/) {}
  virtual void hideDialog(const FlowNode&) {}
  // Calibration states (SDR, HDR, safe zone).
  virtual void showCalibration(const std::string& /*type*/, const FlowNode&) {}
  virtual void hideCalibration(const std::string& /*type*/) {}
  // Settings operations (save, apply, restore ...).
  virtual void settings(const std::string& /*type*/, const XmlNode& /*state*/) {
  }
  // [reconstructed] A screen the engine draws itself
  // (reconstructed__StateEngineScreen, used only by reconstructed flows): runs
  // it and returns the link to follow ("next", "back"), or "" when the game is
  // closing.
  virtual std::string engineScreen(const std::string& /*screen*/) {
    return "next";
  }
};

class FlowRuntime;

struct FlowContext {
  FlowEnvironment& env;
  FlowRuntime& runtime;
  const FlowNode& node;
  const XmlNode& state;  // the state's fields (an inner state for decorators)
  void request(const std::string& key) const;
};

class FlowState {
 public:
  virtual ~FlowState() = default;
  virtual void enter(FlowContext&) {}
  virtual void update(FlowContext&, float /*dt*/, bool /*leaf*/) {}
  virtual void exit(FlowContext&) {}
  // Input reaching this state while it is the leaf; returns true when consumed.
  virtual bool input(FlowContext&, const std::string& /*key*/) { return false; }
  virtual FlowRuntime* nested() { return nullptr; }
  // Whether the state has finished entering (a transition path continues past
  // it only then).
  virtual bool ready() const { return true; }
};

class FlowRuntime {
 public:
  FlowRuntime(FlowEnvironment& env, const FlowBlock& block,
              const std::string& entryPoint = std::string(), int depth = 0);
  ~FlowRuntime();
  FlowRuntime(const FlowRuntime&) = delete;
  FlowRuntime& operator=(const FlowRuntime&) = delete;

  void update(float dt);
  // Input for the active leaf (a nested flow's leaf first): a screen link key,
  // "back", "accept".
  void input(const std::string& key);
  // A link request from a node (queued; resolved on the next update).
  void request(const FlowNode& from, const std::string& key);
  bool finished() const { return done; }
  const std::string& exitPoint() const { return exitId; }
  const FlowBlock& block() const { return flow; }
  // The active path, outermost first, nested flows included ("block:id/id >
  // block:id").
  std::string describe() const;
  const FlowNode* leaf() const {
    return active.empty() ? nullptr : active.back().node;
  }
  // Whether a request for key from node would be handled (a link or an exit
  // point).
  bool handles(const FlowNode& from, const std::string& key) const {
    const FlowNode* target = nullptr;
    std::string exit;
    return resolve(&from, key, target, exit);
  }
  // A key that resolves to the node itself (an ancestor's "next" pointing back
  // at the current screen); following it would only re-enter the same state.
  bool selfLoop(const FlowNode& from, const std::string& key) const {
    const FlowNode* target = nullptr;
    std::string exit;
    return resolve(&from, key, target, exit) && target == &from;
  }
  int level() const { return depth; }

 private:
  struct Active {
    const FlowNode* node;
    std::unique_ptr<FlowState> state;
  };
  void enterNode(const FlowNode* node);
  void exitTop();
  void continueEntering();
  void follow(const std::vector<const FlowNode*>& path);
  bool resolve(const FlowNode* from, const std::string& key,
               const FlowNode*& target, std::string& exit) const;
  void transition(const FlowNode* target);
  FlowContext context(Active& a);

  FlowEnvironment& env;
  const FlowBlock& flow;
  std::vector<Active> active;
  std::vector<std::pair<const FlowNode*, std::string>> pending;
  std::vector<const FlowNode*>
      entering;  // the rest of the current transition path
  bool done = false;
  std::string exitId;
  int depth = 0;
};

// The state behaviour for a type, or null when the type is not implemented.
std::unique_ptr<FlowState> CreateFlowState(const std::string& type,
                                           const XmlNode& state,
                                           FlowEnvironment& env);

// A flow block by document path: the package's document (or the user's
// decrypted copy), else a reconstruction in assets\data named after the path's
// last element (<name>.xml, a rage__fwuiFlowBlock in XML). source says which
// was used; null when neither exists.
std::unique_ptr<FlowBlock> LoadFlowBlock(const UiDocuments* documents,
                                         const std::string& path,
                                         const std::wstring& engineData,
                                         std::string& source);
}  // namespace rage9re

#endif  // RAGE9RE_GAME_FLOW_RUNTIME_H_

// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/game/boot_flow.h"

#include <atomic>
#include <cmath>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <objbase.h>
#include <thread>
#include <wincodec.h>
#include <xinput.h>

#include "rage9re/core/xml.h"
#include "rage9re/game/flow_runtime.h"
#include "rage9re/game/movie_player.h"
#include "rage9re/game/movie_view.h"
#include "rage9re/game/world_view.h"
#include "rage9re/rage/content_table.h"
#include "rage9re/scaleform/avm2.h"

namespace rage9re {

namespace {

const u32 White = Rgba(255, 255, 255), Dim = Rgba(255, 255, 255, 170);

// ---- setup.xml
// ---------------------------------------------------------------------------------

std::wstring SetupPath() { return UserDataDirectory() + L"\\setup.xml"; }

int Attribute(const XmlNode& node, const char* name, int fallback) {
  const std::string* v = node.attribute(name);
  return v ? atoi(v->c_str()) : fallback;
}

// The first element with type="..." in a UI document (animation-stage tree).
const XmlNode* FindType(const XmlNode& node, const char* type) {
  if (const std::string* t = node.attribute("type"))
    if (*t == type) return &node;
  for (const auto& child : node.children)
    if (const XmlNode* found = FindType(*child, type)) return found;
  return nullptr;
}

// ---- images
// ------------------------------------------------------------------------------------

// A PNG (or any WIC format) as RGBA8.
bool LoadImageFile(const std::wstring& path, u32& width, u32& height,
                   std::vector<u8>& rgba) {
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  IWICImagingFactory* factory = nullptr;
  IWICBitmapDecoder* decoder = nullptr;
  IWICBitmapFrameDecode* frame = nullptr;
  IWICFormatConverter* converter = nullptr;
  bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                                       CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&factory))) &&
            SUCCEEDED(factory->CreateDecoderFromFilename(
                path.c_str(), nullptr, GENERIC_READ,
                WICDecodeMetadataCacheOnLoad, &decoder)) &&
            SUCCEEDED(decoder->GetFrame(0, &frame)) &&
            SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
            SUCCEEDED(converter->Initialize(frame, GUID_WICPixelFormat32bppRGBA,
                                            WICBitmapDitherTypeNone, nullptr, 0,
                                            WICBitmapPaletteTypeCustom)) &&
            SUCCEEDED(converter->GetSize(&width, &height));
  if (ok) {
    rgba.resize(size_t(width) * height * 4);
    ok = SUCCEEDED(converter->CopyPixels(nullptr, width * 4, UINT(rgba.size()),
                                         rgba.data()));
  }
  for (IUnknown* p :
       std::initializer_list<IUnknown*>{converter, frame, decoder, factory})
    if (p) p->Release();
  return ok;
}

// ---- the stinger
// -------------------------------------------------------------------------------

struct FindWindowContext {
  DWORD process;
  HWND found;
};

BOOL CALLBACK FindProcessWindow(HWND hwnd, LPARAM parameter) {
  auto* context = reinterpret_cast<FindWindowContext*>(parameter);
  DWORD owner = 0;
  GetWindowThreadProcessId(hwnd, &owner);
  if (owner == context->process && IsWindowVisible(hwnd)) {
    context->found = hwnd;
    return FALSE;
  }
  return TRUE;
}

// The settings menu's tabs and rows. The row structure/order/ranges come from
// the native reflection records exported to assets\data\settings_native.xml;
// the old settings_catalog.xml is only a metadata fallback for
// option/description/preview text.
struct SettingRow {
  std::string kind, key, requires;  // native row type; Header is a section row
  std::string opens;  // an Action that opens a screen ("brightness")
  u32 label = 0, value = 0;
  u32 converter = 0, transition = 0, extra = 0, icon = 0, condition = 0;
  std::vector<u32> options, descriptions;
  std::vector<std::string> previews;
  double min = 0, max = 0, step = 1, def = 0;
  bool floatRange = false;
  bool locked = false;
};

struct SettingTab {
  u32 label = 0;
  std::string layout = "DEFAULT";
  std::vector<SettingRow> rows;
};

std::vector<u32> HashList(const std::string* text) {
  std::vector<u32> out;
  if (!text) return out;
  size_t at = 0;
  while (at < text->size()) {
    size_t end = text->find(' ', at);
    if (end == std::string::npos) end = text->size();
    if (end > at)
      out.push_back(
          u32(strtoul(text->substr(at, end - at).c_str(), nullptr, 16)));
    at = end + 1;
  }
  return out;
}

std::vector<SettingTab> LoadSettingsCatalog(const std::wstring& path) {
  std::vector<SettingTab> tabs;
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    Log("Settings: %s not found; no settings menu.", Narrow(path).c_str());
    return tabs;
  }
  std::vector<u8> bytes((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
  std::unique_ptr<XmlNode> root = ParseXml(bytes, Narrow(path));
  const u32 Off = 0x7D23A14Cu,
            On = 0x89F6A43Eu;  // the settings bank's Off and On
  for (const XmlNode* t : root->all("Tab")) {
    SettingTab tab;
    std::vector<u32> tabLabel = HashList(t->attribute("label"));
    tab.label = tabLabel.empty() ? 0 : tabLabel.front();
    if (const std::string* layout = t->attribute("layout"))
      if (!layout->empty()) tab.layout = *layout;
    for (const auto& r : t->children) {
      SettingRow row;
      row.kind = r->name;
      auto text = [&](const char* name) {
        const std::string* v = r->attribute(name);
        return v ? *v : std::string();
      };
      auto number = [&](const char* name) { return atof(text(name).c_str()); };
      auto flag = [&](const char* name) {
        return text(name) == "true" || text(name) == "1";
      };
      auto hash = [&](const char* name) {
        return u32(strtoul(text(name).c_str(), nullptr, 16));
      };
      row.key = text("key");
      row.opens = text("opens");
      row.requires = text("requires");
      row.locked = flag("locked");
      row.floatRange = flag("float");
      row.converter = hash("converter");
      row.transition = hash("transition");
      row.extra = hash("extra");
      row.icon = hash("icon");
      row.condition = hash("condition");
      std::vector<u32> label = HashList(r->attribute("label"));
      row.label = label.empty() ? 0 : label.front();
      std::vector<u32> value = HashList(r->attribute("value"));
      row.value = value.empty() ? 0 : value.front();
      row.options = HashList(r->attribute("options"));
      row.descriptions = HashList(r->attribute("descriptions"));
      if (row.descriptions.empty())
        row.descriptions = HashList(r->attribute("description"));
      std::string previews = text("previews");
      for (size_t at = 0; at < previews.size();) {
        size_t end = previews.find(' ', at);
        if (end == std::string::npos) end = previews.size();
        if (end > at)
          row.previews.push_back("settings_menu_" +
                                 previews.substr(at, end - at));
        at = end + 1;
      }
      row.min = number("min");
      row.max = number("max");
      row.step = number("step");
      if (row.step <= 0) row.step = 1;
      row.def = number("default");
      if (row.kind == "Toggle" || row.kind == "RadioToggle") {
        row.options = {Off, On};
        row.def = text("default") == "on" || text("default") == "1" ? 1 : 0;
        row.min = 0;
        row.max = 1;
        row.step = 1;
      } else if (row.kind == "Stepper" || row.kind == "StepperRaw" ||
                 row.kind == "StepperNoLabel" || row.kind == "Dropdown" ||
                 row.kind == "HudElement" || row.kind == "LanguageSelect") {
        if (!row.options.empty()) {
          row.max = double(row.options.size()) - 1;
          row.step = 1;
        } else if (row.max <= row.min) {
          row.max = row.min;
        }
      } else if (row.kind == "Slider" || row.kind == "GraphicsPreset") {
        if (row.max < row.min) row.max = row.min;
      }
      if (row.kind == "Header" || row.label) tab.rows.push_back(row);
    }
    tabs.push_back(tab);
  }
  Log("Settings: %zu tabs from %s.", tabs.size(), Narrow(path).c_str());
  return tabs;
}

// MurmurHash3 x64-128 (seed 0), low 64 bits: the content table's name_hash64 of
// a mount path with its extension removed (e.g. "data/lang/american_final").
u64 Murmur64(const std::string& text) {
  const u64 c1 = 0x87C37B91114253D5ull, c2 = 0x4CF5AD432745937Full;
  u64 h1 = 0, h2 = 0;
  const u8* data = reinterpret_cast<const u8*>(text.data());
  const size_t length = text.size(), blocks = length / 16;
  for (size_t i = 0; i < blocks; ++i) {
    u64 k1 = Load<u64>(data + i * 16), k2 = Load<u64>(data + i * 16 + 8);
    k1 *= c1;
    k1 = (k1 << 31) | (k1 >> 33);
    k1 *= c2;
    h1 ^= k1;
    h1 = (h1 << 27) | (h1 >> 37);
    h1 += h2;
    h1 = h1 * 5 + 0x52DCE729;
    k2 *= c2;
    k2 = (k2 << 33) | (k2 >> 31);
    k2 *= c1;
    h2 ^= k2;
    h2 = (h2 << 31) | (h2 >> 33);
    h2 += h1;
    h2 = h2 * 5 + 0x38495AB5;
  }
  u64 k1 = 0, k2 = 0;
  const u8* tail = data + blocks * 16;
  const size_t rest = length & 15;
  for (size_t i = 0; i < rest; ++i) {
    if (i < 8)
      k1 |= u64(tail[i]) << (8 * i);
    else
      k2 |= u64(tail[i]) << (8 * (i - 8));
  }
  if (rest > 8) {
    k2 *= c2;
    k2 = (k2 << 33) | (k2 >> 31);
    k2 *= c1;
    h2 ^= k2;
  }
  if (rest > 0) {
    k1 *= c1;
    k1 = (k1 << 31) | (k1 >> 33);
    k1 *= c2;
    h1 ^= k1;
  }
  h1 ^= length;
  h2 ^= length;
  h1 += h2;
  h2 += h1;
  auto fmix = [](u64 k) {
    k ^= k >> 33;
    k *= 0xFF51AFD7ED558CCDull;
    k ^= k >> 33;
    k *= 0xC4CEB9FE1A85EC53ull;
    k ^= k >> 33;
    return k;
  };
  return fmix(h1) + fmix(h2);
}

// An inline input token (~INPUT_FRONTEND_ACCEPT~) to the button glyph the
// input_icons movie has.
std::string FrontendGlyph(const std::string& token) {
  std::string code = token.substr(0, token.find('|'));
  static const std::map<std::string, std::string> named = {
      {"INPUT_FRONTEND_ACCEPT", "A"},   {"INPUT_FRONTEND_CANCEL", "B"},
      {"INPUT_FRONTEND_X", "X"},        {"INPUT_FRONTEND_Y", "Y"},
      {"INPUT_FRONTEND_LB", "LB"},      {"INPUT_FRONTEND_LT", "LT"},
      {"INPUT_FRONTEND_RB", "RB"},      {"INPUT_FRONTEND_RT", "RT"},
      {"INPUT_FRONTEND_PAUSE", "Menu"}, {"INPUT_FRONTEND_SELECT", "View"},
      {"INPUT_FRONTEND_LS", "LS"},      {"INPUT_FRONTEND_RS", "RS"}};
  auto it = named.find(code);
  if (it != named.end()) return it->second;
  if (code.compare(0, 6, "INPUT_") == 0 && code.size() > 6 &&
      isdigit((unsigned char)code[6]))
    return "#" + code.substr(6);
  return std::string();
}

// The prompt button of a screen input message.
std::string PromptButton(const std::string& message) {
  if (message.find("Accept") != std::string::npos) return "A";
  if (message.find("Back") != std::string::npos ||
      message.find("Cancel") != std::string::npos)
    return "B";
  if (message.find("ExitMenu") != std::string::npos ||
      message.find("Pause") != std::string::npos)
    return "Menu";
  if (message.find("MenuOption") != std::string::npos) return "View";
  if (message.find("ResetDefaultSingle") != std::string::npos) return "X";
  if (message.find("ResetDefault") != std::string::npos ||
      message.find("ToAccountPicker") != std::string::npos)
    return "Y";
  return "X";
}

// The local profile's display name (the account picker shows the signed-in
// player's name).
std::string LocalPlayerName() {
  wchar_t name[256];
  DWORD n = GetEnvironmentVariableW(L"USERNAME", name,
                                    DWORD(sizeof name / sizeof name[0]));
  return n > 0 && n < sizeof name / sizeof name[0]
             ? Narrow(std::wstring(name, n))
             : std::string("Player");
}

class BootScreens : public FlowEnvironment {
 public:
  BootScreens(BootContext& c, const BootOptions& o, BootSetup& s)
      : c(c), options(o), setup(s) {
    continueLabel = c.game.find("IB_CONTINUE");
    backLabel = c.game.find("IB_BACK");
    adjustLabel = c.game.find("IB_ADJUST");
    restoreLabel = c.game.find("MO_RDF_SINGLE");
    settingsLabel = c.game.find("IB_SETTINGS");
  }
  bool run();
  bool runOnly(const std::string& screen);

  // The flow environment of the boot_flow app.
  const FlowBlock* flowBlock(const std::string& path) override;
  bool autoAdvance() override { return options.autoAccept; }
  bool question(const std::string& type, const XmlNode& state) override;
  std::string languageSelect(const XmlNode& state) override;
  std::string accountPicker(const XmlNode& state) override;
  std::string hudAdjustments(const XmlNode& state) override;
  std::string appFlow(const std::string& appId) override;
  void appActive(const std::string& appId, bool active) override;
  float playAnimation(const std::string& path) override;
  void settings(const std::string& type, const XmlNode& state) override;
  std::string engineScreen(const std::string& screen) override;
  // Real flow scene hosts: the state's SceneName is an RBF0 UI document (fwui)
  // drawn while the host is active, with input following the host's links.
  void showScene(const FlowNode& node, const XmlNode& state) override;
  void hideScene(const FlowNode& node, const XmlNode& state) override;

 private:
  bool sequence();        // the startup sequencer (FUN_141d83960)
  bool runBootFlowApp();  // step 0xD: the boot_flow app until it leaves
  bool firstBoot = false, closing = false;
  std::string activeLanguage = "en";  // the text bank currently loaded (c.game)
  std::unique_ptr<UiDocuments> documents;
  std::map<std::string, std::unique_ptr<FlowBlock>> blocks;
  std::map<std::string, std::unique_ptr<XmlNode>> prefabs;
  // The scene host currently on screen (a real boot_flow state).
  std::unique_ptr<XmlNode> sceneDoc;
  std::unique_ptr<UiView> sceneView;
  UiData sceneData;
  std::string scenePath, sceneMovie;
  const FlowNode* sceneNode = nullptr;
  // Scenes under the current one whose states are still active, bottom first: a
  // scene shown while another is on screen goes on top of it (the settings
  // host, the settings screen in its page panel, the brightness screen over
  // both); hiding the top one brings back the one below.
  struct StackedScene {
    const FlowNode* node = nullptr;
    std::unique_ptr<XmlNode> doc;
    std::unique_ptr<UiView> view;
    UiData data;
    std::string path, parent;
  };
  std::vector<StackedScene> sceneStack;
  // The scene data of a scene document on screen (current or below), null when
  // it is not shown.
  UiData* sceneDataOf(const std::string& path);
  // Apps running (rage__StateIsAppActive): boot_flow while the startup runs,
  // the apps it launches.
  std::vector<std::string> activeApps;
  // The fwui UIMovieView host: boot_flow_new/boot_flow_host names
  // generic_movie. A missing document or movie leaves this null and the
  // authored scenes keep drawing as before.
  std::unique_ptr<MovieView> hostMovie;
  std::unique_ptr<UiView> hostView;
  std::unique_ptr<XmlNode> hostDoc;
  UiData hostData;
  void ensureHostMovie();
  // A scene document that plays a BINK movie (the splash's Stinger) and the
  // link its completion event follows; the movie plays while the scene state is
  // on screen.
  bool sceneStingerPending = false;
  std::string sceneStingerLink;
  bool stickUp = false,
       stickDown = false;  // left stick as menu up/down, edge-triggered
  // Hold-to-repeat for left, right, up, down: seconds held and when the next
  // repeat is due.
  double repeatHeld[4] = {0, 0, 0, 0}, repeatNext[4] = {0, 0, 0, 0};
  ULONGLONG repeatClock = 0;
  bool sceneTraced = false;  // --ui-trace: the current scene's laid-out tree
  bool sceneSlotLogged =
      false;        // where the current scene was placed (once per scene)
  int hudPage = 0;  // StateHUDAdjustments: 0 navigation, 1 UI size, 2 subtitles
  ULONGLONG scenePrevious = 0;

  struct Input {
    bool accept = false, back = false, left = false, right = false, up = false,
         down = false, x = false, y = false, menu = false;
    bool option =
        false;  // View / Back button: the screen's "menu option" hotkey
    bool lb = false,
         rb = false;  // tabs: Q / E, Page Up / Page Down, the shoulder buttons
  };
  // One frame: pump, input, draw on a plain background; false when the window
  // closed or an automated capture finished.
  bool frame(u32 background, const std::function<void(float, float)>& draw,
             Input& input);
  void image(int slot, float x, float y, float w, float h, float alpha,
             float tint = 1);
  void cover(int slot, float imageW, float imageH, float alpha);
  void prompts(const std::vector<std::pair<std::string, std::string>>& items,
               float W, float H, bool stacked = false);
  float richText(Face face, float size, float x, float y, float width,
                 u32 color, const std::string& text);
  void gradient(u32 topLeft, u32 bottomRight, float W, float H);
  // The shared UIScreen setup and element drawing (data screens and real flow
  // scenes).
  void setupView(UiView& view);
  void drawElements(UiView& view, float W, float H, float ps);
  // An item template/prefab by document path, decrypted and cached (UiResources
  // cannot read the encrypted boot_flow prefabs).
  const XmlNode* prefabDocument(const std::string& id);
  // The language screen's choice: load data/lang/<name>_final.rpf's text bank
  // into the live bank (the HudScreen and the session's script commands
  // reference the same object) and save it.
  bool applyLanguage(const std::string& code);

  bool splash();
  bool narration();
  bool loadingArt();
  bool stinger();
  // The stinger movie, made playable in the background while the first screens
  // show: the package's Bink file is copied out of movies.rpf and converted to
  // MP4 once (cached).
  struct StingerJob {
    std::atomic<int> state{0};  // 0 preparing, 1 ready, -1 unavailable
    std::wstring movie;
    std::string error;
  };
  std::shared_ptr<StingerJob> stingerJob;
  void prepareStinger();
  bool choice(int screen, int& value, int& next);
  // StateHUDAdjustments: its data store (title/options/selection/previews).
  void updateHudAdjustments();
  int subtitleOption() const;
  // A screen's prompt bar: the focused control's adjust prompt and hotkeys,
  // then the screen's visible hotkeys ({text, button}).
  std::vector<std::pair<std::string, std::string>> screenPrompts(
      const UiView& view) const;
  // A code event a screen hotkey sends to the native state that owns the
  // screen; true when that state handled it (the hotkey's own flow link is then
  // not followed).
  bool screenEvent(const std::string& event, FlowRuntime& flow);
  // Animation node graphs of the scene states (EnterAnimation, ExitAnimation,
  // StatePlayAnimation): boot_flow_enter / boot_flow_exit tween the screen's
  // Alpha over a UI motion duration.
  struct Tween {
    bool valid = false, quad = false;
    float from = 0, to = 1, seconds = 0.2f;
  };
  std::map<std::string, Tween> tweens;
  Tween tween(const std::string& path);
  // A screen kept on display while its ExitAnimation plays (the next screen's
  // EnterAnimation starts when it ends).
  std::unique_ptr<XmlNode> outgoingDoc;
  std::unique_ptr<UiView> outgoingView;
  UiData outgoingData;
  std::string outgoingParent, outgoingPath;
  float outgoingLeft = 0;
  // The prompt glyphs: the package's input_icons movie (platform_xbsx), one
  // symbol per button.
  struct Glyph {
    std::unique_ptr<SymbolInstance> symbol;
    float box[4] = {0, 0, 0, 0};
  };
  Glyph* glyph(const std::string& button);
  std::map<std::string, std::unique_ptr<Glyph>> glyphs;
  bool brightness(int& next);
  bool subtitles(int& next);
  bool finish(int& next);
  // The settings menu: the package's SCRN_SettingsMenu with the catalogue's
  // tabs and rows.
  bool settingsMenu();
  // Shared provider data used by both the direct SCRN_SettingsMenu path and the
  // native settings_app_host/settings_main scene.
  void publishSettings(UiData& data, int tab, int focusedRow);
  bool settingsInput(const Input& input, UiView& view, std::string& link);
  void loadSettingsValues();
  std::vector<SettingTab> settingsTabs;
  std::map<std::string, double> settingsValues;
  std::map<std::string, std::map<std::string, std::string>> settingsConversions;
  int settingsTab = 0;
  int settingsFocused = -1;
  void drawGlyph(Glyph* g, float cx, float cy, float size);
  // A screen from the UI data (a UIScreen document): drawn by the UI runtime,
  // its hotkeys as the prompt bar and input. link: the flow link of the hotkey
  // pressed ("yes", "no", "start", ...). onInput may adjust the data (and the
  // view) and returns a link to leave the screen with.
  using ScreenInput = std::function<std::string(const Input&, UiView&)>;
  bool dataScreen(const std::string& name, UiData& data, std::string& link,
                  const ScreenInput& onInput);
  void calibration(float W, float H, float alpha = 1);
  void vectorFill(const UiView& view, const UiFillStyle& fill, float x, float y,
                  float w, float h, float radius, float alpha);
  bool legal();

  BootContext& c;
  const BootOptions& options;
  BootSetup& setup;
  std::string continueLabel, backLabel, adjustLabel, restoreLabel,
      settingsLabel;
  int framesShown = 0, autoFrames = 0, scriptFrames = 0;
  size_t scriptAt = 0;
  float pixelScale = 1;
};

bool BootScreens::frame(u32 background,
                        const std::function<void(float, float)>& draw,
                        Input& input) {
  if (!c.window.pump()) return false;
  input = Input();
  Pad pad = c.window.pollPad();
  u16 p = pad.connected ? pad.pressed : 0;
  if (p) Log("Boot: pad button %04X pressed.", p);
  input.accept = c.window.takePressed(VK_RETURN) |
                 c.window.takePressed(VK_SPACE) | ((p & XINPUT_GAMEPAD_A) != 0);
  input.back = c.window.takePressed(VK_ESCAPE) | c.window.takePressed(VK_BACK) |
               ((p & XINPUT_GAMEPAD_B) != 0);
  input.left = c.window.takePressed(VK_LEFT) | c.window.takePressed('A') |
               ((p & XINPUT_GAMEPAD_DPAD_LEFT) != 0);
  input.right = c.window.takePressed(VK_RIGHT) | c.window.takePressed('D') |
                ((p & XINPUT_GAMEPAD_DPAD_RIGHT) != 0);
  input.up = c.window.takePressed(VK_UP) | c.window.takePressed('W') |
             ((p & XINPUT_GAMEPAD_DPAD_UP) != 0);
  input.down = c.window.takePressed(VK_DOWN) | c.window.takePressed('S') |
               ((p & XINPUT_GAMEPAD_DPAD_DOWN) != 0);
  input.x = c.window.takePressed('X') | ((p & XINPUT_GAMEPAD_X) != 0);
  input.y = c.window.takePressed('Y') | ((p & XINPUT_GAMEPAD_Y) != 0);
  input.menu = c.window.takePressed(VK_TAB) | ((p & XINPUT_GAMEPAD_START) != 0);
  input.option = c.window.takePressed('V') | ((p & XINPUT_GAMEPAD_BACK) != 0);
  input.lb = c.window.takePressed('Q') | c.window.takePressed(VK_PRIOR) |
             ((p & XINPUT_GAMEPAD_LEFT_SHOULDER) != 0);
  input.rb = c.window.takePressed('E') | c.window.takePressed(VK_NEXT) |
             ((p & XINPUT_GAMEPAD_RIGHT_SHOULDER) != 0);
  if (pad.connected) {
    bool up = pad.leftY > 0.5f, down = pad.leftY < -0.5f;
    input.up |= up && !stickUp;
    input.down |= down && !stickDown;
    stickUp = up;
    stickDown = down;
  } else {
    stickUp = stickDown = false;
  }
  // Holding a direction repeats it (an adjustable control such as the
  // brightness slider keeps stepping; a list keeps moving): the press is the
  // first step, then after RepeatDelay one step every RepeatRate. The game's
  // own repeat timing is in its input layer (not traced); these are the
  // engine's values.
  {
    const double RepeatDelay = 0.4, RepeatRate = 0.06;
    ULONGLONG tick = GetTickCount64();
    double dt = repeatClock ? (tick - repeatClock) / 1000.0 : 0.0;
    repeatClock = tick;
    const u16 b = pad.connected ? pad.buttons : 0;
    const bool held[4] = {c.window.down(VK_LEFT) || c.window.down('A') ||
                              (b & XINPUT_GAMEPAD_DPAD_LEFT) != 0,
                          c.window.down(VK_RIGHT) || c.window.down('D') ||
                              (b & XINPUT_GAMEPAD_DPAD_RIGHT) != 0,
                          c.window.down(VK_UP) || c.window.down('W') ||
                              (b & XINPUT_GAMEPAD_DPAD_UP) != 0 ||
                              (pad.connected && pad.leftY > 0.5f),
                          c.window.down(VK_DOWN) || c.window.down('S') ||
                              (b & XINPUT_GAMEPAD_DPAD_DOWN) != 0 ||
                              (pad.connected && pad.leftY < -0.5f)};
    bool* step[4] = {&input.left, &input.right, &input.up, &input.down};
    for (int i = 0; i < 4; ++i) {
      if (!held[i]) {
        repeatHeld[i] = repeatNext[i] = 0;
        continue;
      }
      repeatHeld[i] += dt;
      if (*step[i] || repeatNext[i] <= 0) {
        repeatNext[i] =
            repeatHeld[i] +
            RepeatDelay;  // the press itself, or a hold that began unseen
        continue;
      }
      if (repeatHeld[i] >= repeatNext[i]) {
        *step[i] = true;
        repeatNext[i] += RepeatRate;
      }
    }
  }
  if (!options.input.empty() && ++scriptFrames % 15 == 0 &&
      scriptAt < options.input.size()) {
    size_t end = options.input.find(',', scriptAt);
    std::string key = options.input.substr(scriptAt, end == std::string::npos
                                                         ? std::string::npos
                                                         : end - scriptAt);
    scriptAt = end == std::string::npos ? options.input.size() : end + 1;
    if (key == "accept")
      input.accept = true;
    else if (key == "back")
      input.back = true;
    else if (key == "left")
      input.left = true;
    else if (key == "right")
      input.right = true;
    else if (key == "up")
      input.up = true;
    else if (key == "down")
      input.down = true;
    else if (key == "x")
      input.x = true;
    else if (key == "y")
      input.y = true;
    else if (key == "menu")
      input.menu = true;
    else if (key == "lb")
      input.lb = true;
    else if (key == "rb")
      input.rb = true;
  }
  if (options.autoAccept && ++autoFrames >= 60) {
    autoFrames = 0;
    input.accept = true;
  }
  if (c.window.takeResized()) c.renderer.resized();
  if (c.window.minimized()) {
    Sleep(30);
    return true;
  }
  RECT client{};
  GetClientRect(c.window.handle(), &client);
  float pw = float(std::max<LONG>(1, client.right)),
        ph = float(std::max<LONG>(1, client.bottom));
  pixelScale = ph / 1080;
  c.hud.begin(pw, ph);
  c.vectors.begin(pw, ph);
  draw(c.hud.width(), c.hud.height());
  c.library.upload(c.renderer);
  c.renderer.setWorldVisible(false, (background & 255) / 255.0f,
                             ((background >> 8) & 255) / 255.0f,
                             ((background >> 16) & 255) / 255.0f);
  bool automated = !options.onlyScreen.empty();
  bool last = automated && ++framesShown >= std::max(1, options.frames);
  Capture capture;
  WorldFrame world;
  c.renderer.draw(world, last ? &capture : nullptr, &c.hud.vertices(),
                  &c.vectors.scene());
  if (last) {
    if (!options.capturePath.empty() && !capture.bgra.empty()) {
      SaveBmp(options.capturePath, capture.width, capture.height, capture.bgra);
      Log("Boot screen %s saved to %s", options.onlyScreen.c_str(),
          Narrow(options.capturePath).c_str());
    }
    return false;
  }
  return true;
}

// An image texture (slot) over a rectangle in HUD units.
void BootScreens::image(int slot, float x, float y, float w, float h,
                        float alpha, float tint) {
  if (slot < 0 || w <= 0 || h <= 0) return;
  float s = pixelScale;
  x *= s, y *= s, w *= s, h *= s;
  VectorParams p;
  p.gradient[0] = 1 / w;
  p.gradient[1] = 0;
  p.gradient[2] = 0;
  p.gradient[3] = 1 / h;
  p.gradientT[0] = -x / w;
  p.gradientT[1] = -y / h;
  p.gradientT[2] = 4;
  p.rows[0] = float(slot);
  p.mul[0] = p.mul[1] = p.mul[2] = tint;
  p.mul[3] = alpha;
  c.vectors.polygon({{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}}, p);
}

// An image filling the screen (cropped to keep its aspect).
void BootScreens::cover(int slot, float imageW, float imageH, float alpha) {
  float W = c.hud.width(), H = c.hud.height();
  float k = std::max(W / imageW, H / imageH);
  image(slot, (W - imageW * k) / 2, (H - imageH * k) / 2, imageW * k,
        imageH * k, alpha);
}

void BootScreens::gradient(u32 topLeft, u32 bottomRight, float W, float H) {
  auto mix = [](u32 a, u32 b) {
    u32 r = 0;
    for (int i = 0; i < 4; ++i)
      r |= ((((a >> (8 * i)) & 255) + ((b >> (8 * i)) & 255)) / 2) << (8 * i);
    return r;
  };
  u32 middle = mix(topLeft, bottomRight);
  c.hud.gradientRect(0, 0, W, H, topLeft, middle, middle, bottomRight);
}

// Button prompts along the bottom right ("CONTINUE (A)   BACK (B)").
// The prompt bar (native): each prompt's label
// (BUTTON_PROMPT_TEXT_NEUTRAL_ENABLED: $Font16, upper case) followed by its
// button, in a row at the bottom right or stacked there. The prompt bar
// (native): each prompt's label (BUTTON_PROMPT_TEXT_NEUTRAL_ENABLED: $Font16,
// upper case, an outline) followed by its button glyph from the package's
// input_icons movie, in a row at the bottom right or stacked there. Sizes and
// spacing are measured from the footage.
void BootScreens::prompts(
    const std::vector<std::pair<std::string, std::string>>& items, float W,
    float H, bool stacked) {
  float size = 26;
  Face face = Face::Title;
  UiTextStyle ts;
  const HudScreen& h = c.hudScreen;
  u32 outline = Rgba(20, 16, 24);
  float ring = 1.5f;
  if (h.uiStyles().loaded() &&
      h.uiStyles().text("BUTTON_PROMPT_TEXT_NEUTRAL_ENABLED", 2, ts)) {
    face = h.uiSubstitutes().font(ts.font);
    size = ts.size / 2.0f;  // 4K units -> the 1080-unit HUD
    u32 rgb = 0;
    if (ts.outlineSize > 0 && h.uiSubstitutes().color(ts.outlineColor, rgb))
      outline = rgb | 0xFF000000u;
    if (ts.outlineSize > 0) ring = std::max(1.0f, ts.outlineSize / 6);
  }
  // Measured against the footage: the bar's labels draw a tenth larger than the
  // style's size.
  size *= 1.1f;
  const float icon = 31, gap = 12, spacing = 26, line = 52;
  float right = W - 40, cy = H - 44;
  for (auto it = items.rbegin(); it != items.rend(); ++it) {
    float x = right;
    if (Glyph* g = glyph(it->second)) {
      drawGlyph(g, x - icon / 2, cy, icon);
    } else {
      c.hud.rect(x - icon, cy - icon / 2, icon, icon, Rgba(255, 255, 255, 40));
      c.hud.text(Face::Bold, 15, x - icon / 2, cy - 9, White, it->second,
                 Align::Center);
    }
    x -= icon + gap;
    std::string label = it->first;
    bool dim = !label.empty() && label[0] == '\x01';
    if (dim) label.erase(0, 1);
    for (char& ch : label)
      if (ch >= 'a' && ch <= 'z') ch = char(ch - 'a' + 'A');
    float top = cy - c.hud.lineHeight(face, size) / 2;
    static const float around[8][2] = {
        {-1, 0},        {1, 0},        {0, -1},       {0, 1},
        {-0.7f, -0.7f}, {0.7f, -0.7f}, {-0.7f, 0.7f}, {0.7f, 0.7f}};
    for (const auto& d : around)
      c.hud.text(face, size, x + d[0] * ring, top + d[1] * ring, outline, label,
                 Align::Right);
    float width =
        c.hud.text(face, size, x, top, dim ? Rgba(255, 255, 255, 110) : White,
                   label, Align::Right);
    if (stacked)
      cy -= line;
    else
      right = x - width - spacing;
  }
}

// A glyph centred at (cx, cy) in HUD units, its larger side `size` long.
void BootScreens::drawGlyph(Glyph* g, float cx, float cy, float size) {
  float bw = g->box[1] - g->box[0], bh = g->box[3] - g->box[2],
        k = size / std::max(bw, bh), s = pixelScale;
  gfx::Matrix m{k * s,
                0,
                0,
                k * s,
                (cx - (g->box[0] + g->box[1]) / 2 * k) * s,
                (cy - (g->box[2] + g->box[3]) / 2 * k) * s};
  g->symbol->draw(c.vectors, m, gfx::ColorTransform());
}

BootScreens::Glyph* BootScreens::glyph(const std::string& button) {
  auto it = glyphs.find(button);
  if (it != glyphs.end()) return it->second.get();
  // input_icons Main.Button_N: 4-11 the d-pad (11 left and right), 30-33 A B X
  // Y, 34-37 LB LT RB RT, 38 Menu, 39 View, 17 and 26 the sticks.
  static const std::map<std::string, int> ids = {
      {"A", 30},  {"B", 31},  {"X", 32},  {"Y", 33},    {"LB", 34},
      {"LT", 35}, {"RB", 36}, {"RT", 37}, {"Menu", 38}, {"View", 39},
      {"<>", 11}, {"^v", 10}, {"LS", 17}, {"RS", 26}};
  std::unique_ptr<Glyph> g;
  auto id = ids.find(button);
  int number =
      button.size() > 1 && button[0] == '#' ? atoi(button.c_str() + 1) : 0;
  if (id != ids.end() || number > 0) {
    try {
      const gfx::Movie& movie = c.library.movie("input_icons");
      int character =
          movie.find(Format("platform_xbsx.input_icons.Main_Button_%d",
                            number > 0 ? number : id->second));
      if (character >= 0) {
        g.reset(new Glyph);
        g->symbol.reset(new SymbolInstance(movie, character));
        VectorSceneBuilder probe(c.library);
        probe.begin(4096, 4096);
        g->symbol->draw(probe, gfx::Matrix(), gfx::ColorTransform());
        if (!probe.bounds(g->box) || g->box[1] <= g->box[0] ||
            g->box[3] <= g->box[2])
          g.reset();
      }
    } catch (const Error& e) {
      Log("Prompt glyphs unavailable: %s", e.what());
    }
  }
  Glyph* out = g.get();
  glyphs[button] = std::move(g);
  return out;
}

// Text with the text bank's markup: ~b~ bold, ~n~ new line, ~INPUT_*~ a button
// name.
float BootScreens::richText(Face face, float size, float x, float y,
                            float width, u32 color, const std::string& text) {
  float line = c.hud.lineHeight(face, size), pen = x, top = y,
        space = c.hud.measure(face, size, " ");
  bool bold = false;
  for (size_t i = 0; i < text.size();) {
    if (text[i] == '~') {
      size_t end = text.find('~', i + 1);
      if (end == std::string::npos) break;
      std::string token = text.substr(i + 1, end - i - 1);
      i = end + 1;
      if (token == "b")
        bold = !bold;
      else if (token == "n") {
        pen = x;
        top += line;
      } else if (token.compare(0, 6, "INPUT_") == 0) {
        std::string button = token.find("ACCEPT") != std::string::npos   ? "A"
                             : token.find("CANCEL") != std::string::npos ? "B"
                             : token.find("PAUSE") != std::string::npos ? "Menu"
                             : token.find("SPRINT") != std::string::npos ? "LS"
                                                                         : "?";
        float w = c.hud.measure(Face::Bold, size * 0.8f, button) + 8;
        c.hud.rect(pen, top + 2, w, size, Rgba(255, 255, 255, 60));
        c.hud.text(Face::Bold, size * 0.8f, pen + w / 2, top + 3, color, button,
                   Align::Center);
        pen += w + space;
      }
      continue;
    }
    if (text[i] == ' ' || text[i] == '\n') {
      if (text[i] == '\n') {
        pen = x;
        top += line;
      }
      ++i;
      continue;
    }
    size_t end = i;
    while (end < text.size() && text[end] != ' ' && text[end] != '~' &&
           text[end] != '\n')
      ++end;
    std::string word = text.substr(i, end - i);
    Face f = bold && face == Face::Body ? Face::Bold : face;
    float w = c.hud.measure(f, size, word);
    if (pen > x && pen + w > x + width) {
      pen = x;
      top += line;
    }
    pen += c.hud.text(f, size, pen, top, color, word) + space;
    i = end;
  }
  return top + line - y;
}

// 1. The platform splash: the package's own splash image, a few seconds (or
// skipped).
bool BootScreens::splash() {
  u32 w = 0, h = 0;
  std::vector<u8> rgba;
  int slot = -1;
  if (LoadImageFile(c.packageDirectory + L"\\xbs_splash.png", w, h, rgba))
    slot = c.library.addTexture(28, w, h, std::move(rgba));
  else
    Log("Boot: xbs_splash.png could not be read; no splash.");
  Log("Boot: splash (xbs_splash.png %ux%u).", w, h);
  double start = GetTickCount64() / 1000.0;
  Input input;
  while (GetTickCount64() / 1000.0 - start < 3.0) {
    if (!frame(
            Rgba(0, 0, 0),
            [&](float W, float H) {
              if (slot < 0) return;
              float k = std::min(W / float(w), H / float(h));
              image(slot, (W - w * k) / 2, (H - h * k) / 2, w * k, h * k, 1);
            },
            input))
      return false;
    if (input.accept || input.back) break;
  }
  return true;
}

// 2. First boot: screen narration (X toggles it), then continue.
bool BootScreens::narration() {
  std::string off = c.game.find(0x85D37A2Bu), on = c.game.find(0x3F3956B7u);
  Log("Boot: screen narration prompt.");
  Input input;
  for (;;) {
    if (!frame(
            Rgba(30, 30, 42),
            [&](float W, float H) {
              prompts({{setup.narration ? on : off, "X"}, {continueLabel, "A"}},
                      W, H);
            },
            input))
      return false;
    if (input.x) setup.narration = !setup.narration;
    if (input.accept) return true;
  }
}

// 3. Loading artwork: a loading_screen movie's Main_Animation clip (its Main
// class adds it at the stage origin), scaled to cover the screen and played at
// the movie's frame rate.
bool BootScreens::loadingArt() {
  std::vector<std::pair<const gfx::Movie*, int>> screens;
  for (int i = 1; i <= 36 && screens.size() < 2; ++i) {
    try {
      const gfx::Movie& movie =
          c.library.movie(Format("loading_screen_%02d", i));
      int id = movie.find("Main_Animation");
      if (id >= 0) screens.push_back({&movie, id});
    } catch (const Error& e) {
      Log("Boot: loading_screen_%02d: %s", i, e.what());
    }
  }
  Log("Boot: loading artwork (%zu loading_screen movies).", screens.size());
  Input input;
  for (const auto& screen : screens) {
    const gfx::Movie& movie = *screen.first;
    SymbolInstance clip(movie, screen.second);
    // The loading movie's own ABC (Main, MovieClipAsset) runs here: its script
    // installs the frame script and calls stop, while the authored
    // Main_Animation clip is still the display object the engine draws.
    std::unique_ptr<abc::File> abcFile;
    std::unique_ptr<avm2::Vm> vm;
    avm2::Value vmRoot;
    if (!movie.abc.empty()) {
      try {
        abcFile = std::make_unique<abc::File>(abc::File::Parse(movie.abc));
        vm = std::make_unique<avm2::Vm>(*abcFile);
        vm->LoadScripts();
        vm->InitializeAllClasses();
        int mainClass =
            abcFile->findClass("loading_screens." + movie.name + "::Main");
        if (mainClass < 0) {
          for (size_t i = 0; i < abcFile->instances.size() && mainClass < 0;
               ++i) {
            std::string name = abcFile->name(abcFile->instances[i].name);
            if (name.size() >= 6 &&
                name.compare(name.size() - 6, 6, "::Main") == 0)
              mainClass = int(i);
          }
        }
        if (mainClass >= 0) vmRoot = vm->ConstructClass(mainClass, {});
        const avm2::RunReport& report = vm->report();
        Log("Boot: %s AVM2: scripts=%zu classes=%zu methods=%zu "
            "instructions=%zu failures=%zu.",
            movie.name.c_str(), report.scripts, report.classesInitialized,
            report.methods, report.instructions, report.failures.size());
        if (!report.failures.empty())
          Log("Boot: %s AVM2 first failure: %s", movie.name.c_str(),
              report.failures.front().c_str());
      } catch (const std::exception& e) {
        Log("Boot: %s AVM2 failed: %s", movie.name.c_str(), e.what());
        vm.reset();
        vmRoot = avm2::Value();
      }
    }
    double start = GetTickCount64() / 1000.0, clock = 0, previous = start;
    bool skip = false;
    for (;;) {
      double now = GetTickCount64() / 1000.0, t = now - start;
      if (t > 4.0 || skip) break;
      for (clock += now - previous; clock >= 1.0 / movie.frameRate;
           clock -= 1.0 / movie.frameRate) {
        clip.advance();
        if (vm && vmRoot.isObject()) vm->RunFrameScripts(vmRoot);
      }
      previous = now;
      float alpha = float(std::min({1.0, t / 0.4, (4.0 - t) / 0.4}));
      if (!frame(
              Rgba(0, 0, 0),
              [&](float, float) {
                RECT client{};
                GetClientRect(c.window.handle(), &client);
                float pw = float(client.right), ph = float(client.bottom);
                float k = std::max(pw / movie.width, ph / movie.height);
                gfx::ColorTransform fade;
                fade.mul[3] = alpha;
                clip.draw(c.vectors,
                          {k, 0, 0, k, (pw - movie.width * k) / 2,
                           (ph - movie.height * k) / 2},
                          fade);
              },
              input))
        return false;
      skip = input.accept;
    }
  }
  return true;
}

// 4. The Rockstar stinger: the content's GROUP_EARLY movie, played by
// binkplay.exe in this window.
void BootScreens::prepareStinger() {
  if (stingerJob) return;
  stingerJob = std::make_shared<StingerJob>();
  std::shared_ptr<StingerJob> job = stingerJob;
  if (c.content.startupMovie.empty()) {
    job->error = "the content boot named no startup movie";
    job->state = -1;
    return;
  }
  std::wstring directory = UserDataDirectory() + L"\\cache";
  CreateDirectoryW(directory.c_str(), nullptr);
  job->movie = directory + L"\\RSG_STINGER.mp4";
  if (GetFileAttributesW(job->movie.c_str()) != INVALID_FILE_ATTRIBUTES) {
    job->state = 1;
    return;
  }
  std::wstring bink = directory + L"\\RSG_STINGER.bk2",
               rad = c.packageDirectory + L"\\radvideo64.exe";
  std::wstring moviesPath = c.packageDirectory + L"\\movies.rpf";
  std::thread([job, bink, rad, moviesPath]() {
    try {
      // movies.rpf holds the movie at the offset the census found (the RPF9
      // table naming it is encrypted); the Bink header confirms it.
      const u64 Offset = 0x3F9BC000, Size = 84828076;
      Archive movies(moviesPath, "movies");
      std::vector<u8> head = movies.read(Offset, 64);
      if (memcmp(head.data(), "KB2", 3) != 0 ||
          Load<u32>(head.data() + 4) + 8 != Size)
        throw Error("RSG_STINGER.bk2 is not at its place in movies.rpf");
      WIN32_FILE_ATTRIBUTE_DATA info{};
      if (!GetFileAttributesExW(bink.c_str(), GetFileExInfoStandard, &info) ||
          (u64(info.nFileSizeHigh) << 32 | info.nFileSizeLow) != Size) {
        std::ofstream out(bink, std::ios::binary | std::ios::trunc);
        for (u64 at = 0; at < Size; at += 4u << 20) {
          std::vector<u8> chunk = movies.read(
              Offset + at, size_t(std::min<u64>(4u << 20, Size - at)));
          out.write(reinterpret_cast<const char*>(chunk.data()),
                    std::streamsize(chunk.size()));
        }
      }
      std::string error;
      if (!ConvertBinkToMp4(rad, bink, job->movie, error)) throw Error(error);
      job->state = 1;
    } catch (const std::exception& e) {
      job->error = e.what();
      job->state = -1;
    }
  }).detach();
}

// The Rockstar stinger: the movie the content boot's early group names
// (RSG_STINGER.bk2), played as the converted MP4 with its sound. The first run
// waits for the conversion (about 20 s). Without RAD Video Tools the loading
// artwork shows instead.
bool BootScreens::stinger() {
  prepareStinger();
  Input input;
  bool announced = false;
  while (stingerJob->state == 0) {
    if (!announced) {
      Log("Boot: converting the stinger to MP4 (first run only)...");
      announced = true;
    }
    if (!frame(Rgba(0, 0, 0), [&](float, float) {}, input)) return false;
    if (input.accept || input.back) {
      Log("Boot: stinger skipped while it was being prepared.");
      return true;
    }
  }
  if (stingerJob->state < 0) {
    Log("Boot: no stinger movie (%s); showing the loading artwork.",
        stingerJob->error.c_str());
    return loadingArt();
  }
  Log("Boot: Rockstar stinger (%s); Enter, Escape, A, B or Menu skips.",
      c.content.startupMovie.c_str());
  int frames = 0;
  std::string error;
  MovieResult result = PlayMovie(
      c.window, stingerJob->movie,
      [&]() {
        Pad pad = c.window.pollPad();
        bool skip = c.window.takePressed(VK_RETURN) |
                    c.window.takePressed(VK_ESCAPE) |
                    c.window.takePressed(VK_SPACE) |
                    (pad.connected &&
                     (pad.pressed & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B |
                                     XINPUT_GAMEPAD_START)) != 0);
        // Automation (--boot-screen stinger --frames n): leave after about n
        // frames' time.
        if (options.frames > 0 && !options.onlyScreen.empty() &&
            ++frames > options.frames * 2)
          skip = true;
        return skip;
      },
      error);
  if (result == MovieResult::Failed) {
    Log("Boot: the stinger did not play (%s); showing the loading artwork.",
        error.c_str());
    return loadingArt();
  }
  Log("Boot: stinger %s.", result == MovieResult::Skipped ? "skipped"
                           : result == MovieResult::Ended ? "finished"
                                                          : "closed");
  return result != MovieResult::Closed;
}

// 5. Setup choices (screen 0 navigation, 1 text size, 2 subtitles, 3 subtitle
// size). next: -1 back, +1 forward. Navigation Experience, UI Text Size and
// Subtitles: SCRN_BootChoice (assets\data\boot_screens.xml, written from the
// package's styles and art), with the package's labels. Left and right change
// the value; the text size applies to the screen at once, and the subtitle size
// shows in the subtitle style at that size.
bool BootScreens::choice(int screen, int& value, int& next) {
  std::string title;
  std::vector<std::string> optionsText, descriptions;
  std::string footer;
  switch (screen) {
    case 0:
      title = c.game.find(0xDE282A3Au);  // Navigation Experience
      optionsText = {c.game.find(0x48A01C61u), c.game.find(0xC63C5811u),
                     c.game.find(0xC6F5F1E3u)};
      descriptions = {c.game.find(0x74C5EA4Cu), c.game.find(0x065A83D1u),
                      c.game.find(0xBD651ACBu)};
      break;
    case 1:
      title = c.game.find(0x1DCC7DD0u);  // UI Text Size: Small (Default),
                                         // Medium, Large, Extra Large
      optionsText = {c.game.find(0x502AC5B8u), c.game.find(0x309A9958u),
                     c.game.find(0x3C7207A1u), c.game.find(0x9C4F9394u)};
      descriptions = {c.game.find(0x086727A7u), c.game.find(0xF2FF4F27u),
                      c.game.find(0x7AA2E536u), c.game.find(0xEC6C6057u)};
      break;
    default:
      title = c.game.find(
          0xD1785886u);  // Subtitles: Off (Default), Small, Medium, Large
      optionsText = {c.game.find(0x84BAAD53u), c.game.find(0xA945695Fu),
                     c.game.find(0x309A9958u), c.game.find(0x3C7207A1u)};
      footer = c.game.find(
          0x61CAB978u);  // More options available in the Settings menu.
      break;
  }
  int count = int(optionsText.size());
  value = std::max(0, std::min(count - 1, value));
  UiData data;
  auto publish = [&]() {
    data.set("boot.title", title);
    data.set("boot.value", optionsText[size_t(value)]);
    // The subtitle sizes preview in the subtitle style (HUD_SUBTITLE_TEXT
    // levels 1-3).
    bool subtitleSize = screen == 2 && value > 0;
    data.set("boot.valueStyle",
             subtitleSize ? "HUD_SUBTITLE_TEXT" : "MENU_TEXT_NEUTRAL_ENABLED");
    data.set("boot.valueLevel", subtitleSize ? Format("%d", value) : "0");
    data.set("boot.description", size_t(value) < descriptions.size()
                                     ? descriptions[size_t(value)]
                                     : footer);
    for (int i = 0; i < 4; ++i) {
      data.set(Format("boot.pip%d", i), i == value ? "true" : "false");
      data.set(Format("boot.pip%dVisible", i), i < count ? "true" : "false");
    }
    data.set("boot.preview", screen == 0 ? "true" : "false");
    data.set("boot.compass", screen == 0 && value == 1 ? "true" : "false");
    data.set("boot.backVisible", screen > 0 ? "true" : "false");
  };
  publish();
  std::string link;
  if (!dataScreen("SCRN_BootChoice", data, link,
                  [&](const Input& in, UiView& view) -> std::string {
                    if (in.left) value = (value + count - 1) % count;
                    if (in.right) value = (value + 1) % count;
                    if (screen == 1) view.textLevel = value + 1;
                    publish();
                    return std::string();
                  }))
    return false;
  if (link == "back" && screen == 0) link = "continue";
  next = link == "back" ? -1 : 1;
  return true;
}

// uiSdrCalibrationTextureRenderBehavior: the hdr_sdr_calibration art, two white
// masks of 512 x 468 (background_hdr a rounded tile, foreground_hdr the R*
// symbol with its ring and the (R) mark). The tile is black on a grey surround
// and the symbol is drawn at a near-black signal level passed through the
// brightness curve, so it shows more as the level rises. The levels are native
// (the screen's data names only the textures): the surround is measured from
// the PS5 footage, the symbol's level and the tile's size (0.36 of the screen
// height) follow the boot tool.
void BootScreens::calibration(float W, float H, float alpha) {
  float bw = 0, bh = 0, fw = 0, fh = 0;
  int background = c.hudScreen.uiImages().named("hdr_sdr_calibration",
                                                "background_hdr", bw, bh);
  int symbol = c.hudScreen.uiImages().named("hdr_sdr_calibration",
                                            "foreground_hdr", fw, fh);
  double exponent = std::pow(2.0, (50 - setup.brightness) / 50.0);
  auto level = [&](double v) { return float(std::pow(v / 255, exponent)); };
  float s = pixelScale;
  VectorParams surround;
  surround.color[0] = 60 / 255.0f;
  surround.color[1] = 62 / 255.0f;
  surround.color[2] = 59 / 255.0f;
  surround.color[3] = alpha;  // the screen's Alpha (it fades with its enter and
                              // exit animations)
  c.vectors.polygon({{0, 0}, {W * s, 0}, {W * s, H * s}, {0, H * s}}, surround);
  float size = H * 0.36f,
        width = size * (bw > 0 && bh > 0 ? bw / bh : 512.0f / 468),
        x = (W - width) / 2, y = (H - size) / 2;
  if (background >= 0) image(background, x, y, width, size, alpha, 0);
  if (symbol >= 0) image(symbol, x, y, width, size, alpha, level(22));
}

// A UI fill in the vector layer (pixels): a solid colour, or a linear gradient
// along the fill's rotation through a ramp the library keeps (t = 0 at the
// corner where the gradient starts).
void BootScreens::vectorFill(const UiView& view, const UiFillStyle& fill,
                             float x, float y, float w, float h, float radius,
                             float alpha) {
  if (w <= 0 || h <= 0) return;
  VectorParams p;
  if (fill.stops.empty()) {
    u32 color = 0;
    if (!view.fillColorAt(fill, 0, alpha, color)) return;
    for (int i = 0; i < 4; ++i)
      p.color[i] = ((color >> (8 * i)) & 255) / 255.0f;
    if (p.color[3] <= 0 && fill.strokeSize <= 0) return;
  } else {
    std::vector<u8> ramp(256 * 4);
    for (int i = 0; i < 256; ++i) {
      u32 color = 0;
      if (!view.fillColorAt(fill, i / 255.0f, 1, color)) return;
      memcpy(&ramp[size_t(i) * 4], &color, 4);
    }
    int row = c.library.addRamp(ramp);
    if (row < 0) return;
    const float pi = 3.14159265f;
    float angle = fill.rotation * pi / 180, dx = -std::sin(angle),
          dy = std::cos(angle);
    float length = std::fabs(w * dx) + std::fabs(h * dy), cx = x + w / 2,
          cy = y + h / 2;
    if (length <= 0) return;
    // g.x = 32768 (t - 0.5): the shader's linear t is (g.x + 16384) / 32768.
    p.gradient[0] = 32768 * dx / length;
    p.gradient[1] = 0;
    p.gradient[2] = 32768 * dy / length;
    p.gradient[3] = 0;
    p.gradientT[0] = -32768 * (cx * dx + cy * dy) / length;
    p.gradientT[1] = 0;
    p.gradientT[2] = 1;
    p.gradientT[3] = 0;
    p.rows[0] = p.rows[1] = (row + 0.5f) / float(c.library.rampRows());
    p.mul[3] = alpha;
  }
  c.vectors.polygon(VectorSceneBuilder::RoundedRect(x, y, w, h, radius), p);
  // The style's outline (its width in design units) inside the shape: the outer
  // contour and the inner one in one even-odd fill, so circles and rounded
  // rectangles keep their shape.
  u32 stroke = 0;
  UiFillStyle edge;
  edge.color = fill.strokeColor;
  edge.opacity = fill.strokeOpacity;
  if (fill.strokeSize > 0 && view.fillColorAt(edge, 0, alpha, stroke)) {
    VectorParams q;
    for (int i = 0; i < 4; ++i)
      q.color[i] = ((stroke >> (8 * i)) & 255) / 255.0f;
    float t = std::max(1.0f, fill.strokeSize * pixelScale / 2);
    if (w > 2 * t && h > 2 * t) {
      std::vector<gfx::Point> ring =
          VectorSceneBuilder::RoundedRect(x, y, w, h, radius);
      gfx::Point first = ring.front();
      std::vector<gfx::Point> inner = VectorSceneBuilder::RoundedRect(
          x + t, y + t, w - 2 * t, h - 2 * t, std::max(0.0f, radius - t));
      ring.push_back(first);
      ring.insert(ring.end(), inner.begin(), inner.end());
      ring.push_back(inner.front());
      c.vectors.polygon(ring, q);
    }
  }
}

bool BootScreens::applyLanguage(const std::string& code) {
  static const std::map<std::string, std::string> files = {
      {"en", "american"},         {"pt", "brazilian"},
      {"zh-hans", "chinesesimp"}, {"zh-hant", "chinesetrad"},
      {"fr", "french"},           {"de", "german"},
      {"it", "italian"},          {"ja", "japanese"},
      {"ko", "korean"},           {"es-mx", "mexican"},
      {"pl", "polish"},           {"ru", "russian"},
      {"es", "spanish"}};
  auto found = files.find(code);
  if (found == files.end()) {
    Log("Language: %s has no text bank.", code.c_str());
    return false;
  }
  if (!c.contentTable) return false;
  const std::string path = "data/lang/" + found->second + "_final";
  const ContentEntry* rpf = c.contentTable->find(Murmur64(path));
  if (!rpf) {
    Log("Language: %s is not in data.rpf.", path.c_str());
    return false;
  }
  const auto& archives = c.contentTable->archives();
  const auto& entries = c.contentTable->entries();
  int child = -1;
  for (size_t i = 0; i < archives.size(); ++i)
    if (archives[i].offset == rpf->offset &&
        archives[i].source == archives[rpf->archive].source) {
      child = int(i);
      break;
    }
  if (child < 0) {
    Log("Language: %s has no archive table.", path.c_str());
    return false;
  }
  const ContentArchive& archive = archives[size_t(child)];
  std::vector<const ContentEntry*> candidates;
  for (u32 k = 0; k < archive.count; ++k)
    candidates.push_back(&entries[archive.first + k]);
  std::sort(candidates.begin(), candidates.end(),
            [](const ContentEntry* a, const ContentEntry* b) {
              return a->unpacked > b->unpacked;
            });
  for (const ContentEntry* bank : candidates) {
    if (bank->resource && bank->extension == ContentExtension::Script) continue;
    try {
      c.game = TextBank::LoadAt(c.mounts["data"], bank->offset + 0x10);
      activeLanguage = code;
      setup.language = code;
      setup.save();
      Log("Language: switched to %s (%s, text bank at %s+0x%llX).",
          code.c_str(), found->second.c_str(), path.c_str(),
          (unsigned long long)bank->offset);
      return true;
    } catch (const std::exception&) {
    }
  }
  Log("Language: no text bank in %s decodes.", path.c_str());
  return false;
}

int BootScreens::subtitleOption() const {
  // The screen's four values: Off, Small, Medium, Large (the setup's sizes
  // 0..2).
  return setup.subtitles ? std::max(0, std::min(2, setup.subtitleSize)) + 1 : 0;
}

// StateHUDAdjustments: the native state behind
// boot_flow_new/screens/hud_adjustments. The package does not hold its pages:
// the exe's data provider defines them in code, one function per page, with
// label tables in .rdata (ported here as they are):
//   - FUN_142395210, navigation: title DE282A3A; options 0..2 (.rdata
//   0x1461CE1F8); tips per option
//     (0x1461CE1EC); Back disabled.
//   - FUN_142395270, UI text size: title 1DCC7DD0; options 0..3 (0x1461CE214);
//   tips per option
//     (0x1461CE204); the setting is stored 1-based; Back enabled.
//   - FUN_1423952D0, subtitles: title D1785886; options 0..3 (0x1461CE224); one
//   tip 61CAB978;
//     Back enabled.
// Page turns are FUN_142395D10 / FUN_142395D80 (StateHUDAdjustments' NEXT_STEP
// / CANCEL_CHANGES). The English fallbacks only show when the text bank lacks a
// label.
void BootScreens::updateHudAdjustments() {
  hudPage = std::max(0, std::min(2, hudPage));
  static const u32 navOptions[3] = {0x48A01C61u, 0xC63C5811u, 0xC6F5F1E3u};
  static const u32 navTips[3] = {0x74C5EA4Cu, 0x065A83D1u, 0xBD651ACBu};
  static const char* navFallback[3] = {
      "Minimap (Dynamic)", "Minimap & Compass (Dynamic)", "Minimap Always On"};
  static const u32 textOptions[4] = {0x502AC5B8u, 0x00D76114u, 0xBB633F54u,
                                     0x211B1FB9u};
  static const u32 textTips[4] = {0x086727A7u, 0xF2FF4F27u, 0x7AA2E536u,
                                  0xEC6C6057u};
  static const char* textFallback[4] = {"Small (Default)", "Medium", "Large",
                                        "X Large"};
  static const u32 subOptions[4] = {0x84BAAD53u, 0x7F284C2Eu, 0x997967FBu,
                                    0x5950F873u};
  static const char* subFallback[4] = {"Off (Default)", "Small", "Medium",
                                       "Large"};
  auto label = [&](u32 hash, const char* fallback) {
    std::string text = c.game.find(hash);
    return text.empty() ? std::string(fallback) : text;
  };
  int count = 1, selected = 0;
  std::string title, option, tip;
  if (hudPage == 0) {
    count = 3;
    selected = std::max(0, std::min(2, setup.navigation));
    title = label(0xDE282A3Au, "Navigation Experience");
    option = label(navOptions[selected], navFallback[selected]);
    tip = label(navTips[selected], "");
  } else if (hudPage == 1) {
    count = 4;
    selected = std::max(0, std::min(3, setup.textSize));
    title = label(0x1DCC7DD0u, "UI Text Size");
    option = label(textOptions[selected], textFallback[selected]);
    tip = label(textTips[selected], "");
  } else {
    count = 4;
    selected = subtitleOption();
    title = label(0xD1785886u, "Subtitles");
    option = label(subOptions[selected], subFallback[selected]);
    tip = label(0x61CAB978u, "");
  }
  sceneData.set("hud_adjustments.currentPageIndex", Format("%d", hudPage));
  sceneData.set("hud_adjustments.settingTitle", title);
  sceneData.set("hud_adjustments.settingOptionsMin", "0");
  sceneData.set("hud_adjustments.settingOptionsMax", Format("%d", count - 1));
  sceneData.set("hud_adjustments.selectedOptionIndex", Format("%d", selected));
  sceneData.set("hud_adjustments.optionText", option);
  sceneData.set("hud_adjustments.optionTipText", tip);
  sceneData.set("hud_adjustments.navExpValue",
                Format("%d", std::max(0, std::min(2, setup.navigation))));
  sceneData.set("hud_adjustments.backButtonEnabled",
                hudPage > 0 ? "true" : "false");
  Log("Startup: HUD adjustments page %d %s: %s (%d of %d).", hudPage + 1,
      title.c_str(), option.c_str(), selected + 1, count);
}

std::vector<std::pair<std::string, std::string>> BootScreens::screenPrompts(
    const UiView& view) const {
  // Prompt order in the footage: adjust, settings (menu), restore default,
  // continue, back.
  auto rank = [](const std::string& button) {
    return button == "<>"     ? 0
           : button == "Menu" ? 1
           : button == "Y"    ? 2
           : button == "X"    ? 3
           : button == "A"    ? 4
                              : 5;
  };
  std::vector<std::pair<std::string, std::string>> items, dimmed;
  if (const UiElement* f = view.focused())
    if (const XmlNode* set = f->node->child("BehaviorSet"))
      if (const XmlNode* behaviors = set->child("Behaviors"))
        for (const auto& b : behaviors->children) {
          const std::string* kind = b->attribute("type");
          // The focused control's own prompt (uiScreenAdjustableEventBehavior:
          // adjust).
          if (kind && *kind == "uiScreenAdjustableEventBehavior") {
            items.push_back({adjustLabel, "<>"});
            continue;
          }
          // Its hotkeys (a settings row: restore its default), dimmed when
          // disabled.
          if (!kind ||
              (*kind != "uiScreenHotkeyBehavior" &&
               *kind != "uiScreenSelectableBehavior") ||
              b->childValue("HintText").empty() ||
              b->childValue("Message").empty())
            continue;
          std::string name = b->childValue("Name"),
                      hint = view.labelText(b->childValue("HintText"));
          bool enabled = true;
          for (const UiBinding& bind : f->bindings)
            if (bind.member == "BehaviorSet.Behaviors." + name + ".Enabled" &&
                f->item) {
              auto v = f->item->find(bind.path);
              if (v != f->item->end())
                enabled = v->second == "true" || v->second == "1";
            }
          if (!hint.empty())
            (enabled ? items : dimmed)
                .push_back({hint, PromptButton(b->childValue("Message"))});
        }
  for (const UiHotkey& k : view.hotkeys()) {
    std::string text = k.visible ? view.hotkeyText(k) : std::string();
    if (!text.empty())
      (k.enabled ? items : dimmed).push_back({text, PromptButton(k.message)});
  }
  for (auto& d : dimmed) items.push_back({"\x01" + d.first, d.second});
  std::stable_sort(items.begin(), items.end(),
                   [&](const auto& a, const auto& b) {
                     return rank(a.second) < rank(b.second);
                   });
  return items;
}

// Code events from a screen's hotkeys, as the exe's native states handle them:
//   StateAccountPicker (FUN_1427ED5F0): AccountSelected (BBA288AB) requests
//   "profile_selected";
//     ToggleScreenNarration (4B5E6BCA) toggles screen narration;
//     OpenAccountPicker (069B5B5B) opens the platform's account picker, which
//     this build does not have.
//   StateHUDAdjustments (FUN_1427EC220): NEXT_STEP (BDF84637) shows the next
//   page, or requests
//     "to_next_screen" after the last; CANCEL_CHANGES (04DD2ED2) shows the
//     previous page, or requests "back" on the first.
// Other events (the calibration screens' NEXT_STEP / CANCEL_CHANGES) leave the
// hotkey's flow link.
bool BootScreens::screenEvent(const std::string& event, FlowRuntime& flow) {
  const bool accountScreen =
      scenePath.find("initial_interaction") != std::string::npos;
  const bool hudScreen = scenePath.find("hud_adjustments") != std::string::npos;
  if (accountScreen && event == "AccountSelected") {
    Log("Startup: account selected (the local profile).");
    flow.input("profile_selected");
    return true;
  }
  if (accountScreen && event == "ToggleScreenNarration") {
    setup.narration = !setup.narration;
    setup.save();
    sceneData.set("account_picker.screenNarrationActive",
                  setup.narration ? "true" : "false");
    Log("Startup: screen narration %s.", setup.narration ? "on" : "off");
    return true;
  }
  if (accountScreen && event == "OpenAccountPicker") {
    Log("Startup: OpenAccountPicker: this build has no platform account "
        "picker.");
    return true;
  }
  if (hudScreen && event == "NEXT_STEP") {
    if (hudPage < 2) {
      ++hudPage;
      updateHudAdjustments();
    } else {
      flow.input("to_next_screen");
    }
    return true;
  }
  if (hudScreen && event == "CANCEL_CHANGES") {
    if (hudPage > 0) {
      --hudPage;
      updateHudAdjustments();
    } else {
      flow.input("back");
    }
    return true;
  }
  return false;
}

// An animation node graph that tweens a screen's Alpha
// (boot_flow_new/animations/boot_flow_enter:
// rage__fwuiAnimationTargetUiObjectV2 on "Alpha", rage__fwuiAnimationOpTweenV2
// from StartValue to EndValue, percent, over DurationId
// "MOTION_DURATION_FAST+QUAD": a UI motion table duration and its easing).
// Other targets and ops are not played.
BootScreens::Tween BootScreens::tween(const std::string& path) {
  auto found = tweens.find(path);
  if (found != tweens.end()) return found->second;
  Tween t;
  if (!documents && c.contentTable)
    documents = std::make_unique<UiDocuments>(*c.contentTable, c.decrypted);
  std::unique_ptr<XmlNode> doc = documents ? documents->load(path) : nullptr;
  const XmlNode* op =
      doc ? FindType(*doc, "rage__fwuiAnimationOpTweenV2") : nullptr;
  const XmlNode* target =
      doc ? FindType(*doc, "rage__fwuiAnimationTargetUiObjectV2") : nullptr;
  const XmlNode* context = target ? target->child("Context") : nullptr;
  if (op && context && context->childValue("Path") == "Alpha") {
    auto value = [](const XmlNode* v) {
      const XmlNode* x = v ? v->child("value") : nullptr;
      const std::string* a = x ? x->attribute("value") : nullptr;
      return a ? float(atof(a->c_str()))
               : 0.0f;  // an absent value is the parser default, 0
    };
    t.from = value(op->child("StartValue")) / 100;
    t.to = value(op->child("EndValue")) / 100;
    std::string id = op->childValue("DurationId");
    size_t plus = id.find('+');
    t.quad = plus != std::string::npos && id.substr(plus + 1) == "QUAD";
    t.seconds = c.hudScreen.uiMotion(id.substr(0, plus).c_str(), 0.2f);
    t.valid = true;
    Log("Startup: animation %s: Alpha %.0f%% -> %.0f%% over %.2f s%s.",
        path.c_str(), t.from * 100, t.to * 100, t.seconds,
        t.quad ? " (quad)" : "");
  } else {
    Log("Startup: animation %s is not an Alpha tween this runtime plays; "
        "skipped.",
        path.c_str());
  }
  tweens[path] = t;
  return t;
}

float BootScreens::playAnimation(const std::string& path) {
  Tween t = tween(path);
  if (!t.valid || !sceneView) return 0;
  sceneView->animateRoot(t.from, t.to, t.seconds, t.quad);
  return t.seconds;
}

// The app manager's launcher flows. The exe launches an app by the joaat of its
// AppID (settings_menu 72417E17 is an immediate at 0x1406AFF5F, 0x142351101,
// 0x1423A3438 ...) and neither it nor the readable UI data holds the AppID ->
// flow document table (no flow path or its hash is in the exe), so this one
// entry is the engine's: the document whose path hash is
// joaat("settings_menu/settings_launcher_flow") = 898CD723 in data.rpf
// (settings_launcher_flow: entry points default and FromBootFlow).
std::string BootScreens::appFlow(const std::string& appId) {
  if (appId == "settings_menu") return "settings_menu/settings_launcher_flow";
  return std::string();
}

void BootScreens::appActive(const std::string& appId, bool active) {
  auto it = std::find(activeApps.begin(), activeApps.end(), appId);
  if (active && it == activeApps.end()) activeApps.push_back(appId);
  if (!active && it != activeApps.end()) activeApps.erase(it);
  Log("Startup: app %s %s.", appId.c_str(), active ? "opened" : "closed");
}

UiData* BootScreens::sceneDataOf(const std::string& path) {
  if (sceneView && scenePath == path) return &sceneData;
  for (StackedScene& s : sceneStack)
    if (s.view && s.path == path) return &s.data;
  return nullptr;
}

const XmlNode* BootScreens::prefabDocument(const std::string& id) {
  auto found = prefabs.find(id);
  if (found != prefabs.end()) return found->second.get();
  if (!documents && c.contentTable)
    documents = std::make_unique<UiDocuments>(*c.contentTable, c.decrypted);
  if (!documents) return nullptr;
  std::unique_ptr<XmlNode> doc = documents->load(id);
  if (!doc) return nullptr;
  auto& slot = prefabs[id];
  slot = std::move(doc);
  return slot.get();
}

void BootScreens::setupView(UiView& view) {
  HudScreen& h = c.hudScreen;
  view.prefabLoader = [this](const std::string& id) {
    return prefabDocument(id);
  };
  view.conversions = &h.uiConversions();
  view.rectanglesAsControls = true;
  view.textLevel = setup.textSize + 1;
  view.imageSize = [this](const UiElement& e, float& w, float& hgt) {
    if (e.type == "UIIcon") {
      w = hgt = 64;  // MENU_PROMPT_ICON_SCALE
      return true;
    }
    return c.hudScreen.uiImages().slotOf(e, w, hgt) >= 0;
  };
  view.fallbackBank = &c.settings;
  view.inlineIcon = [this](const std::string& token, float x, float top,
                           float size, float, bool draw) -> float {
    std::string b = FrontendGlyph(token);
    Glyph* g = b.empty() ? nullptr : glyph(b);
    if (!g) return 0;
    float width = size * 1.1f;
    if (draw)
      drawGlyph(g, x + width / 2, top + c.hud.lineHeight(Face::Body, size) / 2,
                width);
    return width;
  };
}

void BootScreens::drawElements(UiView& view, float /*width*/, float /*height*/,
                               float ps) {
  HudScreen& h = c.hudScreen;
  view.draw(c.hud, [&](const UiElement& e, float a) {
    if (e.type == "UIImage") {
      float tint[3] = {1, 1, 1};
      u32 color = 0;
      UiFillStyle named;
      named.color = e.color.empty() ? 0 : Joaat(e.color.c_str());
      bool tinted = named.color && view.fillColorAt(named, 0, 1, color);
      for (int i = 0; tinted && i < 3; ++i)
        tint[i] = ((color >> (8 * i)) & 255) / 255.0f;
      h.uiImages().draw(c.vectors, e, a, ps, tinted ? tint : nullptr);
    } else if (e.type == "UIIcon") {
      std::string token = e.node->childValue("IconToken");
      token.erase(std::remove(token.begin(), token.end(), '~'), token.end());
      std::string b = FrontendGlyph(token);
      if (Glyph* g = b.empty() ? nullptr : glyph(b))
        drawGlyph(g, (e.rect.x + e.rect.w / 2) / 2,
                  (e.rect.y + e.rect.h / 2) / 2,
                  std::min(e.rect.w, e.rect.h) / 2);
    } else if (e.type == "uiTrapezoid") {
      UiFillStyle fill;
      u32 color = 0;
      if (view.fillOf(e, fill) && view.fillColorAt(fill, 0, a, color)) {
        const float pi = 3.14159265f;
        float left = float(
            atof(e.node->child("AngleLeft") &&
                         e.node->child("AngleLeft")->attribute("value")
                     ? e.node->child("AngleLeft")->attribute("value")->c_str()
                     : "90"));
        float right = float(
            atof(e.node->child("AngleRight") &&
                         e.node->child("AngleRight")->attribute("value")
                     ? e.node->child("AngleRight")->attribute("value")->c_str()
                     : "90"));
        float x0 = e.rect.x * ps, y0 = e.rect.y * ps,
              x1 = (e.rect.x + e.rect.w) * ps, y1 = (e.rect.y + e.rect.h) * ps,
              hh = y1 - y0;
        float dl = hh / std::tan(left * pi / 180),
              dr = hh / std::tan(right * pi / 180);
        VectorParams p;
        for (int i = 0; i < 4; ++i)
          p.color[i] = ((color >> (8 * i)) & 255) / 255.0f;
        c.vectors.polygon({{x0, y1}, {x0 + dl, y0}, {x1 - dr, y0}, {x1, y1}},
                          p);
      }
    } else if (e.type == "UIRectangle" || e.type == "UICircle") {
      UiFillStyle fill;
      if (view.fillOf(e, fill)) {
        float radius = e.type == "UICircle" ? std::min(e.rect.w, e.rect.h) / 2
                       : e.radius > 0       ? e.radius
                                            : fill.radius;
        vectorFill(view, fill, e.rect.x * ps, e.rect.y * ps, e.rect.w * ps,
                   e.rect.h * ps, radius * ps, a);
      }
    }
  });
}

bool BootScreens::dataScreen(const std::string& name, UiData& data,
                             std::string& link, const ScreenInput& onInput) {
  HudScreen& h = c.hudScreen;
  const XmlNode* document = h.uiResources().named("UIScreen", name);
  bool fromPackage = document != nullptr;
  if (!document) document = h.uiSubstitutes().nativeView(name);
  if (!document) {
    Log("Boot: %s is neither in the package's UI data nor in "
        "engine\\data\\boot_screens.xml; skipped.",
        name.c_str());
    link = "missing";
    return true;
  }
  UiView view(h.uiResources(), h.uiStyles(), h.uiSubstitutes(), c.game,
              *document);
  view.conversions = &h.uiConversions();
  view.rectanglesAsControls = true;
  view.textLevel = setup.textSize + 1;
  view.imageSize = [&h](const UiElement& e, float& w, float& hgt) {
    if (e.type == "UIIcon") {
      w = hgt = 64;  // MENU_PROMPT_ICON_SCALE
      return true;
    }
    return h.uiImages().slotOf(e, w, hgt) >= 0;
  };
  view.fallbackBank = &c.settings;
  // Inline input glyphs: ~INPUT_N~ is the input_icons symbol Main_Button_N;
  // named front-end inputs map to their buttons.
  auto glyphFor = [](const std::string& token) -> std::string {
    std::string code = token.substr(0, token.find('|'));
    static const std::map<std::string, std::string> named = {
        {"INPUT_FRONTEND_ACCEPT", "A"},   {"INPUT_FRONTEND_CANCEL", "B"},
        {"INPUT_FRONTEND_X", "X"},        {"INPUT_FRONTEND_Y", "Y"},
        {"INPUT_FRONTEND_LB", "LB"},      {"INPUT_FRONTEND_LT", "LT"},
        {"INPUT_FRONTEND_RB", "RB"},      {"INPUT_FRONTEND_RT", "RT"},
        {"INPUT_FRONTEND_PAUSE", "Menu"}, {"INPUT_FRONTEND_SELECT", "View"},
        {"INPUT_FRONTEND_LS", "LS"},      {"INPUT_FRONTEND_RS", "RS"}};
    auto it = named.find(code);
    if (it != named.end()) return it->second;
    if (code.compare(0, 6, "INPUT_") == 0 && code.size() > 6 &&
        isdigit((unsigned char)code[6]))
      return "#" + code.substr(6);
    return std::string();
  };
  view.inlineIcon = [&](const std::string& token, float x, float top,
                        float size, float, bool draw) -> float {
    std::string b = glyphFor(token);
    Glyph* g = b.empty() ? nullptr : glyph(b);
    if (!g) return 0;
    float width = size * 1.1f;
    if (draw)
      drawGlyph(g, x + width / 2, top + c.hud.lineHeight(Face::Body, size) / 2,
                width);
    return width;
  };
  Log("Boot: %s (%s).", name.c_str(),
      fromPackage ? "from the package's UI data"
                  : "engine view from the package's styles and art");
  Input input;
  bool traced = false;
  bool tracedFocus = false;
  ULONGLONG previous = GetTickCount64();
  for (;;) {
    ULONGLONG now = GetTickCount64();
    view.update(data, (now - previous) / 1000.0);
    previous = now;
    if (!frame(
            Rgba(0, 0, 0),
            [&](float W, float H) {
              float ps =
                  pixelScale / 2;  // pixels per design unit (3840 x 2160)
              if (name == "SCRN_SDR") calibration(W, H);
              view.layout(W * 2, 2160, c.hud);
              if (options.trace && !traced) {
                traced = true;
                Log("%s layout:\n%s", name.c_str(), view.describe().c_str());
              }
              view.draw(c.hud, [&](const UiElement& e, float a) {
                if (e.type == "UIImage") {
                  float tint[3] = {1, 1, 1};
                  u32 color = 0;
                  UiFillStyle named;
                  named.color = e.color.empty() ? 0 : Joaat(e.color.c_str());
                  bool tinted =
                      named.color && view.fillColorAt(named, 0, 1, color);
                  for (int i = 0; tinted && i < 3; ++i)
                    tint[i] = ((color >> (8 * i)) & 255) / 255.0f;
                  h.uiImages().draw(c.vectors, e, a, ps,
                                    tinted ? tint : nullptr);
                } else if (e.type == "UIIcon") {
                  // An input glyph (IconToken ~INPUT_FRONTEND_LB~), centred in
                  // its box.
                  std::string token = e.node->childValue("IconToken");
                  token.erase(std::remove(token.begin(), token.end(), '~'),
                              token.end());
                  std::string b = glyphFor(token);
                  if (Glyph* g = b.empty() ? nullptr : glyph(b))
                    drawGlyph(g, (e.rect.x + e.rect.w / 2) / 2,
                              (e.rect.y + e.rect.h / 2) / 2,
                              std::min(e.rect.w, e.rect.h) / 2);
                } else if (e.type == "uiTrapezoid") {
                  // A quad whose sides lean by AngleLeft / AngleRight (degrees
                  // from the base).
                  UiFillStyle fill;
                  u32 color = 0;
                  if (view.fillOf(e, fill) &&
                      view.fillColorAt(fill, 0, a, color)) {
                    const float pi = 3.14159265f;
                    float left = float(atof(
                        e.node->child("AngleLeft") &&
                                e.node->child("AngleLeft")->attribute("value")
                            ? e.node->child("AngleLeft")
                                  ->attribute("value")
                                  ->c_str()
                            : "90"));
                    float right = float(atof(
                        e.node->child("AngleRight") &&
                                e.node->child("AngleRight")->attribute("value")
                            ? e.node->child("AngleRight")
                                  ->attribute("value")
                                  ->c_str()
                            : "90"));
                    float x0 = e.rect.x * ps;
                    float y0 = e.rect.y * ps;
                    float x1 = (e.rect.x + e.rect.w) * ps;
                    float y1 = (e.rect.y + e.rect.h) * ps;
                    float height = y1 - y0;
                    float left_shift = height / std::tan(left * pi / 180);
                    float right_shift = height / std::tan(right * pi / 180);
                    VectorParams p;
                    for (int i = 0; i < 4; ++i)
                      p.color[i] = ((color >> (8 * i)) & 255) / 255.0f;
                    c.vectors.polygon({{x0, y1},
                                       {x0 + left_shift, y0},
                                       {x1 - right_shift, y0},
                                       {x1, y1}},
                                      p);
                  }
                } else if (e.type == "UIRectangle" || e.type == "UICircle") {
                  UiFillStyle fill;
                  if (view.fillOf(e, fill)) {
                    float radius = e.type == "UICircle"
                                       ? std::min(e.rect.w, e.rect.h) / 2
                                   : e.radius > 0 ? e.radius
                                                  : fill.radius;
                    vectorFill(view, fill, e.rect.x * ps, e.rect.y * ps,
                               e.rect.w * ps, e.rect.h * ps, radius * ps, a);
                  }
                }
              });
              std::vector<std::pair<std::string, std::string>> items =
                  screenPrompts(view);
              if (options.trace && !tracedFocus) {
                tracedFocus = true;
                const UiElement* f = view.focused();
                Log("Focused: %s %s (item %s); prompts:",
                    f ? f->type.c_str() : "-", f ? f->name.c_str() : "-",
                    f && f->item ? "yes" : "no");
                for (const auto& it : items)
                  Log("  %s [%s]", it.first.c_str(), it.second.c_str());
              }
              // The calibration screen keeps the centre clear: its prompts
              // stack at the bottom right.
              prompts(items, W, H, name == "SCRN_SDR");
            },
            input))
      return false;
    if (input.up) view.moveFocus(-1);
    if (input.down) view.moveFocus(1);
    if (onInput) {
      std::string leave = onInput(input, view);
      if (!leave.empty()) {
        link = leave;
        return true;
      }
    }
    // A hotkey with a flow link leaves the screen; hint-only hotkeys are the
    // owner's.
    for (const UiHotkey& k : view.hotkeys()) {
      std::string b = PromptButton(k.message);
      bool hit = (b == "A" && input.accept) || (b == "B" && input.back) ||
                 (b == "Menu" && input.menu) || (b == "Y" && input.y);
      if (hit && k.visible && b != "Y" && b != "X" && !k.link.empty()) {
        link = k.link;
        return true;
      }
    }
  }
}

// Brightness (SCRN_SDR from the package's UI data; the engine's own drawing
// when it is absent).
bool BootScreens::brightness(int& next) {
  if (c.hudScreen.uiResources().named("UIScreen", "SCRN_SDR")) {
    UiData data;
    auto publish = [&]() {
      data.set("sdr_calibration.brightnessSetting.valueBinding",
               Format("%d", setup.brightness));
      data.set("sdr_calibration.brightnessSetting.minimumBinding", "0");
      data.set("sdr_calibration.brightnessSetting.maximumBinding", "100");
      data.set("sdr_calibration.brightnessSetting.stepBinding", "1");
      data.set("sdr_calibration.restoreDefaultPromptActive",
               setup.brightness != 50 ? "true" : "false");
    };
    publish();
    std::string link;
    if (!dataScreen("SCRN_SDR", data, link,
                    [&](const Input& in, UiView&) -> std::string {
                      if (in.left)
                        setup.brightness = std::max(0, setup.brightness - 1);
                      if (in.right)
                        setup.brightness = std::min(100, setup.brightness + 1);
                      if (in.x) setup.brightness = 50;
                      publish();
                      return std::string();
                    }))
      return false;
    next = link == "back" || link == "no" ? -1 : 1;
    return true;
  }
  std::string title = c.game.find("BOOTFLOW_BRIGHTNESS"),
              level = c.game.find("BOOTFLOW_SDR_BRIGHTNESS"),
              hint = c.game.find("BOOTFLOW_SDR_BRIGHTNESS_DESC");
  Input input;
  for (;;) {
    if (!frame(
            Rgba(64, 64, 60),
            [&](float W, float H) {
              c.hud.rect(0, 0, W, H, Rgba(64, 64, 60));
              c.hud.text(Face::Bold, 15, 20, 12, White, title);
              c.hud.rect(16, 34, 300, 120, Rgba(20, 20, 22, 220));
              c.hud.rect(24, 44, 284, 26, Rgba(255, 255, 255, 235));
              c.hud.text(Face::Body, 15, 32, 49, Rgba(30, 30, 34), level);
              c.hud.text(Face::Body, 15, 300, 49, Rgba(30, 30, 34),
                         Format("%d", setup.brightness), Align::Right);
              c.hud.rect(200, 64, 80, 2, Rgba(30, 30, 34, 120));
              c.hud.rect(200, 64, 80.0f * setup.brightness / 100, 2,
                         Rgba(214, 70, 110));
              richText(Face::Body, 14, 24, 82, 280, White, hint);
              // The calibration target: a black tile whose symbol lightens with
              // the level.
              float s = 96;
              c.hud.rect(W / 2 - s / 2, H / 2 - s / 2, s, s, Rgba(6, 6, 6));
              u8 g = u8(std::min(255, 6 + setup.brightness / 4));
              c.hud.text(Face::Title, 64, W / 2, H / 2 - 40, Rgba(g, g, g),
                         "R*", Align::Center);
              prompts({{adjustLabel, "<>"},
                       {restoreLabel, "Y"},
                       {continueLabel, "A"},
                       {backLabel, "B"}},
                      W, H);
            },
            input))
      return false;
    if (input.left) setup.brightness = std::max(0, setup.brightness - 1);
    if (input.right) setup.brightness = std::min(100, setup.brightness + 1);
    if (input.y) setup.brightness = 50;
    if (input.accept) {
      next = 1;
      return true;
    }
    if (input.back) {
      next = -1;
      return true;
    }
  }
}

// "Finish setup?" (SCRN_FinalizeOptions from the package's UI data; the
// engine's own drawing when it is absent).
bool BootScreens::finish(int& next) {
  if (c.hudScreen.uiResources().named("UIScreen", "SCRN_FinalizeOptions")) {
    UiData data;
    data.set("boot_flow.dataProvider.settingsMenuEnabled", "true");
    for (;;) {
      std::string link;
      if (!dataScreen("SCRN_FinalizeOptions", data, link, nullptr))
        return false;
      if (link == "start") {  // Settings: the menu, then back here
        if (!settingsMenu()) return false;
        continue;
      }
      next = link == "no" ? -1 : 1;
      return true;
    }
  }
  Log("Boot: SCRN_FinalizeOptions is not in the package's UI data; setup "
      "finishes without it.");
  next = 1;
  return true;
}

// 6. Legal notices: copyright and the photosensitivity health warning, then
// Next. The legal notices: SCRN_BootLegal (assets\data\boot_screens.xml). As in
// the footage, Copyright is already read (locked), the photosensitivity warning
// shows, and Next unlocks after a countdown.
bool BootScreens::legal() {
  UiData data;
  data.set("legal.title", c.game.find(0x0AF5E6CCu));      // Legal Notices
  data.set("legal.copyright", c.game.find(0xAE5D2B7Bu));  // Copyright
  std::string warning =
      c.game.find(0xDBEBF39Du);  // Photosensitivity Health Warning
  data.set("legal.warning", warning);
  data.set("legal.next", c.game.find(0x63E3F2C6u));  // Next
  data.set("legal.heading", warning);
  data.set("legal.subheading", c.game.find(0x6F835FC4u));
  data.set("legal.p1", c.game.find(0x5D2CBB17u));
  data.set("legal.p2", c.game.find(0x06448D48u));
  data.set("legal.p3", c.game.find(0xEB1456E8u));
  Log("Boot: legal notices.");
  ULONGLONG start = GetTickCount64();
  const int seconds = 5;
  auto publish = [&]() {
    int left = seconds - int((GetTickCount64() - start) / 1000);
    data.set("legal.countdown", left > 0 ? Format("%d", left) : std::string());
    data.set("legal.nextEnabled", left > 0 ? "false" : "true");
    return left <= 0;
  };
  publish();
  std::string link;
  return dataScreen("SCRN_BootLegal", data, link,
                    [&](const Input& in, UiView& view) -> std::string {
                      bool unlocked = publish();
                      const UiElement* focused = view.focused();
                      if (in.accept && unlocked) {
                        if (focused && focused->name == "ROW_Next")
                          return "next";
                        view.moveFocus(1);
                      }
                      return std::string();
                    });
}

// The settings menu: SCRN_SettingsMenu from the package, filled the way the
// game's settings data provider does: Categories (the tab shards), ItemSource
// (rows built from the package's row templates by their Type), InfoPanel (the
// focused row's label, description and preview). Values are kept in setup.xml;
// the boot choices share theirs (brightness, text size, subtitles).
bool BootScreens::settingsMenu() {
  if (settingsTabs.empty()) {
    // The native reflection records, exported by
    // tools/export_settings_catalog.py.
    settingsTabs = LoadSettingsCatalog(c.hudScreen.dataDirectory() +
                                       L"settings_native.xml");
    if (settingsTabs.empty())
      settingsTabs = LoadSettingsCatalog(c.hudScreen.dataDirectory() +
                                         L"settings_catalog.xml");
  }
  if (settingsTabs.empty() ||
      !c.hudScreen.uiResources().named("UIScreen", "SCRN_SettingsMenu")) {
    Log("Settings: the menu is not available.");
    return true;
  }
  std::map<std::string, double> values;
  for (const auto& o : setup.options) values[o.first] = double(o.second);
  // Rows that are the boot choices' own settings.
  auto linked = [&](const std::string& key, double& value, bool write) {
    auto set = [&](int& field) {
      if (write)
        field = int(std::llround(value));
      else
        value = field;
    };
    if (key == "display.brightness")
      set(setup.brightness);
    else if (key == "ui.text_size")
      set(setup.textSize);
    else if (key == "ui.subtitle_size")
      set(setup.subtitleSize);
    else if (key == "ui.subtitles") {
      if (write)
        setup.subtitles = value != 0 ? 1 : 0;
      else
        value = setup.subtitles ? 2 : 0;
    } else
      return false;
    return true;
  };
  auto valueOf = [&](const SettingRow& r) {
    double v = r.def;
    if (!linked(r.key, v, false)) {
      auto it = values.find(r.key);
      if (it != values.end()) v = it->second;
    }
    v = std::max(r.min, std::min(r.max, v));
    if (!r.floatRange && r.step > 0)
      v = r.min + std::round((v - r.min) / r.step) * r.step;
    return v;
  };
  auto setValue = [&](const SettingRow& r, double v) {
    v = std::max(r.min, std::min(r.max, v));
    if (!r.floatRange && r.step > 0)
      v = r.min + std::round((v - r.min) / r.step) * r.step;
    if (!linked(r.key, v, true)) values[r.key] = v;
  };
  auto valueOfKey = [&](const std::string& key) {
    for (const SettingTab& t : settingsTabs)
      for (const SettingRow& r : t.rows)
        if (r.key == key) return valueOf(r);
    return 0.0;
  };
  auto enabled = [&](const SettingRow& r) {
    return !r.locked && (r.requires.empty() || valueOfKey(r.requires) != 0);
  };
  auto adjustable = [&](const SettingRow& r) {
    return r.kind == "Toggle" || r.kind == "RadioToggle" ||
           r.kind == "Stepper" || r.kind == "StepperRaw" ||
           r.kind == "StepperNoLabel" || r.kind == "Dropdown" ||
           r.kind == "HudElement" || r.kind == "LanguageSelect" ||
           r.kind == "Slider" || r.kind == "GraphicsPreset";
  };
  auto numberText = [](const SettingRow& r, double v) {
    return r.floatRange ? Format("%.6g", v)
                        : Format("%d", int(std::llround(v)));
  };
  auto hex = [](u32 hash) { return Format("#%08X", hash); };

  int tab = 0;
  UiData data;
  std::map<std::string, std::map<std::string, std::string>> conversions;
  conversions["settings+toggle"] = {{"0", hex(0x7D23A14Cu)},
                                    {"1", hex(0x89F6A43Eu)}};
  auto publish = [&](int focusedRow) {
    std::vector<UiItem> categories;
    for (size_t i = 0; i < settingsTabs.size(); ++i)
      categories.push_back({{"LabelText", hex(settingsTabs[i].label)},
                            {"isActive", int(i) == tab ? "1" : "0"}});
    data.setList("settings_menu.DataProvider.Categories", categories);
    std::vector<UiItem> rows;
    int settingCount = 0;
    const SettingTab& t = settingsTabs[size_t(tab)];
    for (size_t i = 0; i < t.rows.size(); ++i) {
      const SettingRow& r = t.rows[i];
      // Rows that need an option that is off are not listed (High Contrast's
      // colours).
      if (!r.requires.empty() && valueOfKey(r.requires) == 0) continue;
      UiItem item{{"RowIndex", Format("%zu", i)},
                  {"Name", hex(r.label)},
                  {"Enabled", enabled(r) ? "true" : "false"}};
      if (r.kind == "Header") {
        item["Type"] = "subheader";
      } else {
        ++settingCount;
        double v = valueOf(r);
        item["CanRestoreDefault"] =
            adjustable(r) && enabled(r) && std::abs(v - r.def) > 1e-9 ? "true"
                                                                      : "false";
        if (r.kind == "Toggle" || r.kind == "RadioToggle") {
          item["Type"] = r.kind;
          item["Value"] = v >= 0.5 ? "1" : "0";
          item["Converter"] = "settings+toggle";
          item["Minimum"] = "0";
          item["Maximum"] = "1";
          item["Step"] = "1";
        } else if (r.kind == "Stepper" || r.kind == "StepperRaw" ||
                   r.kind == "StepperNoLabel" || r.kind == "Dropdown" ||
                   r.kind == "HudElement" || r.kind == "LanguageSelect") {
          if (!r.options.empty()) {
            const int index =
                int(std::llround((v - r.min) / (r.step > 0 ? r.step : 1)));
            std::string id = Format("settings+row%d_%zu", tab, i);
            auto& table = conversions[id];
            for (size_t o = 0; o < r.options.size(); ++o)
              table[Format("%zu", o)] = hex(r.options[o]);
            item["Type"] = r.kind;
            item["Value"] = Format(
                "%d", std::max(0, std::min(int(r.options.size()) - 1, index)));
            item["Converter"] = id;
            item["Index"] = Format(
                "%d",
                std::max(0, std::min(int(r.options.size()) - 1, index)) + 1);
            item["RangeSize"] = Format("%zu", r.options.size());
            item["Minimum"] = "0";
            item["Maximum"] = Format("%zu", r.options.size() - 1);
            item["Step"] = "1";
          } else {
            // No option labels were recovered for this native enum. Keep the
            // row functional with its raw numeric value rather than invent
            // labels.
            item["Type"] = "StepperRaw";
            item["Value"] = numberText(r, v);
            item["Minimum"] = numberText(r, r.min);
            item["Maximum"] = numberText(r, r.max);
            item["Step"] = numberText(r, r.step);
            item["Index"] = numberText(r, v);
            item["RangeSize"] = numberText(r, r.max);
          }
        } else if (r.kind == "Slider" || r.kind == "GraphicsPreset") {
          item["Type"] = r.kind;
          item["Value"] = numberText(r, v);
          item["Minimum"] = numberText(r, r.min);
          item["Maximum"] = numberText(r, r.max);
          item["Step"] = numberText(r, r.step);
        } else if (r.kind == "Value" || r.kind == "GeneralInfo") {
          std::string id = Format("settings+value%d_%zu", tab, i);
          conversions[id] = {{"0", hex(r.value)}};
          item["Type"] = "GeneralInfo";
          item["Value"] = "0";
          item["Converter"] = id;
        } else {
          item["Type"] = "Button";
          if (r.transition) item["Transition"] = hex(r.transition);
        }
      }
      rows.push_back(item);
    }
    data.setList("settings_menu.DataProvider.ItemSource", rows);
    data.set("settings_menu.DataProvider.ItemSource.SettingCount",
             Format("%d", settingCount));
    data.set("settings_menu.DataProvider.CurrentCategoryLayoutStyle", t.layout);
    data.set("settings_menu.DataProvider.CurrentCategoryIndex",
             Format("%d", tab));
    data.set("settings_menu.DataProvider.StartCategoryIndex",
             Format("%d", tab));
    data.set("settings_menu.DataProvider.FocusedItemIndex",
             Format("%d", std::max(0, focusedRow)));
    data.set("settings_menu.DataProvider.CategoryChangeStarted", "false");
    data.set("settings_menu.DataProvider.RestoreAllDefaultsEnabled", "true");
    data.set("settings_menu.DataProvider.AccountPickerEnabled", "false");
    data.set("settings_menu.DataProvider.ControlConfigVisible",
             t.layout == "CONTROLS" ? "true" : "false");
    data.set("settings_menu.DataProvider.ScrollHintVisible", "false");
    data.set("settings_menu.DataProvider.TipText", "");
    bool subtitleRow =
        focusedRow >= 0 && size_t(focusedRow) < t.rows.size() &&
        (t.rows[size_t(focusedRow)].key.compare(0, 11, "ui.subtitle") == 0 ||
         t.rows[size_t(focusedRow)].key == "ui.closed_captions" ||
         t.rows[size_t(focusedRow)].key == "ui.speaker_names");
    data.set("settings_menu.DataProvider.ShowExampleSubtitles",
             subtitleRow ? "true" : "false");
    // The info panel: the focused row's label, its description (per option
    // where it has them) and its preview.
    if (focusedRow >= 0 && size_t(focusedRow) < t.rows.size()) {
      const SettingRow& r = t.rows[size_t(focusedRow)];
      int option =
          r.step > 0 ? int(std::llround((valueOf(r) - r.min) / r.step)) : 0;
      option = std::max(0, std::min(int(r.descriptions.size()) - 1, option));
      if (r.descriptions.empty()) option = 0;
      data.set("settings_menu.DataProvider.InfoPanelVisible", "true");
      data.set("settings_menu.DataProvider.InfoPanel.HeaderLabel",
               hex(r.label));
      u32 description =
          r.descriptions.empty()
              ? 0
              : r.descriptions[size_t(std::max(
                    0, std::min(int(r.descriptions.size()) - 1, option)))];
      data.set("settings_menu.DataProvider.InfoPanel.DescriptionLabel",
               description ? hex(description) : std::string());
      std::string preview =
          r.previews.empty()
              ? std::string()
              : r.previews[size_t(
                    std::max(0, std::min(int(r.previews.size()) - 1, option)))];
      data.set("settings_menu.DataProvider.InfoPanel.PreviewTexture", preview);
    } else {
      data.set("settings_menu.DataProvider.InfoPanelVisible", "false");
    }
  };
  int focusedRow = -1;
  bool closedInside = false;
  publish(focusedRow);
  Log("Settings: opened (%zu tabs).", settingsTabs.size());
  std::string link;
  bool ok = dataScreen(
      "SCRN_SettingsMenu", data, link,
      [&](const Input& in, UiView& view) -> std::string {
        if (closedInside) return "closed";
        for (auto& table : conversions)
          view.conversionsById[table.first] = table.second;
        const UiElement* f = view.focused();
        int row = -1;
        if (f && f->item) {
          auto it = f->item->find("RowIndex");
          if (it != f->item->end()) row = atoi(it->second.c_str());
        }
        SettingTab& t = settingsTabs[size_t(tab)];
        if (row >= 0 && size_t(row) < t.rows.size()) {
          const SettingRow& r = t.rows[size_t(row)];
          if (in.accept && r.opens == "brightness") {
            int unused = 0;
            if (!brightness(unused)) return "closed";
          }
          if (enabled(r) && adjustable(r)) {
            const double v = valueOf(r);
            const double step = r.step > 0 ? r.step : 1;
            if (r.kind == "Toggle" || r.kind == "RadioToggle") {
              if (in.accept || in.left || in.right)
                setValue(r, v >= 0.5 ? 0 : 1);
            } else {
              const bool stepper =
                  r.kind == "Stepper" || r.kind == "StepperRaw" ||
                  r.kind == "StepperNoLabel" || r.kind == "Dropdown" ||
                  r.kind == "HudElement" || r.kind == "LanguageSelect";
              const int count =
                  !r.options.empty()
                      ? int(r.options.size())
                      : std::max(1,
                                 int(std::llround((r.max - r.min) / step)) + 1);
              int index = int(std::llround((v - r.min) / step));
              if (stepper) {
                if (in.left) index = (index + count - 1) % count;
                if (in.right) index = (index + 1) % count;
                if (in.left || in.right)
                  setValue(r, r.min + double(index) * step);
              } else {
                if (in.left) setValue(r, v - step);
                if (in.right) setValue(r, v + step);
              }
            }
            if (in.x) setValue(r, r.def);
          }
        }
        if (in.y)  // restore all: every row of this tab
          for (const SettingRow& r : t.rows)
            if (adjustable(r)) setValue(r, r.def);
        if (in.lb || in.rb) {
          tab = (tab + (in.rb ? 1 : int(settingsTabs.size()) - 1)) %
                int(settingsTabs.size());
          view.resetFocus();
          row = -1;
        }
        focusedRow = row;
        publish(focusedRow);
        return std::string();
      });
  // Keep the values (the boot choices' rows are already in the setup).
  setup.options.clear();
  for (const auto& v : values)
    setup.options.emplace_back(v.first, int(std::llround(v.second)));
  Log("Settings: closed (%s).", link.c_str());
  return ok && link != "closed";
}

void BootScreens::loadSettingsValues() {
  settingsValues.clear();
  for (const auto& o : setup.options)
    settingsValues[o.first] = double(o.second);
  if (settingsConversions.empty())
    settingsConversions["settings+toggle"] = {
        {"0", Format("#%08X", 0x7D23A14Cu)},
        {"1", Format("#%08X", 0x89F6A43Eu)}};
}

// The native settings_app_host/settings_main scene has its own data context. It
// uses the same native row set and interaction model as the direct
// SCRN_SettingsMenu path.
void BootScreens::publishSettings(UiData& data, int tab, int focusedRow) {
  auto linked = [&](const std::string& key, double& value, bool write) {
    auto set = [&](int& field) {
      if (write)
        field = int(std::llround(value));
      else
        value = field;
    };
    if (key == "display.brightness")
      set(setup.brightness);
    else if (key == "ui.text_size")
      set(setup.textSize);
    else if (key == "ui.subtitle_size")
      set(setup.subtitleSize);
    else if (key == "ui.subtitles") {
      if (write)
        setup.subtitles = value != 0 ? 1 : 0;
      else
        value = setup.subtitles ? 2 : 0;
    } else
      return false;
    return true;
  };
  auto valueOf = [&](const SettingRow& r) {
    double v = r.def;
    if (!linked(r.key, v, false)) {
      auto it = settingsValues.find(r.key);
      if (it != settingsValues.end()) v = it->second;
    }
    v = std::max(r.min, std::min(r.max, v));
    if (!r.floatRange && r.step > 0)
      v = r.min + std::round((v - r.min) / r.step) * r.step;
    return v;
  };
  auto valueOfKey = [&](const std::string& key) {
    for (const SettingTab& t : settingsTabs)
      for (const SettingRow& r : t.rows)
        if (r.key == key) return valueOf(r);
    return 0.0;
  };
  auto enabled = [&](const SettingRow& r) {
    return !r.locked && (r.requires.empty() || valueOfKey(r.requires) != 0);
  };
  auto adjustable = [&](const SettingRow& r) {
    return r.kind == "Toggle" || r.kind == "RadioToggle" ||
           r.kind == "Stepper" || r.kind == "StepperRaw" ||
           r.kind == "StepperNoLabel" || r.kind == "Dropdown" ||
           r.kind == "HudElement" || r.kind == "LanguageSelect" ||
           r.kind == "Slider" || r.kind == "GraphicsPreset";
  };
  auto numberText = [](const SettingRow& r, double v) {
    return r.floatRange ? Format("%.6g", v)
                        : Format("%d", int(std::llround(v)));
  };
  auto hex = [](u32 hash) { return Format("#%08X", hash); };
  tab = std::max(0, std::min(int(settingsTabs.size()) - 1, tab));
  std::vector<UiItem> categories;
  for (size_t i = 0; i < settingsTabs.size(); ++i)
    categories.push_back({{"LabelText", hex(settingsTabs[i].label)},
                          {"isActive", int(i) == tab ? "1" : "0"}});
  data.setList("settings_menu.DataProvider.Categories", categories);
  std::vector<UiItem> rows;
  int settingCount = 0;
  const SettingTab& t = settingsTabs[size_t(tab)];
  for (size_t i = 0; i < t.rows.size(); ++i) {
    const SettingRow& r = t.rows[i];
    if (!r.requires.empty() && valueOfKey(r.requires) == 0) continue;
    UiItem item{{"RowIndex", Format("%zu", i)},
                {"Name", hex(r.label)},
                {"Enabled", enabled(r) ? "true" : "false"}};
    if (r.kind == "Header") {
      item["Type"] = "subheader";
    } else {
      ++settingCount;
      double v = valueOf(r);
      item["CanRestoreDefault"] =
          adjustable(r) && enabled(r) && std::abs(v - r.def) > 1e-9 ? "true"
                                                                    : "false";
      if (r.kind == "Toggle" || r.kind == "RadioToggle") {
        item["Type"] = r.kind;
        item["Value"] = v >= 0.5 ? "1" : "0";
        item["Converter"] = "settings+toggle";
        item["Minimum"] = "0";
        item["Maximum"] = "1";
        item["Step"] = "1";
      } else if (r.kind == "Stepper" || r.kind == "StepperRaw" ||
                 r.kind == "StepperNoLabel" || r.kind == "Dropdown" ||
                 r.kind == "HudElement" || r.kind == "LanguageSelect") {
        if (!r.options.empty()) {
          const int index =
              int(std::llround((v - r.min) / (r.step > 0 ? r.step : 1)));
          std::string id = Format("settings+row%d_%zu", tab, i);
          auto& table = settingsConversions[id];
          for (size_t o = 0; o < r.options.size(); ++o)
            table[Format("%zu", o)] = hex(r.options[o]);
          item["Type"] = r.kind;
          item["Value"] = Format(
              "%d", std::max(0, std::min(int(r.options.size()) - 1, index)));
          item["Converter"] = id;
          item["Index"] = Format(
              "%d",
              std::max(0, std::min(int(r.options.size()) - 1, index)) + 1);
          item["RangeSize"] = Format("%zu", r.options.size());
          item["Minimum"] = "0";
          item["Maximum"] = Format("%zu", r.options.size() - 1);
          item["Step"] = "1";
        } else {
          item["Type"] = "StepperRaw";
          item["Value"] = numberText(r, v);
          item["Minimum"] = numberText(r, r.min);
          item["Maximum"] = numberText(r, r.max);
          item["Step"] = numberText(r, r.step);
          item["Index"] = numberText(r, v);
          item["RangeSize"] = numberText(r, r.max);
        }
      } else if (r.kind == "Slider" || r.kind == "GraphicsPreset") {
        item["Type"] = r.kind;
        item["Value"] = numberText(r, v);
        item["Minimum"] = numberText(r, r.min);
        item["Maximum"] = numberText(r, r.max);
        item["Step"] = numberText(r, r.step);
        if (r.kind == "GraphicsPreset")
          data.set("settings_menu.DataProvider.GraphicsPreset",
                   "GFX_MASTER_QUALITY_PRESET_CUSTOM");
      } else if (r.kind == "Value" || r.kind == "GeneralInfo") {
        std::string id = Format("settings+value%d_%zu", tab, i);
        settingsConversions[id] = {{"0", hex(r.value)}};
        item["Type"] = r.kind == "GeneralInfo" ? "GeneralInfo" : "GeneralInfo";
        item["Value"] = "0";
        item["Converter"] = id;
      } else {
        item["Type"] = "Button";
        if (r.transition) item["Transition"] = hex(r.transition);
      }
    }
    rows.push_back(item);
  }
  data.setList("settings_menu.DataProvider.ItemSource", rows);
  data.set("settings_menu.DataProvider.ItemSource.SettingCount",
           Format("%d", settingCount));
  bool anyDefault = false;
  for (const SettingRow& r : t.rows)
    if (adjustable(r) && enabled(r)) {
      anyDefault = true;
      break;
    }
  data.set("settings_menu.DataProvider.CurrentCategoryLayoutStyle", t.layout);
  data.set("settings_menu.DataProvider.CurrentCategoryIndex",
           Format("%d", tab));
  data.set("settings_menu.DataProvider.StartCategoryIndex", Format("%d", tab));
  data.set("settings_menu.DataProvider.FocusedItemIndex",
           Format("%d", std::max(0, focusedRow)));
  data.set("settings_menu.DataProvider.CategoryChangeStarted", "false");
  data.set("settings_menu.DataProvider.RestoreAllDefaultsEnabled",
           anyDefault ? "true" : "false");
  data.set("settings_menu.DataProvider.AccountPickerEnabled", "false");
  data.set("settings_menu.DataProvider.ControlConfigVisible",
           t.layout == "CONTROLS" ? "true" : "false");
  data.set("settings_menu.DataProvider.ScrollHintVisible", "false");
  data.set("settings_menu.DataProvider.TipText", "");
  bool subtitleRow =
      focusedRow >= 0 && size_t(focusedRow) < t.rows.size() &&
      (t.rows[size_t(focusedRow)].key.compare(0, 11, "ui.subtitle") == 0 ||
       t.rows[size_t(focusedRow)].key == "ui.closed_captions" ||
       t.rows[size_t(focusedRow)].key == "ui.speaker_names");
  data.set("settings_menu.DataProvider.ShowExampleSubtitles",
           subtitleRow ? "true" : "false");
  if (focusedRow >= 0 && size_t(focusedRow) < t.rows.size()) {
    const SettingRow& r = t.rows[size_t(focusedRow)];
    int option =
        r.step > 0 ? int(std::llround((valueOf(r) - r.min) / r.step)) : 0;
    option =
        r.descriptions.empty()
            ? 0
            : std::max(0, std::min(int(r.descriptions.size()) - 1, option));
    data.set("settings_menu.DataProvider.InfoPanelVisible", "true");
    data.set("settings_menu.DataProvider.InfoPanel.HeaderLabel", hex(r.label));
    u32 description =
        r.descriptions.empty() ? 0 : r.descriptions[size_t(option)];
    data.set("settings_menu.DataProvider.InfoPanel.DescriptionLabel",
             description ? hex(description) : std::string());
    std::string preview =
        r.previews.empty()
            ? std::string()
            : r.previews[size_t(
                  std::max(0, std::min(int(r.previews.size()) - 1, option)))];
    data.set("settings_menu.DataProvider.InfoPanel.PreviewTexture", preview);
  } else {
    data.set("settings_menu.DataProvider.InfoPanelVisible", "false");
  }
}

bool BootScreens::settingsInput(const Input& in, UiView& view,
                                std::string& link) {
  if (settingsTabs.empty()) return false;
  for (auto& table : settingsConversions)
    view.conversionsById[table.first] = table.second;
  auto linked = [&](const std::string& key, double& value, bool write) {
    auto set = [&](int& field) {
      if (write)
        field = int(std::llround(value));
      else
        value = field;
    };
    if (key == "display.brightness")
      set(setup.brightness);
    else if (key == "ui.text_size")
      set(setup.textSize);
    else if (key == "ui.subtitle_size")
      set(setup.subtitleSize);
    else if (key == "ui.subtitles") {
      if (write)
        setup.subtitles = value != 0 ? 1 : 0;
      else
        value = setup.subtitles ? 2 : 0;
    } else
      return false;
    return true;
  };
  auto valueOf = [&](const SettingRow& r) {
    double v = r.def;
    if (!linked(r.key, v, false)) {
      auto it = settingsValues.find(r.key);
      if (it != settingsValues.end()) v = it->second;
    }
    v = std::max(r.min, std::min(r.max, v));
    if (!r.floatRange && r.step > 0)
      v = r.min + std::round((v - r.min) / r.step) * r.step;
    return v;
  };
  auto setValue = [&](const SettingRow& r, double v) {
    v = std::max(r.min, std::min(r.max, v));
    if (!r.floatRange && r.step > 0)
      v = r.min + std::round((v - r.min) / r.step) * r.step;
    if (!linked(r.key, v, true)) settingsValues[r.key] = v;
  };
  auto valueOfKey = [&](const std::string& key) {
    for (const SettingTab& t : settingsTabs)
      for (const SettingRow& r : t.rows)
        if (r.key == key) return valueOf(r);
    return 0.0;
  };
  auto enabled = [&](const SettingRow& r) {
    return !r.locked && (r.requires.empty() || valueOfKey(r.requires) != 0);
  };
  auto adjustable = [&](const SettingRow& r) {
    return r.kind == "Toggle" || r.kind == "RadioToggle" ||
           r.kind == "Stepper" || r.kind == "StepperRaw" ||
           r.kind == "StepperNoLabel" || r.kind == "Dropdown" ||
           r.kind == "HudElement" || r.kind == "LanguageSelect" ||
           r.kind == "Slider" || r.kind == "GraphicsPreset";
  };
  const UiElement* f = view.focused();
  int row = -1;
  if (f && f->item) {
    auto it = f->item->find("RowIndex");
    if (it != f->item->end()) row = atoi(it->second.c_str());
  }
  SettingTab& t = settingsTabs[size_t(settingsTab)];
  if (row >= 0 && size_t(row) < t.rows.size()) {
    const SettingRow& r = t.rows[size_t(row)];
    if (in.accept && r.opens == "brightness") {
      int unused = 0;
      if (!brightness(unused)) {
        link = "closed";
        return true;
      }
    }
    if (enabled(r) && adjustable(r)) {
      const double v = valueOf(r);
      const double step = r.step > 0 ? r.step : 1;
      if (r.kind == "Toggle" || r.kind == "RadioToggle") {
        if (in.accept || in.left || in.right) setValue(r, v >= 0.5 ? 0 : 1);
      } else {
        const bool stepper = r.kind == "Stepper" || r.kind == "StepperRaw" ||
                             r.kind == "StepperNoLabel" ||
                             r.kind == "Dropdown" || r.kind == "HudElement" ||
                             r.kind == "LanguageSelect";
        const int count =
            !r.options.empty()
                ? int(r.options.size())
                : std::max(1, int(std::llround((r.max - r.min) / step)) + 1);
        int index = int(std::llround((v - r.min) / step));
        if (stepper) {
          if (in.left) index = (index + count - 1) % count;
          if (in.right) index = (index + 1) % count;
          if (in.left || in.right) setValue(r, r.min + double(index) * step);
        } else {
          if (in.left) setValue(r, v - step);
          if (in.right) setValue(r, v + step);
        }
      }
      if (in.x) setValue(r, r.def);
    }
  }
  if (in.y)
    for (const SettingRow& r : t.rows)
      if (adjustable(r)) setValue(r, r.def);
  if (in.lb || in.rb) {
    settingsTab = (settingsTab + (in.rb ? 1 : int(settingsTabs.size()) - 1)) %
                  int(settingsTabs.size());
    view.resetFocus();
    row = -1;
  }
  settingsFocused = row;
  return false;
}

// The startup (exe: the top-level application state machine FUN_1453ebfe0).
bool BootScreens::run() {
  firstBoot = !setup.load();
  Log("Startup: %s.", firstBoot ? "first boot (no setup.xml)" : "setup found");
  prepareStinger();
  // Application state 2: the platform splash (xg:/xbs_splash.png).
  Log("Startup: application state 2, the splash.");
  if (!splash()) return false;
  // Application state 3, the main loop: its enter (FUN_14081afb0) runs the
  // startup sequencer.
  Log("Startup: application state 3, the main loop; the startup sequencer "
      "runs.");
  if (!sequence()) return false;
  c.renderer.setWorldVisible(true);
  return true;
}

// The startup sequencer (FUN_141d83960): a step number (DAT_1498f828c) switched
// on until it stops changing. The steps' core-service work (platform services,
// streaming, the session) has no counterpart here beyond what the content boot
// already did; each step is logged with its handler.
bool BootScreens::sequence() {
  int step = 2;
  while (step != 0) {
    switch (step) {
      case 2:  // FUN_1421b7060
        Log("Startup step 2 (FUN_1421b7060) -> 1.");
        step = 1;
        break;
      case 1:  // FUN_14582a8d0
        Log("Startup step 1 (FUN_14582a8d0) -> 3.");
        step = 3;
        break;
      case 3:  // FUN_1421b7070: waits for the core resources while pumping,
               // then platform services
        Log("Startup step 3 (FUN_1421b7070): core resources ready (the content "
            "boot finished) -> 4.");
        step = 4;
        break;
      case 4:  // FUN_1421b71a0
        Log("Startup step 4 (FUN_1421b71a0) -> 5.");
        step = 5;
        break;
      case 5:  // FUN_1421b71e0
        Log("Startup step 5 (FUN_1421b71e0) -> 6.");
        step = 6;
        break;
      case 6:  // FUN_1421b7200: waits out a pending profile load; FUN_145946370
               // keeps the language
        Log("Startup step 6 (FUN_1421b7200): language kept (the package's "
            "American text) -> 0xD.");
        step = 0xD;
        break;
      case 0xD:  // FUN_1421b7530
        if (!runBootFlowApp()) return false;
        // The setup flow is finished; the loading_screen cover now plays while
        // the game level completes, then the sequencer returns to step 0 and
        // the session starts.
        Log("Startup step 0xD: boot_flow is no longer active; loading screen "
            "while the level completes.");
        if (!loadingArt()) return false;
        Log("Startup step 0xD: level loading done -> 0.");
        step = 0;
        break;
      default:
        step = 0;
    }
  }
  Log("Startup: sequencer idle (step 0); the session starts.");
  return true;
}

// Step 0xD: the UI runs while the app boot_flow (joaat BAAB6434) is active. The
// app is launched by the flow state of type E307CF7F (FUN_1427e8c10): with an
// engaged user (here the local user, always present) it requests "exit" and
// posts "launch boot_flow" to the app manager.
bool BootScreens::runBootFlowApp() {
  Log("Startup: engaged user present; state E307CF7F launches app boot_flow.");
  // A language chosen on an earlier boot: the text bank is loaded before the
  // flow, so the startup's labels use it too.
  if (setup.language != activeLanguage) applyLanguage(setup.language);
  ensureHostMovie();
  const FlowBlock* block = flowBlock("boot_flow_new/flow/boot_flow_main");
  if (!block) {
    Log("Startup: boot_flow has no flow block (neither the package's nor a "
        "reconstruction); skipped.");
    return true;
  }
  appActive("boot_flow", true);
  FlowRuntime app(*this, *block);
  std::string last;
  int idle = 0;
  // Flow timers (fades, delays) run on real time: frames are paced by the
  // display, and a state change loops back without a frame (no time passes
  // then). Long stalls (the stinger) count 0.1 s.
  ULONGLONG flowClock = GetTickCount64();
  while (!app.finished() && !closing) {
    ULONGLONG tick = GetTickCount64();
    app.update(std::min(0.1f, float(tick - flowClock) / 1000.0f));
    flowClock = tick;
    // The scene document asked for its BINK movie: play it now, while that
    // scene state is the active one, and follow the document's completion link.
    if (sceneStingerPending && !closing) {
      sceneStingerPending = false;
      prepareStinger();
      if (!stinger()) {
        closing = true;
        break;
      }
      app.input(sceneStingerLink.empty() ? "to_next_screen" : sceneStingerLink);
    }
    std::string now = app.describe();
    if (app.finished()) break;
    if (now != last) {
      Log("Startup: boot_flow at %s", now.c_str());
      last = now;
      idle = 0;
      continue;
    }
    if (app.finished() || closing) break;
    // The flow waits (a fade, a scene, a timer): draw the scene host and keep
    // the window alive.
    Input input;
    if (!frame(
            Rgba(0, 0, 0),
            [&](float W, float H) {
              ULONGLONG now = GetTickCount64();
              const double dt =
                  scenePrevious ? (now - scenePrevious) / 1000.0 : 0.0;
              scenePrevious = now;
              if (hostMovie) hostMovie->update(dt);
              if (hostView) {
                hostView->update(hostData, dt);
                hostView->layout(W * 2, 2160, c.hud);
              }
              auto drawHostView = [&]() {
                if (hostView) drawElements(*hostView, W, H, pixelScale / 2);
              };
              auto drawHost = [&]() {
                if (!hostMovie) return;
                const gfx::Movie& movie = hostMovie->movie();
                if (movie.width <= 0 || movie.height <= 0) return;
                RECT client{};
                GetClientRect(c.window.handle(), &client);
                float pw = float(client.right), ph = float(client.bottom);
                float k = std::max(pw / movie.width, ph / movie.height);
                gfx::ColorTransform color;
                hostMovie->draw(c.vectors,
                                {k, 0, 0, k, (pw - movie.width * k) / 2,
                                 (ph - movie.height * k) / 2},
                                color);
              };
              // The scene state's ParentPath names the view and panel the scene
              // lives in (MV_Boot_Flow_Host.PAN_Host,
              // MV_Settings_Host.PAN_Settings_Page_Host): the scene is laid out
              // in that panel's rectangle. The view is a scene below it (its
              // root's name is the path's first part), else the boot flow's
              // host view.
              auto slotIn = [&](const std::string& parent,
                                const UiElement** found, size_t below) {
                UiRect r{0, 0, W * 2, 2160};
                const UiElement* p = nullptr;
                std::string first = parent.substr(0, parent.find('.'));
                for (size_t i = below; i-- > 0 && !p && !parent.empty();)
                  if (sceneStack[i].view &&
                      sceneStack[i].view->root().name == first)
                    p = sceneStack[i].view->findPath(parent);
                if (!p && hostView && !parent.empty())
                  p = hostView->findPath(parent);
                if (found) *found = p;
                if (p && p->visible && p->rect.w > 0 && p->rect.h > 0)
                  r = p->rect;
                return r;
              };
              // The scenes below the current one, bottom first, each in its
              // parent's panel.
              auto drawStack = [&]() {
                for (size_t i = 0; i < sceneStack.size(); ++i) {
                  StackedScene& s = sceneStack[i];
                  if (!s.view) continue;
                  s.view->update(s.data, dt);
                  s.view->layoutIn(slotIn(s.parent, nullptr, i), c.hud);
                  if (s.path.find("screens/sdr") != std::string::npos)
                    calibration(W, H, s.view->rootOpacity());
                  drawElements(*s.view, W, H, pixelScale / 2);
                }
              };
              // The previous screen while its ExitAnimation plays (then the new
              // one fades in).
              auto drawOutgoing = [&]() {
                if (!outgoingView) return;
                outgoingView->update(outgoingData, dt);
                outgoingView->layoutIn(
                    slotIn(outgoingParent, nullptr, sceneStack.size()), c.hud);
                if (outgoingPath.find("screens/sdr") != std::string::npos)
                  calibration(W, H, outgoingView->rootOpacity());
                drawElements(*outgoingView, W, H, pixelScale / 2);
                if (!outgoingView->rootAnimating()) {
                  outgoingView.reset();
                  outgoingDoc.reset();
                  outgoingLeft = 0;
                }
              };
              if (!sceneView) {
                drawHostView();
                drawHost();
                drawStack();
                drawOutgoing();
                return;
              }
              sceneView->update(sceneData, dt);
              // The scenes below are laid out first: the current one may live
              // in their panels.
              drawHostView();
              drawHost();
              drawStack();
              const UiElement* panel = nullptr;
              UiRect slot = slotIn(sceneMovie, &panel, sceneStack.size());
              if (!sceneSlotLogged) {
                sceneSlotLogged = true;
                if (sceneMovie.empty())
                  Log("Startup: scene %s has no ParentPath; full screen.",
                      scenePath.c_str());
                else if (!panel)
                  Log("Startup: scene %s: ParentPath %s is not in the host "
                      "view; full screen.",
                      scenePath.c_str(), sceneMovie.c_str());
                else
                  Log("Startup: scene %s placed in %s at %.0f,%.0f "
                      "%.0fx%.0f%s.",
                      scenePath.c_str(), sceneMovie.c_str(), slot.x, slot.y,
                      slot.w, slot.h,
                      slot.w == W * 2 && slot.h == 2160 && slot.x == 0 &&
                              slot.y == 0
                          ? " (the full screen)"
                          : "");
              }
              sceneView->layoutIn(slot, c.hud);
              UiView& view = *sceneView;
              if (options.trace && !sceneTraced) {
                sceneTraced = true;
                if (hostView)
                  Log("Startup: host view layout:\n%s",
                      hostView->describe().c_str());
                Log("Startup: scene %s layout:\n%s", scenePath.c_str(),
                    view.describe().c_str());
              }
              drawOutgoing();
              // boot_flow_new/screens/sdr's
              // uiSdrCalibrationTextureRenderBehavior: the native R*
              // calibration image (hdr_sdr_calibration foreground_hdr over
              // background_hdr) at the current brightness, under the screen's
              // panel. The exe renders it in its owner's rectangle
              // (FUN_1423402D0) through a render command (FUN_142340380).
              if (scenePath.find("screens/sdr") != std::string::npos)
                calibration(W, H, view.rootOpacity());
              drawElements(view, W, H, pixelScale / 2);
              // The screen's prompt bar: its hotkeys' hints (the calibration
              // screens keep the centre clear: their prompts stack at the
              // bottom right).
              prompts(screenPrompts(view), W, H,
                      scenePath.find("screens/sdr") != std::string::npos ||
                          scenePath.find("screens/hdr") != std::string::npos);
            },
            input))
      return false;
    if (sceneView) {
      if (input.up) sceneView->moveFocus(-1);
      if (input.down) sceneView->moveFocus(1);
    }
    if (sceneView && scenePath.find("settings_main") != std::string::npos) {
      std::string leave;
      if (settingsInput(input, *sceneView, leave) && !leave.empty()) {
        app.input(leave);
        continue;
      }
      publishSettings(sceneData, settingsTab, settingsFocused);
    }
    // StateHUDAdjustments' option stepper: left and right change the page's
    // setting (the pages themselves turn through the screen's hotkeys, see
    // screenEvent).
    if (scenePath.find("hud_adjustments") != std::string::npos) {
      if (input.left || input.right) {
        int value = hudPage == 0   ? setup.navigation
                    : hudPage == 1 ? setup.textSize
                                   : subtitleOption();
        int count = hudPage == 2 ? 4 : hudPage == 1 ? 4 : 3;
        value = (value + (input.right ? 1 : -1) + count) % count;
        if (hudPage == 0)
          setup.navigation = value;
        else if (hudPage == 1)
          setup.textSize = value;
        else {
          setup.subtitles = value > 0;
          setup.subtitleSize = std::max(0, value - 1);
        }
        if (sceneView) sceneView->textLevel = setup.textSize + 1;
        updateHudAdjustments();
        setup.save();
      }
    }
    if (scenePath.find("screens/sdr") != std::string::npos &&
        (input.left || input.right)) {
      setup.brightness =
          std::max(0, std::min(100, setup.brightness + (input.right ? 1 : -1)));
      sceneData.set("sdr_calibration.brightnessSetting.valueBinding",
                    Format("%d", setup.brightness));
      setup.save();
      Log("Startup: SDR brightness %d.", setup.brightness);
    }
    if (scenePath.find("screens/sdr") != std::string::npos && input.x) {
      setup.brightness = 50;
      sceneData.set("sdr_calibration.brightnessSetting.valueBinding",
                    Format("%d", setup.brightness));
      setup.save();
    }
    if (input.accept && sceneView &&
        scenePath.find("language_selection") != std::string::npos) {
      std::string code = "en";
      if (const UiElement* f = sceneView->focused())
        if (f->item) {
          auto it = f->item->find("Language");
          if (it != f->item->end()) code = it->second;
        }
      if (code != activeLanguage) applyLanguage(code);
    }
    // The screen's hotkeys (uiScreenHotkeyBehavior): a button's input message
    // selects the screen's enabled hotkey for it; its code event goes to the
    // native state that owns the screen (screenEvent), else its flow link is
    // followed. An authored but disabled hotkey swallows the input; a button
    // the screen has no hotkey for falls back to the generic key.
    struct Press {
      bool pressed;
      const char* message;
      const char* fallback;
    };
    // Y is ResetDefaultAllOptions on the calibration screens, ResetDefaults on
    // the settings screen (its restoreDefaultsHotkey).
    const Press presses[] = {
        {input.accept, "rage__fwuiInputMessageAccept", "accept"},
        {input.back, "rage__fwuiInputMessageBack", "back"},
        {input.menu, "rage__fwuiInputMessageExitMenu", "menu"},
        {input.x, "rage__fwuiInputMessageResetDefaultSingleOption", nullptr},
        {input.y, "rage__fwuiInputMessageResetDefaultAllOptions", nullptr},
        {input.y, "rage__fwuiInputMessageResetDefaults", nullptr},
        {input.option, "rage__fwuiInputMessageMenuOption", nullptr}};
    for (const Press& p : presses) {
      if (!p.pressed || app.finished()) continue;
      bool authored = false;
      const UiHotkey* k =
          sceneView ? sceneView->hotkey(p.message, &authored) : nullptr;
      if (k) {
        bool handled = !k->event.empty() && screenEvent(k->event, app);
        if (!handled && !k->link.empty()) app.input(k->link);
      } else if (!authored && p.fallback) {
        app.input(p.fallback);
      }
    }
    if (++idle == 30 * 60)
      Log("Startup: boot_flow is waiting for input at %s.", now.c_str());
  }
  appActive("boot_flow", false);
  if (closing) return false;
  Log("Startup: boot_flow left through '%s'.", app.exitPoint().c_str());
  return true;
}

const FlowBlock* BootScreens::flowBlock(const std::string& path) {
  auto found = blocks.find(path);
  if (found != blocks.end()) return found->second.get();
  if (!documents && c.contentTable)
    documents = std::make_unique<UiDocuments>(*c.contentTable, c.decrypted);
  std::string source;
  std::unique_ptr<FlowBlock> block =
      LoadFlowBlock(documents.get(), path, c.hudScreen.dataDirectory(), source);
  Log("Startup: flow block %s: %s.", path.c_str(),
      block ? source.c_str() : ("unavailable, " + source).c_str());
  return (blocks[path] = std::move(block)).get();
}

// Questions of the reconstructed boot flow (reconstructed__ types), answered
// from the setup and the options.
bool BootScreens::question(const std::string& type, const XmlNode& state) {
  bool answer = false;
  // rage__StateIsAppActive (settings_flow's is_in_boot_flow: AppID boot_flow):
  // whether the app runs.
  if (type == "StateIsAppActive") {
    std::string id = state.childValue("AppID");
    answer =
        std::find(activeApps.begin(), activeApps.end(), id) != activeApps.end();
    Log("Startup: StateIsAppActive %s -> %s.", id.c_str(),
        answer ? "yes" : "no");
    return answer;
  }
  if (type == "reconstructed__StateIsFirstBoot")
    answer = firstBoot;
  else if (type == "reconstructed__StateShouldRunSetup")
    answer = firstBoot || options.setup;
  // Offline boot: there is no Social Club account to link, so the QR prompt is
  // treated as seen and the flow leaves through its own "yes" exit instead of
  // launching the QR app.
  else if (type == "StateHasSocialClubQrBeenSeen")
    answer = true;
  // StateIsWarmBoot (vtable 0x1462EC860; its answer comes from shared question
  // code, not traced). In the flow it is reached only by the account picker's
  // "next_returning_user": "yes" goes to the splash, "no" shows
  // initial_interaction_screen. Launching the game is a cold boot.
  else if (type == "StateIsWarmBoot")
    answer = false;
  else if (type == "reconstructed__StateShouldOpenSettings")
    answer = options.settings;
  else
    Log("Startup: question %s is not answered here; no.", type.c_str());
  Log("Startup: %s -> %s.", type.c_str(), answer ? "yes" : "no");
  return answer;
}

// StateAccountPicker (vtable 0x1462EC3C0). Its update (FUN_1427ED280) turns
// "next" into "next_iis" (89C09BEC): the account picker screen,
// initial_interaction_screen_account_picker. Its message handler
// (FUN_1427ED5F0) then waits for that screen's hotkeys: AccountSelected
// requests "profile_selected" (the splash), ToggleScreenNarration toggles
// narration (see screenEvent).
std::string BootScreens::accountPicker(const XmlNode&) { return "next_iis"; }

// StateHUDAdjustments (vtable 0x1462EC750). Its enter (FUN_1427EC0D0) loads the
// screen with no skip test; its message handler (FUN_1427EC220) pages through
// navigation, text size and subtitles and leaves with "back" before the first
// page or "to_next_screen" after the last.
std::string BootScreens::hudAdjustments(const XmlNode&) { return "next"; }

// StateLanguageSelect (vtable 0x1462EC930). FUN_1427EB390 takes the first
// language that is set (an override, the profile's, the system's:
// FUN_1427EBCE0), and when it is a supported one (FUN_140689230) applies it
// (FUN_1427EB590) without showing the picker. The picker shows only when no
// supported language is known; the saved setup always has one (the package's
// default otherwise).
std::string BootScreens::languageSelect(const XmlNode&) {
  std::string language =
      setup.language.empty() ? std::string("en") : setup.language;
  if (language != activeLanguage) applyLanguage(language);
  Log("Startup: language %s is set; StateLanguageSelect continues without the "
      "picker.",
      language.c_str());
  return "language_selected";
}

void BootScreens::settings(const std::string& type, const XmlNode&) {
  if (type != "StateSaveSettings") return;
  setup.save();
  Log("Startup: settings saved to %s.", Narrow(SetupPath()).c_str());
}

// The screens the engine draws for the reconstructed boot flow; the result is
// the link to follow.
std::string BootScreens::engineScreen(const std::string& screen) {
  int next = 1;
  bool ok = true;
  if (screen == "narration")
    ok = narration();
  else if (screen == "stinger")
    ok = stinger();
  else if (screen == "navigation")
    ok = choice(0, setup.navigation, next);
  else if (screen == "textsize")
    ok = choice(1, setup.textSize, next);
  else if (screen == "subtitles")
    ok = subtitles(next);
  else if (screen == "brightness")
    ok = brightness(next);
  else if (screen == "finish")
    ok = finish(next);
  else if (screen == "settings")
    ok = settingsMenu();
  else if (screen == "legal")
    ok = legal();
  else
    Log("Startup: no engine screen named %s; continuing.", screen.c_str());
  if (!ok) {
    closing = true;
    return std::string();
  }
  return next < 0 ? "back" : "next";
}

void BootScreens::ensureHostMovie() {
  if (hostView) return;
  if (!documents && c.contentTable)
    documents = std::make_unique<UiDocuments>(*c.contentTable, c.decrypted);
  if (!documents) {
    Log("Startup: UIMovieView host has no UI document source; authored scenes "
        "only.");
    return;
  }
  hostDoc = documents->load("boot_flow_new/boot_flow_host");
  if (!hostDoc) {
    Log("Startup: UIMovieView host boot_flow_host is unavailable; authored "
        "scenes only.");
    return;
  }
  hostView = std::make_unique<UiView>(
      c.hudScreen.uiResources(), c.hudScreen.uiStyles(),
      c.hudScreen.uiSubstitutes(), c.game, *hostDoc);
  setupView(*hostView);
  hostData.set("boot_flow.dataProvider.backgroundVisible", "true");
  std::string movieName = hostDoc->childValue("MovieFileName");
  if (movieName.empty()) {
    Log("Startup: UIMovieView host has no MovieFileName; host view only.");
    return;
  }
  hostMovie = MovieView::Load(c.library, movieName);
  if (!hostMovie) {
    Log("Startup: UIMovieView host %s is unavailable; host view only.",
        movieName.c_str());
    return;
  }
  Log("Startup: UIMovieView host %s loads MovieFileName %s.",
      hostDoc->childValue("Name").c_str(), movieName.c_str());
}

void BootScreens::showScene(const FlowNode& node, const XmlNode& state) {
  for (const auto& link : node.links) {
    std::string target;
    for (const std::string& part : link.second)
      target += (target.empty() ? "" : "/") + part;
    Log("Startup: scene link %s -> %s.", link.first.c_str(), target.c_str());
  }
  // A scene on screen whose state is still active (it was not hidden first)
  // stays below this one.
  if (sceneNode) {
    StackedScene below;
    below.node = sceneNode;
    below.doc = std::move(sceneDoc);
    below.view = std::move(sceneView);
    below.data = sceneData;
    below.path = scenePath;
    below.parent = sceneMovie;
    sceneStack.push_back(std::move(below));
    Log("Startup: scene %s stays below the next one.", scenePath.c_str());
  }
  sceneNode = &node;
  scenePath = state.childValue("SceneName");
  sceneMovie = state.childValue("ParentPath");
  sceneView.reset();
  sceneDoc.reset();
  sceneTraced = false;
  sceneSlotLogged = false;
  Log("Startup: scene %s%s%s.", scenePath.c_str(),
      sceneMovie.empty() ? "" : " in ", sceneMovie.c_str());
  if (scenePath.empty()) return;
  if (!documents && c.contentTable)
    documents = std::make_unique<UiDocuments>(*c.contentTable, c.decrypted);
  if (!documents) {
    Log("Startup: scene %s has no UI document index.", scenePath.c_str());
    return;
  }
  sceneDoc = documents->load(scenePath);
  if (!sceneDoc) {
    Log("Startup: scene %s is not readable.", scenePath.c_str());
    return;
  }
  // The splash screen's document owns the Rockstar stinger: a
  // uiBinkMovieDisplayBehavior names Stinger/RSG_STINGER and a
  // uiBinkMovieCompleteEventBehavior links to_next_screen. Play it while this
  // scene state is on screen and leave through that link when it finishes.
  if (const XmlNode* bink = FindType(*sceneDoc, "uiBinkMovieDisplayBehavior")) {
    std::string movieId = bink->childValue("MovieId");
    bool bootMovie = Lower(bink->childValue("IsForBootFlow")) == "true" ||
                     Lower(movieId).find("stinger") != std::string::npos;
    if (!movieId.empty() && bootMovie) {
      sceneStingerLink = "to_next_screen";
      if (const XmlNode* done =
              FindType(*sceneDoc, "uiBinkMovieCompleteEventBehavior")) {
        std::string link = done->childValue("Link");
        if (!link.empty()) sceneStingerLink = link;
      }
      sceneStingerPending = true;
      Log("Startup: scene %s plays BINK %s; completion links %s.",
          scenePath.c_str(), movieId.c_str(), sceneStingerLink.c_str());
    }
  }
  sceneView = std::make_unique<UiView>(
      c.hudScreen.uiResources(), c.hudScreen.uiStyles(),
      c.hudScreen.uiSubstitutes(), c.game, *sceneDoc);
  setupView(*sceneView);
  // EnterAnimation (boot_flow_enter: Alpha 0 -> 100), after the previous
  // screen's exit animation.
  std::string enterAnimation = state.childValue("EnterAnimation");
  if (!enterAnimation.empty()) {
    Tween t = tween(enterAnimation);
    if (t.valid)
      sceneView->animateRoot(t.from, t.to, t.seconds, t.quad,
                             outgoingView ? outgoingLeft : 0.0f);
  }
  sceneData = UiData();
  if (scenePath.find("settings_main") != std::string::npos) {
    // The native settings_app_host flow shows SCRN_SettingsMenu in its page
    // panel. Populate the same provider data the direct settings screen uses.
    if (settingsTabs.empty()) {
      settingsTabs = LoadSettingsCatalog(c.hudScreen.dataDirectory() +
                                         L"settings_native.xml");
      if (settingsTabs.empty())
        settingsTabs = LoadSettingsCatalog(c.hudScreen.dataDirectory() +
                                           L"settings_catalog.xml");
    }
    loadSettingsValues();
    settingsTab = 0;
    settingsFocused = -1;
    publishSettings(sceneData, settingsTab, settingsFocused);
  } else if (scenePath.find("hud_adjustments") != std::string::npos) {
    hudPage = 0;
    updateHudAdjustments();
  } else if (scenePath.find("finalize_options") != std::string::npos) {
    // The finish-setup screen enables the Start hotkey (open settings) when the
    // package's settings app is available; it is, and the exe shows it in this
    // build.
    sceneData.set("boot_flow.dataProvider.settingsMenuEnabled", "true");
    sceneData.set("boot_flow.dataProvider.adjustmentsSkipped", "false");
  } else if (scenePath.find("screens/sdr") != std::string::npos) {
    // StateSDRCalibration's single brightness row: 0..100, step 1, the saved
    // value.
    sceneData.set("sdr_calibration.brightnessSetting.minimumBinding", "0");
    sceneData.set("sdr_calibration.brightnessSetting.maximumBinding", "100");
    sceneData.set("sdr_calibration.brightnessSetting.stepBinding", "1");
    sceneData.set("sdr_calibration.brightnessSetting.valueBinding",
                  Format("%d", setup.brightness));
  } else if (scenePath.find("initial_interaction") != std::string::npos) {
    // StateAccountPicker's data the initial interaction screens bind to: the
    // local profile is signed in, the narration prompt is shown, and its state
    // is the saved narration choice.
    sceneData.set("account_picker.playerSignedIn", "true");
    sceneData.set("account_picker.playerDisplayName", LocalPlayerName());
    sceneData.set("account_picker.showAccountPickerPrompt",
                  "false");  // no platform account picker here
    sceneData.set("account_picker.showNarrationPrompt", "true");
    sceneData.set("account_picker.screenNarrationActive",
                  setup.narration ? "true" : "false");
  }
  if (scenePath.find("language_selection") != std::string::npos) {
    // StateLanguageSelect supplies the platform's language list; the prefab's
    // dictionaries (language_selection_menu_item) name exactly the supported
    // codes. Items bind "Language". The codes are the keys of the item prefab's
    // "Language" conversions (code -> name and flag), in their authored order;
    // the fixed list is used only when the prefab is unreadable.
    std::vector<std::string> codes;
    if (const XmlNode* prefab = prefabDocument(
            "boot_flow_new/controls/language_selection_menu_item")) {
      std::function<void(const XmlNode&)> walk = [&](const XmlNode& n) {
        const XmlNode* bindingSetup = n.child("BindingSetup");
        const XmlNode* converter = n.child("Converter");
        if (bindingSetup && converter &&
            bindingSetup->childValue("Path") == "Language")
          if (const XmlNode* dictionary = converter->child("Dictionary"))
            for (const auto& entry : dictionary->children)
              if (const std::string* key = entry->attribute("key"))
                if (std::find(codes.begin(), codes.end(), *key) == codes.end())
                  codes.push_back(*key);
        for (const auto& child : n.children) walk(*child);
      };
      walk(*prefab);
    }
    if (codes.empty()) {
      Log("Startup: language_selection_menu_item has no Language conversions "
          "here; the engine's list of 13 codes is used.");
      codes = {"en", "fr", "it", "de", "es",      "es-mx",  "pt",
               "ru", "pl", "ja", "ko", "zh-hant", "zh-hans"};
    } else {
      Log("Startup: %zu languages from language_selection_menu_item.",
          codes.size());
    }
    std::vector<UiItem> items;
    for (const std::string& code : codes) {
      UiItem item;
      item["Language"] = code;
      items.push_back(std::move(item));
    }
    sceneData.setList("language_select.AvailableLanguages", std::move(items));
  }
  scenePrevious = GetTickCount64();
}

void BootScreens::hideScene(const FlowNode& node, const XmlNode& state) {
  if (&node != sceneNode) {
    // A scene below the current one (states leave leaf first, so this is rare).
    for (auto it = sceneStack.begin(); it != sceneStack.end(); ++it)
      if (it->node == &node) {
        sceneStack.erase(it);
        break;
      }
    return;
  }
  // ExitAnimation (boot_flow_exit: Alpha 100 -> 0): the screen stays on
  // display, with its data, while it fades out.
  std::string exitAnimation = state.childValue("ExitAnimation");
  Tween t = exitAnimation.empty() ? Tween() : tween(exitAnimation);
  if (t.valid && sceneView && sceneView->rootOpacity() > 0) {
    outgoingView = std::move(sceneView);
    outgoingDoc = std::move(sceneDoc);
    outgoingData = sceneData;
    outgoingParent = sceneMovie;
    outgoingPath = scenePath;
    outgoingView->animateRoot(outgoingView->rootOpacity(), t.to, t.seconds,
                              t.quad);
    outgoingLeft = t.seconds;
  }
  sceneView.reset();
  sceneDoc.reset();
  sceneStingerPending = false;
  sceneStingerLink.clear();
  scenePath.clear();
  sceneMovie.clear();
  sceneNode = nullptr;
  // The scene below becomes the current one again (the settings screen after
  // its brightness screen), as it was left.
  if (!sceneStack.empty()) {
    StackedScene& top = sceneStack.back();
    sceneNode = top.node;
    sceneDoc = std::move(top.doc);
    sceneView = std::move(top.view);
    sceneData = top.data;
    scenePath = top.path;
    sceneMovie = top.parent;
    sceneStack.pop_back();
    sceneTraced = sceneSlotLogged = true;
    Log("Startup: scene %s is on top again.", scenePath.c_str());
  }
}

// The Subtitles screen sets both settings: Off, or on at a size (Small, Medium,
// Large).
bool BootScreens::subtitles(int& next) {
  int value =
      setup.subtitles ? std::max(0, std::min(2, setup.subtitleSize)) + 1 : 0;
  if (!choice(2, value, next)) return false;
  setup.subtitles = value > 0 ? 1 : 0;
  if (value > 0) setup.subtitleSize = value - 1;
  return true;
}

bool BootScreens::runOnly(const std::string& screen) {
  setup.load();
  int next = 0;
  if (screen == "splash") return splash();
  if (screen == "narration") return narration();
  if (screen == "loading") return loadingArt();
  if (screen == "stinger") return stinger();
  if (screen == "navigation") return choice(0, setup.navigation, next);
  if (screen == "textsize") return choice(1, setup.textSize, next);
  if (screen == "subtitles" || screen == "subtitlesize") return subtitles(next);
  if (screen == "brightness") return brightness(next);
  if (screen == "finish") return finish(next);
  if (screen == "legal") return legal();
  if (screen == "settings") return settingsMenu();
  throw Error("Unknown boot screen " + screen +
              " (splash, narration, loading, stinger, navigation, textsize, "
              "subtitles, subtitlesize, brightness, finish, legal).");
}

}  // namespace

bool BootSetup::load() {
  HANDLE file = CreateFileW(SetupPath().c_str(), GENERIC_READ, FILE_SHARE_READ,
                            nullptr, OPEN_EXISTING, 0, nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER size{};
  GetFileSizeEx(file, &size);
  std::vector<u8> bytes(size_t(size.QuadPart));
  DWORD got = 0;
  ReadFile(file, bytes.data(), DWORD(bytes.size()), &got, nullptr);
  CloseHandle(file);
  try {
    std::unique_ptr<XmlNode> root = ParseXml(bytes, "setup.xml");
    if (root->name != "setup" || Attribute(*root, "version", 0) != 3)
      return false;
    const std::string* n = root->attribute("narration");
    narration = n && *n == "true";
    navigation = Attribute(*root, "navigation", 0);
    textSize = Attribute(*root, "textSize", 0);
    subtitles = Attribute(*root, "subtitles", 0);
    subtitleSize = Attribute(*root, "subtitleSize", 1);
    brightness = Attribute(*root, "brightness", 50);
    if (const std::string* l = root->attribute("language")) language = *l;
    options.clear();
    for (const XmlNode* option : root->all("option")) {
      const std::string* key = option->attribute("key");
      if (key) options.push_back({*key, Attribute(*option, "value", 0)});
    }
    return true;
  } catch (const Error&) {
    return false;
  }
}

void BootSetup::save() const {
  CreateDirectoryW(UserDataDirectory().c_str(), nullptr);
  std::ofstream out(SetupPath(), std::ios::trunc);
  out << "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n";
  out << Format(
      "<setup version=\"3\" narration=\"%s\" navigation=\"%d\" textSize=\"%d\" "
      "subtitles=\"%d\" subtitleSize=\"%d\" brightness=\"%d\" language=\"%s\"",
      narration ? "true" : "false", navigation, textSize, subtitles,
      subtitleSize, brightness, language.c_str());
  if (options.empty()) {
    out << " />\n";
    return;
  }
  out << ">\n";
  for (const auto& option : options)
    out << "  <option key=\"" << option.first << "\" value=\"" << option.second
        << "\" />\n";
  out << "</setup>\n";
}

bool RunBootFlow(BootContext& context, const BootOptions& options,
                 BootSetup& setup) {
  BootScreens screens(context, options, setup);
  if (!options.onlyScreen.empty()) {
    screens.runOnly(options.onlyScreen);
    return false;
  }
  return screens.run();
}

}  // namespace rage9re

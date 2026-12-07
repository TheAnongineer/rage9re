// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The UI framework runtime (RAGE fwui) over the package's own UI documents
// (rage/UiResources): a movie view such as MV_HUD becomes a tree of elements
// with their layout parameters, styles, visibility slots and data bindings,
// laid out in the design space of 3840 x 2160 units and drawn through the HUD
// layer. What appears is decided by the data store (UiData), which engine
// systems fill the way the game's native providers do (FeedsRoot.HelpFeed,
// RadarStyle, ...), and by the visibility slots the engine shows. Native
// controls (the compass, the radar, Scaleform display objects) are handed to
// the owner to draw in their laid-out rectangles.
#ifndef RAGE9RE_GAME_FWUI_H_
#define RAGE9RE_GAME_FWUI_H_
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <set>

#include "rage9re/core/xml.h"
#include "rage9re/game/hud.h"
#include "rage9re/rage/style_sheet.h"
#include "rage9re/rage/text_bank.h"
#include "rage9re/rage/ui_resources.h"
#include "rage9re/rage/value_conversions.h"

namespace rage9re {

// Values the package does not hold (its colour palette and the font alias table
// are in the missing executable or in encrypted data), read from
// ui_substitutes.xml beside the engine.
class UiSubstitutes {
 public:
  void load(const std::wstring& path);
  // More native views (fwui XML under <NativeViews>), from another file.
  void loadViews(const std::wstring& path);
  // rgb: 0x00BBGGRR (Rgba layout without alpha); alpha: the colour's own
  // opacity in percent (alpha="63" in the file: COLOR_TEXT_LIGHT_EMPHASIS_LOW
  // is translucent white).
  bool color(u32 nameHash, u32& rgb, int* alpha = nullptr) const;
  Face font(u32 aliasHash) const;
  // Logs an unknown colour once; true the first time.
  bool reportMissingColor(u32 nameHash) const;
  // The game's own palette, platform:/data/ui/loose/main_colortable.zmt: a PSO
  // (PSIN) document. The exe reads it with FUN_141b19640 into a structure of
  // four default colours (one per palette variant), entries {name hash, four
  // colours} kept sorted by hash, and 8-byte alias pairs {name hash, colour
  // name hash} (FUN_141eb59e0). Lookups: FUN_1422fd8a0 direct by hash,
  // FUN_14231e960 through the alias table; the variant index is the palette
  // owner's +0x50. In the file the entries fill PSIN block 1 (20 bytes each); a
  // colour is stored R, G, B, A (0xAABBGGRR). When loaded, the palette is used
  // before the substitutes.
  bool loadPalettePso(const std::vector<u8>& psin, const std::string& source);
  bool hasPalette() const { return !palette.empty(); }
  // A view the game creates natively (its container is not in the package's UI
  // data), written in the substitutes file as fwui XML: <NativeViews><View
  // name="..."><rage__fwuiPanel>...
  const XmlNode* nativeView(const std::string& name) const;

 private:
  std::unique_ptr<XmlNode> document;
  std::vector<std::unique_ptr<XmlNode>> viewDocuments;
  std::map<u32, u32> colors;
  std::map<u32, int> alphas;
  std::map<u32, Face> fonts;
  mutable std::set<u32> reported;
  bool paletteColor(u32 nameHash, u32& argb) const;
  std::map<u32, std::array<u32, 4>>
      palette;                        // name hash -> Color32 per variant
  std::map<u32, u32> paletteAliases;  // name hash -> colour name hash
  u32 paletteDefaults[4] = {0, 0, 0, 0};
  int paletteVariant = 0;
  bool paletteAbgr =
      true;  // byte order (R in the low byte), checked when loading
};

// The engine side of the data bindings: values and lists of items by absolute
// path.
using UiItem = std::map<std::string, std::string>;

class UiData {
 public:
  void set(const std::string& path, const std::string& value);
  void erase(const std::string& path);
  const std::string* get(const std::string& path) const;
  void setList(const std::string& path, std::vector<UiItem> items);
  const std::vector<UiItem>* list(const std::string& path) const;
  u32 version() const { return version_; }

 private:
  std::map<std::string, std::string> values;
  std::map<std::string, std::vector<UiItem>> lists;
  u32 version_ = 1;
};

enum class UiAlign : u8 { Start, Center, End, Stretch };

struct UiRect {
  float x = 0, y = 0, w = 0, h = 0;
};

struct UiBinding {
  std::string member, path;
  bool absolute = false;
  std::string itemTemplate;  // Children: a prefab per list item
  std::map<std::string, std::string>
      typeTemplates;  // ItemCreator TypeConverter: item Type -> prefab
  std::map<std::string, std::string>
      dictionary;  // value -> string (int/hash dictionaries)
  std::string fallback;
  bool applyDefault = true;
  bool invert = false;   // rage__fwuiBoolValueConversion Invert
  bool compare = false;  // rage__fwuiBoolValueConversion TargetValue/Operator
  float target = 0;
  std::string op;
  std::string
      conversionId;  // set through BindingSet.LinkRequests.<n>.ConversionID
};

struct UiTrack {
  int sizing = 0;  // 0 proportional, 1 pixel, 2 auto
  float size = 1, actual = 0, offset = 0, minSize = 0, maxSize = INFINITY;
};

struct UiElement;

// uiBehaviorStyledState(MultiTarget): the styles of the named elements follow
// the owner's focus and enabled state through a conversion of the value
// conversion registry.
struct UiStyledState {
  std::string source;              // "common_controls+list_item_background"
  std::vector<std::string> paths;  // relative to the owner
  std::vector<UiElement*> targets;
};

struct UiElement {
  std::string type, name;
  const XmlNode* node = nullptr;
  // Layout (design units); width/height are NaN when automatic.
  float width = NAN, height = NAN, minWidth = 0, minHeight = 0,
        maxWidth = INFINITY, maxHeight = INFINITY;
  float margin[4] = {0, 0, 0, 0};  // left, top, right, bottom
  UiAlign h = UiAlign::Stretch, v = UiAlign::Stretch;
  bool horizontal = false;
  float padding = 0;
  std::vector<UiTrack> rows, columns;
  int row = 0, column = 0, rowSpan = 1, columnSpan = 1;
  bool ownTracks =
      false;  // rows/columns from the element; otherwise from its style
  bool ownStack =
      false;  // StackPanelParams from the element; otherwise from its style
  // Content.
  std::string baseStyle, style, color, slot, symbol, textLabel, rawText;
  std::string
      stateStyle;  // set by an ancestor's styled-state behaviour ("#hash")
  std::string texture,
      textureDictionary;  // UIImage: Texture (bindable) and TextureDictionary
  std::string fillColorName;  // UIMeter: FillColor (bindable)
  bool ownFill =
      false;  // FillProperties (an inline gradient) instead of the style's fill
  UiFillStyle fill;
  // Focus: uiScreenFocusableBehavior makes an element focusable; the view
  // focuses one.
  bool focusable = false, focused = false, enabled = true;
  float opacity =
      1;  // Alpha (percent / 100), applied to the element and its children
  float scroll =
      0;  // rage__fwuiScrollViewer: the vertical offset of its content
  float content = 0;     // rage__fwuiScrollViewer: the height of its content
  bool clipped = false;  // outside the scroll viewer that holds it (not drawn)
  int styleLevel =
      0;  // a text size level for this element's style (0: the view's)
  std::vector<UiStyledState> styledStates;
  std::vector<UiBinding> bindings;
  bool mask = false;  // uiMaskBehavior: defines a mask, is not painted
  std::string
      maskPath;  // the element it masks (^ = parent), e.g. ^.PAN_Blur_Container
  const UiElement* maskedBy = nullptr;
  float radius = 0;  // RadiusProperties (rounded rectangles and masks)
  UiElement* parent = nullptr;
  bool staticVisible = true;  // the authored Visible value
  bool animated =
      false;        // uiVisibilityAnimationBehavior: shows and hides with fades
  float alpha = 1;  // current fade
  std::vector<std::unique_ptr<UiElement>> children;
  const UiItem* item = nullptr;  // data context of an instantiated template
  size_t itemsBuilt = size_t(-1);
  u32 itemsVersion = 0;
  // Runtime.
  bool visible = true;
  std::string text;                  // resolved text of a UIText
  float meter[3] = {0, 1, 0};        // UIMeter: minimum, maximum, value
  float desiredW = 0, desiredH = 0;  // including margins
  UiRect rect;
};

// A screen hotkey (uiScreenHotkeyBehavior): its hint (a label, or raw text such
// as the player's name), the input message that triggers it
// (rage__fwuiInputMessageAccept / Back / ExitMenu / MenuOption ...), the code
// event it sends to the native state (CodeEventOp: AccountSelected, NEXT_STEP
// ...) and the flow link it follows (FlowOp). Hint, raw hint, visibility and
// enabled state can be bound to the data store.
struct UiHotkey {
  std::string name, hint, rawHint, message, link, event;
  std::string visiblePath, enabledPath, hintPath, rawHintPath;
  std::map<std::string, std::string>
      hintValues;  // a bound HintText's conversion (OnTrue / OnFalse)
  bool staticVisible = true;  // the authored HintVisible
  bool visible = true, enabled = true;
};

class UiView {
 public:
  UiView(const UiResources& resources, const StyleSheet& styles,
         const UiSubstitutes& substitutes, const TextBank& textBank,
         const XmlNode& root);

  std::set<std::string> shown;  // visibility slots the engine shows
  const ValueConversions* conversions =
      nullptr;  // the registry (styled states)
  // Item templates (prefabs) can come from a decrypting document source instead
  // of the raw UiResources scan (encrypted prefabs are absent from that scan).
  std::function<const XmlNode*(const std::string&)> prefabLoader;
  int textLevel = 2;  // UI text size: 1 small .. 4 extra large (Medium)
  float safeframe[2] = {1, 1};  // fraction of the screen inside the safe zone

  // seconds advances show/hide fades (fadeIn/fadeOut: seconds for a full fade).
  void update(const UiData& data, double seconds);
  float fadeIn = 0.2f, fadeOut = 0.2f;
  // A screen authored with Alpha 0 is shown through a transition: it fades in
  // over this time.
  float screenFade = 0.2f;
  // A tween of the root's Alpha (an animation node graph such as
  // boot_flow_new/animations/ boot_flow_enter: rage__fwuiAnimationOpTweenV2 on
  // "Alpha", 0 -> 100 over MOTION_DURATION_FAST, QUAD easing). Opacity 0..1;
  // delay holds the start value first. Replaces the screen fade.
  void animateRoot(float from, float to, float seconds, bool quad,
                   float delay = 0);
  bool rootAnimating() const { return rootTween.active; }
  float rootOpacity() const { return root_->opacity; }
  // The solid colour of a rectangle (its Color, else its style's fill; first
  // stop of a gradient).
  bool fillColor(const UiElement& e, u32& out) const;
  void layout(float designWidth, float designHeight, const Hud& hud);
  // Lays the view out inside a slot (design units): a scene placed in a host
  // view's panel.
  void layoutIn(const UiRect& slot, const Hud& hud);
  // An element by a dotted path of names (a scene's ParentPath,
  // MV_Boot_Flow_Host.PAN_Host): the first name is the root's own or a
  // descendant's, each next one a descendant of the last.
  const UiElement* findPath(const std::string& path) const;
  // Rectangles and text go to the HUD layer (1080 units = design / 2); native
  // controls to control(). control() draws native controls and rounded
  // rectangles with the element's effective alpha.
  void draw(Hud& hud,
            const std::function<void(const UiElement&, float)>& control) const;
  const UiElement* find(const std::string& name) const;
  // Text of a label: a name, or "#XXXXXXXX" (a label hash), from the view's
  // text bank or else the fallback bank (the settings menu's).
  std::string labelText(const std::string& label) const;
  const TextBank* fallbackBank = nullptr;
  // Conversions the owner provides by ID (an item's Converter names one): value
  // -> text label.
  std::map<std::string, std::map<std::string, std::string>> conversionsById;
  // Inline input glyphs in text (~INPUT_FRONTEND_ACCEPT~, ~INPUT_16~): the
  // owner returns the advance width (HUD units; 0 when the token is not a
  // glyph) and draws it when draw is set.
  std::function<float(const std::string& token, float x, float top, float size,
                      float alpha, bool draw)>
      inlineIcon;
  // Focus on the first focusable element once the content is rebuilt (a new
  // tab's list).
  void resetFocus() {
    focusIndex = 0;
    focusDirty = true;
  }
  // Focus moves between focusable elements in document order (the first is
  // focused at start).
  void moveFocus(int step);
  const UiElement* focused() const;
  // Draws a fill (a solid colour or a gradient at its rotation) into a HUD-unit
  // rectangle.
  void drawFill(Hud& hud, const UiFillStyle& fill, float x, float y, float w,
                float h, float alpha) const;
  // An element's fill: its Color, its inline FillProperties or its style's
  // fill.
  bool fillOf(const UiElement& e, UiFillStyle& out) const;
  // A fill's colour at gradient position t (0..1; the solid colour for a solid
  // fill), with alpha applied; false when a palette colour is unknown.
  bool fillColorAt(const UiFillStyle& fill, float t, float alpha,
                   u32& out) const;
  // The owner paints rectangles (control() gets them) so they keep their order
  // with images.
  bool rectanglesAsControls = false;
  // The natural size of an image element (its texture's pixels), for automatic
  // layout.
  std::function<bool(const UiElement&, float&, float&)> imageSize;
  // The text style level an element uses.
  int levelOf(const UiElement& e) const {
    return e.styleLevel > 0 ? e.styleLevel : textLevel;
  }
  const UiElement& root() const { return *root_; }
  const std::vector<UiHotkey>& hotkeys() const { return hotkeys_; }
  // The screen's hotkey for an input message: null when it has none; exists
  // says whether one is authored at all (an authored but disabled hotkey
  // swallows the input).
  const UiHotkey* hotkey(const std::string& message,
                         bool* exists = nullptr) const;
  // A hotkey's prompt text: its raw hint, else its hint label's text.
  std::string hotkeyText(const UiHotkey& h) const {
    return !h.rawHint.empty() ? h.rawHint
           : h.hint.empty()   ? std::string()
                              : labelText(h.hint);
  }
  // The laid-out tree (type, name, rectangle, visibility), for diagnostics.
  std::string describe() const;

 private:
  std::unique_ptr<UiElement> build(const XmlNode& node, const std::string& type,
                                   const UiItem* item);
  void applyLayout(UiElement& e) const;
  void updateElement(UiElement& e, const UiData& data, double seconds);
  void resolveMasks(UiElement& e);
  UiElement* resolvePath(UiElement& from, const std::string& path) const;
  void collectFocusable(UiElement& e, std::vector<UiElement*>& out);
  const std::string* lookup(const UiElement& e, const UiBinding& b,
                            const UiData& data) const;
  void measure(UiElement& e, float availableW, float availableH,
               const Hud& hud);
  void arrange(UiElement& e, const UiRect& slot);
  void arrangeChildren(UiElement& e);
  void drawElement(const UiElement& e, Hud& hud,
                   const std::function<void(const UiElement&, float)>& control,
                   float alpha) const;
  bool colorOf(u32 nameHash, int opacity, u32& out) const;
  mutable std::string colorContext;
  struct TextRun {
    std::string text;
    Face face;
    std::string icon;  // an inline glyph token instead of text
    float width = 0;   // the glyph's advance
  };
  std::vector<std::vector<TextRun>> textLines(const UiElement& e,
                                              const Hud& hud, float maxWidthHud,
                                              float& sizeHud,
                                              float& widestHud) const;

  const UiResources& resources;
  const StyleSheet& styles;
  const UiSubstitutes& substitutes;
  const TextBank& textBank;
  std::unique_ptr<UiElement> root_;
  struct RootTween {
    bool active = false, quad = false, started = false;
    float from = 0, to = 1, seconds = 0.2f, time = 0, delay = 0;
  } rootTween;
  std::vector<UiHotkey> hotkeys_;
  mutable std::map<std::string, std::string>
      computed;  // values of behaviour states read by bindings
  std::vector<UiElement*> focusables;
  size_t focusIndex = 0;
  bool focusDirty = false;  // item creators rebuilt children: collect the
                            // focusable elements again
  void refreshFocus();
  void scrollToFocus(UiElement& viewer);
  void clipTo(UiElement& e, const UiRect& view);
  void placeScrollBars(UiElement& e);
};

}  // namespace rage9re

#endif  // RAGE9RE_GAME_FWUI_H_

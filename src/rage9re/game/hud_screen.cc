// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/game/hud_screen.h"

#include <cmath>

namespace rage9re {

namespace {
const float Pi = 3.14159265358979f;

VectorParams Solid(u32 rgba) {
  VectorParams params;
  for (int i = 0; i < 4; ++i)
    params.color[i] = ((rgba >> (8 * i)) & 255) / 255.0f;
  return params;
}

u32 WithAlpha(u32 color, float alpha) {
  return (color & 0x00FFFFFF) |
         u32(std::max(0.0f, std::min(1.0f, alpha)) * float(color >> 24)) << 24;
}

gfx::ColorTransform Alpha(float alpha) {
  gfx::ColorTransform c;
  c.mul[3] = alpha;
  return c;
}
}  // namespace

HudScreen::HudScreen(const Archive& data, GfxLibrary& library,
                     const TextBank& text, const std::wstring& substitutesPath,
                     const std::wstring& packageDirectory,
                     const Archive* textures)
    : library(library), textBank(text) {
  try {
    resources.load(data);
    styles.load(data);
    substitutes.load(substitutesPath);
    // The boot screens the package has no UI documents for, written from its
    // styles and art.
    size_t slash = substitutesPath.find_last_of(L"\\/");
    dataDirectory_ = slash == std::wstring::npos
                         ? std::wstring()
                         : substitutesPath.substr(0, slash + 1);
    substitutes.loadViews(dataDirectory_ + L"boot_screens.xml");
    conversions.load(data);
    images.reset(new UiImages(styles, library, packageDirectory, textures));
    const XmlNode* root = resources.named("UIMovieView", "MV_HUD");
    if (!root) {
      Log("HUD: the MV_HUD movie view is not among the package's UI documents; "
          "no HUD.");
      return;
    }
    view.reset(new UiView(resources, styles, substitutes, text, *root));
    view->conversions = &conversions;
    motionTable = resources.motionTable();
    float fast = motion("MOTION_DURATION_FAST", 0.2f);
    view->fadeIn = motion("HUD_FADE_IN_DURATION", fast);
    view->fadeOut = motion("HUD_FADE_OUT_DURATION", fast);
    Log("HUD: MV_HUD from the package's UI data (fwui); fades %.2f s in, %.2f "
        "s out (UI motion table: %s).",
        view->fadeIn, view->fadeOut,
        motionTable.empty() ? "not found" : "found");
    if (const XmlNode* native = substitutes.nativeView("subtitles")) {
      subtitles.reset(
          new UiView(resources, styles, substitutes, text, *native));
      subtitles->conversions = &conversions;
    }
    hudMovie = &library.movie("hud");
    int bar = hudMovie->find("Compass_COMPASS_VIEW");
    if (bar >= 0) compass.reset(new SymbolInstance(*hudMovie, bar));
    int wanted = hudMovie->find("WantedStar");
    if (wanted >= 0) star.reset(new SymbolInstance(*hudMovie, wanted));
    // The wanted stars' layout constants, read from the movie's own
    // ActionScript classes.
    if (!hudMovie->abc.empty()) {
      abc::File code = abc::File::Parse(hudMovie->abc);
      auto constant = [&](const char* cls, const char* name, double& value) {
        int index = code.findClass(cls);
        if (index < 0) return;
        const abc::Trait* t =
            code.trait(code.classes[size_t(index)].traits, name);
        double v = 0;
        if (t && t->valueIndex && code.number(t->valueKind, t->valueIndex, v))
          value = v;
      };
      constant("general.hud::WantedStars", "MAX_STARS", stars.maxStars);
      constant("general.hud::WantedStars", "DEFAULT_NUM_DISPLAYED_STARS",
               stars.displayed);
      constant("general.hud::WantedStars", "STAR_SPACING", stars.spacing);
      constant("general.hud::WantedStars", "STAR_OFFSET_X", stars.offsetX);
      constant("general.hud::WantedStars", "STAR_OFFSET_Y", stars.offsetY);
      constant("general.hud::WantedStar", "BACKGROUND_ALPHA",
               stars.inactiveAlpha);
      Log("HUD ActionScript: %zu classes; wanted stars %g shown of %g, spacing "
          "%g, offset %g,%g.",
          code.instances.size(), stars.displayed, stars.maxStars, stars.spacing,
          stars.offsetX, stars.offsetY);
    }
  } catch (const Error& e) {
    Log("HUD unavailable: %s", e.what());
    view.reset();
  }
}

// A duration from the UI motion table: records {u32 name hash, f32 seconds}.
// Entries that refer to another entry instead of holding seconds (the HUD fades
// do) are not followed yet; those use the fallback, and the log says so once.
float HudScreen::motion(const char* name, float fallback) const {
  u32 hash = Joaat(name);
  for (size_t i = 0; i + 8 <= motionTable.size(); i += 4)
    if (Load<u32>(motionTable.data() + i) == hash) {
      float v = Load<float>(motionTable.data() + i + 4);
      if (v > 0 && v < 60) return v;
      Log("UI motion %s refers to another entry (not followed yet); using %.2f "
          "s.",
          name, fallback);
      return fallback;
    }
  return fallback;
}

std::string HudScreen::describe() const {
  std::string out =
      view ? view->describe() : std::string("HUD: no MV_HUD view\n");
  if (subtitles) out += subtitles->describe();
  return out;
}

std::string HudScreen::sampleSubtitleLabel() const {
  for (size_t i = 0; i < resources.count(); ++i) {
    if (resources.all()[i].root != "CMovieSubtitleContainer") continue;
    std::vector<const XmlNode*> stack{resources.document(i)};
    while (!stack.empty()) {
      const XmlNode* n = stack.back();
      stack.pop_back();
      if (!n) continue;
      if (n->name == "cName" && textBank.contains(n->value()))
        return n->value();
      for (auto it = n->children.rbegin(); it != n->children.rend(); ++it)
        stack.push_back(it->get());
    }
  }
  Log("No movie subtitle event names a label in the global text bank.");
  return std::string();
}

void HudScreen::applySetup(int textLevel, bool on, int subtitleLevel) {
  if (view) view->textLevel = std::max(1, std::min(4, textLevel));
  if (subtitles) subtitles->textLevel = std::max(1, std::min(4, subtitleLevel));
  subtitlesOn = on;
}

void HudScreen::missionComplete() {
  if (!hudMovie) return;
  int id = hudMovie->find("MissionCompleteStinger_VIEW");
  if (id < 0) return;
  stinger.reset(new SymbolInstance(*hudMovie, id));
  stinger->loop = false;
  stingerClock = 0;
  stingerHold = 1.5;
  data.set("UiStingerProvider._missionCompleteStingerDurationSeconds",
           Format("%d", int(std::ceil(stinger->frameCount() /
                                          std::max(1.0f, hudMovie->frameRate) +
                                      stingerHold))));
}

void HudScreen::update(double seconds, const GameState& state,
                       const ScriptCommands& commands, bool gameplay,
                       bool instant) {
  if (!view) return;
  yaw = state.player.yaw;
  playerX = state.player.x;
  playerY = state.player.y;
  if (stinger) {
    if (instant)
      stinger->advance();
    else
      for (stingerClock += seconds; stingerClock >= 1.0 / hudMovie->frameRate;
           stingerClock -= 1.0 / hudMovie->frameRate)
        stinger->advance();
    if (stinger->atEnd() && (stingerHold -= seconds) <= 0) stinger.reset();
  }
  bool help = commands.helpSeconds > 0 && !commands.helpText.empty();
  bool missionName =
      commands.missionNameSeconds > 0 && !commands.missionNameText.empty();
  bool subtitle = subtitlesOn && commands.subtitleSeconds > 0 &&
                  !commands.subtitleText.empty();
  wantedLevel = commands.wantedLevel;

  view->shown.clear();
  if (gameplay) {
    view->shown.insert("UI_VISIBILITY_SLOT_COMPASS");
    view->shown.insert("UI_VISIBILITY_SLOT_RADAR");
    if (help) view->shown.insert("UI_VISIBILITY_SLOT_FEED_HELP");
    if (missionName) view->shown.insert("UI_VISIBILITY_SLOT_FEED_MISSION");
    if (wantedLevel > 0) view->shown.insert("UI_VISIBILITY_SLOT_WANTED");
    if (stinger)
      view->shown.insert("UI_VISIBILITY_SLOT_MISSION_COMPLETE_STINGER");
  }
  std::vector<UiItem> helpFeed, missionFeed, lines;
  if (help) helpFeed.push_back({{"BodyRaw", commands.helpText}});
  if (missionName)
    missionFeed.push_back({{"TitleRaw", commands.missionNameText}});
  if (subtitle) lines.push_back({{"Text", commands.subtitleText}});
  data.setList("FeedsRoot.HelpFeed", helpFeed);
  data.setList("FeedsRoot.MissionFeed", missionFeed);
  data.setList("SubtitleData.Lines", lines);
  data.set("ScriptDatastoreRoot.wantedInfo.wantedLevel",
           Format("%d", wantedLevel));
  data.set("ScriptDatastoreRoot.wantedInfo.numberOfStarsVisible",
           Format("%d", wantedLevel));
  data.set(
      "RadarStyle",
      "0");  // on foot: ACTUAL_RADAR_SIZE_SMALL (the view's own dictionary)
  view->update(data, instant ? 1.0 : seconds);
  if (subtitles) subtitles->update(data, seconds);
}

void HudScreen::draw(Hud& hud, VectorSceneBuilder& vectors, float pixelWidth,
                     float pixelHeight) {
  blurs.clear();
  if (!view) return;
  (void)pixelWidth;
  float pixelScale = pixelHeight / 2160;
  auto control = [&](const UiElement& e, float alpha) {
    drawControl(e, alpha, hud, vectors, pixelScale);
  };
  // Nothing in the HUD may paint outside the screen, even when a data element
  // sits at a negative or oversized coordinate (the radar's container starts at
  // -16 design units).
  hud.setClip(0, 0, hud.width(), hud.height());
  view->layout(hud.width() * 2, 2160, hud);
  view->draw(hud, control);
  if (subtitles) {
    subtitles->layout(hud.width() * 2, 2160, hud);
    subtitles->draw(hud, control);
  }
  hud.clearClip();
}

// Native controls in their laid-out rectangles (design units; pixels = design x
// pixelScale, HUD units = design / 2). Symbols are authored in design units.
void HudScreen::drawControl(const UiElement& e, float alpha, Hud& hud,
                            VectorSceneBuilder& vectors, float ps) {
  const UiRect& r = e.rect;
  if (e.type == "UIRectangle") {
    u32 color = 0;
    if (view->fillColor(e, color))
      vectors.polygon(
          VectorSceneBuilder::RoundedRect(r.x * ps, r.y * ps, r.w * ps,
                                          r.h * ps, e.radius * ps),
          Solid(WithAlpha(color, alpha)));
  } else if (e.type == "UIImage" && e.style != "HUD_EFFECT_BACKGROUND_BLUR") {
    if (images) images->draw(vectors, e, alpha, ps);
  } else if (e.type == "UIImage") {
    // HUD_EFFECT_BACKGROUND_BLUR: the background shows blurred inside the
    // element, within its mask when it has one (the help box, the radar).
    UiRect area = r;
    float radius = 0;
    if (e.maskedBy) {
      area = e.maskedBy->rect;
      radius = e.maskedBy->radius;
    } else if (e.parent && e.parent->maskedBy) {
      area = e.parent->maskedBy->rect;
      radius = e.parent->maskedBy->radius;
    }
    if (area.w > 0 && area.h > 0)
      blurs.push_back({area.x * ps, area.y * ps, area.w * ps, area.h * ps,
                       radius * ps, alpha});
  } else if (e.type == "uiCompassView") {
    if (compass)
      compass->draw(vectors, {ps, 0, 0, ps, r.x * ps, r.y * ps}, Alpha(alpha));
    // The control writes the cardinal letters under the strip at their
    // bearings; the spacing (620 units per 90 degrees) and letter size are
    // measured from footage, since the control's code is in the missing
    // executable.
    float bearing = std::fmod(yaw * 180 / Pi + 3600, 360.0f), half = r.w / 2,
          perDegree = 620.0f / 90;
    const std::pair<float, const char*> marks[] = {
        {0.0f, "N"}, {90.0f, "E"}, {180.0f, "S"}, {270.0f, "W"}};
    for (const auto& mark : marks) {
      float delta = std::fmod(mark.first - bearing + 540, 360.0f) - 180,
            offset = delta * perDegree;
      if (std::fabs(offset) > half) continue;
      float fade =
          1 - std::max(0.0f, std::fabs(offset) - half * 0.8f) / (half * 0.2f);
      hud.text(Face::Bold, 17, (r.x + half + offset) / 2, (r.y + r.h) / 2 + 3,
               WithAlpha(Rgba(210, 212, 214), fade * alpha), mark.second,
               Align::Center);
    }
  } else if (e.type == "UIMapViewRadar") {
    if (minimap.slot < 0) return;
    // The map shows inside the radar container's mask (RECT_Blur_Mask:
    // rectangle and corner radius from the data); without one, inside the
    // element less its 80-unit blip gutter.
    UiRect m{r.x + 80, r.y + 80, r.w - 160, r.h - 160};
    float radius = 0;
    const UiElement* container = e.parent ? e.parent->parent : nullptr;
    if (container)
      for (const auto& c : container->children)
        if (c->mask && c->rect.w > 0) {
          m = c->rect;
          radius = c->radius;
          break;
        }
    if (m.w <= 0 || m.h <= 0) return;
    // The map turns with the camera (screen up is the view direction); the
    // player sits three quarters down.
    float c = std::cos(yaw), s = std::sin(yaw),
          metres = 1.5f / ps;  // 1.5 m per design unit
    float cx = (m.x + m.w / 2) * ps, cy = (m.y + m.h * 0.75f) * ps;
    float u0 = (playerX - minimap.minX) / minimap.width,
          v0 = (playerY - minimap.minY) / minimap.height;
    float a = metres * c / minimap.width, cc = -metres * s / minimap.width;
    float b = -metres * s / minimap.height, d = -metres * c / minimap.height;
    VectorParams params;
    params.gradient[0] = a;
    params.gradient[1] = b;
    params.gradient[2] = cc;
    params.gradient[3] = d;
    params.gradientT[0] = u0 - a * cx - cc * cy;
    params.gradientT[1] = v0 - b * cx - d * cy;
    params.gradientT[2] = 4;
    params.rows[0] = float(minimap.slot);
    params.mul[3] = alpha;
    vectors.polygon(VectorSceneBuilder::RoundedRect(
                        m.x * ps, m.y * ps, m.w * ps, m.h * ps, radius * ps),
                    params);
    float k = ps * 2;  // HUD units of the arrow
    vectors.polygon({{cx, cy - 9 * k},
                     {cx - 7 * k, cy + 7 * k},
                     {cx, cy + 3 * k},
                     {cx + 7 * k, cy + 7 * k}},
                    Solid(WithAlpha(Rgba(255, 255, 255), alpha)));
    float dx = -std::sin(yaw), dy = -std::cos(yaw), px = m.x + m.w / 2,
          py = m.y + m.h * 0.75f, t = 1e9f;
    if (dx > 1e-4f) t = std::min(t, (m.x + m.w - px) / dx);
    if (dx < -1e-4f) t = std::min(t, (m.x - px) / dx);
    if (dy > 1e-4f) t = std::min(t, (m.y + m.h - py) / dy);
    if (dy < -1e-4f) t = std::min(t, (m.y - py) / dy);
    hud.text(Face::Bold, 16, (px + dx * (t + 18)) / 2,
             (py + dy * (t + 18)) / 2 - 9,
             WithAlpha(Rgba(255, 255, 255), alpha), "N", Align::Center);
  } else if (e.symbol.find("MissionCompleteStinger") != std::string::npos) {
    if (stinger)
      stinger->draw(vectors,
                    {ps, 0, 0, ps, (r.x + r.w / 2) * ps, (r.y + r.h / 2) * ps},
                    Alpha(alpha));
  } else if (e.symbol.find("WantedStars") != std::string::npos) {
    // general.hud::WantedStars.init places star i at ((MAX_STARS - i - 1) *
    // STAR_SPACING + STAR_OFFSET_X, STAR_OFFSET_Y), star 0 rightmost
    // (transcribed from its bytecode until the interpreter runs it). Stars past
    // the wanted level show their background at WantedStar.BACKGROUND_ALPHA.
    if (!star) return;
    for (int i = 0; i < int(stars.displayed); ++i) {
      float x = r.x +
                float((stars.maxStars - i - 1) * stars.spacing + stars.offsetX),
            y = r.y + float(stars.offsetY);
      star->draw(
          vectors, {ps, 0, 0, ps, x * ps, y * ps},
          Alpha(alpha * (i < wantedLevel ? 1.0f : float(stars.inactiveAlpha))));
    }
  }
}

}  // namespace rage9re

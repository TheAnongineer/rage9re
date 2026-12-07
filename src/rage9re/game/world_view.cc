// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

#include "rage9re/game/world_view.h"

#include <cmath>
#include <fstream>
#include <iterator>
#include <set>
#include <xinput.h>

#include "rage9re/game/boot_flow.h"
#include "rage9re/game/core_flow.h"
#include "rage9re/game/gfx_player.h"
#include "rage9re/game/hud.h"
#include "rage9re/game/hud_screen.h"
#include "rage9re/game/world_models.h"
#include "rage9re/gfx/world_renderer.h"
#include "rage9re/rage/content_table.h"
#include "rage9re/rage/devices.h"
#include "rage9re/rage/game_font.h"
#include "rage9re/rage/missions.h"

namespace rage9re {

namespace {

const float Pi = 3.14159265358979f;

float Clamp01(float value) { return std::max(0.0f, std::min(1.0f, value)); }
float Lerp(float a, float b, float t) { return a + (b - a) * t; }
float Smooth(float from, float to, float value) {
  float t = Clamp01((value - from) / (to - from));
  return t * t * (3 - 2 * t);
}

// The renderable surface from heightmap.dat. The Minimum grid is the ground, or
// the bed of the water above it; the open ocean is stored as the grid minimum
// (no data) and becomes a shallow shelf. Cells whose lowest point is at or
// above the step below zero count as land and sit just above the sea plane;
// deeper cells are water. A shore weight marks land next to water, and an urban
// weight marks land whose Maximum stands over 40 m above the ground
// (structures), which outlines the built-up areas. These weights only colour
// the terrain. With the package's own terrain drawables streamed in
// (belowModels), land sits 1.5 m under the cell's lowest point so the coarse
// grid stays beneath the real ground and only shows where no model is loaded.
struct Surface {
  std::vector<float> ground, shore, urban;
};

Surface BuildSurface(const Heightmap& map, bool belowModels) {
  size_t cells = size_t(map.columns) * map.rows;
  Surface surface;
  surface.ground.assign(cells, 0);
  surface.shore.assign(cells, 0);
  surface.urban.assign(cells, 0);
  std::vector<bool> land(cells);
  for (size_t i = 0; i < cells; ++i) land[i] = map.minimum[i] > -1;
  for (int row = 0; row < map.rows; ++row)
    for (int column = 0; column < map.columns; ++column) {
      size_t i = size_t(row) * map.columns + column;
      if (!land[i]) {
        surface.ground[i] = std::max(-25.0f, std::min(-1.5f, map.minimum[i]));
        continue;
      }
      bool coast = false;
      for (int dy = -1; dy <= 1 && !coast; ++dy)
        for (int dx = -1; dx <= 1 && !coast; ++dx) {
          int r = row + dy, c = column + dx;
          coast = r >= 0 && c >= 0 && r < map.rows && c < map.columns &&
                  !land[size_t(r) * map.columns + c];
        }
      surface.ground[i] = belowModels ? std::max(0.3f, map.minimum[i] - 1.5f)
                                      : std::max(0.0f, map.minimum[i]) + 1;
      surface.shore[i] = coast ? 0.55f : 0;
      surface.urban[i] = map.maximum[i] - map.minimum[i] > 40 ? 1.0f : 0;
    }
  return surface;
}

float Ground(const Heightmap& map, const Surface& surface, float x, float y) {
  int column = int(std::floor((x - map.minX) / map.cellWidth())),
      row = int(std::floor((y - map.minY) / map.cellHeight()));
  if (column < 0 || row < 0 || column >= map.columns || row >= map.rows)
    return 0;
  return surface.ground[size_t(row) * map.columns + column];
}

float CameraHeight(const Heightmap& map, const Surface& surface, float x,
                   float y, float z) {
  return std::min(6000.0f,
                  std::max(z, std::max(0.0f, Ground(map, surface, x, y)) + 3));
}

void Set3(float* target, float a, float b, float c) {
  target[0] = a;
  target[1] = b;
  target[2] = c;
}

// Light, sky and fog for a weather and hour. The light colour and strength, the
// ambient sky multipliers and the weather-wide values (pressure, humidity, fog
// density) are the timecycle's own; the game turns its atmosphere inputs into a
// sky with a physical model that is not in the package, so the sky gradient
// here is an analytic stand-in driven by those inputs.
WorldFrame Lighting(Content& content, const WeatherType& type, float hour) {
  const Timecycle& cycle = content.weatherCycle(type);
  const TimeData& time = content.time;
  auto sample = [&](const char* name, float fallback) {
    return cycle.sample(name, time, hour, fallback);
  };

  // The sun rises in the east at 06:00, passes south at 13:00 and sets in the
  // west at 20:00, matching the dawn (04:00-07:00) and dusk (18:00-22:00)
  // keyframes of TIME.XML.
  double day = (hour - 6) / 14.0;
  double angle =
      (day < 0 || day > 1 ? std::fmod(hour - 20 + 24, 24.0) / 10 + 1 : day) *
      Pi;
  double elevation = std::asin(std::sin(angle) * std::sin(70 * Pi / 180));
  double sunX = std::cos(angle) * std::cos(elevation),
         sunY = -std::sin(angle) * std::cos(elevation),
         sunZ = std::sin(elevation);
  float daylight = Smooth(-0.12f, 0.2f, float(sunZ));
  bool night = sunZ < 0;
  // At night the timecycle's directional light is the moon, opposite the sun.
  WorldFrame frame;
  Set3(frame.lightDirection, float(night ? -sunX : sunX),
       float(night ? -sunY : sunY), float(std::fabs(sunZ)));

  float pressure = cycle.high("atmospheric_pressure", 0.8f),
        humidity = cycle.high("climate_humidity", 0.3f);
  float overcast = Clamp01(1 - pressure / 0.8f) * 0.85f +
                   cycle.high("cloud_type", 0) * 0.15f;
  float strength = sample("light_dir_mult", 1) * type.sun *
                   (1 - overcast * 0.75f) * (night ? 0.06f : 1);
  frame.sunDisc = night ? 0.02f : (1 - overcast);
  Set3(frame.lightColor, sample("light_dir_col_r", 1) * strength,
       sample("light_dir_col_g", 1) * strength,
       sample("light_dir_col_b", 1) * strength);
  frame.fogDensity = 0.00002f +
                     cycle.high("global_fog_density", 0.05f) * 0.0004f +
                     humidity * 0.00003f;
  frame.exposure = 0.9f + (1 - Smooth(-0.15f, 0.02f, float(sunZ))) * 4;

  const float clearZenith[3] = {0.09f, 0.22f, 0.55f},
              clearHorizon[3] = {0.55f, 0.68f, 0.82f};
  const float greyZenith[3] = {0.35f, 0.37f, 0.40f},
              greyHorizon[3] = {0.50f, 0.52f, 0.55f};
  const float nightZenith[3] = {0.002f, 0.004f, 0.012f},
              nightHorizon[3] = {0.008f, 0.012f, 0.022f};
  const float warmth[3] = {0.55f, 0.22f, 0.05f};
  float warm = daylight * (1 - Smooth(0, 0.35f, float(sunZ))) * (1 - overcast);
  for (int i = 0; i < 3; ++i) {
    frame.zenith[i] =
        Lerp(nightZenith[i], Lerp(clearZenith[i], greyZenith[i], overcast),
             daylight);
    frame.horizon[i] =
        Lerp(nightHorizon[i], Lerp(clearHorizon[i], greyHorizon[i], overcast),
             daylight) +
        warmth[i] * warm;
  }
  float ambient = sample("ambient_sky_intensity", 1) * 0.5f;
  const char* multipliers[3] = {"ambient_sky_color_mult_r",
                                "ambient_sky_color_mult_g",
                                "ambient_sky_color_mult_b"};
  for (int i = 0; i < 3; ++i)
    frame.ambient[i] = sample(multipliers[i], 1) * ambient *
                       (frame.zenith[i] + frame.horizon[i]) / 2;
  Set3(frame.sea, Lerp(0.02f, 0.05f, overcast), Lerp(0.10f, 0.08f, overcast),
       Lerp(0.13f, 0.09f, overcast));
  return frame;
}

// Accepts the rendered frame when it is not one flat colour: the sky gradient,
// terrain and sea together give hundreds of distinct colours.
bool CheckFrame(const Capture& capture, std::string& report) {
  if (capture.bgra.empty()) {
    report = "the swapchain does not allow reading back frames";
    return false;
  }
  std::set<u32> colours;
  double sum = 0, sumSquares = 0;
  size_t pixels = size_t(capture.width) * capture.height;
  for (size_t i = 0; i < pixels; i += 7) {
    const u8* p = &capture.bgra[i * 4];
    colours.insert(u32(p[0] >> 2) | u32(p[1] >> 2) << 6 | u32(p[2] >> 2) << 12);
    double luma = 0.0722 * p[0] + 0.7152 * p[1] + 0.2126 * p[2];
    sum += luma;
    sumSquares += luma * luma;
  }
  double count = double((pixels + 6) / 7), mean = sum / count,
         deviation = std::sqrt(std::max(0.0, sumSquares / count - mean * mean));
  report = Format(
      "%ux%u frame, %zu distinct colours, mean luma %.1f, deviation %.1f",
      capture.width, capture.height, colours.size(), mean, deviation);
  return colours.size() >= 64 && deviation > 4;
}

std::wstring ScreenshotPath() {
  std::wstring directory = UserDataDirectory() + L"\\screenshots";
  CreateDirectoryW(directory.c_str(), nullptr);
  SYSTEMTIME now;
  GetLocalTime(&now);
  wchar_t name[64];
  swprintf(name, 64, L"\\world_%04u%02u%02u_%02u%02u%02u.bmp", now.wYear,
           now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
  return directory + name;
}

}  // namespace

void SaveBmp(const std::wstring& path, u32 width, u32 height,
             const std::vector<u8>& bgra) {
  BITMAPFILEHEADER file{};
  BITMAPINFOHEADER info{};
  info.biSize = sizeof info;
  info.biWidth = LONG(width);
  info.biHeight = -LONG(height);  // top-down
  info.biPlanes = 1;
  info.biBitCount = 32;
  info.biCompression = BI_RGB;
  file.bfType = 0x4D42;
  file.bfOffBits = sizeof file + sizeof info;
  file.bfSize = DWORD(file.bfOffBits + bgra.size());
  HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE)
    throw Error("Cannot write " + Narrow(path));
  DWORD written = 0;
  bool ok =
      WriteFile(handle, &file, sizeof file, &written, nullptr) &&
      WriteFile(handle, &info, sizeof info, &written, nullptr) &&
      WriteFile(handle, bgra.data(), DWORD(bgra.size()), &written, nullptr);
  CloseHandle(handle);
  if (!ok) throw Error("Cannot write " + Narrow(path));
}

// The lighting of a weather pair, blended field by field (lightDirection ..
// exposure are contiguous floats in WorldFrame).
WorldFrame BlendFrames(const WorldFrame& a, const WorldFrame& b, float t) {
  if (t <= 0) return a;
  WorldFrame out = a;
  const float* pa = &a.lightDirection[0];
  const float* pb = &b.lightDirection[0];
  float* po = &out.lightDirection[0];
  size_t count = size_t(&a.exposure - pa) + 1;
  for (size_t i = 0; i < count; ++i) po[i] = pa[i] + (pb[i] - pa[i]) * t;
  return out;
}

int RunWorld(Window& window, Content& content, const Mounts& mounts,
             const WorldOptions& options) {
  const Heightmap& map = content.heightmap;
  Surface surface = BuildSurface(
      map, options.worldModels && !options.debugModels &&
               GetFileAttributesW(
                   (options.packageDirectory + L"\\rpf9_content_table.sqlite")
                       .c_str()) != INVALID_FILE_ATTRIBUTES);
  WorldTerrain terrain;
  terrain.columns = map.columns;
  terrain.rows = map.rows;
  terrain.minX = map.minX;
  terrain.minY = map.minY;
  terrain.cellWidth = map.cellWidth();
  terrain.cellHeight = map.cellHeight();
  terrain.heights = surface.ground.data();
  terrain.shore = surface.shore.data();
  terrain.urban = surface.urban.data();
  WorldRenderer renderer(window.handle(), terrain, options.validation);
  u32 api = renderer.apiVersion();
  Log("World renderer: Vulkan %u.%u on %s; %d x %d terrain grid, sea at z = 0.",
      VK_API_VERSION_MAJOR(api), VK_API_VERSION_MINOR(api),
      renderer.gpuName().c_str(), map.columns, map.rows);

  // Story data and the HUD fonts (titles in gta_art_deco_condensed_bold, body
  // text in robin_pro).
  TextBank text = TextBank::LoadGame(mounts["data"]);
  MissionList missions = MissionList::Load(mounts["common"], text);
  FontAtlas atlas =
      BuildFontAtlas(mounts["data"], {{"gta_art_deco_condensed_bold", 72},
                                      {"robin_pro_regular", 40},
                                      {"robin_pro_bold", 40}});
  Log("HUD fonts: %zu faces in a %u x %u atlas.", atlas.faces.size(),
      atlas.width, atlas.height);
  renderer.setOverlayAtlas(atlas.width, atlas.height, atlas.alpha);
  Hud hud(atlas);

  // The session, run by the core flow (the stand-in for the encrypted core
  // script).
  GameState state;
  state.clock.scale = options.clockScale;
  state.weather.init(content.weather);
  ScriptCommands commands(state, content.weather, text, options.traceCommands);
  StoryProgress progress(missions, UserDataDirectory() + L"\\progress.xml");
  CoreFlowOptions flowOptions;
  flowOptions.newGame = options.newGame ||
                        options.verify;  // verification never depends on a save
  flowOptions.instant = options.verify || options.frames > 0;
  flowOptions.haveStart = options.haveStart;
  for (int i = 0; i < 5; ++i) flowOptions.start[i] = options.start[i];
  flowOptions.hour = options.hour;
  flowOptions.weather = options.weather;
  flowOptions.completeAtStart = options.completeAtStart;
  flowOptions.debugFeeds = options.debugFeeds;
  GfxLibrary library(mounts["data"]);
  CoreFlow flow(content, missions, commands, state, progress, flowOptions);
  // The game HUD: the package's MV_HUD view; values the package lacks come from
  // ui_substitutes.xml.
  HudScreen hudScreen(mounts["data"], library, text,
                      AssetDirectory() + L"ui_substitutes.xml",
                      options.packageDirectory, &mounts["textures"]);
  {
    // Water teal and land grey-green as the game's minimap shows them; built-up
    // cells lighter.
    std::vector<u8> pixels(size_t(map.columns) * map.rows * 4);
    for (size_t i = 0; i < size_t(map.columns) * map.rows; ++i) {
      u8* p = &pixels[i * 4];
      bool land = surface.ground[i] > 0;
      u8 r = 53, g = 112, b = 126;
      if (land) {
        r = 112, g = 120, b = 108;
        if (surface.urban[i] > 0)
          r = 146, g = 150, b = 144;
        else if (surface.shore[i] > 0)
          r = 128, g = 132, b = 118;
      }
      p[0] = r;
      p[1] = g;
      p[2] = b;
      p[3] = 255;
    }
    MinimapSource source;
    source.slot = library.addTexture(28, u32(map.columns), u32(map.rows),
                                     std::move(pixels));
    source.minX = map.minX;
    source.minY = map.minY;
    source.width = map.cellWidth() * map.columns;
    source.height = map.cellHeight() * map.rows;
    hudScreen.setMinimap(source);
  }
  library.upload(renderer);
  VectorSceneBuilder vectors(library);
  vectors.missingImages = false;
  // The content table: UI documents for the startup's flows, and the placed
  // world below.
  std::unique_ptr<ContentTable> contentTable;
  if ((options.worldModels && !options.debugModels) || options.bootFlow)
    contentTable = ContentTable::Open(options.packageDirectory);
  // The game's UI palette, platform:/data/ui/loose/main_colortable.zmt
  // (data/startup lists it; the exe loads it with FUN_141b19640): a PSIN
  // document with the colours of the boot screens and the HUD. From the content
  // table when its reader yields the PSIN bytes, else from a supplied copy at
  // its device path (<decrypted>\platform\data\ui\loose\main_colortable.zmt or
  // .psin; the decoded PSIN bytes); without either, the substitutes'.
  {
    const std::string palettePath = "platform:/data/ui/loose/main_colortable";
    std::vector<u8> psin;
    std::string source;
    if (contentTable)
      if (const ContentEntry* entry = contentTable->find(
              0xAEEDADA88C420773ull))  // name_hash64 of
                                       // data/ui/loose/main_colortable
                                       // (data.rpf 343/158)
        if (contentTable->readFile(*entry, psin) && psin.size() >= 4 &&
            memcmp(psin.data(), "PSIN", 4) == 0)
          source = palettePath;
    Devices supplied(options.decrypted);
    for (const char* extension : {".zmt", ".psin"}) {
      if (!source.empty()) break;
      std::wstring file = supplied.resolve(palettePath + extension);
      if (file.empty()) continue;
      psin = supplied.read(palettePath + extension);
      source = Narrow(file);
    }
    if (!source.empty())
      hudScreen.loadPalette(psin, source);
    else
      Log("UI palette %s.zmt: the content table's reader does not yield its "
          "PSIN bytes and the decrypted folder has no copy; the substitutes' "
          "colours are used.",
          palettePath.c_str());
  }
  // The startup (splash, the sequencer and the boot_flow app) before the
  // session.
  if (options.bootFlow || !options.bootScreen.empty()) {
    TextBank settingsText = TextBank::LoadSettings(mounts["data"]);
    BootContext boot{window,
                     renderer,
                     hud,
                     vectors,
                     library,
                     text,
                     settingsText,
                     content,
                     mounts,
                     options.packageDirectory,
                     hudScreen,
                     contentTable.get(),
                     options.decrypted};
    BootOptions bootOptions;
    bootOptions.setup = options.bootSetup;
    bootOptions.onlyScreen = options.bootScreen;
    bootOptions.frames = options.frames;
    bootOptions.capturePath = options.capturePath;
    bootOptions.autoAccept = options.bootAuto;
    bootOptions.trace = options.uiTrace;
    bootOptions.input = options.bootInput;
    bootOptions.settings = options.bootSettings;
    BootSetup setup;
    if (!RunBootFlow(boot, bootOptions, setup)) return 0;
    hudScreen.applySetup(setup.textSize + 1, setup.subtitles != 0,
                         setup.subtitleSize + 1);
  } else {
    BootSetup setup;
    if (setup.load())
      hudScreen.applySetup(setup.textSize + 1, setup.subtitles != 0,
                           setup.subtitleSize + 1);
  }
  // The exe applies the session content stages only now, once the startup has
  // left step 0xD.
  content.runSession();
  flow.start();
  if (options.debugFeeds) {
    std::string label = hudScreen.sampleSubtitleLabel();
    if (!label.empty()) commands.PRINT(label, 6000);
  }

  // Weathers a player can pick by hand (the calibration weather is a test
  // pattern).
  std::vector<std::string> playable;
  for (const WeatherType& type : content.weather.types)
    if (Lower(type.name) != "calibration") playable.push_back(type.name);
  int manualWeather = -1;

  LARGE_INTEGER frequency, previous, now;
  QueryPerformanceFrequency(&frequency);
  QueryPerformanceCounter(&previous);
  double fpsTime = 0;
  int fpsFrames = 0, fps = 0, frames = 0;
  bool leave = false, screenshot = false;
  int exitCode = 0;
  PlayerState& player = state.player;
  // --debug-models: a row of textured boxes ahead of the start position, to
  // check the model renderer before the package's drawables are decoded.
  if (options.debugModels)
    if (ModelRenderer* models = renderer.models()) {
      ModelMesh box;
      const float faces[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                 {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
      for (const auto& n : faces) {
        // Two axes across the face.
        float u[3] = {n[1] != 0 || n[2] != 0 ? 1.0f : 0.0f,
                      n[0] != 0 ? 1.0f : 0.0f, 0};
        float v[3] = {n[1] * u[2] - n[2] * u[1], n[2] * u[0] - n[0] * u[2],
                      n[0] * u[1] - n[1] * u[0]};
        u32 base = u32(box.vertices.size());
        for (int k = 0; k < 4; ++k) {
          float a = (k & 1) ? 1.0f : -1.0f, b = (k & 2) ? 1.0f : -1.0f;
          ModelVertex vertex{};
          for (int c = 0; c < 3; ++c) {
            vertex.position[c] = (n[c] + u[c] * a + v[c] * b) * 5;
            vertex.normal[c] = n[c];
          }
          vertex.position[2] += 5;
          vertex.uv[0] = (a + 1) * 2;
          vertex.uv[1] = (b + 1) * 2;
          box.vertices.push_back(vertex);
        }
        for (u32 index : {0u, 1u, 3u, 0u, 3u, 2u})
          box.indices.push_back(base + index);
      }
      std::vector<u8> checker(64 * 64 * 4);
      for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
          bool dark = ((x / 8) + (y / 8)) & 1;
          u8* p = &checker[size_t(y * 64 + x) * 4];
          p[0] = dark ? 60 : 230;
          p[1] = dark ? 90 : 200;
          p[2] = dark ? 160 : 120;
          p[3] = 255;
        }
      int texture = models->addTexture(28, 64, 64, 1, checker);
      box.parts.push_back({0, u32(box.indices.size()), texture, 0});
      int id = models->addModel(box);
      std::vector<ModelInstance> instances;
      float s = std::sin(player.yaw), c = std::cos(player.yaw);
      for (int i = -2; i <= 2; ++i) {
        ModelInstance instance;
        instance.model = u32(id);
        float ahead = 60, side = float(i) * 25;
        instance.rows[3] = player.x + s * ahead + c * side;
        instance.rows[7] = player.y + c * ahead - s * side;
        instance.rows[11] = player.z - 20;
        instances.push_back(instance);
      }
      renderer.setModelInstances(instances);
      Log("Debug models: %zu boxes ahead of the start position.",
          instances.size());
    }

  // The placed world: maps, drawables and textures located through the content
  // table.
  std::unique_ptr<TexturePools> texturePools;
  std::unique_ptr<WorldModels> worldModels;
  if (options.worldModels && !options.debugModels) {
    if (!contentTable)
      Log("World models: rpf9_content_table.sqlite is not in the package "
          "folder, so the map's drawables are not drawn.");
    else if (ModelRenderer* models = renderer.models()) {
      texturePools = std::make_unique<TexturePools>(options.packageDirectory +
                                                    L"\\data\\ttdb");
      worldModels =
          std::make_unique<WorldModels>(*contentTable, *texturePools, *models);
    }
  }
  std::vector<ModelInstance> worldInstances;
  double settleStart = -1;
  // The coarse heightmap grid floats over the package's own terrain models;
  // with them it only shows on request (F4).
  renderer.setTerrainVisible(options.terrain && !worldModels);

  bool hudTraced = false;
  while (!leave && window.pump()) {
    if (window.minimized()) {
      WaitMessage();
      continue;
    }
    if (window.takeResized()) renderer.resized();
    QueryPerformanceCounter(&now);
    double elapsed =
        double(now.QuadPart - previous.QuadPart) / double(frequency.QuadPart);
    float dt = float(std::min(0.1, elapsed));
    previous = now;

    Pad pad = window.pollPad();
    if (!flow.update(dt, window, pad)) break;
    if (flow.takeMissionComplete()) hudScreen.missionComplete();
    if (window.takePressed(VK_F8)) {
      // Debug: a subtitle line, from the package's own movie subtitle data.
      std::string label = hudScreen.sampleSubtitleLabel();
      if (!label.empty()) commands.PRINT(label, 5000);
    }
    hudScreen.update(dt, state, commands, flow.cameraInput(),
                     flowOptions.instant);
    if (window.takePressed(VK_F12)) screenshot = true;
    if (window.takePressed(VK_F4))
      renderer.setTerrainVisible(!renderer.isTerrainVisible());

    bool clearWeather = window.takePressed('C');
    int weatherStep = 0;
    if (window.takePressed(VK_OEM_6)) ++weatherStep;
    if (window.takePressed(VK_OEM_4)) --weatherStep;
    if (flow.cameraInput()) {
      float moveX = 0, moveY = 0, lookX = 0, lookY = 0, rise = 0, hourStep = 0;
      bool fast = window.down(VK_SHIFT);
      if (pad.connected) {
        moveX += pad.leftX;
        moveY += pad.leftY;
        lookX += pad.rightX;
        lookY += pad.rightY;
        rise += pad.rightTrigger - pad.leftTrigger;
        fast |= (pad.buttons & XINPUT_GAMEPAD_A) != 0;
        if (pad.pressed & XINPUT_GAMEPAD_RIGHT_SHOULDER) ++weatherStep;
        if (pad.pressed & XINPUT_GAMEPAD_LEFT_SHOULDER) --weatherStep;
        if (pad.buttons & XINPUT_GAMEPAD_DPAD_RIGHT) hourStep += 2 * dt;
        if (pad.buttons & XINPUT_GAMEPAD_DPAD_LEFT) hourStep -= 2 * dt;
      }
      if (window.down('W')) moveY += 1;
      if (window.down('S')) moveY -= 1;
      if (window.down('D')) moveX += 1;
      if (window.down('A')) moveX -= 1;
      if (window.down(VK_RIGHT)) lookX += 1;
      if (window.down(VK_LEFT)) lookX -= 1;
      if (window.down(VK_UP)) lookY += 1;
      if (window.down(VK_DOWN)) lookY -= 1;
      if (window.down('E')) rise += 1;
      if (window.down('Q')) rise -= 1;
      if (window.down(VK_OEM_PLUS) || window.down(VK_ADD)) hourStep += 2 * dt;
      if (window.down(VK_OEM_MINUS) || window.down(VK_SUBTRACT))
        hourStep -= 2 * dt;

      player.yaw += lookX * 1.8f * dt;
      player.pitch =
          std::max(-1.45f, std::min(1.45f, player.pitch + lookY * 1.2f * dt));
      float speed = fast ? 900.0f : 150.0f;
      float s = std::sin(player.yaw), c = std::cos(player.yaw);
      player.x += (s * moveY + c * moveX) * speed * dt;
      player.y += (c * moveY - s * moveX) * speed * dt;
      player.z += rise * speed * dt;
      // Debug overrides of the core flow's clock and weather.
      if (hourStep != 0)
        state.clock.minutes = std::fmod(
            std::fmod(state.clock.minutes + hourStep * 60, 1440.0) + 1440.0,
            1440.0);
      if (clearWeather && state.weather.overridden()) {
        commands.CLEAR_OVERRIDE_WEATHER();
        manualWeather = -1;
      }
      if (weatherStep != 0 && !playable.empty()) {
        int count = int(playable.size());
        if (manualWeather < 0) {
          manualWeather = 0;
          for (int i = 0; i < count; ++i)
            if (Lower(playable[i]) ==
                Lower(content.weather.types[state.weather.current()].name))
              manualWeather = i;
        }
        manualWeather = ((manualWeather + weatherStep) % count + count) % count;
        commands.SET_WEATHER_TYPE_NOW(playable[manualWeather]);
      }
    }
    player.z = CameraHeight(map, surface, player.x, player.y, player.z);

    float hour = state.clock.hour();
    const WeatherType& typeA = content.weather.types[state.weather.current()];
    const WeatherType& typeB = content.weather.types[state.weather.next()];
    std::string worldStatus;
    if (worldModels) {
      WorldModelsStats s = worldModels->stats();
      worldStatus = s.indexing ? Format(" | indexing world %d%%",
                                        int(s.indexProgress * 100))
                               : Format(" | %zu maps, %zu models, %zu drawn",
                                        s.maps, s.models, s.visible);
    }
    window.setTitle(
        Format("rage9re | americas | %02d:%02d %s | %d fps%s | %.0f %.0f %.0f",
               state.clock.hours(), state.clock.minute(), typeA.name.c_str(),
               fps, worldStatus.c_str(), player.x, player.y, player.z));
    WorldFrame frame = Lighting(content, typeA, hour);
    float blend = state.weather.blend();
    if (blend > 0)
      frame = BlendFrames(frame, Lighting(content, typeB, hour), blend);
    Set3(frame.camera, player.x, player.y, player.z);
    frame.yaw = player.yaw;
    frame.pitch = player.pitch;
    frame.fovY = 0.9f;
    if (worldModels) {
      worldModels->update(frame.camera, worldInstances);
      renderer.setModelInstances(worldInstances);
    }

    RECT client{};
    GetClientRect(window.handle(), &client);
    hud.begin(float(client.right), float(client.bottom));
    vectors.begin(float(client.right), float(client.bottom));
    hudScreen.draw(hud, vectors, float(client.right), float(client.bottom));
    if (options.uiTrace && !hudTraced) {
      hudTraced = true;
      Log("HUD tree:\n%s", hudScreen.describe().c_str());
    }
    library.upload(renderer);  // images the HUD loaded this frame
    flow.draw(hud);

    bool last = (options.frames > 0 && frames + 1 >= options.frames) ||
                (options.verify && frames + 1 >= 3);
    bool wantCapture =
        screenshot ||
        (last && (options.verify || !options.capturePath.empty()));
    Capture capture;
    if (!renderer.draw(frame, wantCapture ? &capture : nullptr, &hud.vertices(),
                       &vectors.scene(), &hudScreen.blurRegions()))
      continue;
    // --settle: hold the frame count until the world around the camera has
    // streamed in.
    bool holding = false;
    if (options.settle && worldModels && worldModels->busy()) {
      double t = double(now.QuadPart) / double(frequency.QuadPart);
      if (settleStart < 0) settleStart = t;
      holding = t - settleStart < 600;
    }
    if (!holding) ++frames;
    ++fpsFrames;
    fpsTime += dt;
    if (fpsTime >= 0.5) {
      fps = int(fpsFrames / fpsTime + 0.5);
      fpsFrames = 0;
      fpsTime = 0;
    }
    if (screenshot && !capture.bgra.empty()) {
      std::wstring path = ScreenshotPath();
      SaveBmp(path, capture.width, capture.height, capture.bgra);
      Log("Screenshot saved to %s", Narrow(path).c_str());
      screenshot = false;
    }
    if (last) {
      if (!options.capturePath.empty() && !capture.bgra.empty()) {
        SaveBmp(options.capturePath, capture.width, capture.height,
                capture.bgra);
        Log("Frame %d saved to %s (camera %.0f %.0f %.0f, yaw %.2f, pitch "
            "%.2f)",
            frames, Narrow(options.capturePath).c_str(), player.x, player.y,
            player.z, player.yaw, player.pitch);
      }
      if (options.verify) {
        std::string report;
        bool good = CheckFrame(capture, report);
        Log("Verify world frame: %s: %s", good ? "passed" : "FAILED",
            report.c_str());
        exitCode = good ? 0 : 3;
      }
      leave = true;
    }
  }
  Log("World view closed after %d frames at %02d:%02d.", frames,
      state.clock.hours(), state.clock.minute());
  return exitCode;
}

}  // namespace rage9re

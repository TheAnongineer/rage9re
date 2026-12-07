// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// Command-line entry point. The complete option reference is in docs/usage.md.
#include "rage9re/core/common.h"
#include "rage9re/game/gfx_viewer.h"
#include "rage9re/game/ui_tool.h"
#include "rage9re/game/world_view.h"
#include "rage9re/rage/census.h"
#include "rage9re/rage/content.h"
#include "rage9re/rage/story.h"

namespace rage9re {
namespace {

const char* const kMountOrder[] = {"common",   "data",  "script", "shaders",
                                   "textures", "anim",  "packs",  "navmeshes",
                                   "movies",   "audio", "levels"};

struct Arguments {
  std::wstring package, decrypted;
  std::string mode = "--world";
  std::vector<std::string> censusArchives;
  std::string uiArgument;
  std::string flowJsonOutput;
  WorldOptions world;
  GfxViewerOptions gfx;
};

void Usage() {
  Log("usage: rage9re.exe [--package <dir>] [--decrypted <dir>] [--world | "
      "--boot-report | --verify | --census [archive ...] | --story | --gfx "
      "movie [--symbol s] [--frame n] | --ui-list | --ui-audit | --ui-dump id "
      "| --ui-style name | --flow path | --flow-json path]");
  Log("       [--at x,y,z,yaw,pitch] [--hour h] [--weather NAME] [--frames n] "
      "[--capture file.bmp] [--validation]");
  Log("       [--new-game] [--clock-scale f] [--trace-commands]");
}

Arguments Parse(int argc, wchar_t** argv) {
  Arguments arguments;
  bool skipBoot = false, forceBoot = false;
  arguments.package = ExecutableDirectory();
  for (int i = 1; i < argc; ++i) {
    std::string argument = Narrow(argv[i]);
    auto next = [&]() -> std::string {
      if (i + 1 >= argc) throw Error(argument + " needs a value");
      return Narrow(argv[++i]);
    };
    if (argument == "--package")
      arguments.package = Widen(next());
    else if (argument == "--decrypted")
      arguments.decrypted = Widen(next());
    else if (argument == "--world" || argument == "--boot-report" ||
             argument == "--verify" || argument == "--census" ||
             argument == "--story") {
      arguments.mode = argument;
      arguments.world.verify = argument == "--verify";
      if (argument == "--census")
        while (i + 1 < argc && argv[i + 1][0] != L'-')
          arguments.censusArchives.push_back(Narrow(argv[++i]));
    } else if (argument == "--at") {
      std::string value = next();
      float* start = arguments.world.start;
      if (sscanf_s(value.c_str(), "%f,%f,%f,%f,%f", &start[0], &start[1],
                   &start[2], &start[3], &start[4]) != 5)
        throw Error("--at expects x,y,z,yaw,pitch");
      arguments.world.haveStart = true;
    } else if (argument == "--hour")
      arguments.world.hour = float(atof(next().c_str()));
    else if (argument == "--weather")
      arguments.world.weather = next();
    else if (argument == "--frames")
      arguments.world.frames = atoi(next().c_str());
    else if (argument == "--capture")
      arguments.world.capturePath = Widen(next());
    else if (argument == "--validation")
      arguments.world.validation = true;
    else if (argument == "--gfx") {
      arguments.mode = argument;
      arguments.gfx.movie = next();
    } else if (argument == "--ui-list" || argument == "--ui-audit" ||
               argument == "--world-index")
      arguments.mode = argument;
    else if (argument == "--flow") {
      arguments.mode = argument;
      arguments.uiArgument = next();
    } else if (argument == "--flow-json") {
      arguments.mode = argument;
      arguments.uiArgument = next();
      if (i + 1 < argc && argv[i + 1][0] != L'-')
        arguments.flowJsonOutput = next();
    } else if (argument == "--content") {
      arguments.mode = argument;
      arguments.uiArgument = next();
    } else if (argument == "--ui-textures") {
      arguments.mode = argument;
      arguments.uiArgument = next();
      if (i + 1 < argc && argv[i + 1][0] != L'-')
        arguments.uiArgument += " " + Narrow(argv[++i]);
    } else if (argument == "--ui-dump" || argument == "--ui-style" ||
               argument == "--ui-text" || argument == "--abc") {
      arguments.mode = argument;
      arguments.uiArgument = next();
    } else if (argument == "--symbol")
      arguments.gfx.symbol = next();
    else if (argument == "--frame")
      arguments.gfx.frame = atoi(next().c_str());
    else if (argument == "--new-game")
      arguments.world.newGame = true;
    else if (argument == "--debug-complete")
      arguments.world.completeAtStart = true;
    else if (argument == "--debug-hud-feeds")
      arguments.world.debugFeeds = true;
    else if (argument == "--debug-models")
      arguments.world.debugModels = true;
    else if (argument == "--no-world-models")
      arguments.world.worldModels = false;
    else if (argument == "--settle")
      arguments.world.settle = true;
    else if (argument == "--no-terrain")
      arguments.world.terrain = false;
    else if (argument == "--skip-boot")
      skipBoot = true;
    else if (argument == "--boot-flow")
      forceBoot = true;
    else if (argument == "--setup")
      arguments.world.bootSetup = true;
    else if (argument == "--boot-screen")
      arguments.world.bootScreen = next();
    else if (argument == "--boot-auto")
      arguments.world.bootAuto = true;
    else if (argument == "--ui-trace")
      arguments.world.uiTrace = true;
    else if (argument == "--boot-input")
      arguments.world.bootInput = next();
    else if (argument == "--settings") {
      arguments.world.bootSettings = true;
      forceBoot = true;
    } else if (argument == "--clock-scale")
      arguments.world.clockScale = std::max(0.0, atof(next().c_str()));
    else if (argument == "--trace-commands")
      arguments.world.traceCommands = true;
    else if (argument == "--help" || argument == "-h" || argument == "/?") {
      Usage();
      exit(0);
    } else
      throw Error("Unknown argument " + argument);
  }
  if (!arguments.world.capturePath.empty() && arguments.world.frames == 0)
    arguments.world.frames = 3;
  if (arguments.decrypted.empty())
    arguments.decrypted = arguments.package + L"\\decrypted";
  // A normal start runs the boot sequence; automation (--frames, --capture,
  // --verify) skips it unless --boot-flow asks for it.
  arguments.world.bootFlow =
      forceBoot ||
      (!skipBoot && arguments.world.frames == 0 && !arguments.world.verify);
  arguments.world.packageDirectory = arguments.package;
  arguments.world.decrypted = arguments.decrypted;
  return arguments;
}

int Run(int argc, wchar_t** argv) {
  OpenLog(UserDataDirectory() + L"\\rage9re.log");
  Arguments arguments = Parse(argc, argv);
  Log("rage9re: RAGE v9 runtime reimplementation (package %s)",
      Narrow(arguments.package).c_str());

  if (arguments.mode == "--census")
    return RunCensus(arguments.package, arguments.censusArchives);
  if (arguments.mode == "--story") return RunStory(arguments.package);
  if (arguments.mode.compare(0, 5, "--ui-") == 0)
    return RunUiTool(arguments.package, arguments.mode, arguments.uiArgument);
  if (arguments.mode == "--abc")
    return RunAbcTool(arguments.package, arguments.uiArgument);
  if (arguments.mode == "--world-index" || arguments.mode == "--content")
    return RunWorldTool(arguments.package, arguments.mode,
                        arguments.uiArgument);
  if (arguments.mode == "--flow")
    return RunFlowTool(arguments.package, arguments.decrypted,
                       arguments.uiArgument);
  if (arguments.mode == "--flow-json")
    return RunFlowJson(arguments.package, arguments.decrypted,
                       arguments.uiArgument, arguments.flowJsonOutput);
  if (arguments.mode == "--gfx") {
    Mounts mounts;
    mounts.mount(arguments.package, "data");
    arguments.gfx.frames = arguments.world.frames;
    arguments.gfx.capturePath = arguments.world.capturePath;
    arguments.gfx.validation = arguments.world.validation;
    Window window(L"rage9re | gfx", 1600, 900);
    return RunGfxViewer(window, mounts, arguments.gfx);
  }

  Mounts mounts;
  for (const char* name : kMountOrder) mounts.mount(arguments.package, name);
  LARGE_INTEGER frequency, start, end;
  QueryPerformanceFrequency(&frequency);
  QueryPerformanceCounter(&start);
  Devices devices(arguments.decrypted);
  std::unique_ptr<Content> content = Content::Boot(mounts, &devices);
  QueryPerformanceCounter(&end);
  Log("Content boot finished in %.0f ms.",
      1000.0 * double(end.QuadPart - start.QuadPart) /
          double(frequency.QuadPart));
  if (arguments.mode == "--boot-report") return 0;

  Window window(L"rage9re | americas", 1600, 900);
  return RunWorld(window, *content, mounts, arguments.world);
}

}  // namespace
}  // namespace rage9re

int wmain(int argc, wchar_t** argv) {
  try {
    return rage9re::Run(argc, argv);
  } catch (const std::exception& error) {
    rage9re::Log("error: %s", error.what());
    if (!rage9re::LogHasOutput())
      MessageBoxW(nullptr, rage9re::Widen(error.what()).c_str(), L"rage9re",
                  MB_ICONERROR | MB_OK);
    return 1;
  }
}

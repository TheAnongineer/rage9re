# rage9re

**Rockstar Advanced Game Engine 9 reimplementation for Grand Theft Auto VI**

rage9re is an experimental, native C++17 compatibility and reimplementation project for the
Windows version of the RAGE 9 runtime used by *Grand Theft Auto VI*. It mounts the user's own
RPF9 package data, reconstructs startup and frontend behavior from package metadata, and renders
the game world with Vulkan.

This repository does not contain a playable game, Rockstar binaries, RPF archives, or other
proprietary game content. You must provide a legally obtained copy of the game.

> **Project status:** early development. The renderer, startup flow, frontend, world streaming,
> and diagnostic tools are functional only to the extent described in the usage documentation.
> Compatibility is not complete, and behavior may change without notice.

## Highlights

- Vulkan renderer with world geometry, terrain, text, vector UI, post-processing, and screenshots.
- RPF9 archive access and content indexing against package manifests.
- Boot-flow reconstruction using the package's own data where available.
- Scaleform-style GFX playback and a compact ActionScript 3 virtual machine.
- World streaming, placement-map decoding, drawable parsing, and texture-pool support.
- Headless inspection tools for content, UI resources, story data, and archive metadata.

See [usage](docs/usage.md) for commands, controls, runtime data, and known limitations. See
[architecture](docs/architecture.md) for the source layout and subsystem boundaries.

## Requirements

- Windows 10 or Windows 11, 64-bit.
- A legally obtained copy of the supported game package.
- Visual Studio 2022 or newer with the x64 C++ build tools and Windows SDK.
- CMake 3.25 or newer and Ninja. Both are included with recent Visual Studio installations.
- A Vulkan-capable GPU and current graphics driver.
- Python 3.10 or newer for the test and data-maintenance scripts.

The bundled DirectX Shader Compiler in `third_party/dxc` is used to compile HLSL entry points to
SPIR-V. The bundled Vulkan headers are consumed from `third_party/vulkan_headers`.

## Build

From the repository root:

```powershell
.\scripts\build.ps1 -Configuration Release
```

The build wrapper locates Visual Studio, imports its x64 developer environment, configures CMake
with Ninja, compiles the shaders, and writes the executable to:

```text
build\release\rage9re.exe
```

Runtime assets are copied to `build\release\assets` automatically. A conventional CMake workflow
also works from an x64 Developer PowerShell:

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target rage9re
```

## Run

Point rage9re at the directory containing the user's game package:

```powershell
.\build\release\rage9re.exe --package "D:\Games\GTA VI"
```

Without `--package`, the executable uses its own directory. Keep the `assets` directory beside
the executable when creating a distributable build.

Useful diagnostics:

```powershell
.\build\release\rage9re.exe --help
.\build\release\rage9re.exe --boot-report --package "D:\Games\GTA VI"
.\build\release\rage9re.exe --census --package "D:\Games\GTA VI"
```

## Tests

The basic executable test is registered with CTest:

```powershell
ctest --test-dir build\release --output-on-failure
```

Package-dependent integration tests can be configured with `RAGE9RE_PACKAGE_DIR`; see
[CONTRIBUTING.md](CONTRIBUTING.md).

## Project layout

| Path | Purpose |
|---|---|
| `src/rage9re/core` | Platform helpers, XML, SQLite, and DEFLATE primitives. |
| `src/rage9re/rage` | RAGE resource formats, archives, content tables, and UI data. |
| `src/rage9re/scaleform` | GFX playback and ActionScript 3 interpretation. |
| `src/rage9re/gfx` | Vulkan context, pipelines, and renderer implementations. |
| `src/rage9re/game` | Startup flow, frontend, HUD, world streaming, and CLI tools. |
| `assets` | Project-authored runtime XML and HLSL source. |
| `third_party` | Vendored dependencies and their upstream licenses. |
| `tests` | Executable and package integration tests. |
| `tools` | Standalone data extraction and inspection utilities. |

## Contributing

Contributions are welcome. Read [CONTRIBUTING.md](CONTRIBUTING.md) and the
[Code of Conduct](CODE_OF_CONDUCT.md) before opening a pull request. Security issues should follow
[SECURITY.md](SECURITY.md).

The C++ code follows the Google C++ Style Guide. Run `.\scripts\format.ps1` before submitting
changes and `.\scripts\check-format.ps1` to verify formatting.

## Legal

rage9re is an independent community project. It is not affiliated with or endorsed by Rockstar
Games or Take-Two Interactive. *Grand Theft Auto*, *Rockstar Advanced Game Engine*, and related
names and marks belong to their respective owners.

No original Rockstar executable or RPF archive is distributed here. Users are responsible for
obtaining and using the game lawfully in their jurisdiction. See [NOTICE.md](NOTICE.md) for
additional details.

## License

rage9re is licensed under the GNU General Public License, version 3 only. See [LICENSE](LICENSE).
Vendored components retain their own licenses under `third_party`.


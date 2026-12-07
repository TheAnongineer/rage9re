# Architecture

rage9re is split into dependency-ordered static libraries. The executable target links the game
layer, which in turn links the renderer, Scaleform runtime, RAGE format layer, and platform core.

```text
rage9re executable
└── rage9re_game
    ├── rage9re_scaleform
    │   └── rage9re_rage
    │       └── rage9re_core
    └── rage9re_gfx
        └── rage9re_core
```

## Modules

| Module | Responsibility |
|---|---|
| `core` | UTF-8/Win32 conversion, logging, paths, XML parsing, SQLite reading, and zlib-compatible inflate. |
| `rage` | Archive I/O, table-of-contents parsing, resource formats, content lookup, text banks, and UI metadata. |
| `scaleform` | GFX display-list playback and the subset of ActionScript 3 needed by supported UI movies. |
| `gfx` | Vulkan device setup, swapchains, render passes, and world, model, vector, text, and blur renderers. |
| `game` | CLI parsing, startup sequencing, frontend, HUD, controls, streaming, saves, and tool modes. |

Headers and implementation files are colocated under their module. Public project includes use
repository-root paths, for example:

```cpp
#include "rage9re/gfx/world_renderer.h"
```

This keeps include ownership explicit and avoids fragile relative paths between directories.

## Startup data flow

1. The CLI resolves the game package and runtime asset directories.
2. `Mounts` opens the package archives and `Content::Boot` reads the package manifests.
3. `ContentTable` locates resources by name and content hash.
4. The startup and frontend layers load UI resources from package data, falling back to
   project-authored reconstructions in `assets/data`.
5. `WorldView` creates the Vulkan context, streams nearby world data, and drives the frame loop.

All user-writable state is stored below `%LOCALAPPDATA%\rage9re`. The game package is treated as
read-only.

## Runtime assets

`AssetDirectory()` searches common development and installed layouts, including:

- `<executable>\assets\data`
- `<executable>\..\assets\data`
- `<executable>\engine\data` for compatibility with the original development tree

CMake copies `assets/data` beside the built executable. Distributable builds therefore only need
to keep that directory next to `rage9re.exe`.

## Threading

Archive reads are positioned and thread-safe. Long archive scans and world-index construction use
worker threads with bounded queues. Vulkan command recording and UI state remain on the main
thread unless a specific class documents otherwise.

## Error handling

Expected failures in package data or platform setup are reported with `rage9re::Error`, which is
derived from `std::runtime_error`. The executable catches standard exceptions at the outer CLI
boundary, writes `rage9re.log`, and returns a non-zero exit code. Threads must not let exceptions
escape their entry points.


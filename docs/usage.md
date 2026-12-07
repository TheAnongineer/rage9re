# Usage

This document is the detailed command, control, runtime-data, and limitation reference for
rage9re. The package's own executable, `game_scarlett_master.exe`, remains untouched. rage9re
mounts the user's RPF9 archives, runs the content boot from package manifests, and renders with
Vulkan.

## Build

See the repository [README](../README.md) for prerequisites. From the repository root, run
`.\scripts\build.ps1 -Configuration Release`. The build:

- compiles `assets/shaders/*.hlsl` to SPIR-V with `third_party/dxc`;
- compiles `src/rage9re` against the Khronos headers in `third_party/vulkan_headers`;
- writes `build/release/rage9re.exe` and copies runtime data to `build/release/assets`.

The engine loads `vulkan-1.dll` (installed with the GPU driver) at run time, so there is no
import library to link against. The `--validation` option needs the LunarG Vulkan SDK.

## Run

| Command | What it does |
|---|---|
| `rage9re.exe` or `--world` | Runs the content boot and the boot sequence, then the story session in the world. |
| `--boot-report` | Runs the content boot only. |
| `--verify` | Runs the content boot, draws three frames, and checks the last one. |
| `--census [archive ...]` | Indexes every `.rpf`, or only the named ones. |
| `--story` | Writes the story outline from the mission list and the text bank. |
| `--ui-list` | Lists the UI framework documents (RBF0) found in `data.rpf`. |
| `--ui-dump <id or name>` | Prints one UI document as XML, for example `hud/feeds/help/help_template` or `MV_HUD`. |
| `--ui-style <name>` | Prints what the style sheet holds for a style (text, layout, fill, specialised layout). A name hash works as `#XXXXXXXX`. |
| `--ui-text <text>` | Searches the game and settings text banks (case-insensitive), or looks up one label hash (8 hex digits). |
| `--ui-textures <dictionary> [dir]` | Writes a UI texture dictionary (boot_flow, controls_core, hdr_sdr_calibration, settings_menu) as DDS files. |
| `--abc <movie>[/<class>]` | Lists a Scaleform movie's ActionScript 3 classes, or prints one class: traits, constants and disassembled methods. |
| `--world-index` | Builds (or loads) the index of the world's placement maps and archetype LOD distances. |
| `--content <name or key>` | Looks an asset up in the content table by name or 16-digit key and decodes it (drawable geometry, shaders and pool textures; map entities). |

### The placed world

The world's maps, drawables, and textures are located through the content table export
`rpf9_content_table.sqlite` in the package folder. The engine reads the export; it does not decode
archive tables itself. The first start converts it to `cache\content_table.bin` (under a second).
It then reads every map and map-types resource of `levels.rpf` once (several GB) to build
`cache\world_index.bin`.

Around the camera, the engine:

- loads the maps whose streaming extents contain the camera;
- resolves each entity's archetype key to its drawable or fragment;
- decodes the drawables and their albedo textures from the `data\ttdb` pools.

An entity draws within its LOD distance. LOD and SLOD entities whose archetype key has no drawable entry name a
member of a drawable dictionary by their archetype hash; the index lists every dictionary member (about 128,000) and
the member drawable is decoded from the dictionary. Not drawn yet:

- decals and transparency;
- interiors;
- textures stored with BCPack.

The in-game HUD is the package's own `MV_HUD` movie view, from the UI documents in `data.rpf`. Layout, styles and
visibility slots come from that data. The first run scans `data.rpf` for the documents, which takes about 13 s;
the index is then cached in `%LOCALAPPDATA%\rage9re\cache`.

The package does not hold the colour palette or the font alias table. `assets\data\ui_substitutes.xml` supplies
labelled substitutes for them. Colours without an entry are not drawn, and the log names them.

## Boot sequence

The startup follows observations of the original executable's startup sequencer:

1. Application state 2 shows the splash.
2. State 3 runs the startup sequencer: steps 2, 1, 3, 4, 5 and 6, then 0xD. The log names each step's handler in
   the executable.
3. In step 0xD, the engagement gate launches the `boot_flow` app. The flow engine (`game/FlowRuntime`) runs it until
   it leaves, and then the session starts.

The app is the flow block `boot_flow_new/flow/boot_flow_main`, which the package stores encrypted.
- With a decrypted copy (`--decrypted <dir>`, as `ui\boot_flow_new\flow\boot_flow_main.rbf`), that copy runs.
- Otherwise `assets\data\boot_flow_main.xml` runs. It is a labelled reconstruction in the same flow-block format.
  Its `reconstructed__` state types are screens the engine draws and questions it answers (first boot, `--setup`,
  `--settings`).

`rage9re.exe --flow boot_flow_new/flow/boot_flow_main` runs the flow headless.

The reconstruction shows the screens in the order the console shows them:

1. The platform splash (`xbs_splash.png`).
2. On first boot only, the screen narration prompt.
3. The Rockstar stinger video: the movie the content boot's early group names (`RSG_STINGER.bk2`), with its sound. The package's movies are Xbox Bink 2. RAD Video Tools (`radvideo64.exe` beside the package) converts the stinger to MP4 once, in the background while the first screens show; the first run waits about 20 s. Media Foundation then plays it in the game window. The MP4 is cached in `%LOCALAPPDATA%\rage9re\cache`. Without RAD Video Tools, the loading artwork (`loading_screen_*` `Main_Animation` clips) shows instead.
4. On first boot (or with `--setup`): navigation, UI text size, subtitles (off or a size), brightness, and Finish setup. Finish setup's Settings prompt (Tab or Menu) opens the settings menu.
5. The legal notices.

The settings menu is the package's `SCRN_SettingsMenu`, with its tab shards, row templates, info panel and art. The package does not hold the list of tabs and rows; the game's executable builds it. `assets\data\settings_catalog.xml` supplies it (8 tabs, about 200 rows, all as package text labels). Values are saved with the setup in `setup.xml`. Brightness, text size and subtitles share the setup screens' values. Brightness Calibration opens the calibration screen. Settings controls: Q and E (or Page Up and Page Down, LB and RB) change tabs, the arrows move and change values, X restores the focused row's default, Y restores the whole tab, and Escape (B) goes back.

The choices are saved to `%LOCALAPPDATA%\rage9re\setup.xml`, in the same format rage9re uses. The UI text size and subtitle choices apply to the HUD.

Brightness and Finish setup are the package's own screens, `SCRN_SDR` and `SCRN_FinalizeOptions`. Their styles, gradients and art come from the package, and so do the focus states of list rows (the value conversion registry at `data.rpf` 0x1C330000). The package has no screens for navigation, UI text size, subtitles or the legal notices. `assets\data\boot_screens.xml` writes them in the package's own UI format, from its styles, value conversions and art (the stepper chevron, pagination pips, minimap and compass previews, the legal notices art). Their placement is measured from the footage. The prompt bar is native: its labels use the package's prompt text style, and its button glyphs come from the package's `input_icons` movie (the Xbox Series set). The calibration levels are native too, measured from the footage.

| Option | Effect |
|---|---|
| `--skip-boot` | Starts the session without the boot sequence. |
| `--boot-flow` | Runs the boot sequence even with `--frames` or `--capture`. |
| `--setup` | Shows the setup screens again. |
| `--settings` | Opens the settings menu during the boot, then saves the setup. |
| `--boot-screen <name>` | Shows one screen and captures it with `--frames n --capture file.bmp`. The names are splash, narration, loading, stinger, navigation, textsize, subtitles, brightness, finish, legal and settings. |
| `--boot-auto` | Continues each screen by itself (for testing). |
| `--boot-input <keys>` | Scripted key presses for tests, one every 15 frames, for example `rb,down,left,back`. The keys are accept, back, left, right, up, down, x, y, menu, lb and rb. |

Boot screen controls: Enter or Space (A) continues, Escape or Backspace (B) goes back, the arrow keys change values, X toggles narration and restores a default, Y restores all, and Tab (Menu) is Settings.

The content boot reads `setup2.xml`, then `content.xml`, then applies the change-set groups in RAGE v8 order, then runs the level loaders.

World options:

| Option | Effect |
|---|---|
| `--at x,y,z,yaw,pitch` | Sets the camera start. |
| `--hour h` | Sets the hour. |
| `--weather NAME` | Sets the weather. |
| `--frames n` | Leaves after n frames. |
| `--capture file.bmp` | Saves the last frame. |
| `--debug-complete` | Completes the current mission at start (plays the mission-complete stinger). |
| `--debug-hud-feeds` | Sets wanted level 3, posts the current mission's name, and prints a subtitle line at start. |
| `--no-world-models` | Leaves out the placed world (maps and drawables); only the terrain grid, sea and sky draw. |
| `--no-terrain` | Hides the coarse heightmap grid (already hidden while world models stream; F4 toggles it). |
| `--settle` | With `--frames`, frames count only once the world around the camera has streamed in (for captures). |
| `--package <dir>` | Uses another package folder. |

World controls:

| Action | Keyboard | Controller |
|---|---|---|
| Move | WASD | Left stick |
| Look | Arrow keys | Right stick |
| Rise and sink | E and Q | Triggers |
| Move faster | Shift | A |
| Change the weather | `[` and `]` | LB and RB |
| Change the hour | `-` and `+` | D-pad left and right |
| Save a screenshot | F12 | — |
| Debug HUD feeds: wanted level, mission name, subtitle | F6, F7, F8 | — |
| Leave | Esc | Menu |

## Decrypted copies

Extracted folders that keep the original paths can go in `<package>\decrypted\`. You can also point to
them with `--decrypted <dir>`. Each folder under that root is a device or an archive, for example
`common\` or `common.rpf\`, `platform\` or `story000\`. `core:/` and `common:/` both map to common.rpf.
The content boot reads a manifest path from these folders first and falls back to the packaged
archives. The boot report shows how many files came from the folders. The engine never decrypts
anything itself.

## Output

Everything goes under `%LOCALAPPDATA%\rage9re`:

- `rage9re.log`: the log of the last run.
- `screenshots\`: screenshots saved with F12.
- `catalog\census.md`: the census report, with one section per archive. Each archive also gets:
  - `<archive>.files.tsv`: every file found, with its class, detail and names;
  - `<archive>.names.tsv`: the `name.#dr/#ft/#dd` resource names;
  - `<archive>.raw.tsv`: Bink, RSC8, nested RPF9 and AWC headers;
  - `<archive>.lists.tsv`: the file lists that XML documents contain;
  - `xml\<archive>\`: every XML document found in the archive.
- `catalog\story.md` and `story.tsv`: the missions by chapter, with titles and synopses.
- `catalog\text_american.tsv`: every string in the game text bank.

## Limits

- The RPF9 tables of contents, the script programs and `gameos.xvd` are encrypted. The engine
  does not try to break them.
- Files are located by content. Mission logic comes only from data that is readable in the
  package.
- Format facts come from this project's own measurements and from the Leonida project's
  documentation. No Leonida code is used, because that project is GPL-3.0.

# Velocitor

**Velocitor** is an independent open-source game engine and data
compatibility project for the 1995 MS-DOS game Terminal Velocity. It is
written in C and uses SDL3 directly.

Velocitor is an independent project name. It is not the name of the original
game or an official release. The project is not affiliated with or
endorsed by the game's rights holders.

## Required game data

The original game data is not included and is not reproduced here.
You must provide a legally obtained copy of Terminal Velocity. The
initial compatibility target is version 1.2 data.

Place the game files in `TV/` and keep the `TV/TVI/` subdirectory.

## Development environment

Development is performed inside the Fedora `my-distrobox` container.
When invoking it from the VS Code Flatpak, use `flatpak-spawn`:

```sh
flatpak-spawn --host distrobox enter my-distrobox
```

## Build and test

Dependencies: a C11 compiler, CMake, pkg-config, SDL3 3.4 or newer
with its GPU renderer, a working Vulkan driver, Vulkan development headers/
loader, glslangValidator, libpng, and libopenmpt (including development headers).
On Fedora the added build packages include `SDL3-devel`, `vulkan-headers`,
`vulkan-loader-devel`, `glslang` and `libpng-devel`. SDL2 and sdl2-compat are no
longer used.
Original textures require no AI model. Optional AI enhancement uses an external
Upscayl NCNN Vulkan runtime; CUDA and ROCm are not required. The 3D shaders are
compiled and embedded during the build; no shader compiler is needed at runtime.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
ctest --test-dir build --output-on-failure
```

The synthetic POD, terrain-loading, and model-parser tests run without game data. When the
relevant original files are present at configure time, CTest also checks the
real archives and performs a headless terrain-rendering test.
`RelWithDebInfo` enables compiler optimizations while retaining debug symbols;
use `Debug` instead when debugging without compiler optimizations.

The build produces `velocitor` for normal play and `velocitor_check` for
testing. Test options, including the test pilot, recording and `--test-mode`,
are only available in `velocitor_check`. `CMAKE_BUILD_TYPE` controls compiler
optimization and debug information for both executables.

The build separates the pickup collision and storage mechanism (`photex_pickups`)
from Terminal Velocity's campaign, pickup rules, weapon behavior, projectile
model choices and combat orchestration (`tvgame`). The model renderer accepts
the projectile model list from the game. The format readers remain in `tvdata`.
Source files are grouped under `src/photex/` for resource readers, world data,
rendering and video; `src/TV/` for Terminal Velocity gameplay, UI, audio and
rendering; and `src/app/` for application startup and window setup. `src/main.c`
is the entry point. The TV game loop and some data formats still contain mixed
responsibilities, so this is an initial boundary rather than a complete engine
separation.

The flight viewer uses SDL3's GPU renderer with Vulkan and reports
the renderer at startup. It reports an error instead of falling back to OpenGL
or software if Vulkan is unavailable. Headless rendering tests use SDL's dummy
video driver and software renderer.
To also run Vulkan rendering and tunnel tests on a machine with a working
Vulkan driver, configure with `-DTV_ENABLE_VULKAN_TESTS=ON` before running
CTest. These tests use SDL's offscreen video driver.

Outdoor terrain, models and projectiles use a native SDL3 GPU 3D pass with
perspective-correct texture interpolation and a 32-bit floating-point reverse-Z
depth buffer. It shares the Vulkan device and textures with SDL's 2D renderer;
sky, effects and HUD retain their existing composition. Original/Enhanced
textures and outdoor lighting are preserved; volumetric fog replaces the outdoor
palette-fog bands. Transparent texture
holes do not write depth. Tunnel mouths retain their painter-composited imagery
at the aperture depth; tunnel interiors and model-only previews keep their
existing render path. Software rendering remains available only to tests.

Outdoor screen-space ambient occlusion uses the actual depth buffer and view-space
face normals; it is not baked into geometry or textures. A half-resolution pass
uses 16 deterministic depth samples, then a depth/normal-aware full-resolution
filter composites the result before effects and HUD. Vulkan tests include exact
depth-order, perspective-interpolation, transparency, clipping, viewport/resize,
UI-composition, AO contact/exclusion and volumetric extinction/scattering checks.
Audio uses SDL3 playback streams while retaining the existing 44.1 kHz stereo
mixer, music, volume controls and pause behavior.

## Experimental terrain viewer

From the project directory, after building:

```sh
./build/terrain_viewer
```

Press Escape or Q to close the window. Use `+`/`-` to zoom, the arrow keys
to pan, and `0` to reset the view. To select a different archive, pass
`--pod /path/to/CDROM.POD`. Press `O` to toggle all active object markers;
the `--show-objects` option enables them at startup. Press `M` to toggle all
markers. To center the view on an object from the terminal legend, start with
`--focus-object ID` (for example `--focus-object 5`). To render without displaying a window:

```sh
SDL_VIDEO_DRIVER=dummy ./build/terrain_viewer --output terrain.bmp
```

For a model close-up without markers:

```sh
SDL_VIDEO_DRIVER=dummy ./build/terrain_viewer --focus-object 5 --hide-markers --output model.bmp
```

The experiment reads `LEVELS\ARTIC.LVL` and its referenced 256-by-256
`DATA\ARTIC.RAW` resource from the archive, together with the level's
texture-index map, texture list, palette, briefing, navigation and object data.
It prints the briefing and numbered navigation-point legend to the terminal,
including referenced target object models and descriptions. Yellow markers
are the stored NAV coordinates; red outlines mark active referenced target
objects and cyan outlines mark other active object slots when enabled.
Object markers include definition X/Z offsets, but are approximate: they
sample terrain height rather than positioning the original 3D models. They do
not represent playable objectives. The map wraps at its edges, so adjacent
points can appear on opposite edges.

The viewer renders a textured, isometric height mesh and the original object
models and textures. Animation uses the first frame only. Object placement,
lighting, face ordering, altitude, and rotation are approximate; models are
drawn on top of the terrain, without terrain occlusion, and only yaw is applied.
Textures stored as 256×256 are downsampled to 64×64 for the terrain. The view
is not a faithful in-game scene: camera, fog, sky and gameplay are not
implemented. The heightmap
interpretation is informed by the independent
[original-engine notes](https://github.com/AdmiralLordM/tv/blob/1db605c2afeeae2f8cd3715e6297e10f1172f7e4/docs/original-engine.md);
the model format was also researched using the independent
[model format reader](https://github.com/AdmiralLordM/tv/blob/1db605c2afeeae2f8cd3715e6297e10f1172f7e4/src/bin.js).
The viewer is an exploratory approximation.
The mission parser supports navigation types 0 through 6, including boss
objectives. Unknown types and malformed records are rejected.

Arctic's `.tdf` references the tunnel level `artic-t1.lvl`, with entrance and
exit coordinates and textures. The referenced `.tnl` contains 32 segments,
including individual wall-face texture indices, obstacle types and texture
indices, and lighting parameters. Its `.tex` lists eight textures; five are
256-by-256 pixels and three are 64-by-64. The viewer does not yet reproduce
the original light-face texture regions or tunnel lighting.
The flight viewer loads the portal and tunnel segments and supports entry,
flight through the tunnel and exit back to the surface. Its portal rendering,
wall collision and transitions are approximations that still need comparison
against the original game. The DUN trigger, fly-out and Arctic debriefing are
implemented, including progression to the next VOX entry when its data is
supported (see the compatibility results below).
See the [original-engine notes](https://github.com/AdmiralLordM/tv/blob/1db605c2afeeae2f8cd3715e6297e10f1172f7e4/docs/original-engine.md#6-tunnels)
for the independent analysis of tunnel geometry and entry/exit behavior.

## Menu and campaign flow

Run `./build/velocitor` inside Distrobox. Startup shows a short Velocitor
wordmark intro (two game seconds), then Velocitor aircraft action artwork
(four game seconds), followed by the main menu. A key/click advances one screen;
holding it does not skip multiple screens. The original publisher/developer
splashes and Terminal Velocity title artwork/palettes are no longer loaded.
Original-game attribution remains in Credits.

The modern menu reuses the HUD's metal panels, green type and orange selection.
Its background is new planet artwork, cropped without stretching to fill the
display. The title image is fitted in full, with letterboxing when needed.
The bundled `assets/velocitor-title.png` and `assets/velocitor-menu.png` are
AI-generated Velocitor artwork; the aircraft is an artistic interpretation of
the player fighter, not an exact model render. These PNGs are not processed by
the gameplay texture upscaler. CMake copies them to `build/assets/`; keep that
directory beside the executable when moving a build. Artwork is located relative
to the executable, not the current working directory. Missing or invalid artwork
is reported as a frontend load error, not replaced with the old title image.
The unbranded original briefing panel (`BRIEF.RAW`), story/credits backdrop
(`VEL2.RAW`), level previews, HUD and all gameplay artwork remain unchanged.

- Up/Down wrap the selection; Enter selects; Esc returns to the parent.
  Mouse hover/click also works. Esc on the main menu opens a quit confirmation.
- **Play Game → New Game** opens **Select Mission → Select Difficulty Level →
  Pilot Registration**, then the existing story/briefing/tactical-report flow.
  Choose Episode One: Tactical Strike, Episode Two: Heavy Fire or Episode Three:
  The Mad God; play starts at the selected episode's first level.
  `SHARE.VOX`, `RETAIL1.VOX` and `RETAIL2.VOX` must be beside the archives.
- Difficulty defaults to **Normal**. **Easy** reduces incoming damage to half
  plus one; **Hard** gives placed enemies 150% strength and **Terminal** 200%,
  including tunnel enemies. Fire rates, projectile damage definitions and speed
  are unchanged. These are the established rules from the
  [original-engine analysis](https://github.com/AdmiralLordM/tv/blob/1db605c2afeeae2f8cd3715e6297e10f1172f7e4/docs/original-engine.md#9r-power-ups-afterburner-fuel-difficulty-the-arsenal-between-levels-o).
  Difficulty-dependent enemy spawning remains unimplemented with the spawner.
- Name and call sign take up to nine characters: ASCII letters, numbers, spaces
  and `- . _ '`. Enter/Tab moves between fields, Backspace edits, and mouse clicks
  focus a field. Empty fields become **John Doe** and **Ice Man**. The registration
  panel shows the rotating player ship; briefings with a call-sign marker use
  the entered call sign. Profile and difficulty last for the current process,
  carry through level changes/retries, and are not written to disk.
  Esc goes back through setup without replacing a running game.
- The level descriptor supplies the opening story and briefing. The sequence is
  story → scrolling briefing and textured planet → tactical report → arrival.
  Tactical entries follow definition order, require the original report flag,
  and show the first placement and its description in an orbiting scene preview.
  These previews do not advance combat.
- Space continues; Esc skips the remainder of the briefing/report into arrival.
  PgUp/PgDn scroll the briefing. Story typing and the report's two-orbit minimum
  follow the original analysis; the panels and typography are modern layouts.
- Esc during normal flight asks **Return to Menu?**. Choose Yes/Y to keep the
  session, or No/N/Esc to resume. **Play Game → Resume Game** is preselected while
  a session exists. Flight, projectiles, effects and damage timers pause in menus.
  Starting another game requires confirmation and resets objects, pickups,
  weapons, shields, route, tunnel state and active sounds.
- **Options** changes sound/music volume (0–100%, in 25% steps), switches
  fullscreen/windowed mode, and selects **Textures: Original / Enhanced**.
  Texture mode is saved between launches; other settings last for the current process. Menu and level
  music use the original modules; muted tracks continue advancing.
- **Instructions** and **Options → Controls** show the current bindings.
  **F1** during flight (including tunnels) opens this same controls screen and
  pauses gameplay; F1, Enter or Esc closes it and resumes flight. F1 in menus also
  opens the modern controls screen and returns to the previous menu/selection.
  Legacy help/options pages and links to them are not loaded or offered.
- **Credits** identifies the original game and this port. High scores and
  save/restore slots are not implemented or offered as working actions.

### Enhanced textures

**Original / Enhanced** are the only modes. Enhanced uses local ClearRealityV1
(Normal, SPAN 4x) upscaling for terrain, buildings, models and other textures,
with 50% procedural material-detail strength added to terrain only.
The former non-AI Scale4x scaler
has been removed. Original is the initial mode; installing the optional local
ClearReality/Upscayl runtime enables a startup consent dialog. Nothing is downloaded
by the game. "Original for now" does not authorize inference and leaves AI
unavailable for that session; restart to reconsider. After approval, preparation
happens as textures are loaded, with a progress screen and Esc cancellation.
Preparation can take several minutes on first use or when visiting new levels.
Inference runs locally via Vulkan in a child process, one texture at a time,
with tile32, one processing worker and no TTA or repeated AI passes. The model
does not remain loaded during flight. AI textures are 4x in each dimension;
terrain tiles are always 256x256. Native 256x256 terrain sources are inferred at
full resolution, then the 1024x1024 result is box-filtered back to 256x256 for the
existing atlas. This retains the atlas's memory footprint.

**F6** during flight switches Original/Enhanced immediately, saves the selection
and displays a short texture-mode message. Holding the key does not repeat the
switch; failed changes retain the active mode and display an error message.

The RGB cache, `textures-ai.cfg`, and `ai-consent.cfg` live in SDL's preference directory
(`~/.local/share/Velocitor/Velocitor/` on a typical Linux setup; Flatpak may relocate
it). Old Scale4x and x4plus caches are ignored and not automatically deleted.
Existing `ai-x4plus` texture/consent settings are accepted; new writes use
`ai-clearreality`, preserving the user's Original/Enhanced selection and consent.
Original POD files are never modified. Cache keys include
source indices, the palette, dimensions, processing profile, algorithm
version and runtime/model fingerprints. Cache records verify exact input and output
checksums. Corrupt entries are reported and rebuilt. Warm caches require no inference.

AI reconstructs RGB detail rather than palette indices. Transparent index zero is
preserved with the original nearest-neighbor alpha mask; transparent input RGB is
padded from opaque neighbors before inference to reduce dark fringes. A single
terrain boundary texel retains the bilinearly interpolated source edge, feathered
inward over eight enhanced texels to avoid thick pixelated border strips.
Outdoor Vulkan rendering applies volumetric fog after texturing and lighting,
without baking palette fog into the texture atlas. The software test path still
transfers the original fog palette's color mapping to enhanced RGB and attenuates
detail as that palette loses contrast.

Terrain combines ClearReality with the existing deterministic procedural material
profiles. Only multiplicative luminance detail is extracted from those profiles
and applied at 50% strength: this is not a 50/50 blend of two complete images,
and does not mix the interpolated source's blur into the AI result.
Dark source regions (mean RGB below 8) receive no extra detail. The source colors,
large-scale patterns and markings remain the basis. Resource families select material profiles;
source colors blend grass/rock/snow, rock/lava and grass/rock/water within
transition tiles. Grass uses deterministic short blades; rock uses multiscale
grain and fine creases, sand uses grain and ripples, and snow/water use gentler
detail. Mixed base/platform tiles preserve their layouts and apply natural
detail to the corresponding colored regions. Technical surfaces and unknown
resource names receive only a subtle surface grain; photographic/text artwork
in the `TRI` family receives no additional procedural grain.
The detail fields are periodic in both directions. Unlike the standalone blend
comparison (which kept AI edges), gameplay feathers the AI result to the original
source over eight enhanced texels to preserve tile joins. Final tile boundaries retain
the original edge colors rather than forcing unrelated opposite edges to match.
Raw ClearReality results are cached, including native-resolution inference.
The inexpensive detail and boundary treatment are rebuilt when loading a level,
not per frame. Original mode and POD files are unchanged.
Surface, sky, model, pickup, tunnel and explosion textures use the selected mode;
menu artwork and the vector-style HUD retain their existing rendering.
Preparation, timeout, cancellation and allocation failures are logged and surfaced,
release enhanced GPU textures and use Original for the session; the next launch retries.
Runtime output must have exactly 4x dimensions and may not be blank for nonuniform
input. `ai-inference.log` records external runtime diagnostics.

#### Optional Linux x86_64 AI runtime setup

The implementation uses the external
[Upscayl NCNN Vulkan runtime](https://github.com/upscayl/upscayl-ncnn/releases/tag/20251207-174704)
and [Kim2091's ClearRealityV1 Normal](https://huggingface.co/Kim2091/ClearRealityV1).
The older Real-ESRGAN executable cannot run this SPAN conversion.
Download `upscayl-bin-20251207-174704-linux.zip` from the linked official release.
Provide a recent [pnnx converter](https://github.com/pnnx/pnnx) with ONNX support
(tested with `pnnx==20261020`), then:

```sh
cmake -DARCHIVE=/path/to/upscayl-bin-20251207-174704-linux.zip \
  -DPNNX=/absolute/path/to/pnnx \
  -DDESTINATION="$HOME/.local/share/Velocitor/Velocitor" \
  -P tools/install_ai.cmake
```

The installer verifies the runtime archive, downloads the pinned author ONNX
and license/model-card notices with SHA-256 checks, and converts locally to NCNN.
It renames input/output blobs to `data`/`output`; it does not edit model weights.
The resulting `ai-clearreality/` directory includes conversion logs and provenance.
An existing `ai/` installation is left untouched; an existing `ai-clearreality/`
is never overwritten. It does not change texture settings or consent.
Use the actual SDL preference directory if relocated by Flatpak.
For another local installation, set absolute `TV_AI_RUNTIME` (executable path)
and `TV_AI_MODELS` (directory with `clearreality-v1.bin` and `.param`) instead.
The CLI must support Upscayl's `-z 4 -s 4` model/output-scale arguments.

The runtime bundle includes an AGPL-3.0 license; its corresponding source is
available from the linked release repository. The author's pinned model card
declares Apache-2.0, whereas OpenModelDB lists a conflicting license. Keep these
notices and clarify the discrepancy before redistributing the model. No model
weights or external runtime binaries are shipped in this repository.

GPU 0 is used explicitly, both for the hardware check and runtime. A hardware
Vulkan GPU and a device-local heap of at least the estimated 384 MiB workspace
are required. This is a conservative allocation estimate, **not** a universal VRAM
minimum or a guarantee of available memory. When `VK_EXT_memory_budget` is exposed,
the check uses the current free budget instead of total heap size; if not, this
limitation is logged explicitly. The 384 MiB guard is retained conservatively
from the previous runtime, not a measured ClearReality minimum.
Shared-memory devices and driver behavior vary;
the consent dialog explains this and allocation failures retain Original.

`texture_settings` and `terrain_procedural` need no model. With the original
campaign data present, `terrain_procedural_campaign` checks every terrain tile
across all 26 entries without a GPU or AI runtime, using source-based stand-ins
for the AI baseline. It checks opaque output,
source-edge preservation and unchanged original pixels; synthetic checks also
cover determinism, distinct material detail, luminance-only modulation, the 50%
strength bounds, unchanged AI border pixels and the dark-region guard.
Optional `texture_vulkan_ai` and
`flight_vulkan_enhanced_textures` require the two environment variables above and
`TV_ENABLE_VULKAN_TESTS=ON`; otherwise they are explicitly skipped. They check real
inference, exact output sizes, alpha, shared boundary colors,
fog identity/collapse, palette-aware cache keys, corruption recovery, missing runtime
failure, F6/menu mode changes, campaign reloads and warm-cache reuse. Check binaries
use `--texture-cache <directory>` to isolate settings and generated assets.
To export selected terrain comparisons without running AI, create an output
directory and run `./build/terrain_texture_test --real-data /path/to/output`
from the repository root.

#### Local texture comparison and profiling

The optional probe explicitly authorizes inference in its own output cache and
exports Original/Enhanced BMPs (legacy `-ai.bmp` filenames) and a source manifest.
Terrain samples use the same ClearReality-plus-detail path as gameplay; other
samples use ClearReality alone.
From the repository root, with
the original game data and the runtime environment variables set:

```sh
cmake --build build --target texture_ai_probe texture_ai_profile
mkdir -p /path/to/probe
./build/texture_ai_probe /path/to/probe
# For a separate direct-runtime timing measurement (ImageMagick is optional):
magick /path/to/probe/terrain-1-original.bmp /path/to/probe/input.png
./build/texture_ai_profile /path/to/probe/metrics.csv \
  /sys/class/drm/card0/device/mem_info_vram_used \
  /path/to/upscayl-bin \
  -i /path/to/probe/input.png -o /path/to/probe/ai.png \
  -m /path/to/models -n clearreality-v1 -z 4 -s 4 -t 32 -j 1:1:1 -g 0
```

Choose the GPU ID and DRM counter for the same physical GPU. The profiler measures
whole-process elapsed time (including model loading), the largest observed DRM
client's VRAM allocation, and device-wide baseline/peak/delta, sampling about every
5 ms. `client_vram_available=0` means process-specific reporting was unavailable,
not zero VRAM use. Client allocation is not the same as resident memory; peaks can
be missed, and device-wide figures include other applications. These observations
do not establish a universal minimum VRAM requirement. Inference failures propagate
their exit status rather than becoming successful measurements.

No game textures are uploaded; keep extracted and enhanced game assets local.
ClearReality can invent details or smooth source features. It has no CFG scale
or diffusion sampling steps. Neither TTA nor a second inference pass is used.

After departure, the planet preview and debrief show destroyed air/ground/organic
targets and uniquely discovered tunnels. Continuing loads the next entry from
`SHARE.VOX`, then `RETAIL1.VOX`, then `RETAIL2.VOX`. The campaign state machine
ends at the final entry instead of wrapping or trying a nonexistent level.
Full campaign playthroughs are **not supported yet**: later data still has
compatibility blockers listed below. No entries are silently skipped.

A level change recreates terrain, palette/fog, sky, models, enemies, pickups,
tunnels, route and spawn, and switches to that level's music. Guns/ammunition
and remaining afterburner fuel carry forward; shields refill and transient
projectiles, impacts, boost activation, timers and discovery statistics reset.
Options remain unchanged. Identical briefings are not repeated for later stages
of the same planet; a changed briefing starts the next planet's opening flow.
Missing optional story tails and `null` story/`null.txt` briefing markers are
handled by the frontend. Completion plays the descriptor's leave TVI and closing
MIC story after the debrief; `null.txt` skips the debrief. The final campaign entry
then shows "Mission Complete" for two game seconds, plays `TV/TVI/ENDG.TVI`, and
returns to the main menu. Scores and saves remain deferred.
The native TVI player decodes the original 320x200 indexed delta frames at 15 fps,
uses the original VGA palette and 4:3 display aspect, and plays 11025 Hz mono PCM.
Game music/effects pause during movies; sound volume and `--no-sound` are respected.
Enter, Space, Esc, F1 or a left click skips a movie. Missing or invalid movie data
produces an explicit error, not a silently skipped ending.
Multi-portal scene storage keeps each tunnel's state separately. Tunnel exits can
lead into caves, which have a mirrored ceiling, rock and projectile collisions,
and return tunnels to the surface.

Aircraft AI looks ahead over terrain and keeps its complete model above the
ground, including when chasing a low-flying player. The mothership's scripted
ground launch remains separate from normal airborne pursuit.

The player can collide with terrain, cave ceilings and building bounds.
Swept collision checks stop fast flight passing through thin buildings.
Tunnel openings cut a ship-sized passage through static entrance housings
(such as Desert's skull), while their rims and unrelated buildings remain solid.
Entrance housings use swept sphere-to-model contacts rather than solid bounding
boxes, so their visible side openings are also accessible.
Tunnel walls constrain ships to the inset of the rendered section, including
partial sections. The chase camera stays inside the tunnel at its entrance.
Impacts deflect the aircraft and cause shield damage proportional to the square
of the speed into the surface; glancing or slow impacts do less damage.
A short damage grace period prevents repeated damage every frame.
Test-mode and invincibility prevent crash damage, but do not allow noclip.
At zero shields, **Game Over** offers **Retry Level** or **Main Menu**.
Retry reloads the same level with fresh shields, inventory, enemies and pickups,
while preserving options, pilot identity and difficulty. A lost game cannot be resumed.

If a later level cannot be loaded, an error screen identifies the stopped level
and directs you to the terminal's precise resource/format error. Enter/Esc returns
to the menu; New Game starts the campaign again. A failed or completed level is
not offered as a resumable game.

`frontend_test` covers screen transitions, held-key gating, keyboard/mouse input
and original artwork/modern controls at 4:3, 16:10 and 1920×1080.
The check-only `velocitor_check --check-menu --test-mode` exercises the full
intro/menu/Arctic loop, including F1 controls pause/resume, F6 texture comparison
when a texture cache is enabled, departure into Arctic's second
stage, inventory/settings transfer, loading the third stage, a clean new game
and loading a menu-selected level from another episode. It also checks a fatal
ground crash, Game Over, retrying that same level and returning to the main menu.
The new-game checks also enter a name/call sign, start the second episode on
Hard and verify that the loaded enemy strengths match that choice.
Adding `--output FILE.bmp` captures the main menu and adds `.briefing.bmp`,
`.tactical.bmp`, `.debrief.bmp`, `.next-level.bmp`, `.level-selection.bmp`, `.game-over.bmp`,
`.episodes.bmp`, `.difficulty.bmp` and `.pilot.bmp`
companion captures. The Vulkan variants use
the same flow and asset checks.

### Current campaign compatibility

All 26 entries in the three original VOX files have been tested. Their terrain,
portal and object tables, including the referenced tunnel object tables, load.
The flight-resource/render probe succeeds for all 26 levels with software and
Vulkan rendering. A load/render success is not a full gameplay playthrough.

### Experimental test pilot and recording

The separately invoked pilot uses the normal menus, flight and weapon
simulation, and engages nearby enemy aircraft. A complete campaign run is not
part of the regular test suite; focused steering and obstacle regressions are.
It predicts flight paths using the current speed and steering
response, avoids terrain, cave boundaries, object bounds and tunnel obstacles,
and slows down for evasive maneuvers. Tunnel probes share the collision geometry,
predict moving obstacle phases and never damage barriers or emit impact events.
Destructible barriers must be shot open. Avoidance takes priority over chasing
aircraft; if no safe flight path can be found, the pilot stops with an explicit
error instead of forcing its way through. It uses the same saved Original/Enhanced texture choice
and startup consent as the normal game:

```sh
./build/velocitor_check --pilot --test-mode --record gameplay.webm
```

Omit `--test-mode` to keep normal damage; if shields reach zero, the pilot briefly
records Game Over and stops with a partial video. `--pilot-level artic6.lvl`
starts at a specific campaign level for diagnosis and does not test
earlier levels. `--pilot-frame-limit 120` stops early with a failure status and,
when recording, saves a partial video. The frame limit includes menu frames and,
when recording, movie frames.

Recording requires `ffmpeg` with VP9 (`libvpx-vp9`) and Opus (`libopus`)
encoders. It writes WebM files (use the `.webm` extension) with
1024x768 video at 60 fps with game music and effects, using temporary disk space
for video and uncompressed audio. Audio is mixed into the recording rather than
played live. Existing output files are not overwritten. The recording includes
the startup screens, menus, briefings, gameplay, debriefings and original movie
clips encountered during the run.

The recorder prints its temporary directory at startup (`TMPDIR`, or `/tmp`
by default). If finalization fails, the separate `video.webm` and `audio.pcm`
files are preserved there for recovery; temporary directories may be cleared
at reboot. Set `TMPDIR` to a persistent directory with enough free space for
long diagnostic recordings. To recover a finalized video stream manually:

```sh
ffmpeg -n -i /path/to/video.webm -f s16le -ar 44100 -ac 2 \
  -i /path/to/audio.pcm -c:v copy -c:a libopus -b:a 128k \
  -shortest recovered.webm
```

The pilot is experimental: it reports a stall or failed resource explicitly, and
neither skips objectives nor claims success when it stops early. A complete
campaign run has not yet been verified. In a normal-damage trial the pilot lost
its shields in the first level, so it cannot yet reliably finish that mode.
Type 5 boss objectives validate the boss and part slots, follow the last living
part, protect the boss while parts survive, and advance after its destruction.
They show a boss health gauge, warning and destruction notices, play boss music,
and hide/block tunnel entrances until the objective is cleared. Boss-specific
enemy AI and complete cave gameplay have not yet been verified;
loading a boss level is not proof that the original boss fight is complete.
Stationary weapon simulation now covers turret logics 1/3/6/10/11/22 and
independently aimed gun mounts 12/13/14/30/31/35, including tunnel turrets.
The Arctic boss hangs from the cave roof and spins while its gun aims
independently. Canyon's mothership (28) takes off before using fighter behavior;
fighter variants 8/29/38/39 also use the existing fighter simulation. Actors
marked boss-only in their definitions remain dormant until a type-5 objective.
`mounted_weapons_real_data` verifies projectile emission from the shipped
Arctic, Canyon, Mine and Lava bosses; combat tests also check turret damage and
boss-only activation. This does not yet implement all boss phases, model
switching or secondary fighter guns (including Alien's staged boss behavior).
The check-only `velocitor_check --check-boss` exercises weapon hits,
temporary part protection, boss music and route progression on Canyon's real
boss, using a synthetic part and shortened boss health. It is not a full playthrough.
Compatibility work targets shared formats and missing subsystems, not per-level
exceptions. Existing Arctic gameplay remains the regression baseline.

Object definitions support the original 5-field and newer 9-field muzzle lists,
9/17-field hit records and optional hit, attack/retreat, secondary-weapon and sound
extensions. Missing extensions use their legacy defaults; malformed present
extensions are rejected. Briefing geometry and its textures are resolved by
resource presence in the startup and level archives. `NULL.TXT` explicitly means
no briefing; the finale needs its own post-level movie flow, still unimplemented.

Model parsing additionally supports the stored BSP/jump records and inline-UV
masked faces used by `HELICOPT.BIN`. The faces are flattened into the engine's own
BSP/depth-rendering path; branch targets must point to parsed command boundaries.
Masked unlit faces retain that property under outdoor lighting and AO.
This does not implement every model command: translated sub-lists (`0x10`, e.g.
`RADAR.BIN`) and other unhandled commands still fail explicitly.

`campaign_real_data` tests VOX order/boundaries and all terrain/portal/object tables;
`campaign_level_compatibility` and optional `campaign_vulkan_compatibility` probe
every entry and assert the known successful loads and explicit rejections
(a crash is a failure, not an accepted rejection).
Synthetic tests cover older record layouts, missing optional briefing markers,
malformed extensions and model control targets. `model_real_data` checks the
helicopter's 147 faces, including four masked faces. Briefing tests exercise
geometry and textures from both archives on software and Vulkan.
Run a single full-resource probe without entering the menus:

```sh
SDL_VIDEO_DRIVER=dummy ./build/velocitor_check --check-level --level artic3.lvl --no-sound
```

## Experimental flight view

After choosing New Game, the player starts at the first
type-6 navigation point, half a tile above the terrain, with its stored
orientation. If the first point is not a start point, the fallback is the
terrain origin with zero orientation. This generic mechanism follows the
independent engine analysis. The current playable resource coverage is listed
above.
Terrain interpolation and angle conventions remain approximate. The player
moves forward automatically.

Turning and pitch inputs ramp up and down, and the aircraft banks into turns
and gradually levels out on release. This is a frame-rate-independent
approximation of the original flight dynamics, not yet its full body-axis
rotation or damping; pitch is unrestricted, allowing full loops. The sky
rendering during a loop remains approximate; compare the response in DOSBox.

Normal speed starts at approximately 0.506 terrain tiles per real second and
is limited to approximately 0.253–1.011 tiles per second. These steady-state
values and the throttle adjustment rate follow the independent
[flight-model analysis](https://github.com/AdmiralLordM/tv/blob/1db605c2afeeae2f8cd3715e6297e10f1172f7e4/docs/original-engine.md#23-speed-and-steering-o);
the original's frame-dependent acceleration is not simulated. Holding Alt with
afterburner fuel overrides the throttle at approximately 3.03 tiles per second,
consuming six fuel units per second; its engine sound currently plays at a fixed
pitch rather than accelerating.
There is no full stop or reverse in normal flight.

For damage-free testing, run `./build/velocitor_check --test-mode`.
This opens the normal intro/title/menu flow; `--testmode` is also accepted.
Standalone checks, screenshot captures and an explicit `--level` bypass that flow.
Enemy shots still hit and disappear, but they do not reduce the player's shields;
enemy damage and combat remain enabled. Test mode has unlimited afterburner
(the HUD shows `INF`), shows an FPS counter and lets you collect Shield Restore
even with full shields. In **Play Game > Level Selection**, choose an episode
and level with Left/Right or Enter, then **Start Level**. All three campaign
episodes are available; starting a selected level replaces the current game,
resets player inventory and shields, and uses the normal briefing/loading flow.
Omit the option for normal damage, finite fuel, no FPS counter and no level selector.

- Left/right arrows: turn.
- Up/down arrows: pitch down/up (pull back to climb).
- W/S: increase/decrease speed within the normal flight range.
- Left or right Alt: use afterburner while fuel is available.
- C: switch between cockpit and third-person view.
- Space: fire the default Plasma weapon (unlimited ammunition).
- 1-7: select an available weapon.
- X: toggle the original flight sight.
- N: select the next navigation point (experimental).
- Escape: confirm returning to the menu; Q: quit immediately during flight.

Press C to switch to third-person. This loads the original
`MODELS\SHIP.BIN` from `STARTUP.POD` next to the selected `CDROM.POD`.
The camera is an approximation positioned behind and above the ship; it is
farther back than the original chase camera to avoid this viewer's near clip.
Its rotation and behind/above offset follow the ship with shortest-path quaternion
slerp (a 0.125-second response time), independent of frame rate. Position stays
anchored to the ship; flight controls and cockpit view are unchanged. Switching
views, changing levels or crossing a tunnel entrance resets the rotational lag.

The flight viewer opens borderless fullscreen at the desktop resolution, including
native 1920x1080 output on a Full HD desktop. Projection follows the actual drawable
pixel dimensions (including HiDPI), keeping the original vertical field of view:
16:9 and ultrawide show more horizontally instead of stretching or cropping a 4:3 image.
The same projection is used for terrain, models, shots, sights, effects and tunnels.
The original terrain draw distance is unchanged.

### Outdoor lighting

The flight view uses hemispheric sky/ground lighting on outdoor terrain,
buildings, enemies and the player ship, in both Original and Enhanced texture
modes. Each level's visible sky pixels provide a subtle sky tint; the terrain
tiles actually used on its map provide the ground-bounce tint. Upward-facing
surfaces receive more sky light, while sides and undersides are darker.
Model lighting follows the transformed face normals, including pitch and bank.
Dark sky artwork changes the tint, not the overall exposure.

Directional sunlight adds a fixed world-space direction towards
`(-0.48, 0.8, 0.36)` (about 53 degrees above the horizon), shared by all levels.
The final light is 65% sky/ground ambient and 35% diffuse sunlight, based on the
surface normal's alignment with the sun. This reserves brightness for sun-facing
surfaces without clipping texture colors or adding an HDR pass. Rotating the
camera does not rotate the sun; pitching or banking a model changes its lighting.

This is flat face-based lighting, without local dynamic lights or cast shadows.
Existing texture shading is
retained. Volumetric fog attenuates the lit outdoor scene while retaining the
level's original fog colors as its basis. Tunnel interiors, tunnel mouths and their contents retain
their previous rendering; sky, HUD, effects, pickups, departure markers and
menu previews are not tinted.

Screen-space ambient occlusion adds restrained contact darkening to the lit
outdoor terrain and model surfaces in both texture modes. It reconstructs
view-space positions from the reverse-Z buffer, with a 0.28-map-tile sampling
radius, a 0.012-tile self-occlusion bias and at most 38% darkening.
AO retains its depth fade between 1 and `64/17` map tiles. It modulates the
existing combined lighting before the volumetric pass, so atmospheric
transmission attenuates its contribution naturally. It does
not add sun shadows or change texture data.
Unlit pickups, projectiles, departure markers and tunnel-mouth imagery neither
receive nor contribute AO. Tunnel interiors and model-only previews retain
their previous render path; sky, transparent holes, effects and HUD are excluded.
Depth and normal weighting prevent the half-resolution filter from bleeding
across foreground silhouettes. There is no random per-frame kernel or temporal
history, avoiding added noise flicker and history ghosting.
As with other screen-space techniques, offscreen and hidden geometry cannot
contribute; very thin details can be missed at half resolution.

For an exact same-frame A/B capture, the check-only `velocitor_check`
accepts `--no-sunlight` to retain only hemispheric lighting, or `--no-skylight`
to disable both, alongside `--output FILE.bmp`. Add `--no-ao` to bypass the AO
postprocess independently. The normal executable uses AO for outdoor flight.
The lighting tests cover sky/ground tint sampling, face orientation,
sun-facing versus opposite faces, transformed models, all terrain fog bands
and unchanged tunnel-interior pixels,
using software rendering and Vulkan model checks.
`flight_gpu_depth` additionally checks measurable AO contact darkening on both
floor and wall, unchanged coplanar/sloped surfaces, radius rejection, fog fade,
unlit/portal exclusions, transparency, exact frame-to-frame repeatability, HUD
composition and odd-sized targets.

### Volumetric outdoor fog

The Vulkan flight view integrates extinction and single-scattered light along
each viewing ray in 32 deterministic midpoint steps. Rays stop at the actual
reverse-Z scene depth, or at eight map tiles for the sky. Terrain and outdoor
models, including unlit pickups, projectiles and departure markers, therefore
share the same atmosphere in Original and Enhanced modes. The old terrain
palette-fog bands are disabled on this path rather than applied a second time.

Density decreases exponentially above the level's mean terrain height and is
capped below that height to avoid opaque valleys. A small haze component remains
at altitude. Two stationary, world-periodic density variations add restrained
structure without moving noise, temporal history or wrap seams. The starting
extinction coefficient is 0.32 per map tile, height falloff 0.65, haze 0.12 and
spatial variation 22%. Fog color combines the original far-fog palette colors of
the terrain actually used in the map (80%) with its sky artwork (20%).
Sky tint and the existing fixed sun illuminate the volume, with mild forward
scattering towards the sun.

This is an unshadowed, display-referred SDR atmosphere, not an HDR or
multiple-scattering simulation. Obstacles do not yet shadow the volume, so there
are no occluded sun shafts. Tunnel-mouth imagery and interiors remain unchanged;
SDL-composited billboard effects and HUD still draw afterwards and are not fogged.
The software test renderer retains its original palette fog.
The check-only `velocitor_check --no-fog --output FILE.bmp` bypasses fog
independently of AO and lighting.

GPU tests compare homogeneous extinction/scattering against Beer-Lambert's law
and a height-varying ray against a finer CPU integration, within one color value.
They also cover depth termination, sky and masked holes, zero density,
world wrapping, fixed variation, sunlight, portal/HUD exclusions, odd target
sizes and multi-viewport cycling with AO enabled. Campaign metadata checks load
fog resources and validate atmospheric color/height for all 26 levels.

### HUD

The new industrial corner HUD uses beveled metal frames, green bitmap lettering
and orange accents, with an unobstructed center:

- Top left: shield percentage and an orange gauge; afterburner fuel and a blue gauge.
  The boost gauge fills at 120 fuel (one pickup); additional fuel is still counted,
  and the BOOST label turns orange while burning.
- Top right: a circular heading-up radar with nearby Arctic fighters and tanks;
  a bright red dot on its rim points toward the active navigation target, including
  static targets outside radar contact range. Ordinary contacts cannot cover this dot.
- Bottom left: selected weapon and its remaining ammunition;
  Plasma shows `AMMO INF`.
- Bottom right: the original navigation type code (`TGT`, `TUN`, `CHK`, `DUN`,
  `XIT`, `BOS`, `STR`) and distance. `DUN` is the mission goal, not a tunnel;
  inside a tunnel the code is `XIT`. Large fuel/ammo counts use K/M/G.
- Bottom center: the FPS counter, only in `--test-mode`.

Panels retain their proportions and anchor to the drawable corners at 4:3, 16:10,
16:9 and ultrawide. The HUD is drawn at the output resolution, independently of the
original texture sizes; it no longer stretches `STATBAR.RAW` across the display.
The menu uses the same visual language over the original game artwork;
offline texture upscaling and native SDL3 migration remain separate steps.

Distance uses 16 units per terrain tile, with vertical distance
included for tunnel entrances. The first target point tracks its first live
object. Target groups advance automatically once all their objects are destroyed;
checkpoints advance when approached. The distance and navigation marker track
the current live target or waypoint, and a short notice reports completed target
groups. N still cycles navigation points manually. The route switches to XIT on
entering a tunnel and to the next target on leaving.
Mission notices use the original large bitmap font from
`STARTUP.POD`, with aspect-preserving placement. The new HUD is a modernized
layout, not a pixel-identical recreation of the DOS instruments. Radar contacts
and enemy movement remain approximate.

### Arrival and departure

Normal play starts with the original fly-in (`GAME.EXE` routine `0x4a690`):
the camera begins four tiles above the spawn's ground height, facing down, turns
a quarter revolution per game second and descends one tile per game second. The
ship stays at its spawn until the camera is within 1/16 tile; flight controls and
the HUD then take over. Space, F1 or Esc skip the arrival without quitting.

The original `JUMP-PNT.BIN` marks each DUN point on the ground. Approaching the
active DUN within strictly 0.9375 tile horizontally ends the level; exhausting a
nonempty route also ends it. Destroying the final target group before DUN shows
"Mission Complete", but departure waits for the DUN approach.

The fly-out (`0x4a1f0`, outside tunnels and with a living player) disables controls,
levels roll, pitches the ship upwards and refills shields. The camera circles at
a quarter revolution per game second, first rising and then lowering its viewing
angle. The original executable's camera distance at data address `0x64cd8` is
`0x20000` world units, **1/8 tile**, not two tiles; the cinematic near plane is
0.002 tile so the original ship remains visible at this distance. At seven game
seconds `BLAST4.WAV` plays; the camera stops following at eight, the jump flashes
and jolts the view at 8.5, the ship disappears at nine, and the sequence ends at
eleven. A game second is 0.98864 real seconds. Esc or F1 skip departure.

Departure leads to the debrief, optional leave movie and closing story, then the
next campaign level or final ending sequence described above.
Existing render/benchmark checks bypass the menu and story/briefing. The check-only
`--check-cinematics` option runs arrival, an automatic DUN approach and departure;
`--output FILE.bmp` captures the fly-out. The unit tests cover camera timing,
visibility, skip transitions and DUN boundary/wraparound behavior.
The check-only `--check-ending` exercises the final frontend sequence using
`MCORE.LVL` metadata without loading its still-unsupported full gameplay.
Movie tests fully decode both ending films; software/Vulkan checks cover
playback, audio and skipping.

The Arctic tunnel has its original segment geometry and wall textures. Fly down
into the dark entrance and steer through it with the usual flight controls.
Tunnel walls constrain the aircraft, and the exit returns it to the surface.
The entrance uses the transparent center of its original mouth texture to show
the first tunnel segments. Crossing the entrance texture while facing into the
terrain enters the tunnel. This rectangular trigger is an approximation, as
are the exterior exit view, lighting and wall collision.
The check build's `--check-tunnel --output FILE.bmp` captures the entry as
`FILE.bmp.entry.bmp` and the view after two seconds as `FILE.bmp`; add
`--third-person` to check the chase view.
On the surface, mouth geometry is clipped into terrain-tile footprints and
drawn with those tiles, rather than over the completed scene. Foreground terrain
can therefore hide an entrance; a hill behind it does not hide it.
Tunnel fighters use their original placements, models and weapon parameters, with
approximate movement. Electric-field textures mask palette index 0 rather than
drawing it as an opaque black background; ordinary wall textures remain opaque.
Light faces sample the lit quarter of their texture atlas, including at the
entrance and exit, instead of stretching unused black atlas regions over the wall.
This applies to both Original and Enhanced texture resolutions; tunnel lighting
and light animation remain approximate.
Tunnel contents (pickups, enemies, shots, explosions and the
chase-view ship) are drawn within the back-to-front segment pass, before each
segment's foreground obstacle. Geometry crossing a segment boundary is clipped
into slices, preserving visibility through openings without drawing through solid
obstacle panels. Segment order and the wall/content/obstacle pass reverse when
looking backwards, so preceding walls do not paint over obstacle sides.
This remains a painter renderer, not a general depth-buffer solution.
The biting jaws use the original `JAW1.BIN`/`JAW2.BIN`
models; the iris morphs between `IRIS1.BIN` and `IRIS4.BIN`, opening with a
twisting, rounded aperture. These models inherit each segment's obstacle texture.
Fixed and rotating plates have textured sides and back faces at the existing
1/8-tile obstacle depth, rather than a single flat front, with darker sides to
distinguish their depth. The jaw halves retain their original model origins so
the teeth interlock when closed. A stationary backing joins the iris to the
actual polygonal tunnel section, leaving the collision-defined maximum circular
aperture free while the original blades animate in front of it.
The plate mesh completion and iris backing are visual reconstruction, not
independently verified DOS geometry.
Obstacles use independent starting phases, a four-game-second movement cycle
(one game second is approximately 0.98864 real seconds) and a 1/8-tile collision
depth. Aircraft and both friendly and hostile shots use the same obstacle rules.
Wall/obstacle contact deals 0x800 shield damage outside the damage grace period;
test mode preserves the collision but suppresses player damage.

The rules follow the independent
[engine analysis](https://github.com/AdmiralLordM/tv/blob/1db605c2afeeae2f8cd3715e6297e10f1172f7e4/docs/original-engine.md):

| Type (decimal) | Behavior |
| --- | --- |
| 0, 1, 3 | Empty, fixed frame, destroyed barrier; no obstacle push. Type 3 is not drawn. |
| 2 | Solid barrier; loses four times projectile damage, changes to type 3 at zero HP with an explosion. Ship contact supplies 0x10000 damage. Blocks the view beyond it while intact. |
| 4-7, 12-15 | Fixed half plates, with the original axis and threshold rules. |
| 8-11 | Four sliding-door directions, translating both geometry and texture. |
| 16-17 | Rotating half/three-quarter plates; the original collision switch does not block ships or shots. |
| 18 | Fan body and rotating blade, with a rotating slot of half-width rx/8. |
| 19-20 | Vertical/horizontal jaws; collision clamps the corresponding axis, not individual teeth. |
| 21-24 | Original beam model in four orientations. |
| 25 | Electric field: on for half of every game second, four animation frames, `ELECTRIC.WAV` when a visible field switches on. |
| 26-29 | Collision aliases of 4-7; no separate drawing rule established by the reference analysis. |
| 30 | Morphing iris; collision uses a circle with a maximum radius of rx/2, not the exact blade silhouette. |

Tests cover these collision rules, cycle boundaries, texture translation,
projectile blocking/target ordering, barrier destruction, contact damage,
sound selection and the original model assets. They also scan the shipped tunnel
descriptors for unsupported types (65 tunnel descriptors in the supplied 1.2
archive). This is verification against the documented
reverse engineering, not a DOSBox parity certification: fan model sizing, model
placement, random-number sequence, wall collision, lighting and exact visual
timing still require comparison with the running original. Beam-alias drawing
remains unverified rather than inventing geometry.

All twelve pickup types use their original models, pickup sound and notifications.
Keys 1-7 select P.A.C., I.O.N., R.T.L., M.A.M., S.A.D., S.W.T. and D.A.M.
The R.T.L. and P.A.C. pickups upgrade their firing modes; missile pickups add
ammunition, and D.A.M. damages nearby targets and restores shields. Invisibility
and invincibility protect the ship for 30 game seconds. Shield Restore is not
collected when shields are already at least 60000, except in test mode; a second
D.A.M. and a Power Core at full shields also remain available. Objects can drop
these pickups according to their drop chances and types. Surface drops are raised
slightly to remain reachable with this viewer's higher terrain clearance.
Missile targeting and weapon behavior have not been compared against a full
original-game playthrough. Outside-world combat is paused inside the tunnel. Third-person view
remains available, and N is disabled inside so navigation stays on the exit.

The original level's sky texture and palette are used for an approximate
rotating background, not the original sky-plane renderer. The empty `STARS.VOX`
resource is a sky-mode marker, not image data: it selects a black sky with 1000
stationary world-direction stars and a black reserved sky palette band. Their
seeded arrangement approximates the original star field; yaw, pitch and bank
rotate the view, while translation and world wrapping do not move the stars.
Volumetric fog is enabled
by default on the Vulkan outdoor path, using the level's original `.FOG` table
and sky colors as its tint basis. The software test path retains the original
16-by-256 palette-index fog table and sky palette band.
Its experimental depth thresholds follow the independent
[engine notes](https://github.com/AdmiralLordM/tv/blob/1db605c2afeeae2f8cd3715e6297e10f1172f7e4/docs/original-engine.md#32-terrain-draw-view-distance-fog-o)
and need DOSBox comparison; only that software path leaves models and sky unfogged.
The surface draw window
is 11 by 11 tiles around the camera, matching the original terrain radius;
object, pickup and projectile bounds use the same window as an approximation.
Flight controls, terrain collision, object heights and rendering order remain
experimental. Surface models, including tactical previews and the cinematic
aircraft, are clipped into terrain-tile footprints. Tiles are drawn in
back-to-front Manhattan-distance order, with each tile's terrain before its
model slices, so an adjacent terrain tile cannot erase an overhanging roof or
aircraft nose. Bounds include all tiles touched by a model, not just its anchor.
Each model caches a BSP of its original triangles, splitting intersecting
triangles with interpolated UVs and traversing the result back-to-front from the
current camera. This replaces average-face-depth sorting for concave and
overlapping faces, including the briefing globe and building roofs.
Terrain, model and tunnel triangles are
subdivided to approximate perspective-correct texture mapping. The subdivision
error estimate includes screen-space distortion as well as texture coordinates.
Textured quads retain their original triangle planes before near-plane,
viewport or world-slice clipping, avoiding camera-dependent texture deformation.
Without a depth buffer some overlap artifacts remain, especially where separate
models intersect or a model penetrates the terrain within one tile; this is not
a general depth-buffer solution.
full mission progression is not implemented. The raw `.DEF` logic value is stored with each loaded
definition-specific model; it is not yet a verified enemy/friendly classification.

Rendering regressions include six differently colored model sides viewed from
all six directions, crossing planes viewed from both sides with rotated poses,
and briefing-model cache reloads (`cinematic_real_data` / `cinematic_vulkan_models`).
Real aircraft and building silhouettes are checked from sixteen shallow and
steep views straddling tile boundaries (at most 1% plus one pixel may differ
through clipped-edge rasterization), with zero visible
pixels behind a foreground ridge and retained visibility in front of a distant
ridge (`flight_model_occlusion` / `flight_vulkan_model_occlusion`).
Additional checks cover pixel-exact
agreement between clipped textured quads and their original triangles
(`flight_test`), and a tunnel mouth that remains visible on flat ground or in
front of a hill but has zero visible marker pixels behind a foreground ridge
(`flight_portal_occlusion` / `flight_vulkan_portal_occlusion`).

Experimental Arctic fighter movement is enabled by default. Live `logic = 7` aircraft approach a
point ahead of the camera and break off using the two `.DEF` distance values.
This prototype uses a fixed 60 Hz simulation and the definition's
speed, turn and radius. It approximates the break-off heading, terrain clearance
and starting height; the original uses the loaded model radius and additional
per-object variation. Fighters fire visual projectiles in attack mode using
their `.DEF` firing interval, projectile speed, and the 2.5-tile horizontal
range described in the engine notes. Projectiles move along the aircraft's
heading, expire after two game seconds, and disappear below the terrain.
Their red billboard appearance is an approximation, not the original model.
The player starts with full shields; projectile hits use the original
1/16-tile per-axis hit box, the weapon's damage, and a one-second grace period.
Shots pass through during grace. Easy applies the original half-damage-plus-one
rule; Normal, Hard and Terminal retain the definition's damage. Zero shields
ends flight and opens Game Over. Moving-player
collision and timing are approximations, and there is no firing spread,
secondary weapon, random manoeuvres, roll, spawning, or other object behavior.
This is not yet a verified reproduction: compare it with observations from the
original game, noting the difficulty and player movement.

The experimental Arctic `logic = 10` tanks are also enabled. Tanks remain stationary, turn
horizontally toward a predicted player position and fire along their body.
They use the definition's turn rate, firing interval, projectile type, damage,
speed and two model firing vertices. Their shots share the fighter collision
and shield logic. The two muzzles alternate rather than being selected randomly;
turn-rate variation, spread and the original projectile model are not
implemented. Their purple billboards and player-velocity prediction are
approximations.

The default Plasma weapon fires at six shots per second with the original
damage, alternating muzzle positions, two-second projectile lifetime and
original `LASER2.WAV`. The green sight uses the original `TARGET.BIN` model.
Hits reduce placed objects' strength. Destroyed Arctic buildings (logic 9) switch
to their original wreck model, which can be destroyed separately; fighters
and tanks disappear at zero strength. Hits use the original `BLAST` frames
at the impact point; aircraft use an airborne `BLAST` on destruction, while
buildings and tanks use ground-anchored `BIGEX` and trees use `BILLOW`.
Positioning, particle behavior and model bounding boxes remain approximate. Collision uses approximate
model-based boxes; debris, enemy drops, other weapon upgrades and full mission
completion are not yet implemented. Player projectiles use the original `LASER3.BIN` geometry and
`SQGLSR.RAW` texture, oriented along the firing direction.

The viewer loads the original Plasma shot, projectile fly-by and
hit WAVs from `STARTUP.POD`. An enemy projectile plays its fly-by once as it
approaches within one tile; hits play an explosion sound. The Arctic tank and
fighters specify no firing sound, so there is no separate sound at the muzzle.
This follows the independent
[sound analysis](https://github.com/AdmiralLordM/tv/blob/1db605c2afeeae2f8cd3715e6297e10f1172f7e4/docs/original-engine.md#9t-enemy-shots);
the timing, hit-sound selection and stereo panning are approximations.
The level's original tracker music is loaded from its `.LVL` descriptor and
looped with libopenmpt. At 100% music volume, decoded samples are mixed at unity
gain, without extra attenuation relative to sound effects.

The object loader also preserves the numeric definition records, including
movement and weapon parameters, attack/retreat parameters, hit data, firing
vertices, and secondary-weapon parameters, as well as both sound names. The
movement/weapon field names follow the independent
[enemy AI analysis](https://github.com/AdmiralLordM/tv/blob/1db605c2afeeae2f8cd3715e6297e10f1172f7e4/docs/original-engine.md#9-enemy-ai-srcaijs);
the other records retain their original integer values and ordering without
assuming every field's meaning. The fighter prototype uses a
subset of them.
Tests check the SnowScout and IceRider definitions against the original Arctic
data when available. The loader currently accepts the Arctic-style record
layout only, and reports unsupported layouts rather than guessing.

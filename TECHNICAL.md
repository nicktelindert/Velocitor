# Technical notes

For playing Velocitor, see the [README](README.md). Licensing and packaging
requirements are in [third-party notices](THIRD_PARTY_NOTICES.md).

## Build and test

The current development environment is Linux/Fedora. Requirements: a C11
compiler, CMake, pkg-config, SDL3 >= 3.4, libopenmpt, libpng, glslangValidator,
and a working Vulkan driver for normal play (the Vulkan SDK headers are not
needed; the game talks to the loader through SDL). Fedora packages include
`SDL3-devel`, `libopenmpt-devel`, `libpng-devel` and `glslang`. On macOS the
build additionally uses `spirv-cross` to generate Metal shaders from the same
GLSL sources (see the Releases section).

Run from the repository root:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
ctest --test-dir build --output-on-failure
./build/velocitor
```

In the existing VS Code Flatpak/Distrobox setup, enter the development container
first with `flatpak-spawn --host distrobox enter my-distrobox`.
Keep `assets/` beside a relocated executable and launch from the directory
containing user-provided `TV/` data. Never package that data or derived caches.

Synthetic tests need no game data. Tests using original resources are enabled
when the relevant files are present at configure time. Add
`-DTV_ENABLE_VULKAN_TESTS=ON` when configuring to enable GPU integration tests.
Successful resource/render checks do not prove a full campaign playthrough.

## Code layout

- `src/photex/`: resource readers, world data, rendering and video.
- `src/TV/`: Terminal Velocity gameplay, campaign, menus and audio.
- `src/app/`: application startup and window setup; `src/main.c` is the entry point.
- `tests/`: focused regression tests; `assets/shaders/`: GPU shaders.

This separation is still evolving. Normal rendering requires Vulkan; software
rendering is for automated checks. Music uses libopenmpt and the SDL3 audio mixer.
GPU object models are submitted once per object within the terrain window;
the depth buffer handles terrain occlusion. The software path retains tile slicing.
Explosion particles use the reusable simulation in `src/photex/particle/`;
procedural animated flame sprites share an atlas with the smoke and sparks.
With enhanced textures enabled, explosions play high-resolution frames:
each animation first tries a Blender-rendered PNG sequence in
`assets/explosions/blast`, `assets/explosions/bigexp` or
`assets/explosions/billow` (frames named `0000.png` upward, any count up to
128), falling back to the 256x256 frames generated in
`src/TV/render/explosion_frames.c` that recreate the original BLAST, BIGEX
and BILLOW animations without upscaling the blocky 64x64 sprites; classic
textures keep the original indexed frames. `tools/preview_explosions.c` and
`tools/dump_explosions.c` render the generated and original frames to PNG for
comparison.
Player energy bolts and enemy shots use particles synchronized with the
gameplay projectiles; missiles retain their models with particle exhaust.
The outdoor GPU path blends them against scene depth without writing depth,
after ambient occlusion and fog (the particles themselves are not fogged).
The outdoor cloud deck follows the game data: levels whose descriptor names
a sky map (SKY.RAW, NEWSKY.RAW or CLOUDX.RAW) get the deck, while levels
with the STARS.VOX star sky (the alien, asteroid, mine and Geiger worlds)
have no atmosphere and no deck. As a research alternative, `tools/scalefx_preview.c`
renders a texture four ways at 4x: nearest, bilinear, a ScaleFX-style
edge-directed pass and the xBRZ reference. The per-texture xBRZ upscaler
(GPL-3.0, Zenju, formerly vendored in `src/photex/render/xbrz/`) is fully
retired: the FSR1 frame upscale replaced it, the textures stay original and
the level-load enhancement cost is gone. The options menu carries the render
mode as "RENDER: OFF/PERFORMANCE/QUALITY" (persisted in `textures.cfg`
inside the SDL preference directory; a legacy `textures-ai.cfg` or factor
value maps onto it), and F5/F6 switch the render mode in-flight. Leftovers
from the old ClearReality AI pipeline (cache binaries, the `ai-clearreality`
runtime directory, consent/log/work files) are deleted automatically at
startup. The first start loads only
the menu and the ship-selection preview; the level loads when a game
starts. Setting `TV_PROFILE=1` prints timestamps for the level-load
phases and the shutdown teardown to stderr.
The flight HUD is the original STATBAR
status bar from the startup archive, stretched over the full window width
at the top of the screen, while the transparent dial
interior stays masked. The radar content (the dial fill, the
navtarg marker and the outlined blips) is drawn first and the status bar
goes over it, so only the dial interior shows through the transparent hole.
The boss gauge is the original paintBossBar (a palette-8 box around the
label and the dithered 0x68 ramp) at the bottom of the view while the
route's point is type 5. The radar's navtarg marker renders with back-face
culling: the model faces are single-sided, so the mirrored backs of the
arrow parts do not draw over the front.
Tunnel and software rendering retain their existing sliced/ordered paths.
Rounded outdoor terrain is uploaded once per level to a 144 MiB GPU vertex buffer;
only tiles in the terrain window are submitted. Its tile UVs are slope-corrected:
each axis scales by the local surface stretch (capped, clamped to the tile), so
steep walls compress the texture instead of stretching it while flat ground keeps
the original mapping. Original terrain, caves and the
software renderer use the existing dynamic path. The dynamic path also preserves
near-plane clipping when terrain is very close to the camera.
The outdoor terrain and object window extends ten tiles from the camera in each
horizontal direction; cave and tunnel draw ranges are unchanged.
Format and behavior research references:
[independent engine analysis](https://github.com/AdmiralLordM/tv/blob/1db605c2afeeae2f8cd3715e6297e10f1172f7e4/docs/original-engine.md)
and [model-format reader](https://github.com/AdmiralLordM/tv/blob/1db605c2afeeae2f8cd3715e6297e10f1172f7e4/src/bin.js).

## Test build and recording

`velocitor` is the normal executable; `velocitor_check` adds diagnostic options.
Both open the normal menus by default. Explicit `--level` and standalone checks
bypass menus.
Interactive play in either executable uses the saved texture preferences and
startup consent, including when a level is selected directly with `--level`.
Standalone rendering checks prepare AI textures only with `--texture-cache`.

```sh
./build/velocitor_check --test-mode
./build/velocitor_check --level lava.lvl --check-tunnel
./build/velocitor_check --record gameplay.webm
./build/velocitor_check --pilot --test-mode --record gameplay.webm
```

`--test-mode` (alias `--testmode`) disables player damage, provides unlimited
afterburner, shows FPS and enables **Play Game > Level Selection**. Collision
still applies. `--check-menu` checks menu/game transitions; `--check-startup`
checks default startup. `--check-tunnel --output tunnel.bmp` captures entry and
a later tunnel frame; add `--third-person` for the chase camera.
`--check-terrain-buffer` compares the cached and dynamic GPU paths;
`--no-terrain-buffer` disables the cache for diagnostics and benchmarks.

Rounded terrain is enabled by default on all surface levels. F7 toggles it for
the current session. Rendering, collision, objects and portal orientation use
the same surface; flat terrain stays flat. Rounding applies to natural ground
only: the MARK, CANYON, LAVA, TEXT and ASTRO ground families plus GOODSAND and
GBUBBLE. Constructed tiles such as base floors, pads, roads, walls and tunnel
holes keep their original faceted shape, so structures and cave entrances sit
exactly where the original data puts them. Unknown textures count as
constructed and stay unrounded.

The experimental pilot navigates and fights but is not a verified campaign
completion tool. `--pilot-level artic6.lvl` selects a campaign starting level;
`--pilot-frame-limit 120` bounds a diagnostic run.
It prioritizes mission objectives, fires at tanks and aircraft encountered along
the route, and uses the afterburner on clear, aligned surface approaches after
checking the faster path for obstacles.
It advances menus and mission screens with Space, using Enter only for pilot
name fields. Mission movies play normally. If a moving aircraft leaves no
predicted safe path on the surface, the pilot retries without aircraft that do
not cause player collisions, while still checking terrain and solid objects.
In tunnels the equivalent retry still checks the tunnel walls and obstacles.
If no collision-free tunnel path is predicted, the pilot warns and continues
with its best evasive maneuver rather than ending the run; contact is still
possible.

Recording requires FFmpeg with `libvpx-vp9` and `libopus`. It includes startup
and menus, records the drawable's actual resolution at 60 fps, and mixes audio
into the file. Without `--pilot`, play normally and quit to finish the recording;
audio also plays live and the game is paced to 60 frames per second.
With `--pilot`, recording runs without live audio or real-time pacing.
Frame encoding runs concurrently with rendering using a bounded queue; if the
encoder cannot keep up, recording slows down instead of dropping frames.
VP9 uses a fast real-time preset to reduce the impact on gameplay, at some
cost to compression efficiency and image quality.
Existing output files are not overwritten. Use
a persistent `TMPDIR` with ample free space for long runs. The printed temporary
directory retains `video.webm` and `audio.pcm` if finalization fails; recover with:

```sh
ffmpeg -n -i /path/to/video.webm -f s16le -ar 44100 -ac 2 \
  -i /path/to/audio.pcm -c:v copy -c:a libopus -b:a 128k \
  -shortest recovered.webm
```

## Releases

Tagging `main` (for example `0.3`) starts the release workflow in
`.github/workflows/release.yml`. The workflow writes the tag into
`src/version.txt`, commits that change back to `main` so the version stays in
sync, builds the project on GitHub runners and attaches the archives to a
GitHub release for the tag. `workflow_dispatch` builds the same archives as
test artifacts without creating a release.

Three build jobs run: the Linux **AppImage** (Ubuntu 24.04, named
`velocitor-<tag without dots>.appimage`), the **Windows x64** zip
(`windows-latest` + MSYS2 MinGW64; the SDL3, libopenmpt, libpng and MinGW
runtime DLLs are bundled, found with `ntldd`) and the **macOS arm64** zip
(`macos-latest`; `spirv-cross` turns the shaders into Metal source and the
build compiles `tvgpu` with `TV_ENABLE_MSL_SHADERS`). The macOS bundle is a
self-contained `Velocitor.app`: the Homebrew/SDL dylibs are embedded in
`Contents/Frameworks` with their load paths rewritten through
`install_name_tool`, the bundle is ad-hoc signed (`codesign --force --deep
-s -`), and the launcher script looks for the `TV/` game data next to the
app or in `$VELOCITOR_TV_DIR`. A release job combines the three archives on
tag pushes.

The archives bundle `assets/` and `version.txt` next to the executable. The
user-provided `TV/` game data is never packaged; at startup it is picked up
from `$VELOCITOR_TV_DIR`, the directory the app was started from, or the
directory containing the app. Tag the current tip of `main`, otherwise
the version bump cannot be pushed as a fast-forward. The AppImage build uses
Ubuntu 24.04, so it needs a similarly recent glibc on the player's system.

## Texture settings

The render mode is the only stored texture setting: "RENDER:
OFF/PERFORMANCE/QUALITY" in the options menu, persisted in `textures.cfg`
inside the SDL preference directory (normally
`~/.local/share/Velocitor/Velocitor/`). A leftover `textures-ai.cfg` from an
older build is renamed automatically (its factor value maps onto the render
mode), and old AI pipeline leftovers are deleted.

## AI UI upscaler

The frontend artwork, the status bar and the notice banners upscale 2x with
the Real-ESRGAN animevideov3 x2 model (MIT, Xintao Wang) at load time,
through ncnn (BSD-3-Clause, Tencent; fetched at configure time and linked
statically). The model files live in `assets/ai/`; the inference runs on
Vulkan device 0 when a device is available and on the CPU otherwise, and
`TV_AI_SCALE=0` keeps the original bitmaps (the pixel-exact rendering tests
use it). Without the model files the game falls back to the original
bitmaps. The probe `tools/ai_scale_probe.c` writes the original (nearest 2x)
and the AI result side by side as PNGs for the quality check. The ncnn CPU
kernels are multi-gigabyte compilation units: build with a bounded
parallelism (two jobs) to avoid the OOM killer.


The Vulkan rendering tests are a build option: `TV_ENABLE_VULKAN_TESTS=ON`
registers them (the release workflow builds without them; a development
build can keep them on).

## FSR1 frame upscale (the default render path)

The GPU renderer upscales with frame-level FSR1 by default, in two presets:
**Quality** renders the 3D view at half the output resolution with 8x MSAA
and 16x anisotropic filtering; **Performance** renders at quarter
resolution with 4x MSAA and 8x AF (both validated against the device, with
fallbacks). The AMD FidelityFX-FSR1 reference passes (EASU upscale + RCAS
sharpen, vendored under `assets/shaders/ffx/`, MIT) take the frame to the
window size; the HUD composites on top at native resolution.

The 3D geometry textures (the terrain atlas, the sky, the model and tunnel
textures) upload with a full mip chain and sample through the surface
sampler: bilinear filtering with mipmaps and anisotropy, which keeps the
distant surfaces sharp and free of shimmer. The 2D layers (the frontend
artwork, the HUD bar, the notices) keep nearest sampling without mipmaps,
so the bitmap letters stay exact. The scene pass resolves its multisample
colour, normal and depth targets into the 1x textures the postprocess
passes sample; the depth also lands in an R32F colour target, since
multisample textures cannot be sampled.

The options menu carries the mode as "RENDER: OFF/PERFORMANCE/QUALITY"
(persisted in `textures.cfg`, where the legacy factor values map onto it),
F5 selects performance and F6 quality in-flight, and
`TV_FSR1=performance|quality|off` overrides for the session.

The per-texture xBRZ enhancement is retired: the textures stay original,
which removes the level-load enhancement cost entirely and keeps the
bitmap letters untouched. The xBRZ library, the stored-source pair system
and the factor machinery are fully removed from the codebase. The
software renderer and the pixel-exact rendering checks stay on the native
resolution path.

The 2D UI layers (the frontend artwork, the HUD bar, the notices) draw
directly at window resolution through the renderer's own scaling, on top of
the AI 2x load-time upscale. The sharp-bilinear GPU UI pass was re-tested
behind the AI-scaled art (a 2x target at the window aspect, sharp-bilinear
presentation) and removed for good: the vector HUD content draws at 2x in
the pass target instead of the native window resolution (visibly softer),
and at fractional window scales the sharp-bilinear filter degenerates to
plain bilinear, so the AI bitmaps gain nothing over the single clean linear
resample the renderer already performs. The pass code (`tv_gpu_ui_begin`/
`tv_gpu_ui_end`, `ui_sharp.frag`) and the unused CPU Catmull-Rom resample
(`tv_gpu_ui_smooth_4x`) are fully removed.

The options menu carries two independent presentation settings, persisted as
the second and third lines of `textures.cfg`. **"UI: ORIGINAL/STRETCH"** is
the front end presentation: **Original** (the default) letterboxes every
frontend screen into the centred 4:3 region the way the DOS front end did —
the vertical scale is 1.2x the horizontal one — while **Stretch** keeps the
per-screen fill. The region offset travels through the 320-space origin
(`x0`), so no render viewport is involved. **"HUD: CLASSIC/WIDE"** is the
flight HUD style: **Wide** (the default) draws the remastered full-frame
HUD artwork (`assets/hud/wide-hud.png`, 2688x1512, transparent background)
across the whole window with the same readouts mapped onto its displays,
the gauge ramps over its grooves and the radar content on its baked dial;
**Classic** centres the original status bar in the 4:3 region (the radar
dial is a circle again). Without the artwork Wide falls back to the split
status bar (the gauges at the left edge, the radar at the right edge behind
the generated atlas ring from `tools/hud_atlas.c`). The HUD glyph font
carries the extra E/W/M/V/J and colon glyphs for the readouts.

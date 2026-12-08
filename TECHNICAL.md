# Technical notes

For playing Velocitor, see the [README](README.md). Licensing and packaging
requirements are in [third-party notices](THIRD_PARTY_NOTICES.md).

## Build and test

The current development environment is Linux/Fedora. Requirements: a C11
compiler, CMake, pkg-config, SDL3 >= 3.4, libopenmpt, libpng, Vulkan development
headers/loader, glslangValidator, and a working Vulkan driver for normal play.
Fedora packages include `SDL3-devel`, `libopenmpt-devel`, `libpng-devel`,
`vulkan-headers`, `vulkan-loader-devel` and `glslang`.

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
have no atmosphere and no deck. The flight HUD is the original STATBAR
status bar from the startup archive, stretched over the full window width
at the top of the screen; it stays at its original resolution because
ClearReality distorts the pixel art. The radar content (the dial fill, the
navtarg marker and the outlined blips) is drawn first and the status bar
goes over it, so only the dial interior shows through the transparent hole.
The boss gauge is the original paintBossBar (a palette-8 box around the
label and the dithered 0x68 ramp) at the bottom of the view while the
route's point is type 5.
Tunnel and software rendering retain their existing sliced/ordered paths.
Rounded outdoor terrain is uploaded once per level to a 144 MiB GPU vertex buffer;
only tiles in the terrain window are submitted. Original terrain, caves and the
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
sync, builds the project on GitHub runners, packages it as an AppImage and
attaches it to a GitHub release for the tag. The AppImage is named
`velocitor-<tag without dots>.appimage`; tag `0.2` becomes
`velocitor-02.appimage`.

The AppImage bundles `assets/` and `version.txt` next to the executable. The
user-provided `TV/` game data is never packaged; at startup it is picked up
from `$VELOCITOR_TV_DIR`, the directory the AppImage was started from, or the
directory containing the AppImage. Tag the current tip of `main`, otherwise
the version bump cannot be pushed as a fast-forward. The build uses Ubuntu
24.04, so the AppImage needs a similarly recent glibc on the player's system.

## Optional enhanced-texture setup

Release AppImages bundle the pinned Upscayl runtime and ClearRealityV1 model
so enhanced textures work out of the box; the game still asks for consent at
startup. Source builds do not include the component. The installer uses the
pinned runtime and model, preserves provenance/notices and converts locally
using pnnx. Review their [licensing caveats](THIRD_PARTY_NOTICES.md) before
redistributing anything.

Download `upscayl-bin-20251207-174704-linux.zip` from the
[official release](https://github.com/upscayl/upscayl-ncnn/releases/tag/20251207-174704).
Provide a recent pnnx with ONNX support (tested: `20261020`), then run:

```sh
cmake -DARCHIVE=/path/to/upscayl-bin-20251207-174704-linux.zip \
  -DPNNX=/absolute/path/to/pnnx \
  -DDESTINATION="$HOME/.local/share/Velocitor/Velocitor" \
  -P tools/install_ai.cmake
```

Use the actual SDL preference directory if relocated by Flatpak. Alternatively,
set absolute `TV_AI_RUNTIME` and `TV_AI_MODELS` paths; the model directory must
contain `clearreality-v1.bin` and `.param`. A Vulkan-capable GPU is required.
Startup asks for consent; preparation is local, cancellable and cached.
Original mode needs neither runtime nor model. Settings and caches normally
live in `~/.local/share/Velocitor/Velocitor/`; keep extracted/enhanced assets local.

# Velocitor — Technical Overview

**Velocitor** is an open-source (GPL-3.0) modern engine reimplementation of *Terminal Velocity* (1995) written primarily in **C11** (with small C++ bridges for `ncnn` and `bc7enc`), targeting **Linux** and **Windows** using **SDL3** and **Vulkan** (via SDL3 GPU).

---

## 1. High-Level Architecture

The codebase enforces a strict separation between the game-neutral engine layer (`src/engine/`) and the *Terminal Velocity*-specific game layer (`src/TV/`), coordinated by a thin application entry point (`src/app/`):

```text
src/
├── main.c                  # CLI entry point & startup wiring
├── version.txt             # Semantic version string (used by UI & auto-updater)
├── app/                    # Window/app bootstrap & standalone terrain_viewer tool
├── engine/                 # Game-neutral engine libraries
│   ├── resources/          # POD, VOX, BIN 3D models, text resources, ISO9660 reader
│   ├── world/              # Heightmap terrain, mission/waypoints, objects, tunnels, pickups
│   ├── render/             # SDL3 GPU/Vulkan scene renderer, texture cache, ncnn AI scale, BC7
│   ├── video/              # .TVI full-motion video decoder + threaded AI upscaler
│   └── particle/           # Generic particle simulation & emitters
└── TV/                     # Terminal Velocity game logic, rendering & UI
    ├── game.c              # Main loop, state transitions, input routing, live hot-reload
    ├── install.c           # Cross-platform SDL3 folder/ISO/Boosted POD5 installer
    ├── updater.c           # GitHub latest-release checker & interactive auto-updater
    ├── audio/              # Tracker music (libopenmpt) & 3D-attenuated SFX
    ├── campaign/           # 3 main episodes + Hidden Planet (GEIGER.VOX), Top Aces scores
    ├── gameplay/           # Flight, tunnel/cave transitions, combat, AI, weapons, savegames
    ├── render/             # Flight view, terrain atlas, 3D model scene, cinematics, effects
    └── ui/                 # Classic frontend, HUD, notices, credits, OSK, remappable controls
```

### Internal Library Targets (`CMakeLists.txt`)
| Target | Scope | Key Responsibilities |
| :--- | :--- | :--- |
| `tvgpu` | Engine | SDL3 GPU / Vulkan 3D scene renderer & 18 compiled SPIR-V shaders |
| `tvtexture` | Engine | Persistent settings, disk cache, `ncnn` AI upscaling, `bc7enc` BC7 compression |
| `tvdata` | Engine | Native archive/world parsers (`.POD`, `.VOX`, `.LVL`, `.RAW`, `.CLR`, `.TEX`, `.DEF`, `.NAV`, `.TDF`, `.BIN`) |
| `engine_pickups` | Engine | Generic world pickup placement & collision |
| `engine_particles` | Engine | Generic particle pool & lifecycle |
| `tvgame` | Game | Campaign, scores, combat, weapons, flight, savegames, terrain atlas, control bindings |
| `velocitor` | Executable | Full release binary |
| `velocitor_check` | Executable | Instrumented build (`TV_FLIGHT_CHECK`) with automated test pilot & video capture |

---

## 2. Native File Format & Data Compatibility

Velocitor reads original game data directly without requiring external conversion tools:

* **Archives & Media:** Original DOS `STARTUP.POD` / `CDROM.POD` (POD1), *Terminal Velocity: Boosted Edition* `COMMON.POD` (built-in POD5 extractor), and raw CD-ROM `.ISO` images (built-in ISO9660 reader).
* **World & Mission Data:** `.VOX` episode manifests (including hidden `GEIGER.VOX`), `.LVL` level descriptors, 256×256 `.RAW` heightmaps, `.CLR` tile maps, `.TEX` texture lists, `.DEF` entity placements, `.NAV` mission waypoints, `.TDF` tunnel definitions, `.ACT` 256-color palettes, and `.BIN` 3D models.
* **Audio & Video:** `.MOD`/`.S3M` tracker music via `libopenmpt`, original PCM sound effects, and `.TVI` cinematics.
* **Saves & Scores:** Binary-compatible, case-insensitive DOS `SAVE0.DAT`–`SAVE7.DAT` savegames and `SCORE.DAT` Top Aces high-score tables.

---

## 3. Rendering Pipeline

3D rendering runs on **Vulkan** via **SDL3 GPU** (`src/engine/render/gpu_scene.c`), composited with the 2D HUD and frontend via `SDL_Renderer`:

* **18 GLSL -> SPIR-V Shaders (`assets/shaders/`):**
  * **Terrain (`terrain.vert`, `terrain.frag`, `terrain_array.frag`):** GPU-uploaded toroidal 256×256 heightmap with configurable outdoor draw distance (8–32 tiles), optional rounded terrain interpolation, normal/roughness/height maps, parallax occlusion mapping (with grazing-angle fade to prevent warping), and fragment-only animated water ripples & molten lava flow.
  * **3D Models & Effects (`flight.vert`, `flight.frag`, `flight_array.frag`, `particle.frag`):** Keyframed `.BIN` models, seamless spherical planet projection for briefings, explosions, and projectiles.
  * **Atmosphere (`sky.frag`, `cloud.vert`, `cloud.frag`, `fog.frag`):** Authentic sky/cloud layers (including above-the-clouds flight) and distance fog.
  * **Lighting, Shadows & Hybrid Raytracing (`shadow.*`, `ao.*`, `ao_composite.frag`, `rt_hybrid.frag`, `rt_composite.frag`):** Optional directional shadow maps, ambient occlusion, and 3-tier hybrid raytracing (`Off` / `Medium` / `High`).
* **Filtering & Presentation:** Configurable MSAA (`1x`–`8x`), anisotropic filtering (`0`–`16x`), widescreen-only resolution selector (Desktop fullscreen or custom widescreen presets), Classic/Wide HUD, and Original 4:3 / Stretch UI modes.

---

## 4. AI Upscaling & Runtime BC7 Caching

* **AI Super-Resolution (`src/engine/render/ai_scale.cpp`):** Statically linked **ncnn** (Vulkan compute with automatic CPU fallback) running Real-ESRGAN `animevideov3` models:
  * **Textures (`Original` / `High` 256×256 / `Ultra` 512×512):** Batch-upscaled once per level with live progress bar updates (`SDL_PumpEvents` kept responsive), plus generated normal, roughness, and height maps.
  * **UI & Fonts:** Frontend artwork upscaled on load; bitmap font rendered via a 4× Catmull-Rom glyph atlas with authentic 1-DOS-pixel black outlines.
  * **Cinematics (`src/engine/video/movie.c`):** Real-time 1-frame lookahead worker thread upscaling only the active 320×120 `.TVI` strip (2× on `High`, 4× on `Ultra`) with graceful fallback to preserve audio sync.
* **Texture Compression (`src/engine/render/bc7_cache.cpp`):** Uses **bc7enc** to encode upscaled RGBA32 terrain tiles in memory into cached `.dds` BC7 files on disk for fast subsequent level loads.

---

## 5. Gameplay, Input & User Experience

* **World Spaces & AI:** Seamless transitions between `TV_SPACE_SURFACE`, `TV_SPACE_TUNNEL`, and `TV_SPACE_CAVE`, with air fighters, ground tanks/turrets, cave bosses, destructible targets, pickups, and 7 switchable weapons + afterburner.
* **Campaign Flow:** Full 3-episode campaign + unlockable **Hidden Planet** (`Terminal` / `Velocity` or `Reality`), tactical 3D mission briefings, debriefing stats, Top Aces leaderboard, and Words of Wisdom.
* **Input & Remapping (`src/TV/ui/controls.c`):**
  * Full **Keyboard** and **Xbox Controller** (`SDL_Gamepad` with hot-plugging, analog deadzones, and tactile rumble on weapon fire, hits, scrapes, and bombs).
  * Interactive **Options -> Controls** editor (Keyboard & Controller tabs, analog trigger binding, conflict-free binding swap, Invert Pitch, Reset Defaults) persisted to `controls.cfg`, plus dynamic `F1`/`View` quick-reference overlay.
  * Built-in cockpit **On-Screen Keyboard (OSK)** for controller text entry (pilot name, callsign, save descriptions, Words of Wisdom).
* **Installer & Updates:**
  * Unified cross-platform SDL3 dialog installer (`Select Folder` / `Select ISO`) recursively scanning DOS PODs or Boosted Edition `COMMON.POD` into the user data directory.
  * Startup GitHub release checker (`src/TV/updater.c`) with user-confirmed self-update.

---

## 6. Dependencies, Build & Testing

### Core Dependencies
| Dependency | Purpose | Integration |
| :--- | :--- | :--- |
| **SDL3** (`>= 3.4.0`) | Windowing, GPU/Vulkan, 2D renderer, audio output, gamepad, native dialogs | `pkg-config` |
| **libopenmpt** | `.MOD` / `.S3M` tracker music playback | `pkg-config` |
| **libpng** | Asset & screenshot I/O | `find_package(PNG)` |
| **glslangValidator** | Build-time GLSL -> SPIR-V header generation | Build tool |
| **ncnn** (`20261020`) | AI texture & video upscaling (Vulkan/CPU) | `FetchContent` (static) |
| **bc7enc** | Runtime BC7 `.dds` texture caching | `FetchContent` (static) |

### Build & Packaging
* **Build:** Standard CMake (`cmake -B build && cmake --build build -j`).
* **Packaging (`packaging/`):** Linux AppImage (`AppRun`, `.desktop`, icon), Windows native build, and a Lutris GOG installer script (`packaging/lutris-gog-velocitor.yml`, supporting both GOG DOS and Boosted Edition).

### Automated Test Suite
`ctest --test-dir build` runs **29 automated test suites** covering binary formats (`tvformat_test`, `model_test`, `terrain_test`), world & gameplay simulation (`flight_test`, `tunnel_flight_test`, `cave_test`, `fighter_test`, `tank_test`, `weapon_test`, `pickup_test`, `engine_pickup_test`, `game_combat_test`, `route_test`, `campaign_test`), persistence & distribution (`savegame_test`, `texture_test`, `iso_install_test`, `updater_test`), audio/video/rendering (`audio_test`, `movie_test`, `effects_test`, `cinematic_test`, `atlas_layout_test`, `gpu_scene_test`), UI (`frontend_test`, `hud_test`, `notice_test`), and CLI regression checks.

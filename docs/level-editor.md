# Design Document: Integrated Terrain & Episode Builder (`custom.pod`)
**`custom.pod` is a placeholder name for any `.pod` archive saved in the `mods/` directory.**

---

## 1. Goal & Integration
Add an in-engine **Terrain & Episode Builder** so players and creators can build custom levels and complete episodes using the original game's native file formats (`.VOX`, `.LVL`, `.RAW`, `.ACT`, `.CLR`, `.TEX`, `.DEF`, `.NAV`, `.TDF`, `.TNL`, `.PUP`, and `.TXT`).

- **Main Menu Integration:** Automatically scan the `mods/` directory for `.pod` archives and display a **Custom Episodes** entry directly beneath Episode 3.
- **POD Overlay / Virtual Filesystem (VFS):** Unified lookup layer (`active_mod.pod` -> `CDROM.POD` -> `STARTUP.POD`) so loaders resolve modified or new files from the active mod first and fall back to base assets automatically.
- **Shared Texture Cache Integration:** The editor never manages per-level texture caches. All texture requests flow through the shared BC7/DDS pool (`textures-cache/schema_v<N>/<preset>/<asset_key>_<source_hash>.dds`, see [`docs/texture-caching.md`](texture-caching.md)).
- **Native File Compatibility:** Export directly into the original `STARTUP.POD` / `CDROM.POD` directory layout so custom episodes stay compact and avoid redistributing unmodified base assets.
- **Instant Playtest:** Switch between editing and live flight in-engine to immediately verify terrain, lighting, entities, waypoints, and tunnels.

### Non-Wrapping Terrain in Editor Mode (Important Rendering Constraint)
The engine reuses parts of the core game renderer to draw the heightmap. In normal gameplay (and **Playtest**), *Terminal Velocity* wraps/repeats the 256×256 terrain seamlessly in all directions.

- **Editor Mode requirement:** Terrain repetition/wrapping **must be disabled** while inside Editor Mode.
  - Render only the single bounded `[0..255, 0..255]` terrain grid with clear map edges.
  - Disable toroidal wrap-around in editor camera clamping, overlay markers, and terrain raycasting so creators always see true map boundaries and never accidentally paint or place entities across a wrapped seam.
- **Gameplay / Playtest parity:** Terrain renders seamlessly across map edges. Custom episodes and **Playtest** allow one map width in each direction from START (a 512×512 tile area). Crossing the outer boundary turns the ship back and shows `MISSION BOUNDARY`. Save loads and tunnel exits use the copy nearest START. Original campaign flight remains unrestricted.

---

## 2. Target Module Layout (Refactoring `editor.c`)
The current `editor.c` proof-of-concept mixes UI, input, procedural generation, VFS/POD serialization, and texture import/previews inside a single `TvEditor` monolith. Refactor into focused modules aligned with clean-code boundaries:

| Module | Responsibility | Notes on Current `editor.c` Extraction |
| :--- | :--- | :--- |
| `editor_core` | State, mode switching, undo/redo history, action queue (`TV_EDITOR_*`) | Replace raw `TerrainSnapshot` array handling with clean snapshot helpers |
| `editor_input` | SDL3 event translation, quarter-turn camera controls, bounded raycasting, brush strokes | Decouple `nk_window_is_any_hovered` / input gating from sculpting math |
| `editor_terrain` | Theme presets, `periodic_fbm` generator, auto-tiling, plateau flattening, terrain guardrails | Isolate `assign_theme_textures`, `stamp_themed_structures`, and theme classification |
| `editor_entities` | Object placement/removal, mission route generation, waypoint/DUN/tunnel linking | Keep `TvMission` & `TvObjects` mutations behind explicit helpers |
| `editor_tunnels` | Tunnel anchor/segment graph (`pinned` vs `interpolated`), cave state, closure validation | Isolate `.TDF`/`.TNL` generation and exit-guardrail checks |
| `editor_pod_io` | `.POD` v1 writer, `.VOX`/`.LVL`/`.DEF`/`.NAV`/`.TDF` serialization, slot append/overwrite | Isolate `write_episode_pod`, `build_empty_tunnel_files`, `find_def_objects_offset` |
| `editor_tex_flow` | `.PNG`/`.BMP` import, palette quantization, custom texture naming, cache requests | Replace ad-hoc `rebuild_tex_previews` & `TV_EDITOR_REBUILD_ATLAS` coupling |
| `editor_ui` | Nuklear panels (`Terrain`, `Texture`, `Entity`, `Mission`, `Episode`, `Load`, `Tunnel`) | Read-only view over editor state + emitted actions |

---

## 3. Editor Tabs & Detailed Functional Specification

The editor uses a Nuklear immediate-mode panel over SDL3 (`TvNkSdl3`), active exclusively in Editor mode, plus persistent bottom/header actions (`Undo (Ctrl+Z)`, `Redo (Ctrl+Y)`, `Playtest`, `Exit Editor`, and the live tile/height/status readout).

### Xbox controller

The editor and game menus follow the last input device used. Connecting a controller or moving a stick slightly near its resting position leaves the current hints in place. A key, mouse movement, click or scroll restores the desktop hints. The game uses Xbox button names for all SDL gamepads.

| Xbox input | Editor action |
| --- | --- |
| Left stick | Move the cursor. Tilt slightly for precision. |
| A | Select a tool, place an object or hold to paint or drag. |
| B | Reset painted tiles, remove an entity or remove a tunnel pin or chamber. |
| Right stick | Move the camera or pan the tunnel view. |
| D-pad up/down | Scroll over a panel or zoom over the map. |
| D-pad left/right | Turn the terrain camera by 90 degrees. |
| LT / RT | Lower or raise the camera. |
| LB + A | Drag an interior tunnel point to adjust depth. |
| X / Y | Undo or redo. |
| Menu during playtest | Return to the editor. |

In **Episode → New Episode**, move the cursor over the title, filename, briefing or transmission and press **A** to open the pilot screen keyboard. Navigate with the D-pad or left stick. **A** types, **Y** switches case, **X** or **LB** deletes the last character and **RB** inserts a space. Briefing and transmission include an extra row with punctuation and **NL** for a new line. **Menu**, **OK** and **B** close the keyboard and keep edits. Switching to mouse or keyboard also keeps edits. The existing episode fields stay locked when appending a level.

### Tab 1: `Terrain`
- **Planet Theme Presets:** *Arctic*, *Lava*, *Desert*, *Canyon*, *Alien*, and *Asteroid*. Selecting a preset prompts a confirmation (`Confirm` / `Cancel`) before switching themes and creating a fresh flat terrain.
- **Sculpting Tools:** `Raise`, `Lower`, `Smooth`, and `Flatten` (with `Target Height` `0..255` when `Flatten` is active).
- **Brush Controls & Startup Defaults:**
  - `Brush Radius`: `1..16` (always initialized to **`1`** tile on startup).
  - `Brush Strength`: `1..32` (always initialized to **`1`** on startup).
- **Terrain Actions:** `New Flat Terrain` and `Generate Terrain`.
- **Theme-Aware Terrain Guardrails (Pattern Classification):**
  - Classify reference levels into **structural/grid** vs. **natural/landscape** patterns.
  - **Alien (Structure-dominant):** Suppress mountain-scale fBM ridges; generate mostly flat/stepped artificial platforms and pads so `APANEL` / grid textures align cleanly.
  - **Natural/Mixed themes (`Arctic`, `Lava`, `Desert`, `Canyon`, `Asteroid`):** Preserve dunes, plateaus, craters, and ridges while flattening under stamped structures, portals, and `DUN` endpoints.

### Tab 2: `Texture`
- **Brush Radius:** `1..16` (default `1` on startup).
- **Import Controls:** `+ assets/textures` quick load and `Load Folder...` (`SDL_ShowOpenFolderDialog`) for `.PNG`/`.BMP` files.
- **Texture Palette Grid:** Displays thumbnails loaded from the shared BC7/DDS texture pool (filtering out tunnel-mouth tiles from the main paint palette).
  - Thumbnails rotate in sync with the camera's **quarter-turn orientation** so previews match placement direction.
  - Selected tile readout shows `#<index>: <name/label>`.
- **Painting Controls:**
  - **Left-click:** Paint selected texture onto `terrain->tiles` (auto-flattening height for structure tiles, excluding tunnel mouths).
  - **Right-click:** Reset tile back to `0`.

### Tab 3: `Entity`
- **Category Filters:** `All`, `Targets`, `Powerup`, `Enemies`, and `Props`.
- **Options:** `Auto-target (Targets only)` checkbox (automatically registers newly placed targets as mission waypoints).
- **Actions:** `Undo Entity` (removes last placed object and updates mission references) and `Clear Entities` (resets objects and waypoints to `START`).
- **Object Browser with Thumbnails:** Renders visual thumbnails alongside each entity entry (`[TGT]`, `[ENM]`, `[PWR]`, `[PRP]`) so creators see what they are placing. Filters out internal/unsupported entries (`JUMP-PNT.BIN`, `CUBE.BIN`, bosses handled separately).
- **Placement Controls:** **Left-click** on map to place; **Right-click** on map to remove nearest entity.

### Tab 4: `Mission`
- **Route Generator:** `Generate Mission` button to populate theme-matched targets, close guards, corridor patrols, powerups, props, `START`, `NAV`, and `DUN`.
  - The generator orders targets by increasing horizontal distance from the final `START` position. It links the three sectors with two editable, theme-matched tunnels. The route runs from `START` through target 1, tunnel 1, targets 2–3, tunnel 2, `NAV`, targets 4–5, and `DUN`. Manual routes retain their chosen order.
  - Consecutive generated waypoints are at most 10 tiles apart. The HUD uses 16 distance units per tile.
  - The player faces the first target from three tiles away on Desert (about six seconds at starting speed) and 4–8 tiles away on other themes. The generator samples the terrain along each candidate approach to favor a clear, level view.
  - Five targets share three sectors. Each target has two ground defenders and two flanking aircraft. Two more aircraft patrol each of the two later approaches, for 24 enemies total. If a theme only provides one enemy type, it fills both roles.
  - The generator levels target pads after placing scenery and saves object and waypoint heights from the finished terrain.
- **Marker Placement:** `Spawn` (sets camera position as `START`), `+ Nav` (checkpoint), `Add DUN` / `Cancel DUN` (unique mission endpoint kept at the end of the route), and `+ Tunnel` / `Cancel` (2-step placement: Entrance -> Exit).
- **Placed Objects List:** Lists placed entities; clicking an entry promotes it to a mission target (`[T]`).
- **Mission Route List:** Ordered waypoint list (`[START]`, `[TARGET #id]`, `[TUN-IN]`, `[TUN-OUT]`, `[NAV]`, `[DUN]`, `[BOSS]`); clicking an entry removes it.

### Tab 5: `Tunnel` (Tunnel & Cave Editor Mode)
- **Activation:**
  - Automatically entered when the user manually places a matching **Tunnel Exit** (`TUNNEL OUT`).
  - Not automatically entered after procedural generation; accessible anytime a complete tunnel exists via the `Tunnel` tab or the **bottom-right Terrain / Tunnel Mode toggle**.
- **Transparent Terrain & Picking:** Terrain renders semi-transparently (still non-wrapping). Raycasts ignore the terrain and pick exclusively against tunnel nodes, segments, cave walls/floors, and subterranean entities.
- **Anchor-Based Editing & Controls:**
  - Repeating baseline tunnel element matched to the active theme links `TUNNEL IN` to `TUNNEL OUT` immediately.
  - **`pinned` nodes** (endpoints, cave portals, and user-dropped nodes) stay fixed; **`interpolated` nodes** recompute by adding/removing discrete segments to match distance (never stretching meshes).
  - Grid-snapped dragging (1 tunnel element per step) in both XZ and vertical Y.
- **Theme Guardrails:** Clamps slope, turn angles, and cross-sections to theme limits. Applies coherent **texture groups** from reference levels so faces never mix incompatible textures.
- **Cave Editing (when supported by theme):** Placing a cave auto-connects to the nearest tunnel path by distance. Creators can edit cave walls/floor (using theme texture groups) and place subterranean entities inside chamber bounds.
- **Exit Guardrail (Mandatory):** Switching back to Terrain Mode is **blocked** unless:
  1. Every tunnel chain continuously links `TUNNEL IN` to `TUNNEL OUT` with no detached/open segments.
  2. Every cave has `walls_closed == true` and all portals are snapped cleanly.
  - On failure, highlight open gaps/walls and display a clear status message.

### Tab 6: `Episode`
- **Mode Switch:** `New Episode` vs. `Add to Existing`.
- **When `New Episode` is selected:**
  - Editable `Episode Title`
  - Editable `Mod Filename (.pod)`
  - Editable **`Briefing`** and **`Transmission`** storyline text fields
  - Actions: `Save to mods/` and `Export...`
- **When `Add to Existing` is selected:**
  - List of existing `.pod` episodes in `mods/` with `Refresh`
  - Shows locked target slot (`LEVEL1-<slot>.LVL`)
  - **`Briefing` and `Transmission` inputs are locked/disabled** (read-only) so appending a level cannot alter or fragment an existing episode's narrative.
  - Per-level tactical descriptions are derived automatically from placed targets, enemies, and bosses.
  - Action: `Save Level 1-<slot> to Episode`
- **Editing a Loaded Slot:** When an existing custom level is loaded, show `Save Changes (LEVEL1-<slot>)` to overwrite that slot safely.

### Tab 7: `Load`
- **Episode List:** Scans `mods/` via `.VOX` manifests with `Refresh`, showing episode title and level count.
- **Level List:** Shows all levels in the selected episode (`<ep>-<sec>: <level_name>`).
- **Action:** `Load Selected Level` loads the level via VFS overlay, sets `loaded_mod_index` / `loaded_slot`, and restores custom textures, objects, waypoints, and tunnel portals.

---

## 4. Custom Texture Flow Specification

### 4.1 Core Rules
- **No base-pool pollution:** Custom textures may reuse base filenames (e.g., `ICE01.RAW`). Content hashing over `raw_bytes + palette_bytes` keeps cache entries isolated.
- **No per-level cache directories:** Custom and base textures share the same `textures-cache/schema_v<N>/<preset>/` pool.
- **Native export hygiene:** Only custom/modified textures are packed into `ART/` inside the exported `.pod`.

### 4.2 End-to-End Flow
1. **Import & Quantize (`editor_tex_flow`):** Load `.PNG`/`.BMP`, scale to `64x64` RGBA32, quantize against the active `.ACT` palette (`quantize_rgb`), and assign a slot name (`CUSTxx.RAW`, mapped to `ART\L<slot>C<xx>.RAW` when `slot > 1`).
2. **Stage in Active Episode / VFS:** Append to `custom_tex[]` and `terrain->textures` / `terrain->texture_names` so VFS resolves custom assets ahead of `CDROM.POD` / `STARTUP.POD`.
3. **Cache Lookup & Generation (`docs/texture-caching.md`):** Request `(virtual_path, active_preset, raw_bytes, palette_bytes)` from the shared cache.
   - **Hit:** Reuse existing BC7 `.dds` + PBR maps (`_normal`, `_height`, `_roughness`) and refresh thumbnails/GPU handles.
   - **Miss:** Generate upscaled/PBR maps, encode BC7 `.dds`, atomically write (`tmp` + rename) to `textures-cache/schema_v<N>/<preset>/`, and upload.
4. **Live Re-Import:** Modified bytes change `source_hash` automatically—no manual cache flush needed.
5. **Export & Portability:** `editor_pod_io` bundles only `custom_tex[]` under `ART/`. Receiving players populate their own local shared cache on first miss.

---

## 5. UX & Interaction Specification

### 5.1 Camera Controls & Orientation Lock
- **No free-look rotation:** Free mouse-drag camera rotation is replaced by deterministic **quarter-turn steps** (90° increments).
- **Terrain navigation:** Use the **arrow keys** to move across the bounded (non-wrapping) terrain relative to the current camera orientation.
- **Perspective-locked texture thumbnails:** Rotating the camera by a quarter turn rotates the texture palette thumbnails in sync with the camera yaw so previews match placement orientation.

### 5.2 Startup Defaults
- Brush radius defaults to **`1`** (1 tile) and brush strength defaults to **`1`** on editor startup.

### 5.3 Bottom-Right Terrain / Tunnel Mode Toggle
- **Conditional visibility:** When in **Terrain Mode** **and** at least one **complete tunnel** (linked entrance and exit) exists, show a **Terrain / Tunnel Mode** toggle button in the **bottom-right corner** of the viewport.
- **Behavior:** Clicking switches directly between Terrain Mode and Tunnel Editor Mode (enforcing the closure guardrail when returning to Terrain Mode).

### 5.4 Narrative Locking
- `Briefing` and `Transmission` are editable only for `New Episode`; both are disabled/locked when `Add to Existing` is active.

---

## 6. Episode Structure (Native Format)
```text
custom.pod
├── ART/                   # Optional: custom/quantized 64x64 .RAW overrides only
├── DATA/
│   ├── CUSTOM.VOX
│   ├── EP1INTRO.TXT       # Episode briefing/transmission (New Episode only)
│   ├── EP1END.TXT
│   ├── BRIEF1-<slot>.TXT
│   ├── LEVEL1-<slot>.DEF
│   ├── LEVEL1-<slot>.NAV
│   └── L<slot>T<n>.TNL / .PUP / .DEF
└── LEVELS/
    ├── LEVEL1-<slot>.LVL
    ├── LEVEL1-<slot>.RAW
    ├── LEVEL1-<slot>.CLR
    ├── LEVEL1-<slot>.TEX
    ├── LEVEL1-<slot>.TDF
    └── L<slot>T<n>.LVL

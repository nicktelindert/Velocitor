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

### VFS Path & Case Normalization
- **Canonical internal form:** Internally, normalize all virtual asset paths to forward slashes (`/`) and uppercase DOS 8.3 filenames before VFS lookups, deduplication, or hashing.
- **Archive export mapping:** Translate canonical internal paths to the expected `.POD` directory layout (`ART\`, `DATA\`, `LEVELS\`) during export in `editor_pod_io`.
- **Custom art slot mapping & collisions:** Map working-set names (`CUSTxx.RAW`) to `ART\L<slot>C<xx>.RAW` when `slot > 1`. When saving in `Add to Existing` mode, verify that generated slot-prefixed names do not collide with existing entries in the target `.pod` archive.

---

## 2. Target Module Layout (Refactoring `editor.c`)
The current `editor.c` proof-of-concept mixes UI, input, procedural generation, VFS/POD serialization, and texture import/previews inside a single `TvEditor` monolith. Refactor into focused modules aligned with clean-code boundaries:

| Module | Responsibility | Notes on Current `editor.c` Extraction |
| :--- | :--- | :--- |
| `editor_core` | Single source of truth for state, mode switching, undo/redo snapshots, `loaded_mod_index`/`loaded_slot` ownership, dirty-flags, playtest data handoff, and action queue (`TV_EDITOR_*`) | Replace raw `TerrainSnapshot` array handling with clean snapshot helpers |
| `editor_input` | SDL3 event translation, quarter-turn camera controls, bounded raycasting, brush strokes | Decouple `nk_window_is_any_hovered` / input gating from sculpting math |
| `editor_terrain` | Theme presets, `periodic_fbm` generator, auto-tiling, plateau flattening, terrain guardrails | Isolate `assign_theme_textures`, `stamp_themed_structures`, and theme classification |
| `editor_entities` | Object placement/removal, mission route generation, waypoint/DUN/tunnel linking | Keep `TvMission` & `TvObjects` mutations behind explicit helpers |
| `editor_tunnels` | Tunnel anchor/segment graph (`pinned` vs `interpolated`), cave state, closure validation | Isolate `.TDF`/`.TNL` generation and exit-guardrail checks |
| `editor_pod_io` | `.POD` v1 writer, `.VOX`/`.LVL`/`.DEF`/`.NAV`/`.TDF` serialization, slot append/overwrite, atomic staging writes | Isolate `write_episode_pod`, `build_empty_tunnel_files`, `find_def_objects_offset` |
| `editor_tex_flow` | `.PNG`/`.BMP` import, palette quantization, custom texture naming, cache requests | Replace ad-hoc `rebuild_tex_previews` & `TV_EDITOR_REBUILD_ATLAS` coupling |
| `editor_ui` | Nuklear panels (`Terrain`, `Texture`, `Entity`, `Mission`, `Episode`, `Load`, `Tunnel`) | Read-only view over editor state + emitted actions |

### State Ownership, Dirty-Flags & Playtest Data Contract
- **Read-only UI boundary:** `editor_ui` reads a read-only view of editor state and emits `TV_EDITOR_*` actions. Mutations to `TvMission`, `TvObjects`, terrain buffers, or tunnel graphs are executed strictly through `editor_core` and domain helpers.
- **Domain dirty-flags:** Track unsaved/rebuild state independently via `terrain_dirty`, `entities_dirty`, `tunnels_dirty`, `textures_dirty`, and `episode_meta_dirty` to avoid unnecessary atlas rebuilds or full saves.
- **Snapshot & mod ownership (`editor_core`):** `editor_core` owns the undo/redo snapshot helpers, `loaded_mod_index`, and `loaded_slot`, and resets or transfers them explicitly when switching between `New Episode`, `Add to Existing`, and `Load`.
- **Playtest data handoff:** When entering **Playtest**, `editor_core` provides the active session data snapshot so runtime playtest mutations do not pollute the editor undo/redo stack. Returning to the editor restores the active sub-mode (`Terrain` or `Tunnel`); existing playtest cleanup handles temporary runtime entities and projectiles.

---

## 3. Editor Tabs & Detailed Functional Specification

The editor uses a Nuklear immediate-mode panel over SDL3 (`TvNkSdl3`), active exclusively in Editor mode, plus persistent bottom/header actions (`Undo (Ctrl+Z)`, `Redo (Ctrl+Y)`, `Playtest`, `Exit Editor`, and the live tile/height/status readout).

### Limits, Validation & Atomic Saves
- **Waypoint & target limit:** Maximum **25 waypoints** per mission route. Because mission targets are registered as waypoints, this caps targets simultaneously. When at 25 waypoints, reject new additions with a clear status message (do not silently drop or truncate existing entries).
- **Tunnel size limit:** No separate hard cap on tunnel count or length beyond the natural bounds of the 256×256 terrain grid.
- **Atomic `.POD` & manifest writes:** Write updated `.pod` archives and manifests via temporary staging files and atomic rename where supported. On any write or serialization failure, leave the previous valid `.pod` intact and surface an error status.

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
- **Options:** `Auto-target (Targets only)` checkbox (automatically registers newly placed targets as mission waypoints, subject to the 25-waypoint limit).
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
- **Mission Route List:** Ordered waypoint list (`[START]`, `[TARGET #id]`, `[TUN-IN]`, `[TUN-OUT]`, `[NAV]`, `[DUN]`, `[BOSS]`); clicking an entry removes it. Maximum 25 entries.

### Tab 5: `Tunnel` (Tunnel & Cave Editor Mode)
- **Activation:**
  - Automatically entered when the user manually places a matching **Tunnel Exit** (`TUNNEL OUT`).
  - Not automatically entered after procedural generation; accessible anytime a complete tunnel exists via the `Tunnel` tab or the **bottom-right Terrain / Tunnel Mode toggle**.
- **Top-Down View & Picking:** Uses a top-down viewport with semi-transparent, non-wrapping terrain. Raycasts ignore the terrain and pick exclusively against tunnel elements/segments, pinned/interpolated nodes, cave chambers, obstacles, and subterranean entities.
- **Anchor-Based Editing & Controls:**
  - Repeating baseline tunnel element matched to the active theme links `TUNNEL IN` to `TUNNEL OUT` immediately.
  - **`pinned` nodes** (endpoints, cave portals, and user-dropped nodes) stay fixed; **`interpolated` nodes** recompute by adding/removing discrete segments to match distance (never stretching meshes).
  - Grid-snapped dragging (1 tunnel element per step) in both XZ and vertical Y.
- **Theme-Matched Texture Groups (Whole-Element Application):**
  - Instead of painting individual faces manually, the `Tunnel` tab exposes **theme-valid texture groups** curated from reference levels. Each group bundles a matching set of textures for the **entire tunnel element** (floor, walls, and ceiling) so incompatible textures are never mixed.
  - **Top-down painting:** Selecting a texture group lets creators apply it directly in the top-down view:
    - **Left-click** on a tunnel element (or drag across segments) to assign the active texture group to those elements.
    - **Apply to Entire Tunnel** button to restyle all segments in the active tunnel chain at once.
    - Group previews reflect the active theme and filter out groups belonging to other planet themes.
- **Tunnel Obstacles:**
  - The `Tunnel` tab includes a theme-filtered **Obstacle Palette** (e.g., pillars, gates, barriers, or rock/strut formations supported by the active theme's `.TNL`/`.LVL` geometry).
  - **Left-click** inside a tunnel segment or cave chamber in top-down view to place an obstacle snapped to that segment's bounds and orientation; **Right-click** removes the nearest obstacle.
  - Obstacles remain confined to the inner cross-section of their host segment/chamber and move or remove cleanly if the underlying segment is reshaped or deleted.
- **Free Enemy Placement in Tunnels:**
  - Creators can place theme-matched enemies **freely anywhere inside tunnel segments and cave chambers** using the top-down view (not locked to waypoints or chamber centers).
  - Placement clamps the entity's XZ position inside the segment/chamber wall bounds and defaults Y to a navigable clearance height inside that element (adjustable with vertical drag where needed).
  - **Right-click** removes the nearest subterranean enemy or obstacle.
- **Theme Guardrails:** Clamps slope, turn angles, and cross-sections to theme limits.
- **Cave Editing (when supported by theme):** Placing a cave auto-connects to the nearest tunnel path by distance. Creators can apply theme texture groups to cave walls/floor and place obstacles or subterranean enemies inside chamber bounds.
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
```

---
## 7. Testing Strategy (Per-Module Split)
Replace the single monolithic editor test with focused test suites aligned with the module layout in Section 2 so regressions map directly to the responsible module:

| Test Suite | Target Module | Primary Verification Focus |
| :--- | :--- | :--- |
| `editor_core_test` | `editor_core` | Undo/redo snapshots, dirty-flags per domain, mode switching, `loaded_mod_index`/`loaded_slot` lifecycle, playtest snapshot isolation |
| `editor_input_test` | `editor_input` | Quarter-turn camera mapping, non-wrapping `[0..255]` bounds clamping, raycast gating vs. UI hover |
| `editor_terrain_test` | `editor_terrain` | Theme presets, `Alien` structural vs. natural pattern guardrails, brush startup defaults (`1`/`1`), plateau flattening |
| `editor_entities_test` | `editor_entities` | Entity placement/removal, 25-waypoint/target cap enforcement, mission route ordering, `Generate Mission` invariants |
| `editor_tunnels_test` | `editor_tunnels` | `pinned` vs. `interpolated` node recomputation, cave portal snapping, exit-guardrail blocking on open segments/walls |
| `editor_pod_io_test` | `editor_pod_io` | Round-trip `.POD`/`.LVL`/`.DEF`/`.NAV`/`.TDF` serialization, VFS path/case normalization, atomic staging writes & rollback, slot append without overwriting narrative |
| `editor_tex_flow_test` | `editor_tex_flow` | `.PNG`/`.BMP` quantization, `CUSTxx.RAW` -> `ART\L<slot>C<xx>.RAW` mapping, collision checks in `Add to Existing` |
| `editor_ui_test` | `editor_ui` | Read-only view contract, emitted `TV_EDITOR_*` actions, narrative-locking state, conditional bottom-right Tunnel toggle |
| `editor_tunnels_test` | `editor_tunnels` | `pinned` vs. `interpolated` node recomputation, whole-element theme texture-group assignment, tunnel obstacle placement/removal, free enemy placement clamping inside tunnel cave bounds, cave portal snapping, exit-guardrail blocking on open segments/walls |
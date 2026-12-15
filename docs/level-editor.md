# Design Document: Integrated Terrain & Episode Builder (`custom.pod`)
**`custom.pod` is a placeholder name for any `.pod` archive saved in the `mods/` directory.**

---

## 1. Goal & Integration
Add an in-engine **Terrain & Episode Builder** so players and creators can build custom levels and complete episodes using the original game's native file formats (`.VOX`, `.LVL`, `.RAW`, `.CLR`, `.TEX`, `.DEF`, `.NAV`, `.TDF`, and `.TXT`).

* **Main Menu Integration:** Automatically scan the `mods/` directory for `.pod` archives and display a **Custom Episodes** entry directly beneath Episode 3.
* **POD Overlay / Virtual Filesystem (VFS):** Introduce a lightweight unified lookup layer (`active_mod.pod` -> `CDROM.POD` -> `STARTUP.POD`) so every existing loader resolves modified or new files from the mod first and falls back to the original game assets automatically—without per-loader translation code.
* **Native File Compatibility:** Export directly into the original `STARTUP.POD` / `CDROM.POD` directory structure so custom episodes stay compact, easy to share, and free of redistributed original assets.
* **Instant Playtest:** Because the editor lives inside the Velocitor engine, creators can switch between editing and live flight with a single button press, immediately testing terrain, lighting, enemies, waypoints, and tunnels in-engine.

---

## 2. Editor UI & Workflow
While the gameplay menus preserve the authentic `SAVESC.RAW` cockpit presentation, a 3D level editor requires denser tooling (brush sliders, texture thumbnail browsers, entity/waypoint inspectors, briefing text editors, and undo/redo).

* **Dedicated Immediate-Mode Editor UI:** Integrate a lightweight immediate-mode UI (**Nuklear** for pure C99 single-header fit, or **Dear ImGui** via its SDL3 backend) active exclusively inside Editor mode.
* **Planet Theme Presets:** New levels start from a selectable theme preset (e.g., *Arctic*, *Lava*, *Ocean*, *Moon*) that pre-populates the `.ACT` palette, skybox, fog color, and default music track—allowing creators to get an authentic atmosphere immediately and customize from there.
* **Undo / Redo & Live GPU Updates:** Sculpting and texture painting update the GPU terrain buffer (`tv_upload_gpu_terrain`) in real time, backed by a lightweight undo/redo history stack.

---

## 3. Editor Modes

### A. Terrain & Mission Edit Mode
* **Base Canvas:** Start from a flat terrain heightmap (default 256x256 grid) paired with a Planet Theme preset.
* **Sculpting Tools:** Raise, lower, smooth, and flatten terrain vertices using adjustable brush radius and strength.
* **Tunnel Portals:** Place dedicated **Tunnel Entrance** and **Tunnel Exit** markers on the terrain surface.
* **Target & Enemy Placement (`.DEF`):** Place mission targets, ground defenses, and air enemies using existing 3D models and entity definitions from the original game.
* **Boss Placement:** Place an end-of-level boss selected from the original game's boss roster.
* **Mission Waypoints (`.NAV`):** Place and order navigation waypoints on the terrain (linking targets, tunnel portals, and exit beacons) so the radar, route tracker, and level-completion logic work natively.

### B. Texture Mode
* **Grid Overlay:** Switch the viewport into a tile-aligned grid overlay matching the `.CLR` texture map.
* **Texture Palette:** Browse and select from all original `.RAW` textures available via the POD overlay, with live preview thumbnails.
* **Click-to-Paint Controls:**
  * **Left-click** on a grid cell: Apply the currently selected texture.
  * **Right-click** on a grid cell: Clear/reset the texture on that cell back to the default base tile.

### C. Tunnel & Cave Mode
* **Activation Requirement:** Unlocked once both a **Tunnel Entrance** and **Tunnel Exit** have been placed in *Terrain & Mission Edit Mode*.
* **Spline / Control-Point Tunnel Pathing (`.TDF`):** Rather than manually aligning individual tunnel segments from entrance to exit, creators place 3D control points along an underground path and the editor automatically generates smooth, valid, connected `.TDF` segments.
* **Pre-Validated Cave Templates:** Attach tested subterranean cave templates (e.g., *Small Chamber*, *Large Hall*, *Boss Arena*) along or at the end of a tunnel path, guaranteeing safe camera clearance and collision margins.
* **Subterranean Bosses & Targets:** Support placing targets, pickups, and bosses inside underground cave chambers, validated against the chamber bounds.

---

## 4. Episode Structure & Storylines (Native Format)
Follow the original `STARTUP.POD` / `CDROM.POD` naming conventions and plain-text files so episodes, levels, waypoints, tunnels, and briefings link together natively:

```text
custom.pod
├── DATA/
│   ├── CUSTOM.VOX         # Episode manifest (level order, titles, music, intro/outro links)
│   ├── EP1INTRO.TXT       # Episode opening storyline / intro briefing
│   ├── EP1END.TXT         # Episode completion outro text
│   ├── BRIEF1-1.TXT       # Pre-mission briefing for Level 1
│   ├── BRIEF1-2.TXT       # Pre-mission briefing for Level 2
│   └── BRIEF1-3.TXT       # Pre-mission briefing for Level 3
└── LEVELS/
    ├── LEVEL1-1.LVL       # Level 1 master definition (links heightmap, .TEX, .DEF, .NAV, .TDF)
    ├── LEVEL1-1.RAW       # Level 1 heightmap
    ├── LEVEL1-1.CLR       # Level 1 texture index map
    ├── LEVEL1-1.TEX       # Level 1 texture filename list
    ├── LEVEL1-1.DEF       # Level 1 entity, target, tunnel portal, and boss placements
    ├── LEVEL1-1.NAV       # Level 1 mission waypoints & route sequence
    ├── LEVEL1-1.TDF       # Level 1 generated tunnel & cave geometry (optional)
    ├── LEVEL1-2.*         # Level 2 files
    └── LEVEL1-3.*         # Level 3 files
```

---

## 5. Internal Development Milestones
Because a mod loader without creation tooling offers little immediate value to players, all three milestones below target a single cohesive public release (optionally preceded by a small teaser/demo custom episode to showcase the format):

1. **Milestone 1 — POD Overlay & Mod Discovery:** Unified VFS/POD-stack lookup, `mods/` folder scanning, `.VOX` loading for custom episodes, and the **Custom Episodes** menu entry.
2. **Milestone 2 — Surface Editor, UI & Instant Playtest:** Immediate-mode editor UI, Planet Theme presets, terrain sculpting, `.CLR` texture painting, `.DEF`/`.NAV` placement, `.pod` export, and 1-click Playtest.
3. **Milestone 3 — Tunnels, Caves & Episode Bundler:** Control-point `.TDF` tunnel generator, cave templates, subterranean targets/bosses, and the in-editor briefing/episode packager.

```

---

## 5. Internal Development Milestones
Because a mod loader without creation tooling offers little immediate value to players, all three milestones below target a single cohesive public release (optionally preceded by a small teaser/demo custom episode to showcase the format):

1. **Milestone 1 — POD Overlay & Mod Discovery:** Unified VFS/POD-stack lookup, `mods/` folder scanning, `.VOX` loading for custom episodes, and the **Custom Episodes** menu entry.
2. **Milestone 2 — Surface Editor, UI & Instant Playtest:** Immediate-mode editor UI, Planet Theme presets, terrain sculpting, `.CLR` texture painting, `.DEF`/`.NAV` placement, `.pod` export, and 1-click Playtest.
3. **Milestone 3 — Tunnels, Caves & Episode Bundler:** Control-point `.TDF` tunnel generator, cave templates, subterranean targets/bosses, and the in-editor briefing/episode packager.
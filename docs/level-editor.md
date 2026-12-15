# Design Document: Integrated Terrain & Episode Builder (`custom.pod`) 
**custom.pod is a placeholder name for the file that will be saved in the mods directory**

## 1. Goal & Integration
Add an in-engine **Terrain & Episode Builder** so players and creators can build custom levels and complete episodes using the original game's native file formats (`.LVL`, `.RAW`, `.CLR`, `.TEX`, `.DEF`, and `.TXT`).

* **Main Menu Integration:** Automatically detect `custom.pod` (or multiple `.pod` files in a `mods/` directory) and display a **Custom Episodes** entry directly beneath Episode 3.
* **Native File Compatibility:** Export directly into the original `STARTUP.POD` directory and file structure so the existing level and asset loaders can load custom episodes without translation layers.
* **Asset Fallback:** Resolve missing textures, 3D models, or audio from `STARTUP.POD` so `custom.pod` only needs to package modified or newly created files.

---

## 2. Editor Modes

### A. Terrain Edit Mode
* **Base Canvas:** Start from a flat terrain heightmap (default 256×256 grid).
* **Sculpting Tools:** Raise, lower, smooth, and flatten terrain vertices using adjustable brush radius and strength.
* **Tunnel Portals:** Place dedicated **Tunnel Entrance** and **Tunnel Exit** markers on the terrain surface.
* **Target Placement:** Place mission targets and standard enemies using existing 3D models and entity definitions from the original game.
* **Boss Placement:** Place an end-of-level boss selected from the original game's boss roster.

### B. Texture Mode
* **Grid Overlay:** Switch the viewport into a tile-aligned grid overlay matching the `.CLR` texture map.
* **Texture Palette:** Browse and select from all original `.RAW` textures extracted from `STARTUP.POD`.
* **Click-to-Paint Controls:**
  * **Left-click** on a grid cell: Apply the currently selected texture.
  * **Right-click** on a grid cell: Clear/reset the texture on that cell back to the default base tile.

### C. Tunnel & Cave Mode
* **Activation Requirement:** Unlocked once both a **Tunnel Entrance** and **Tunnel Exit** have been placed in *Terrain Edit Mode*.
* **Tunnel Pathing:** Connect the entrance to the exit by placing/shaping tunnel segments underground.
* **Caves & Chambers:** Carve out subterranean cave chambers along the tunnel path using original underground architectural elements.
* **Subterranean Bosses & Targets:** Support placing targets and bosses inside underground cave chambers, validated against chamber clearance/space.

---

## 3. Episode Structure & Storylines (Native Format)

Follow the original `STARTUP.POD` naming conventions and plain-text briefing files so episodes, levels, and story text link together natively:

```text
custom.pod
├── DATA/
│   ├── EP1INTRO.TXT       # Episode opening storyline / intro briefing
│   ├── EP1END.TXT         # Episode completion outro text
│   ├── BRIEF1-1.TXT       # Pre-mission briefing for Level 1
│   ├── BRIEF1-2.TXT       # Pre-mission briefing for Level 2
│   └── BRIEF1-3.TXT       # Pre-mission briefing for Level 3
└── LEVELS/
    ├── LEVEL1-1.LVL       # Level 1 master definition (links heightmap, .TEX, .DEF, next level)
    ├── LEVEL1-1.RAW       # Level 1 heightmap
    ├── LEVEL1-1.CLR       # Level 1 texture index map
    ├── LEVEL1-1.TEX       # Level 1 texture filename list
    ├── LEVEL1-1.DEF       # Level 1 entity, target, tunnel, and boss placements
    ├── LEVEL1-2.*         # Level 2 files
    └── LEVEL1-3.*         # Level 3 files
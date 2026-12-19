# Terminal Velocity `.POD` & Asset Layout Specification

## 1. POD v1 File Format (Container)
The `.POD` archive (*Packed Object Database*) is an uncompressed, little-endian container with no magic bytes or encryption.

### Header (84 bytes / `0x54`)
| Offset | Size | Type | Description |
| :--- | :--- | :--- | :--- |
| `0x00` | 4 bytes | `uint32` | `file_count` — total number of entries in the archive |
| `0x04` | 80 bytes | `char[80]` | `comment` — null-terminated ASCII description |

### Directory Table (`file_count × 40` bytes, starting at `0x54`)
| Offset (within entry) | Size | Type | Description |
| :--- | :--- | :--- | :--- |
| `0x00` | 32 bytes | `char[32]` | `path` — relative path, null-terminated (DOS backslashes `\`, case-insensitive) |
| `0x20` | 4 bytes | `uint32` | `size` — entry size in bytes |
| `0x24` | 4 bytes | `uint32` | `offset` — absolute byte offset from the start of the `.POD` file |

### Parser Validation & Normalization
- Verify `0x54 + (file_count * 40) <= pod_file_size`.
- Verify `offset + size <= pod_file_size` for every entry.
- Normalize internal paths on load to **lowercase** with **forward slashes** (`/`).

---

## 2. Virtual Directory Layout (Game Structure)
Original Terminal Velocity CD-ROM assets are typically organized inside the `.POD` archive as follows:

| Path | Contents | Common Extensions | Role |
| :--- | :--- | :--- | :--- |
| `ART/` | Textures, sprites, HUD, palettes | `.RAW`, `.ACT`, `.BIN` | 256-color palette-based textures (`RAW`) and palettes (`ACT`) |
| `DATA/` | Definitions, configs, text | `.TXT`, `.DAT`, `.DEF` | Level lists, weapon/enemy configs, briefings |
| `LEVELS/` | Level definitions & geometry | `.LVL`, `.CLR`, `.TAG` (varies) | Terrain heightmaps, texture indices, tunnels, objects/targets |
| `MODELS/` | 3D assets (craft, enemies, bosses) | `.BIN` | Low-poly meshes and texture references |
| `MUSIC/` | Background music | `.MOD` (tracker) | Level and menu tracks (release-dependent; sometimes CD audio) |
| `SOUND/` | Sound effects | `.WAV`, `.RAW` | Explosions, lasers, thruster audio, UI cues |
| `VIDEO/` | Cinematics / intro & outro clips | `.TVI` | Terminal Reality video format (often loose on disc or in archive) |

---

## 3. Level Definitions & Dependencies (Level Editor)
A playable Terminal Velocity level ties together three main areas:

1. **Geometry & Heightmap (`LEVELS/*.LVL`):**
   - Defines the terrain grid (elevation values), **per-cell texture indices**, **tunnels/caves**, and placement of **targets, pickups, enemies, and bosses**.
2. **Texture Set & Palette (`ART/`):**
   - Texture indices in the level data map to a fixed set of `RAW` textures and an associated `ACT` palette (including atmosphere/sky and ground shading).
3. **Music & Briefing (`DATA/` + `MUSIC/`):**
   - Episode or level metadata links each stage to a title, briefing text, progression target, and a `.MOD` track.

---

## 4. Custom Episode `.POD` Specification
To load user-created levels/episodes from the built-in level editor as standalone `.POD` files without mutating original CD-ROM assets:

### Minimum Custom `.POD` Structure
- Standard POD v1 header (84 bytes, with a clear episode label in `comment`).
- **Required paths:**
  - `DATA/` — episode manifest (level order, title, author, palette/music references).
  - `LEVELS/` — one or more `.LVL` files.
- **Optional override paths:**
  - `ART/` — custom or replacement textures/palettes only; missing entries fall back to the base `.POD`.
  - `MUSIC/` — custom `.MOD` tracks.
  - `SOUND/` — custom sound effects.

### Mount Order (Virtual File System Layering)
1. Mount the original base `.POD` (read-only).
2. Mount the selected custom episode `.POD` on top.
3. On path lookup, the **custom `.POD`** wins; if absent, fall back to the base `.POD`.

### Architecture & Clean Code Rules
- Keep `.POD` parsing (read, validate, normalize paths) strictly separate from VFS layering and game-specific level loading.
- Never rely on hardcoded absolute paths; use normalized virtual paths (`levels/custom01.lvl`).
- Fail softly on missing custom assets (fallback to base assets or clear log warnings rather than crashing).

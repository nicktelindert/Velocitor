# Texture Caching Architecture & Refactor Specification

## 1. Overview & Goals
Velocitor converts original *Terminal Velocity* palette-based textures (`RAW` + `ACT`) into **BC7-compressed `.dds` files** and generates matching PBR maps (**normal**, **height**, and **roughness**). The engine exposes three texture quality presets in the options menu:

- **`original`** — Original resolution converted to BC7 `.dds` with generated PBR maps.
- **`high`** — Upscaled textures converted to BC7 `.dds` with regenerated matching PBR maps.
- **`ultra`** — Higher-tier upscaled textures converted to BC7 `.dds` with regenerated matching PBR maps.

This document records:
1. Why the previous per-level cache duplicated work.
2. The shared texture-pool architecture.
3. The detailed runtime lookup, generation, and episode-select warm-up flows.
4. The technical rationale and trade-offs behind each design decision.

---

## 2. Previous Implementation & Problem Statement
The old cache generated and stored textures **per level**. Velocitor now ignores those directories.

### Why This Breaks Down
- **Shared biome pools:** *Terminal Velocity* does not author a unique texture set for every individual stage. Instead, textures are grouped into **shared biome/theme pools** (e.g., `Arctic`, `Canyon`, `Desert`, `Alien`) reused across multiple levels.
- **Redundant work & disk bloat:** Caching per level forces the engine to convert, upscale, and generate normal/height/roughness maps for the exact same assets repeatedly, wasting CPU/GPU time, loading time, and disk space.
- **Level editor friction:** The built-in level editor frequently switches, reloads, and creates custom levels that reuse base biome pools. A per-level cache turns routine editing and testing into unnecessary regeneration work.

---

## 3. Detailed Cache Lookup & Generation Flow

This section defines the exact runtime lifecycle for resolving a texture request across the in-memory cache, the shared on-disk BC7/DDS pool, and the conversion/upscaling pipeline.

### Processing profiles

The pool lives in `src/engine/render/texture_pool.cpp`. Schema 1 uses the following prefixes inside the asset key.

| Prefix | Processing | Required files |
| --- | --- | --- |
| `material_` | Terrain tile with edge-aware padding | Albedo, normal, height, roughness |
| `model_` | Opaque model or tunnel surface | Albedo, normal, height, roughness |
| `masked_` | Model or tunnel cutout with transparency | Albedo, normal, height, roughness |
| `sky_` | Periodic sky with palette correction | Albedo only |

The four-file flow below describes materials. A sky uses the same lookup and storage functions with a single mipmapped BC7 image. The loader still applies sky colors and calculates lighting on every load. An empty `STARS.VOX` selects the procedural star field and bypasses the pool.

When PBR generation is disabled or a model is unavailable, the renderer can use the available maps for the current load. Only complete material sets are published. Software rendering with baked fog bypasses the shared terrain pool because the fog table affects the pixels.

### 3.1 Inputs to a Lookup Request
Every caller (level loader, renderer, or level editor) passes a structured request containing:
- **`virtual_path`** — Normalized asset path (lowercase, forward slashes, e.g. `art/ice01.raw`).
- **`preset`** — Active quality preset (`original`, `high`, or `ultra`).
- **`raw_bytes`** — Uncompressed 256-color pixel buffer read from the active VFS layer (base `.POD` or custom episode `.POD` override).
- **`palette_bytes`** — Associated `.ACT` palette buffer paired with the texture.
- **`profile`** — Processing profile from the table above. The pool supplies `CACHE_SCHEMA_VERSION` internally.

> **Important:** Callers do **not** pass a level ID, episode name, or filesystem path. All cache scoping is derived from the virtual identifier, asset bytes, processing profile, preset and schema version.

---

### 3.2 Step-by-Step Resolution Flow

1. **Normalize Asset Identifier**
   - Lowercase `virtual_path`, convert `\` to `/`, strip leading slashes, and replace path separators with a safe flat key character (e.g., `art/ice01.raw` → `art__ice01`).
   - Prefix the flattened name with the profile. Escape literal underscores so that asset names cannot collide with flattened directory separators.
   - Reject empty or malformed paths early with a logged error.

2. **Compute Content Hash**
   - Calculate **FNV-1a 64** with unsigned 64-bit little-endian lengths over the following buffers.
     - `raw_bytes` (length + content)
     - `palette_bytes` (length + content)
   - Use the effective material palette after applying the sky colors. For the sky itself use the original ACT before correction. Explicit lengths distinguish pixel and palette boundaries.
   - Format the hash as fixed-width lowercase hex (16 characters for 64-bit).

3. **Construct Cache Key & Target Paths**
   - Key format: `schema_v<N>/<preset>/<sanitized_asset_key>_<source_hash>`
   - Expected file set for a complete entry (4 files):
     - `<key>.dds` (albedo / base color)
     - `<key>_normal.dds`
     - `<key>_height.dds`
     - `<key>_roughness.dds`
   - Base directory is resolved once at startup via SDL3 (`SDL_GetPrefPath`).

4. **Layer 1: In-Memory Runtime Cache Check**
   - Look up `<key>` in the engine's active GPU/runtime texture map.
   - **Hit:** Return the existing GPU handle immediately (zero disk I/O).
   - The runtime retains up to 128 SDL textures and the last complete terrain array bundle. Terrain arrays require identical ordered layer keys and the same renderer. Other layouts reuse individual BC7 tiles when assembling new arrays.
   - Up to 128 MiB of idle BC7 images remain available in memory. Active batches pin their images until the last requester releases them.
   - **Miss:** Proceed to Step 5.

5. **Layer 2: On-Disk Shared Pool Verification**
   - Ensure the target directory (`textures-cache/schema_v<N>/<preset>/`) exists.
   - Check that **all four** expected `.dds` files exist on disk.
   - For each existing file, run a **lightweight DDS validation check**:
     - File size is at least the minimum DDS + DX10 header size.
     - Magic bytes equal `DDS ` (`0x20534444`).
     - Pixel format indicates BC7 (`DX10` extended header with `DXGI_FORMAT_BC7_UNORM` / `SRGB` as expected by map type).
     - Expected dimensions / mipmap chain count are non-zero and self-consistent.
   - **Complete Valid Hit:** Load all four `.dds` files into memory/GPU, register `<key>` in the in-memory cache, and return the handle.
   - **Partial Miss or Validation Failure:** Log a warning specifying which file was missing or invalid, then proceed to Step 6 to regenerate the **entire** 4-file set (never mix stale and freshly generated PBR maps from different runs).

6. **Generation & Encoding Pipeline (Cache Miss)**
   - **Decode:** Expand 8-bit `raw_bytes` + `palette_bytes` into linear/sRGB RGBA pixels.
   - **Upscale (if `preset` is `high` or `ultra`):** Run the configured upscaling model for the active tier.
   - **Generate PBR Maps:** Produce matching `normal`, `height`, and `roughness` maps from the resolved albedo/height data.
   - **Compress to BC7:** Encode albedo and PBR maps into `.dds` containers with precomputed mipmaps.

7. **Atomic Write & Commit to Shared Pool**
   - Write each output file to a temporary sibling file in the same directory:
     - e.g. `<key>.dds.tmp.<pid_or_seq>`
   - Flush file buffers to disk before closing.
   - Verify the temporary file wrote cleanly (non-zero size, expected byte count).
   - **Atomically rename** each `.tmp` file to its final `.dds` filename. For a replacement, remove the old albedo before changing the siblings and publish the new albedo last. An interrupted material commit therefore leaves an incomplete set.
   - If any step fails, delete leftover `.tmp` files so the cache directory stays clean.

8. **Register & Return**
   - Upload the freshly encoded textures to the GPU (Vulkan).
   - Insert `<key>` into the in-memory runtime cache.
   - Return the texture handle to the caller.

---

### 3.3 Lookup Outcome Matrix

| Scenario | In-Memory | On-Disk Pool | Action Taken | Disk Writes? |
| :--- | :--- | :--- | :--- | :--- |
| **Warm Hit** | Present | Valid | Return existing GPU handle immediately | No |
| **Cold Hit** | Absent | All 4 valid | Load `.dds` set from disk, upload to GPU, cache in memory | No |
| **Clean Miss** | Absent | None present | Decode → (upscale) → PBR → BC7 encode → atomic write → load | Yes (4 files) |
| **Partial Miss** | Absent | 1–3 present | Log warning, regenerate full 4-file set to keep maps in sync | Yes (4 files) |
| **Corrupt Entry** | Absent | Invalid header | Log warning, overwrite via temp + atomic rename | Yes (4 files) |
| **Custom `.POD` Override** | Absent (new hash) | Miss (new hash) | Cached alongside base pool under its own hash; no collision | Yes (4 files) |
| **Write Failure (e.g. read-only / disk full)** | Absent | Miss | Log error, keep generated texture in memory for current session | No |

---

### 3.4 Reference Pseudocode

```text
function resolve_texture(virtual_path, profile, preset, raw_bytes, palette_bytes):
    asset_key   = profile + "_" + normalize_key(virtual_path)
    source_hash = hash64(raw_bytes.len, raw_bytes, palette_bytes.len, palette_bytes)
    cache_key   = "schema_v" + CACHE_SCHEMA_VERSION + "/" + preset + "/" + asset_key + "_" + hex(source_hash)

    // Layer 1: In-memory lookup
    if memory_cache.contains(cache_key):
        return memory_cache.get(cache_key)

    // Layer 2: On-disk lookup
    paths = build_dds_paths(cache_root, cache_key) // albedo, normal, height, roughness
    if all_exist_and_valid_dds(paths):
        handle = load_dds_set_to_gpu(paths)
        if handle.ok:
            memory_cache.insert(cache_key, handle)
            return handle
        log_warn("Failed to upload cached DDS set, regenerating: " + cache_key)

    // Cache miss: generate full set
    rgba   = decode_paletted(raw_bytes, palette_bytes)
    albedo = (preset == "original") ? rgba : upscale(rgba, preset)
    pbr    = (profile == "sky") ? [] : generate_pbr_maps(albedo, preset)
    dds    = encode_bc7_dds_set(albedo, pbr)

    // Best-effort atomic persistence
    if not write_dds_set_atomic(paths, dds):
        log_warn("Disk cache write failed; using in-memory texture only: " + cache_key)

    handle = upload_dds_set_to_gpu(dds)
    memory_cache.insert(cache_key, handle)
    return handle
```

---

### 3.5 Edge Cases & Operational Notes
- **Concurrent Requests / Background Workers:** Guard generation per `cache_key` (single-flight lock) and use unique `.tmp` filenames + atomic rename to avoid duplicate encoding or race conditions on write.
- **Level Editor Live Edits:** When a user edits or swaps a texture in the editor, the new `raw_bytes`/`palette_bytes` produce a different `source_hash` automatically—no manual cache flush is required.
- **Read-Only / Disk-Full Fallback:** A failed disk write must not crash the game; the freshly generated texture is still uploaded to the GPU and used for the active session.
- **Orphaned `.tmp` Files:** Optionally sweep stale `*.tmp.*` files left behind by hard crashes during startup.

---

### 3.6 Episode-Select Background Warm-Up (Pre-Transmission)
Instead of prefetching the entire game blindly from the main menu, start a **scoped, low-priority cache warm-up** as soon as the player selects an **episode** (before the intro/briefing and **transmission** screens, ahead of actual level loading).

The game starts a low-priority worker on entry to difficulty selection. The worker snapshots the episode list, preset and POD overlay. It visits skies, tiles, placed models and tunnels in campaign order and deduplicates by cache key. It pauses between assets during foreground level loading and resumes afterwards. GPU uploads stay on the renderer thread.

- **Scoped queue:** Queue only the unique textures referenced by the selected episode's active VFS layer (including any custom `.POD` overrides), prioritized by the first level's biome pool.
- **Same cache contract:** Warm-up workers run through the exact same `resolve_texture` key format (`schema_v<N>/<preset>/<asset_key>_<source_hash>`), DDS validation, and **write-to-temp + atomic rename** path.
- **Single-flight & preemption:** If the foreground level loader requests a `cache_key` currently being generated by a warm-up worker, it waits on or takes over that single-flight job rather than encoding twice. Any unstarted warm-up jobs yield to foreground requests.
- **Cancellation on back/preset change:** Tag each warm-up queue with a generation/preset token. If the player backs out to the menu or changes the texture quality preset in Options, cancel pending queue items immediately; already-committed atomic `.dds` sets remain valid in the shared pool.
- **Graceful fallback:** If the player clicks through to gameplay before warm-up finishes, loading continues seamlessly via normal on-demand lookup with no error state.

---

## 4. Rationale Behind Technical Decisions

### 4.1 Shared Asset Pool Instead of Per-Level Cache
- **Decision:** Store cached textures in a single global pool organized by quality preset, independent of level identity.
- **Why:** Original *Terminal Velocity* assets are naturally shared across levels within the same biome. Generating each unique texture once directly reduces duplicate processing and disk footprint.
- **Benefit for the level editor:** Custom levels built on existing biomes reuse already-cached textures immediately with minimal regeneration overhead.

### 4.2 BC7-Compressed `.dds` Storage Format
- **Decision:** Persist converted albedo and generated PBR maps as BC7 `.dds` files rather than uncompressed RGBA or PNG.
- **Why:** BC7 provides high visual fidelity for both base color and normal/height/roughness data at a fraction of the VRAM and disk size, and can be uploaded directly to the GPU (Vulkan) without slow CPU decompression or runtime transcoding.
- **Trade-off:** Encoding BC7 on a cache miss takes longer than writing PNG, which makes avoiding duplicate per-level generation (Section 4.1) and warming up on episode selection (Section 3.6) especially valuable.

### 4.3 Source Content Hash Alongside Asset Names
- **Decision:** Include a fast non-cryptographic content hash (e.g., **xxHash64** or **FNV-1a**) computed from the original `RAW` bytes **plus** the associated `ACT` palette bytes in the cache filename.
- **Why not filenames alone?** Base `.POD` filenames are unique, so mirroring them alone would work if only the original CD-ROM assets were ever loaded. However, **custom episode `.POD` files** created by users can override existing filenames (e.g., shipping a different `art/ice01.raw`). Without a content hash, a custom texture would silently collide with and overwrite or poison the shared cache used by other levels.
- **Why include the palette (`.ACT`)?** In *Terminal Velocity*, textures are 256-color paletted. The same `RAW` pixel indices paired with a different palette produce a visually different texture; hashing both ensures accurate cache separation.
- **Performance:** Hashing small retro `RAW` + `ACT` buffers takes microseconds—negligible compared to texture conversion, upscaling, or disk I/O.

### 4.4 Preset Subdirectories (`original` / `high` / `ultra`)
- **Decision:** Separate generated outputs into top-level folders per quality preset.
- **Why:** Players can switch quality levels in the options menu without invalidating previously generated caches. It also makes inspecting disk usage or manually clearing a single tier (e.g., removing `ultra` to save space) straightforward.

### 4.5 Explicit Schema Versioning (`schema_v<N>`)
- **Decision:** Prefix the cache layout with a single `CACHE_SCHEMA_VERSION` directory (e.g., `schema_v1/`).
- **Why:** Whenever the BC7 encoder settings, AI upscaling models, or PBR map generation algorithms change, bumping one constant cleanly isolates new outputs from stale files without fragile per-file metadata parsing.

### 4.6 SDL3 Platform Path Resolution
- **Decision:** Resolve the cache root directory via SDL3 (`SDL_GetPrefPath` or equivalent platform helper) rather than hardcoding OS paths or environment variables.
- **Why:** Keeps cross-platform behavior consistent across Linux and Windows without maintaining custom path-discovery code or risking incorrect `AppData`/XDG handling.

### 4.7 Write-to-Temp + Atomic Rename
- **Decision:** Write newly generated `.dds` files to a temporary filename and atomically rename them into place when complete.
- **Why:** If the game crashes, closes abruptly, or loses power during texture generation, partially written files will not be mistaken for valid cache entries on the next launch. Combined with a lightweight DDS header check on load, this prevents corrupted textures or load-time crashes.

---

## 5. Migration & Legacy Cleanup
- Existing per-level cache directories can be safely ignored once the shared pool is active.
- Optionally add a one-time startup check or maintenance helper that detects and deletes legacy per-level cache folders so users reclaim disk space automatically.

---

## 6. Architecture & Clean Code Constraints
- **Separation of concerns:** Keep these responsibilities in small, focused modules:
  1. Platform path resolution (SDL3 wrapper)
  2. Cache key generation (path normalization + content hashing)
  3. Cache storage, single-flight locking, warm-up queue, & atomic file I/O
  4. Texture conversion, upscaling, and PBR map generation
- **Decoupled callers:** The level loader and level editor must only request textures by virtual path, source data, and active quality preset. They should have no knowledge of cache directory layout, `.dds` naming, or disk persistence.
- **Fail softly:** Any missing, unreadable, or corrupt cache entry triggers a warning log and clean regeneration rather than crashing the engine.

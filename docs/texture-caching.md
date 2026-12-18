# Texture Caching Architecture & Refactor Specification

## 1. Overview & Goals
Velocitor converts original *Terminal Velocity* palette-based textures (`RAW` + `ACT`) into **BC7-compressed `.dds` files** and generates matching PBR maps (**normal**, **height**, and **roughness**). The engine exposes three texture quality presets in the options menu:

- **`original`** — Original resolution converted to BC7 `.dds` with generated PBR maps.
- **`high`** — Upscaled textures converted to BC7 `.dds` with regenerated matching PBR maps.
- **`ultra`** — Higher-tier upscaled textures converted to BC7 `.dds` with regenerated matching PBR maps.

This document records:
1. Why the current per-level cache design is suboptimal.
2. The target shared texture-pool architecture.
3. The detailed runtime lookup, generation, and episode-select warm-up flows.
4. The technical rationale and trade-offs behind each design decision.

---

## 2. Current Implementation (As-Is) & Problem Statement
Currently, the texture cache is generated and stored **per level**.

### Why This Breaks Down
- **Shared biome pools:** *Terminal Velocity* does not author a unique texture set for every individual stage. Instead, textures are grouped into **shared biome/theme pools** (e.g., `Arctic`, `Canyon`, `Desert`, `Alien`) reused across multiple levels.
- **Redundant work & disk bloat:** Caching per level forces the engine to convert, upscale, and generate normal/height/roughness maps for the exact same assets repeatedly, wasting CPU/GPU time, loading time, and disk space.
- **Level editor friction:** The built-in level editor frequently switches, reloads, and creates custom levels that reuse base biome pools. A per-level cache turns routine editing and testing into unnecessary regeneration work.

---

## 3. Detailed Cache Lookup & Generation Flow

This section defines the exact runtime lifecycle for resolving a texture request across the in-memory cache, the shared on-disk BC7/DDS pool, and the conversion/upscaling pipeline.

### 3.1 Inputs to a Lookup Request
Every caller (level loader, renderer, or level editor) passes a structured request containing:
- **`virtual_path`** — Normalized asset path (lowercase, forward slashes, e.g. `art/ice01.raw`).
- **`preset`** — Active quality preset (`original`, `high`, or `ultra`).
- **`raw_bytes`** — Uncompressed 256-color pixel buffer read from the active VFS layer (base `.POD` or custom episode `.POD` override).
- **`palette_bytes`** — Associated `.ACT` palette buffer paired with the texture.
- **`schema_version`** — Current `CACHE_SCHEMA_VERSION` constant.

> **Important:** Callers do **not** pass a level ID, episode name, or filesystem path. All cache scoping is derived from the asset bytes, preset, and schema version.

---

### 3.2 Step-by-Step Resolution Flow

1. **Normalize Asset Identifier**
   - Lowercase `virtual_path`, convert `\` to `/`, strip leading slashes, and replace path separators with a safe flat key character (e.g., `art/ice01.raw` → `art__ice01`).
   - Reject empty or malformed paths early with a logged error.

2. **Compute Content Hash**
   - Calculate a fast 64-bit non-cryptographic hash (e.g., **xxHash64** or **FNV-1a**) over:
     - `raw_bytes` (length + content)
     - `palette_bytes` (length + content)
   - Including explicit lengths prevents accidental boundary collisions between pixel data and palette data.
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
   - **Atomically rename** each `.tmp` file to its final `.dds` filename.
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
function resolve_texture(virtual_path, preset, raw_bytes, palette_bytes):
    asset_key   = normalize_key(virtual_path)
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
    pbr    = generate_pbr_maps(albedo, preset)
    dds    = encode_bc7_dds_set(albedo, pbr)

    // Best-effort atomic persistence
    if not write_dds_set_atomic(paths, dds):
        log_warn("Disk cache write failed; using in-memory texture only: " + cache_key)

    handle = upload_dds_set_to_gpu(dds)
    memory_cache.insert(cache_key, handle)
    return handle

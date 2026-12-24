# Technical Specification: Procedural Texture Synthesis & PBR Pipeline (64×64 → 512×512)

**Project:** Velocitor  
**Status:** Draft / Experimental Replacement for AI Upscaling  
**Target Resolution:** 64×64 (original MS-DOS asset) → 512×512 (8× upscale)  
**Target Output:** Offline/on-demand baked BC7 texture atlases with precomputed mipmaps (`up_` cache prefix) + PBR channels (Albedo, Normal, Roughness, Height)

---

## 1. Objective & Scope

Replace the current AI-based upscaling step in *Velocitor* with a deterministic, procedural texture synthesis and Vulkan shader pipeline.

### Primary Goals
* **Eliminate excessive first-run load times** on lower-end GPUs and Intel iGPUs (reducing generation from ~1 hour down to seconds).
* **Preserve original *Terminal Velocity* visual identity** by treating the 64×64 texture as the canonical source of color intent and structural layout—minimizing AI hallucinations, style drift, and temporal shimmer.
* **Integrate seamlessly with the existing BC7 + PBR architecture** (`orig_` / `up_` cache prefixes, precomputed mipmaps, normal/roughness/height maps).
* **Keep the architecture simple, deterministic, and testable** without requiring runtime AI inference for terrain or structures.

### Non-Goals
* Re-creating high-resolution painterly or img2img interpretations of classic assets.
* Replacing the existing `.TVI` video on-the-fly scaler (out of scope for this document).
* Changing the existing BC7 atlas packing or heightfield raytracing pipeline.

---

## 2. High-Level Architecture

Instead of attempting to stretch a 64×64 pixel grid 8× using spatial interpolation (e.g., Lanczos) or neural inference, the pipeline **decouples macro-intent from micro-detail**:

    [64×64 Original Texture]
             │
             ▼
    [Existing Real-Time Classifier]
       ├─► Branch A: Natural Terrain (Snow, Sand, Rock, Lava, Water, Grass)
       └─► Branch B: Man-Made Structures (Metal, Bases, Panels, Tunnels, Trim)
             │
             ▼
    [Seamless Wrap-Around Decomposition]
       ├─► Base Color / Low-Frequency Tint Anchor
       └─► Structure Line & Seam Mask (Branch B only; high priority)
             │
             ▼
    [Procedural 512×512 Synthesis & PBR Bake (Vulkan Compute / Fragment Pass)]
       ├─► Albedo 512×512 (color anchor + subtle procedural variation)
       ├─► Height 512×512 (domain-specific noise + beveled structural seams)
       ├─► Normal 512×512 (derived from synthesized 512×512 heightfield)
       └─► Roughness 512×512 (material-profile driven + cavity/edge modulation)
             │
             ▼
    [Precomputed Mipmap Chain + BC7 Compression → `up_` Cache Atlas]

---

## 3. Classification & Branching Strategy

*Velocitor* already performs real-time surface classification. The procedural synthesizer hooks directly into these labels to apply fundamentally different rules to **natural terrain** versus **man-made structures**.

### 3.1 Natural Terrain Branch (Snow, Sand, Rock, Lava, Water, etc.)
* **Line detection:** **Disabled / suppressed.** Sharp edge extraction on organic 64×64 noise (e.g., sand grains or snow drifts) produces artificial cracks and grid artifacts.
* **Color anchor:** Smooth, wrap-around upsampled 64×64 base (bilinear/bicubic or gentle Lanczos) used strictly for macro tint and regional transitions.
* **Detail synthesis:** Multi-octave, tileable procedural noise tuned per material profile (e.g., wind ripples for desert sand, fine crystalline sparkle/noise for arctic snow, layered fracture noise for rock, emissive/darkened fissures for lava).
* **PBR response:** Heightfield and roughness contrast carry the perceived sharpness at 512×512 rather than hard albedo edges.

### 3.2 Structure Branch (Buildings, Platforms, Tunnels, Doors, Tech Surfaces)
* **Line detection:** **High priority.** The classifier should strongly prioritize identifying clean horizontal, vertical, and consistent structural lines (panel seams, rivets, window strips, hazard borders, metal plating).
* **Wrap-around extraction:** All neighborhood sampling must use toroidal (modulo 64) wrapping so seams across tile boundaries remain continuous when tiled in world space.
* **Line-to-mask conversion:** Extracted structural lines are converted into a clean **512×512 distance/coverage mask** (using thresholded signed-distance or anti-aliased bevel approximation) so diagonal and straight lines render cleanly without 8× nearest-neighbor stair-stepping.
* **Region isolation:** Flat color regions inside structural boundaries receive controlled micro-detail (brushed metal grain, subtle grime, wear near seams) without blurring or erasing the crisp boundary lines.

---

## 4. Pipeline Stages (512×512 Generation)

### Stage 1: Base Color Decomposition (CPU or Vulkan Compute)
1. Sample the 64×64 source with toroidal wrap-around.
2. Generate a smooth 512×512 low-frequency color map (macro anchor).
3. For the **Structure** branch only:
   * Detect high-contrast gradients and palette-index discontinuities indicative of man-made lines.
   * Weight horizontal/vertical alignment slightly higher to avoid misclassifying random dithering as structural geometry.
   * Output a normalized `line_mask` (0.0 = flat surface, 1.0 = seam/edge) and optional `bevel_dir` hint.

### Stage 2: Procedural Micro-Detail Synthesis (Vulkan Shader)
Run a single Vulkan compute/render pass at 512×512 per texture (or per atlas batch) combining:
* **Base Albedo:** `color_anchor` modulated by low-amplitude material noise (keeps original *Terminal Velocity* hues intact).
* **Height Map:**
  * *Natural:* Domain-specific tileable fBM / ridge / ripple noise.
  * *Structure:* Flat plate plateaus with recessed/beveled grooves driven by `line_mask`, plus subtle surface grain.
* **Normal Map:** Generated via Sobel/Scharr central differences directly from the 512×512 **Height Map**, ensuring alignment between lighting and geometry.
* **Roughness Map:**
  * Driven by the material profile (e.g., low roughness on ice/water/metal edges, high roughness on dry sand/rock).
  * Modulated by height cavity (darker, recessed grooves are slightly rougher or gather subtle ambient occlusion) and specular rim highlights along structural bevels.

### Stage 3: Mipmap Generation & BC7 Atlas Baking
1. Generate full mipmap chain from 512×512 down to 1×1.
   * Apply subtle high-frequency attenuation/filtering in higher mip levels to reduce shimmering/aliasing on distant terrain during heightfield raytracing.
2. Compress to BC7 and store in the existing `up_` cache atlas alongside the original metadata/hash so subsequent runs load instantly.

---

## 5. First Trial: Arctic & Desert Test Sheet

Before integrating this as the full replacement for AI upscaling in the main rendering loop, **Phase 1 must be a dedicated test sheet** covering the **Arctic** and **Desert** levels.

### Why Arctic & Desert First?
* **Arctic** tests subtle low-contrast albedo gradients (snow/ice), high-roughness vs. specular surfaces, and stark contrast between natural snowfields and dark/metallic base structures.
* **Desert** tests warm low-contrast terrain (sand ripples, dunes), rock strata, and man-made desert installations where sharp structural lines meet organic sand.

### Test Sheet Requirements
1. **Selected Tiles:** Representative set from both **Arctic** and **Desert** episodes covering:
   * Pure natural terrain (snow, ice, sand, desert rock)
   * Pure man-made structures (base walls, tunnel panels, metallic trim)
   * Transition/hybrid tiles (e.g., snow/sand bordering rock or metal)
2. **Comparison Columns:**
   * Original 64×64 (nearest/reference)
   * Current AI-upscaled 512×512 (baseline)
   * New Procedural 512×512 + PBR (lit preview, not just flat maps)
3. **Evaluation Criteria:**
   * **Tile Continuity:** No visible seams across a 2×2 tiled preview.
   * **Line Crispness (Structures):** Straight/angled seams remain clean and beveled without stair-stepping or blur.
   * **Organic Cohesion (Terrain):** No artificial grid lines, fake cracks, or overly noisy sand/snow.
   * **Style Fidelity:** Immediately recognizable as *Terminal Velocity* (Arctic/Desert palette preserved).
   * **Generation Time:** Measure wall-clock bake time per episode on both discrete GPU (AMD/NVIDIA) and iGPU (Intel).

---

## 6. Performance & Compatibility Targets

| Metric | Target |
| :--- | :--- |
| **Bake time (full episode)** | ~ < 5 seconds on discrete GPU; ~ < 15 seconds on Intel iGPU |
| **Runtime GPU overhead** | Negligible extra cost (baked once to BC7 `up_` atlas) |
| **Determinism** | Reproducible output for identical input texture + seed |
| **Fallback behavior** | Graceful handling when a texture has low classifier confidence (defaults to gentle micro-grain + low-amplitude normal) |

---

## 7. Open Questions & Risks

1. **Hybrid / Transition Tiles:** Some 64×64 tiles contain both natural ground and man-made structures. A soft per-pixel blend weight between *Natural* and *Structure* masks may be needed to avoid hard edges where sand meets metal.
2. **Thin Diagonal Lines:** 1-pixel diagonal lines at 64×64 remain challenging at 8× magnification. Test whether SDF smoothing or slight stylized thickening yields the cleanest look inside the real renderer.
3. **Flat Test Sheet Bias:** As noted during earlier Lanczos experiments, flat 2D PBR sheets alone can under-represent how well normal/roughness detail reads under dynamic lighting and heightfield raytracing. The Arctic & Desert test sheet should include **a simple lit directional preview** (or small harness render) alongside the raw PBR channels.

---

## 8. Next Steps

1. Tune the existing **Structure Classifier** to add/raise priority for clean structural line detection (and explicitly suppress line detection for natural terrain classes).
2. Implement the prototype **wrap-around base color + line mask extractor**.
3. Author the initial material profiles for **Arctic** (snow, ice, metal/base) and **Desert** (sand, rock, installation panels).
4. Generate and review the **Arctic & Desert lit test sheet** side-by-side against the current AI baseline.
5. Decide based on the test sheet whether to proceed with full AI replacement or retain AI strictly as an optional legacy/high-end mode.

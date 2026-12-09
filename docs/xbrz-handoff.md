# xBRZ upscaling — handoff

State of the xBRZ+RCAS replacement for the ClearReality AI upscaling, and the
remaining work. Written as the handoff for the follow-up session.

## What is done and verified

- **The CPU xBRZ+RCAS chain** replaces the ClearReality AI:
  [`src/photex/render/xbrz_enhance.cpp`](../src/photex/render/xbrz_enhance.cpp)
  (xBRZ 4x + the AMD FSR1 RCAS sharpening, a faithful FsrRcasH port, mild
  0.5 stops, the noise detection enabled, the wrapped edges).
- **The xBRZ reference** (GPL-3.0, Zenju 1.9) is vendored in
  [`src/photex/render/xbrz/`](../src/photex/render/xbrz) with License.txt.
- **The original HUD is restored**:
  [`src/TV/ui/hud.c`](../src/TV/ui/hud.c) draws the original STATBAR status
  bar (full window width, top of the screen), the original gauges (the
  dithered palette ramps), the radar with the navtarg model marker and the
  outlined blips, and the original paintBossBar boss gauge at the bottom of
  the view. The radar content is drawn first and the status bar goes over
  it, so only the dial interior shows through the transparent hole.
- **The nav marker back-face culling**: the model faces are single-sided;
  the mirrored backs no longer draw over the front (the 3D arrow is
  restored).
- **F5/F6** in the flight loop: the upscale factor cycle 1 (original) → 2 →
  4 → 6, with the level reload and the status notices.
- **The AI system is removed**: the ClearReality runtime checks, the
  consent dialog, the inference subprocess, the RGB cache, the progress
  callbacks and the `TV_AI_RUNTIME`/`TV_AI_MODELS` environment overrides
  are gone from [`src/photex/render/texture.c`](../src/photex/render/texture.c)
  and [`src/photex/render/texture.h`](../src/photex/render/texture.h).
  `tv_texture_start` takes no arguments; `tv_texture_enhance` delegates to
  the xBRZ path unconditionally; `tv_texture_scale` accepts 1 (original)
  through 6. The `textures-ai.cfg` preference read, `tv_texture_select`,
  `tv_texture_disable_enhanced` and the terrain/fog/pair code are kept.
  The AI test programs (`texture_ai_fixture`, `texture_ai_probe`,
  `texture_ai_profile`), the AI preference startup tests and
  `tools/install_ai.cmake` are removed; [`tests/texture_test.c`](../tests/texture_test.c)
  covers the xBRZ path, the factor cycle, terrain detail and fog.
- **The project is GPL-3.0** now: `LICENSE` is GPL-3.0,
  [`THIRD_PARTY_NOTICES.md`](../THIRD_PARTY_NOTICES.md) attributes the
  vendored xBRZ and drops the removed Upscayl/ClearReality components, and
  the release workflow no longer bundles the AI runtime. The GPL-3 switch
  landed before any distribution of the xBRZ build.
- **The GPU passes existed but were opt-in and NOT the default** (they are
  removed now, see the third session results below): the edge-directed
  upscale pass (`upscale.frag`, a GLSL port of the ScaleFX-style research
  pass in `tools/scalefx_preview.c`) and the RCAS pass (`rcas.frag`, an
  exact port of the verified CPU kernel) lost visible quality against the
  CPU xBRZ reference on artwork (rough, noisy edges), so the CPU xBRZ chain
  remained the default for every texture. Making a GPU path match requires
  a faithful xBRZ GLSL port, not the ScaleFX-style approximation.
- **The texture setting is the default upscale factor now**: the options
  menu item is "TEXTURES: 1X/2X/4X/6X" (the default scaling), persisted in
  `textures.cfg` as `x1/x2/x4/x6` (the legacy `original` and
  `ai-clearreality` values keep working as 1x and 4x). F5 steps the factor
  down and F6 up during flight (1 = original); the change applies in place
  without a level reload.
- The build is green: 108/108 tests pass (with the Vulkan tests enabled).

## The build

```
cmake -S . -B build
cmake --build build -j4
ctest --test-dir build
```

## Follow-up session results

- **The terrain atlas is factor-independent**: `tv_texture_terrain` clamps
  the tile factor at the 4x design size, so the atlas geometry and the
  procedural detail stay valid at every global factor and the F5/F6
  handler no longer rebuilds the atlas.
- **The HUD status bar follows F5/F6**: `tv_hud_reenhance` rebuilds the
  bar from the stored raw indices at the current factor (the surface
  matches the enhanced buffer at 2x/4x/6x; 1x falls back to the original
  resolution).
- **The cloud deck follows F5/F6**: `tv_effects_reenhance` rebuilds the
  enhanced deck from the stored blurred density map.
- **The ship-selection preview converts with the menu palette**: the
  preview model loads after `front.movie_palette` arrives (it previously
  converted against a zeroed palette and rendered wrong).
- **The procedural grass field is generated once** (`grass_cache`): the
  deterministic 12000-blade field is shared by every vegetation tile
  instead of being regenerated per tile per atlas build.
- **User feedback for the waits**: the F5/F6 handler presents the status
  notice before the synchronous re-enhancement, and a level load presents
  a LOADING LEVEL frame before the blocking work.
- **Profiling**: `TV_PROFILE=1` prints timestamps for the level-load
  phases, the factor switch and the shutdown teardown. Measured at 6x:
  the level load is ~14 s (terrain atlas ~6.2 s, explosion frames
  ~4.8 s, object models ~1.8 s, pickups ~1.2 s), the factor switch is
  0.8 s at 2x / 2.7 s at 4x / 5.8 s at 6x (25 pairs, dominated by the
  large frontend artwork), and the shutdown teardown is ~80 ms.
- 108/108 tests pass after these changes.

## Fourth session results

- **The dithering is analysed, not documented anywhere**: the new
  `tools/dither_analyze.c` measures the alternation rate, the 2x2
  checkerboard phases, the 4x4 two-colour blocks and the differ-map
  autocorrelation. Verdict across every texture family (artic, lava,
  desert, alien; 64x64 and 256x256-native): 49-89% of the neighbour pairs
  alternate between near palette-ramp colours, but ordered patterns are
  absent (0.5-2.8% checkerboards, no phase preference, autocorrelation ~0
  at every lag). The dither is aperiodic error-diffusion noise from the
  24-bit-to-256-colour quantization; there is no pattern to invert.
- **The shipping chain gains a denoise pre-pass**: the 50% edge-preserving
  3x3 smooth runs on the small source before the scaler
  (`tv_texture_dedither` mode 3, threshold RGB-48), followed by the RCAS
  sharpening at 0.25 stops after the upscale (the FSR1 order). RCAS before
  the scaler was tested and rejected: the upscale smears the sharpening
  and the edges come out softer. Both knobs stay settable
  (`tv_texture_dedither`, `tv_texture_rcas_sharpness`,
  `tv_texture_rcas_before`); the comparisons live in
  `tools/dedither_compare.c` and `tools/rcas_compare.c`.
- 108/108 tests pass with the new default.

## Third session results

- **The GPU passes are removed** (the decision above was executed):
  `upscale.frag`, `rcas.frag`, `tv_gpu_texture_enhance` and the
  `TV_GPU_UPSCALE` branch are gone, together with the `enhance_probe`
  diagnostic tool. The CPU xBRZ chain is the only texture path.
- **The texture setting moved to `textures.cfg`**: a legacy
  `textures-ai.cfg` is renamed on the next start, and any leftovers from
  the removed ClearReality AI pipeline (the `ai-clearreality-v2-*.bin`
  cache binaries, the `ai-clearreality` runtime directory, `ai-consent.cfg`,
  `ai-inference.log`, `ai-work-*` work directories) are deleted
  automatically at startup (`tv_texture_init`).
- **The original menu font is the shipping font again**: the Anton TTF
  replacement (`font_ttf.c`, the FreeType dependency and the bundled font)
  is removed; the frontend, briefing and notice text all use the game's own
  `STARTUP\FONT.BIN` glyphs, smoothed with the Catmull-Rom 4x resample.
  Visual comparison showed the original glyphs match the DOS front end
  much more closely than the modern typeface.
- **The white nav arrow is fixed**: the nav marker vertices carried a
  vertex colour of 255 per channel (an unnormalized float colour). The
  GPU renderer multiplies without clamping, so every lit texel saturated
  to white; the software renderer clamped first. The colour is 1/1/1/1
  now and the arrow shows its textured shading on every backend.
- The Blender explosion frames bypass the scaler by design
  (`load_png_frames` uploads the PNGs directly), so the high-quality
  renderings are never re-upscaled; only the classic 64x64 POD frames
  go through the enhanced pipeline.

## Remaining work

1. **A per-level terrain tile cache on disk** would remove the largest
   level-load cost: the 256px tiles are factor-independent and stable per
   level, so about 13 MB per level can be cached and reloaded instead of
   re-running the xBRZ + procedural pipeline at every load (key: level
   name, texture content, a cache version).
2. **Dynamische terrain-tilegrootte** (the full 3-solution): 64*factor
   tiles including the procedural detail resampling and the edge joins in
   `tv_texture_terrain`, `tv_texture_terrain_detail` and
   `terrain_atlas_enhanced`.

## The order recommendation

The CPU xBRZ chain is the shipping path and the quality reference. The GPU
passes are gone; only revisit them if a faithful xBRZ GLSL port is built
and the CPU cost ever becomes a problem.

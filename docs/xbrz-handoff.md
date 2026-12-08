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
- **The GPU passes exist but are opt-in and NOT the default**: the
  edge-directed upscale pass
  ([`assets/shaders/upscale.frag`](../assets/shaders/upscale.frag), a GLSL
  port of the ScaleFX-style research pass in `tools/scalefx_preview.c`) and
  the RCAS pass ([`assets/shaders/rcas.frag`](../assets/shaders/rcas.frag),
  an exact port of the verified CPU kernel) run via
  [`tv_gpu_texture_enhance`](../src/photex/render/gpu_scene.c), but only
  when `TV_GPU_UPSCALE=1` is set. Visual comparison showed the
  ScaleFX-style pass is clearly worse than the CPU xBRZ reference on
  artwork (rough, noisy edges), so the CPU xBRZ chain remains the default
  for every texture. Making the GPU path match requires a faithful xBRZ
  GLSL port, not the ScaleFX-style approximation.
- **The texture setting is the default upscale factor now**: the options
  menu item is "TEXTURES: 1X/2X/4X/6X" (the default scaling), persisted in
  `textures-ai.cfg` as `x1/x2/x4/x6` (the legacy `original` and
  `ai-clearreality` values keep working as 1x and 4x). F5 steps the factor
  down and F6 up during flight (1 = original); the change is per-session
  and a level reload is only triggered when the GPU re-run cannot refresh
  the pairs (`tv_texture_reload_needed`).
- The build is green: 108/108 tests pass (with the Vulkan tests enabled).

## The build

```
cmake -S . -B build
cmake --build build -j4
ctest --test-dir build
```

## Remaining work

1. **A faithful xBRZ GLSL port** if the GPU path is ever to become the
   default: the current `upscale.frag` is the ScaleFX-style approximation
   and loses visible quality against the CPU xBRZ. Port the xBRZ blend
   rules from [`src/photex/render/xbrz/xbrz.cpp`](../src/photex/render/xbrz/xbrz.cpp)
   (or drop the GPU passes and delete `upscale.frag`, `rcas.frag` and
   `tv_gpu_texture_enhance` if the CPU route is fast enough).

## The order recommendation

The CPU xBRZ chain is the shipping path and the quality reference. Only
pursue the GPU port if the CPU cost ever becomes a problem; otherwise
remove the experimental GPU passes.

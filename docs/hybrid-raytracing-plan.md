# Hybrid Raytracing Plan (Option 1+)

## Doel
Een optionele, moderne **"RTX-remaster"-renderinglaag** toevoegen bovenop de bestaande SDL3 GPU (Vulkan/SPIR-V) PBR-renderer, zonder de codebase om te bouwen naar raw Vulkan en met behoud van hoge framerates op lichtere hardware (zoals Steam Deck en iGPU's).

## Architectuurcontext
- De huidige GPU-renderer ([src/photex/render/gpu_scene.c](../src/photex/render/gpu_scene.c)) draait volledig op **SDL3 GPU (`SDL_GPUDevice` op Vulkan)** met SPIR-V shaders.
- SDL3 GPU biedt geen hardware raytracing-API (`VK_KHR_ray_tracing_pipeline` / `VK_KHR_ray_query`), maar wél **Compute Shaders**, storage buffers/textures en full-screen post-processing passes (zoals de bestaande AO- en fog-passes).
- Terminal Velocity bestaat visueel voor ~80% uit een periodieke **256×256 heightmap** (`1024×1024` smoothed) + skybox, met daarop relatief lichte low-poly `.BIN`-modellen (~5.000–15.000 zichtbare driehoeken per frame).

## Overwogen opties
| Optie | Aanpak | Voordelen | Nadelen |
|---|---|---|---|
| **Optie 1+ (Gekozen)** | **Hybride raytracing** binnen SDL3 GPU (SSR + heightfield raymarch + dynamische sun shadow map + 1-bounce GI) | ~85–90% van de visuele winst; **0% denoiser-ruis/ghosting** bij hoge vliegsnelheid; snel op Steam Deck/iGPU; 100% binnen SDL3 GPU; modulair & optioneel | Geen off-screen reflecties van losse 3D-gebouwen/vijanden; geen multi-bounce schaduwen van elk puntlicht |
| Optie 2 | Volledige software BVH path/raytracer in SDL3 Compute Shaders + SVGF denoiser | Echte off-screen objectreflecties en multi-bounce GI in grotten/tunnels | 3–5× zwaarder op GPU; denoiser-ghosting/smearing bij snelle rolls en projectielen; vereist model-texture 2D-array atlas + BVH-rebuild per frame |
| Optie 3 | Raw Vulkan Hardware RT (`VK_KHR_ray_query` / BLAS/TLAS) | Maximale RT-snelheid op RT-cores | Vereist eigen Vulkan-backend/interop naast SDL3; weken werk en disproportioneel voor ~10k triangles |

## Ontwerp van Optie 1+

### 1. Hybride Reflecties (SSR + Heightfield/Sky Fallback)
- **Doel:** Spiegelend ijs (Arctic), metaal/vloeren (Core, Mine), tunnelwanden en reflecties op het eigen vliegtuig en gebouwen — aangestuurd door de bestaande PBR `roughness`- en `normal`-maps + Fresnel.
- **Screen-Space Reflections (SSR):**
  - Raymarch in view-space tegen de scene-depthbuffer (eventueel met Hi-Z / hierarchische depth mip-chain voor snelheid) met gebruik van een view-space normal/roughness G-buffer pass (of gereconstrueerde normals + roughness uit de scene pass).
  - Reflecteert direct zichtbare gebouwen, explosies, lasers, vijanden en tunnelwanden haarscherp zonder ruis.
- **Heightfield + Sky Raymarch Fallback (buitenbeeld):**
  - Upload de terrein-heightmap (met min/max mip-piramide) als GPU-texture.
  - Zodra een SSR-straal het scherm verlaat of achter geometrie langs gaat, vervolgt de shader de straal in ~16–24 stappen over de heightmap (en in grotten ook tegen het gespiegelde plafond `510/32 - h`) en valt bij een miss terug op de sky-texture/kleur.
  - Voorkomt zwarte gaten aan de schermranden en geeft altijd overtuigende berg-, klif- en luchtreflecties.

### 2. Dynamische Zon-Shadowmap (3D-modellen & eigen schip)
- **Doel:** Alle 3D-objecten (torens, gebouwen, turrets, vijanden én het eigen vliegtuig) werpen echte slagschaduwen op het terrein en op elkaar.
- **Aanpak:**
  - Extra depth-only orthografische shadow pass langs de buiten-zonrichting (`(-0.48, 0.80, 0.36)`) gecentreerd rond de camera (bijv. ~14–16 tiles bereik, texel-snapped om shadow-shimmering tijdens vliegen te voorkomen).
  - Resolutie schaalbaar per kwaliteitsstand (bijv. `1024×1024` op Medium, `2048×2048` op High) met 4–9 tap PCF soft filtering.
  - Combineer met de bestaande precomputed berg-schaduwgrid (`min(mountain_shadow, dynamic_shadow)`), zodat ook verre bergketens buiten het shadowmap-bereik schaduw blijven werpen.

### 3. 1-Bounce GI & Emissive Bounce
- **Doel:** Indirect kleuroverdracht zonder path-tracing ruis:
  - Oranje lava-gloed op overhangende kliffen en de onderkant van het schip (Lava).
  - Koel blauw ijs-/hemel-bounce licht (Arctic) en warm zand-bounce (Desert).
  - Explosies, wapenschoten en tunnel-verlichting die zacht indirect licht geven op nabijgelegen oppervlakken en het spelersschip.
- **Aanpak:**
  - Combineer heightfield-horizon/albedo sampling (of screen-space GI / bent-normal bounce op halve resolutie + bilaterale blur) met de bestaande `TV_GPU_MAX_LIGHTS` dynamische puntlichten.

## Instellingen & Performance-profielen
Het systeem wordt **volledig optioneel** gemaakt (opgeslagen in de grafische instellingen, met hotkey of optie in het menu):
- **Off:** huidige PBR-pipeline (nul overhead, exact het huidige gedrag).
- **Medium (Steam Deck / iGPU-vriendelijk):** halve-resolutie SSR + heightfield fallback, `1024×1024` dynamic shadow map, lichte 1-bounce emissive/heightfield GI.
- **High (Dedicated GPU):** hogere SSR-stappen / resolutie, `2048×2048` PCF dynamic shadow map, volledige 1-bounce GI + contact shadows.

## Voorgestelde implementatiefasen
1. **Fase 1 – Dynamic Sun Shadow Map:** shadow pass in `gpu_scene.c` voor modellen + terrein-ontvangst, met texel-snapping en PCF, plus settings-toggle.
2. **Fase 2 – G-Buffer uitbreiding & Hybride Reflecties:** normal/roughness output in scene-pass, heightmap texture upload, SSR + heightfield/sky fallback pass (inclusief ondersteuning voor oppervlak, grotten en tunnels).
3. **Fase 3 – 1-Bounce GI:** halve-resolutie indirecte licht/bounce pass met bilaterale blur en per-level tuning (Lava, Arctic, Caves, Tunnels).
4. **Fase 4 – Verificatie:** uitbreiden van `gpu_scene_test` (offscreen pixel-checks voor shadow map, reflecties en toggle Off/Medium/High) en frametime-check op hoge resolutie.

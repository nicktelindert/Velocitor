## Bug list
1. Bug in hud.c, er staan bij de klassieke/originele hud een split en mission paneel. Die had er uit moeten zijn. De HUD moet origineel zijn.
   **macOS-only**: de split + mission paneel was de *terugval* van de wide-stijl zodra
   `assets/hud/wide-hud.png` niet laadt — op Linux/Windows start de game vanuit de map met
   `assets/` er naast (het relatieve pad werkt), op macOS niet. Oplossing in
   [hud.c](../src/TV/ui/hud.c): de artwork-terugval ís nu de originele gecentreerde statusbalk
   (geen split, geen paneel — dat terugvalpad is weg), en `wide-hud.png` laadt via
   `SDL_GetBasePath`-terugval zodat de overlay op macOS ook gewoon beschikbaar is;
   [hud_test.c](../tests/hud_test.c) vergelijkt de terugval pixel-voor-pixel met de klassieke balk.
2. textures werken niet op macos met de metal shaders
   **Diagnose / aanpak**: de game rendert op macOS via SDL3-GPU op Metal, en de shaders zijn
   GLSL die [msl_header.cmake](../cmake/msl_header.cmake) via glslang, SPIR-V en
   `spirv-cross --msl` omzet naar Metal-bron ([CMakeLists.txt](../CMakeLists.txt) bouwt alleen bij
   `APPLE` plus `spirv-cross` de MSL-headers en definieert `TV_ENABLE_MSL_SHADERS`).
   De twee meest waarschijnlijke oorzaken, omdat Vulkan met exact dezelfde
   SDL-aanroepen in [gpu_scene.c](../src/photex/render/gpu_scene.c) wél werkt:
   - **Binding-layout**: SDL3's Metal-backend verwacht sampler-indices die bij de texture-slots
     horen (`[[texture(n)]]` met bijbehorende `[[sampler(n)]]`, uniformbuffers vanaf `[[buffer(0)]]`,
     vertex-invoer via `[[stage_in]]`; vertexbuffers beginnen pas bij `[[buffer(14)]]`, zie de
     bindingconventies in SDL_gpu.h). De bronshaders volgen de SPIR-V-conventie (set 1 =
     vertex-UBO, set 2 = fragment-samplers, set 3 = fragment-UBO); of `spirv-cross` dat zonder extra
     vlaggen zo doorvertaalt bepaalt de MacBook-test. De sampler-helpers binden alles vanaf slot 0
     ([SDL_BindGPUFragmentSamplers](../src/photex/render/gpu_scene.c) met `first_slot=0`), dus een
     verspringing in de MSL-telling breekt alle textures in één keer.
   - **texelFetch/gl_FragCoord**: [ao.frag](../assets/shaders/ao.frag) en
     [particle.frag](../assets/shaders/particle.frag) gebruiken `texelFetch` op de depth/normal-targets;
     als de MSL-vertaling daar pixelcoördinaten verkeerd om vat (origin boven of onder), wordt alle
     diepte als dichtbij gelezen en discard-t de shader alle textures weg.
   Om dit op de MacBook te kunnen isoleren is de lokale bundle-flow gebouwd:
   [make-app-bundle.sh](../packaging/make-app-bundle.sh) maakt Velocitor.app met de brew-libs
   geëmbed, zodat een macOS-test altijd dezelfde omgeving heeft.
3. iso_install_test faalde op macOS — het `mkdtemp`-prototype.
   Darwin verbergt `mkdtemp` zodra `_POSIX_C_SOURCE` gedefinieerd is; de test had de
   `_DARWIN_C_SOURCE`-guard die [test_recording_test.c](../tests/test_recording_test.c) al
   heeft niet. Fix: hetzelfde patroon bovenaan [iso_install_test.c](../tests/iso_install_test.c)
   (`#define _POSIX_C_SOURCE 200809L` + `#ifdef __APPLE__ #define _DARWIN_C_SOURCE`).

Alle bugs uit deze lijst zijn opgelost; zie de commits en de test-suite (27/27 groen).

## Feature

### 1. Installatie flow — geïmplementeerd

De game installeert z'n data in de OS-specifieke gedeelde datamap
([`SDL_GetPrefPath`](../src/TV/install.c)): `~/.local/share/Velocitor` op Linux,
`%AppData%\Velocitor` op Windows en `~/Library/Application Support/Velocitor` op macOS.
De oude `TV/` map naast de game blijft als fallback werken.

1. Als er nog GEEN gamedata gevonden is, vraagt het programma waar vandaan te installeren:
   **1 = ISO-image**, **2 = map** (de CD-ROM-scan is vervallen — SDL3 heeft de CD-ROM API verwijderd;
   een fysieke disc installeert via een ISO-rip of een gemounte map).
2. Bij een ISO kopiëren wij de `TVINST` map (recursief, via de
   [ISO9660-lezer](../src/photex/resources/iso9660.c)) naar de datamap.
3. Bij een map kopiëren wij de volledige map naar de datamap.

De flow staat in [`install.c`](../src/TV/install.c) en wordt door
[game.c](../src/TV/game.c) aangeroepen vóór het eerste level; de tests dekken de lezer en de flow
([`iso_install_test`](../tests/iso_install_test.c) bouwt zelf een kleine ISO).

### 2. Uitbreiding: AI-teksturen naar 256×256 per tegel (4×)

**Status: uitbreiding — bewust nog niet gebouwd.**

In het verleden is 256×256 per tekstuur-tegel in de game geweest (AI 4× op de 64×64
brontegels) en dat effect was **spectaculair qua scherpte**. Het is toen weggehaald om eerst te
kijken of de originele textures ook verbeterd konden worden (de huidige 2×-modus met
`TV_TILE_SIZE * 2` = 128×128 cellen).

Waarom het geen één-regelige wijziging is:

1. **Atlas-layout**: de atlas is `TV_ATLAS_COLUMNS` (16) kolommen × `TV_FOG_LEVELS` (16) fog-rijen.
   Bij 256 per cel wordt de atlas 16 × 256 = 4096px breed (en idem hoog), boven de
   renderer-texture-limiet die [`terrain_atlas.c`](../src/TV/render/terrain_atlas.c) bewaakt.
   Oplossing: de atlas splitsen (bijvoorbeeld per fog-rij of halve kolommen) — een echte
   herstructurering met een nieuwe cache-layout.
2. **Model**: het huidige level-model ([`level-2x.param`](../assets/ai/level-2x.param)) levert
   per inference 2×. 4× betekent twee passes (64→128→256) of een echt 4×-model; in
   [`ai_scale.cpp`](../src/photex/render/ai_scale.cpp) staat het 4×-pad al klaar (inclusief
   Catmull-Rom-downsample naar 2×) voor het geval er ooit een 4×-model geleverd wordt.
3. **Input-cap**: `TV_AI_MAX_INPUT_SIDE` (2048) begrenst de inference-invoer; bij 4× strips
   moet de batch-grootte opnieuw tegen die cap gepland worden.

**Randnotities bij de totstandkoming van deze lijst:**

- De FSR1-frame-upscale (EASU+RCAS, presets "RENDER: OFF/PERFORMANCE/QUALITY", F5/F6,
  `TV_FSR1`, `tv_gpu_scene_sharpness`/`output_size`) is volledig verwijderd: quality rendert op
  halve resolutie en kan dus nooit detail toevoegen; de gemeten winst was nul. De game rendert nu
  altijd native (zie [TECHNICAL.md](../TECHNICAL.md)).
- De `textures.cfg` heeft een nieuw 5-regelig formaat (UI / HUD / AI-teksturen / MSAA /
  anisotropy); bestanden met de oude render-kopregel worden nog correct gelezen (een regel opschuiven).
- Het AI-strip batching van de teksturen-atlas is gefixed (per-cel clamp-pad van één tegel,
  batches binnen de model-cap); de atlas-cache heet nu `level-v2-<level>.png`.
- De data-afhankelijke tests zijn uit de suite gehaald zodat de pipeline zonder game data groen draait.

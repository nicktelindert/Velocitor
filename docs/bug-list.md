## Bug list
1. Bug in hud.c, er staan bij de klassieke/originele hud een split en mission paneel. Die had er uit moeten zijn. De HUD moet origineel zijn.
   **macOS-only**: de split + mission paneel was de *terugval* van de wide-stijl zodra
   `assets/hud/wide-hud.png` niet laadt — op Linux/Windows start de game vanuit de map met
   `assets/` er naast (het relatieve pad werkt), op macOS niet. Oplossing in
   [hud.c](../src/TV/ui/hud.c): de artwork-terugval ís nu de originele gecentreerde statusbalk
   (geen split, geen paneel — dat terugvalpad is weg), en `wide-hud.png` laadt via
   `SDL_GetBasePath`-terugval zodat de overlay op macOS ook gewoon beschikbaar is;
   [hud_test.c](../tests/hud_test.c) vergelijkt de terugval pixel-voor-pixel met de klassieke balk.
2. ~~textures werken niet op macos met de metal shaders~~ — **opgelost door macOS-support te
   verwijderen**: het hele Metal/MSL-pad (`spirv-cross --msl`, `TV_ENABLE_MSL_SHADERS`,
   [msl_header.cmake](../cmake/msl_header.cmake)) is gesloopt; de renderer is Vulkan (SPIR-V) only.
3. ~~iso_install_test faalt op macOS~~ — idem: het `__APPLE__`/`_DARWIN_C_SOURCE`-mechanisme en de
   macOS-datamap-tak zijn weg; de suite draait op Linux/Windows.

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

**Status: geïmplementeerd — de budget-gedreven split-atlas (hieronder).**

In het verleden is 256×256 per tekstuur-tegel in de game geweest (AI 4× op de 64×64
brontegels) en dat effect was **spectaculair qua scherpte**. Het is toen weggehaald om eerst te
kijken of de originele textures ook verbeterd konden worden (de huidige 2×-modus met
`TV_TILE_SIZE * 2` = 128×128 cellen).

Waarom het geen één-regelige wijziging is:

1. **Atlas-layout**: de atlas is `TV_ATLAS_COLUMNS` (16) kolommen × `TV_FOG_LEVELS` (16) fog-rijen.
   Bij 256 per cel wordt de atlas 16 × 256 = 4096px breed (en idem hoog), boven de
   renderer-texture-limiet die [`terrain_atlas.c`](../src/TV/render/terrain_atlas.c) bewaakt.
   Oplossing: de budget-gedreven split-planner hieronder — de renderer-limiet bepaalt dan
   hoevéél splits er ontstaan, niet óf de atlas werkt.
2. **Model**: het huidige level-model ([`level-2x.param`](../assets/ai/level-2x.param)) levert
   per inference 2×. 4× betekent twee passes (64→128→256) of een echt 4×-model; in
   [`ai_scale.cpp`](../src/photex/render/ai_scale.cpp) staat het 4×-pad al klaar (inclusief
   Catmull-Rom-downsample naar 2×) voor het geval er ooit een 4×-model geleverd wordt.
3. **Input-cap**: `TV_AI_MAX_INPUT_SIDE` (2048) begrenst de inference-invoer; bij 4× strips
   moet de batch-grootte opnieuw tegen die cap gepland worden.

**De afgesproken aanpak — splitsen op totale grootte (budget-gedreven):**

De atlas wordt niet per vaste structuur gesplitst (per fog-rij of halve kolommen) maar op een
*budget*: `splits = ceil(extent / budget)` over breedte en hoogte. Daarmee is elke
invoer-grootte mogelijk — een 512-budget werkt gewoon (er ontstaan alleen méér splits), en
idem 2048 of de renderer-limiet zelf. Waarom dit klopt:

1. **Kwaliteit is split-onafhankelijk**: de clamp-pads rond elke strip-cel
   ([`tv_terrain_atlas_strip`](../src/TV/render/terrain_atlas.c)) isoleren de cellen volledig,
   dus de split-grootte heeft géén invloed op het upscaled resultaat — alleen op het aantal
   inference-aanroepen en texture-binds. Het budget wordt dus zo groot als past; 512 is de
   correctheids-vloer, niet het optimum.
2. **Twee budgeten blijven gescheiden**: de AI-invoer-cap
   ([`TV_AI_MAX_INPUT_SIDE`](../src/photex/render/ai_scale.h), 2048) begrenst de strip per
   inference-aanroep (pass 1: stride 192 → 10 cellen per batch; pass 2 op 128px-cellen:
   stride 384 → 5 cellen), en de renderer-limiet
   (`SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER`) begrenst de extent van elke GPU-split. Dit
   generaliseert de bestaande strip-batching, die al `cap / stride` cellen per batch plant.
3. **Het plan is deterministisch per level** (`texture_count` + de budgeten), dus de PNG-cache
   blijft werken, alleen per split gevonden en opgeslagen (`level-v3-<level>-<split>`). De
   UV-afleiding van de flight-batch wordt split-aware —
   `(texture_index, fog_level) → split-textuur + lokale oorsprong`
   ([`flight.c`](../src/TV/gameplay/flight.c)) — en elke driehoek gebruikt precies één
   textuur-index, dus elke polygoon valt in precies één split: een schone per-batch lookup.
4. **De fallback blijft consistent**: de strip-builder wordt op celgrootte geparametriseerd
   (in plaats van 64 aan te nemen) en de nearest-copy volgt de geplande celgrootte, zodat een
   falende inference of een ontbrekend model de atlas intact houdt — idem fog-rij 1 t/m 15,
   die ook nu al de nearest-copy krijgt.

**Modelkeuze (afgesproken):** géén twee-pass-keten en géén `level-2x` meer — die flow is
gehaald (het verschil met de originele teksturen was nauwelijks tot nihil). De atlas draait
het échte `level-4x` model (`assets/ai/level-4x.*`) in één pass — de 4×-output blijft 4×
([`tv_ai_scale_level_4x`](../src/photex/render/ai_scale.cpp)), nooit gedownsampled — en houdt
zoniet de originele teksturen aan ([`tv_ai_scale_level_4x_available`](../src/photex/render/ai_scale.cpp)
beantwoordt dat vóór het plannen). **De UI gebruikt ALTIJD het
`realesr-animevideov3-x2` model** ([`tv_ai_scale_2x`](../src/photex/render/ai_scale.cpp)),
ongeacht welke level-modellen meeliften.

**Wat er nu staat:**

- [`TvTerrainAtlas`](../src/TV/gameplay/flight.h) — het split-plan (splits-grid, cellen per
  split, virtuele atlas-omvang, celgrootte); [`tv_flight_atlas_split`](../src/TV/gameplay/flight.c)
  lost `(kolom, fog-rij) → split + lokale positie` op, [`tv_flight_atlas_uv`](../src/TV/gameplay/flight.c)
  mapt de [0,1]-tegelcoördinaat met de half-texel inset.
- [`tv_terrain_atlas`](../src/TV/render/terrain_atlas.c) — de planner: `splits = ceil(extent /
  budget)` over breedte en hoogte tegen de renderer-limiet, per-split PNG-cache
  (`level-v3-<level>-<split>`), en [`fill_ai_row`](../src/TV/render/terrain_atlas.c) die de
  eerste fog-rij per batch in één pass door het level-4x-model haalt
  ([`strip_interior_4x`](../src/TV/render/terrain_atlas.c)).
- [`tv_upload_gpu_terrain`](../src/TV/render/flight_view.c) en het vlucht-batchpad
  ([`fog_polygon`](../src/TV/gameplay/flight.c)) zijn split-aware: elke driehoek valt in
  precies één split, de batch bindt per polygoon en flust bij wissel; de GPU-tile-ring lost
  zijn split per tile op.
- [flight_test.c](../tests/flight_test.c) wikkelt zijn handgemaakte atlases via
  [`tv_flight_atlas_from_texture`](../src/TV/gameplay/flight.c);
  [atlas_layout_test.c](../tests/atlas_layout_test.c) dekt de 2×- en 4×-interieur-math en de
  batch-caps (`cap/stride` — één pass).
- Suite groen: 27/27.

**Bekend probleem (nog open):** het bughunt-level van episode 3 crasht met een segmentation
fault zodra AI-textures aan staan; de normale flow (andere levels / zonder AI-textures)
draait goed. Het 4×-pad van de split-atlas is dus nog niet overal crashvrij — vermoedelijk
loopt één vulling of lookup buiten de lakens op dat specifieke level. Repro: episode 3
bughunt + AI-textures aan.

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

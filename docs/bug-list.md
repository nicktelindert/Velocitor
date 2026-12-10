## Openstaand — overdracht voor volgende sessie

### A. UI-upscaling: ESRGAN AI-scaler via Vulkan (gebouwd en aangesloten; cache + afwerking volgt)

De sharp-bilinear UI-pass is gebouwd, aangesloten en getest, en daarna
**verworpen** (zie de vierde vervolgsessie, punt 28): het zichtbare
verschil met de gewone renderer-schaal is verwaarloosbaar, de 4x-Catmull-Rom
variant blies de dithering-ruis op tot grove spikkels, en de pass heeft een
per-frame target-readback nodig (SDL's GPU-renderer stelt 2D-geschreven
target-content niet bloot aan handmatig gesubmitte command buffers) die bij
laag vliegen glitches gaf. De UI tekent nu weer direct op vensterresolutie.

**Het besluit:** de UI-bitmaps (frontend-artwork 320x200, HUD-balk 320x64,
notices) krijgen een echte AI-upscale **bij het laden** (eenmalig, niet per
frame), met een ESRGAN-variant die geschikt is voor dit type getekende UI
(de Riven-ESRGAN-richting), gedraaid via Vulkan, met een model dat we
**mee mogen leveren** (de licentie moet dat expliciet toestaan; zo nodig het
model converteren). Twee varianten zijn overwogen; **gekozen is variant 1**:

1. **2x AI-scaler, directe weergave op vensterresolutie.** De keuze:
   bij 4x vult het model ~94% van de output-pixels aan (15 van de 16 zijn
   nieuw) en bij 2x 75% — het hallucinatierisico (verzonnen detail,
   veranderde bitmap-letters) is bij 2x klein en **handmatig verifieerbaar**
   (side-by-side per element), en de inferentie-kost is ~4x lager.
2. **4x AI-scaler en de UI-pass volledig verwijderen** — verworpen: meer
   hallucinatierisico, moeilijker te verifiëren, en de 4x-output wordt toch
   nog door de renderer naar het venster geschaald.

**Gebouwd in de vijfde sessie:** ncnn 20261020 via FetchContent (statisch,
Vulkan + CPU), het officiële MIT-model `realesr-animevideov3-x2` (1,2 MB)
in `assets/ai/`, en de laadtijd-module
[`ai_scale.cpp`](../src/photex/render/ai_scale.cpp)
(`tv_ai_scale_2x`, Vulkan-device 0 met de CPU als fallback,
`TV_AI_SCALE=0` als nooduitgang). Aangesloten op de frontend-artwork
(`frontend_assets.c`), de HUD-balk (`hud.c`) en de notices (`notice.c`),
met de originele bitmaps als fallback. De probe
(`tools/ai_scale_probe.c`) schrijft de vergelijking naar
`build/ai-scale-*-original.png` / `-ai.png` — het resultaat: glad, de
dithering weg, de vormen exact behouden. De alpha reist apart mee: het
model ziet alleen RGB, het transparantiemask (het HUD-dial-interieur, de
notice-transparantie) schaalt met de Catmull-Rom-kernel in `tv_ai_scale_2x`
— de dial blijft transparant (geverifieerd met de probe op
`ART\STATBAR.RAW`). 106/106 tests groen (de pixel-exacte UI-tests draaien
met `TV_AI_SCALE=0`).

**Tussenstap (UI-pass-test, afgerond):** de sharp-bilinear-pass is nog een
   keer aangesloten als A/B-schakelaar achter de AI-schaal (`TV_UI_PASS=1`:
   HUD + notices in een 2x-GPU-target op venster-aspect, de AI-bitmaps 1:1,
   presentatie met sharp-bilinear). Uitkomst: **de pass verliest van de
   directe weergave** — de vectorcontent (HUD-letters, radar-blips) tekent
   op 2x in het target in plaats van op native vensterresolutie (zichtbaar
   zachter), en bij fractionele vensterschalen degeneert sharp-bilinear tot
   gewone bilineair, zodat de AI-bitmaps niets winnen boven de enkele
   lineaire herschaling die de renderer al doet. De pass is daarom
   **volledig verwijderd** (ook `tv_gpu_ui_smooth_4x`, de dode
   Catmull-Rom-code, en `ui_sharp.frag` uit de shader-lijst); de AI-2x-art
   wordt direct op vensterresolutie geschaald. 106/106 tests groen.

**UI- en HUD-opties (gebouwd, ontkoppeld):** twee aparte opties in het
   optiemenu, allebei persist in `textures.cfg` (regel 2 en 3). De
   standaardwaarden: RENDER quality, UI ORIGINAL (4:3) en HUD WIDE:
   - **"UI: ORIGINAL/STRETCH"** — de frontend-presentatie. ORIGINAL
     letterboxt élk frontend-scherm in de gecentreerde 4:3-regio (zwarte
     balken): de menu's (`original_menu` vult de regio exact), de
     episode/difficulty-menu's (binnen de monitor-opening, die de
     tekstgrootte zelf regelt), de briefing/tactical/debrief/pilot-schermen
     (de BRIEF/VEL2-artwork op 4:3 in plaats van de 16:9-stretch; de
     pixel-tekstlaag composeert op 640x400 en landt op de regio) en de
     notices. STRETCH is de vorige weergave (de per-scherm vulling). De
     regio-offset reist door de 320-space-oorsprong (`x0`), dus er is geen
     render-viewport aan te pas gekomen.
   - **"HUD: CLASSIC/WIDE"** — de vlucht-HUD-stijl, onafhankelijk van de
     UI-optie. CLASSIC: de originele STATBAR gecentreerd in de 4:3-regio.
     WIDE: de remastered HUD-artwork (`assets/hud/wide-hud.png`, 2688x1512,
     transparant frame) over de volle vensterbreedte — dezelfde info als
     classic, met de readouts op de LED-displays, de schild/throttle-ramps
     in de groeven en de radar-inhoud (de blips, de pijl) op de ingebakken
     dial; de layout-constanten zijn de artwork-coördinaten in
     `wide_draw`. Zonder de artwork valt WIDE terug op de gesplitste
     STATBAR (de gauges links, de radar rechts met de gegenereerde
     atlas-ring uit `tools/hud_atlas.c` → `assets/hud/atlas.png`).
   De HUD/notices krijgen de modi via `tv_hud_set_wide`/
   `tv_notice_set_ui_stretch` (de structs zijn opaak); de menu's lezen
   `f->ui_mode`/`f->hud_mode` direct. De check-binary heeft een
   `--window BxH`-vlag om UI-layouts op elke resolutie te testen.

**Nog af te maken:**
- **Schijf-cache** voor de AI-outputs in de preference-directory (de
   CPU-fallback-machines laden anders ~10 s extra bij de eerste start; de
   oude texture-cache-aanpak uit `docs/xbrz-handoff.md` is het voorbeeld).
- **De workflow's ncnn-build**: de drie jobs bouwen ncnn mee via
  FetchContent; de build-paralleliteit is begrensd op 2 (de ncnn
  CPU-kernels zijn multi-GB-compilatie-eenheden — een OOM-kill op een
  32 GB-machine bij volle paralleliteit). Controleer de build-tijd in CI en
  overweeg de ncnn-ISA-varianten te beperken.
- **macOS**: de CPU-inferentie is de fallback (geen MoltenVK nodig);
  overweeg MoltenVK (Apache-2.0, mee te leveren) als de CPU-laadtijd te
  lang wordt.
- **De Riven-ESRGAN-variant**: de architectuur is model-onafhankelijk; een
  Riven-model (OpenModelDB, licentie checken) kan via `pnnx` geconverteerd
  en naast het huidige model gelegd worden.

### B. Overig openstaand

- De `SDL_Delay(1)` onderaan de **frontend-lus** staat er nog (bewust gelaten:
  alleen de vluchtlus hoefde het plafond niet te hebben).
- De resterende dithering-ruis in de donkere hoeken van de menu-artwork is
  met de handmatige denoise-drempel (RGB-48) niet volledig weg — de
  AI-scaler neemt dit punt over.

## Opgelost in de vierde vervolgsessie

20. **CMakeLists.txt bijgewerkt.** `cloud.vert`, `cloud.frag` en
    `ui_sharp.frag` zijn geregistreerd in de shader-lijst;
    `find_package(Vulkan)`/`Vulkan::Vulkan` zijn verwijderd (de game spreekt
    de loader alleen via SDL aan); `-lm` is conditioneel (`TV_LIBM`, leeg op
    Windows); `_POSIX_C_SOURCE` is Linux-only; en op Apple genereert
    `spirv-cross` per shader een `*_msl.h` C-string header
    (`cmake/msl_header.cmake`) met `TV_ENABLE_MSL_SHADERS` op `tvgpu`.
21. **GPU-terrein front-to-back + 1x overlay.** De GPU-terreintegels worden
    in Chebyshev-ringen van 0 tot `range` rond de camera ingediend
    (front-to-back voor Early-Z op 8x MSAA) in plaats van in de
    achter-naar-voren painter-volgorde van de tegellijst; de
    tunnel-mouth-overlay (`draw_surface_tunnel_mouths`) roept bij
    `view.gpu != NULL` één keer per frame aan met het volledige
    range-venster in plaats van 441x in de tegellus.
22. **`terrain_near_plane_clear`-fallback verwijderd (met nuance).** De
    fallback viel bij grondnabije duikvluchten terug op de CPU-pad en maakte
    daarmee het terrein onzichtbaar voor het dieptebuffer — modellen waren
    dan niet meer geoccludeerd ("in de modellen kijken" bij laag vliegen).
    De GPU-path blijft nu altijd aan (smooth terrein) en `terrain.vert`
    discardt de sub-near fragmenten; de synthetische graze-views in
    `--check-terrain-buffer` (bijv. view 4 met clearance 0.03, of een heuvel
    op alien.lvl) renderen per ontwerp anders dan de CPU-referentie en
    worden met `terrain_near_plane_grazed` gedetecteerd en overgeslagen.
23. **`SDL_Delay(1)` uit de GPU-vluchtlus.** De onvoorwaardelijke delay
    onderaan de vluchtlus is weg (het ~600 fps-plafond); de frontend-lus
    houdt zijn delay.
24. **Metal + portabiliteit.** De GPU-driver-check accepteert op `__APPLE__`
    ook `"metal"`; `app_create_renderer` gebruikt
    `SDL_CreateRendererWithProperties` met
    `SDL_PROP_RENDERER_CREATE_GPU_SHADERS_MSL_BOOLEAN` op macOS en
    `..._SPIRV_BOOLEAN` elders, en forceert de Vulkan-driver-hint niet meer
    op Apple; de resterende `strcasecmp`-gebruikers (`game.c`, `terrain.c`,
    `route.c`, `test_pilot.c`, `test_recording.c`, `texture.c`) gebruiken
    `SDL_strcasecmp`/`SDL_strncasecmp`; de `STARTUP.POD`/`TVI/`-padafleiding
    accepteert `'/'` en `'\\'` (`game.c`, `tunnel_flight.c`);
    `texture.c` gebruikt de SDL3-pad-API's (`SDL_CreateDirectory`,
    `SDL_EnumerateDirectory`, `SDL_RemovePath`, `SDL_RenamePath`,
    `SDL_GetPathInfo`, `SDL_IOFromFile`) in plaats van
    `mkdir`/`opendir`/`mkstemp`/`unlink`/`rename`/`access`;
    `test_recording.c` compileert op MinGW achter `#ifndef _WIN32` met een
    nette stub.
25. **xBRZ volledig verwijderd.** De bibliotheek (`xbrz/`, `xbrz_enhance.cpp`),
    het stored-source pair-systeem, de factor-machinery
    (`tv_texture_scale`/`select`/`default`/`enhance`/`pair`/`available`/
    `enabled`), de enhanced terrain-atlas (xBRZ + procedureel detail), de
    cloud-improved-ramp, `tv_hud_reenhance` en `tv_effects_reenhance` zijn
    weg; `texture.c` is een slanke settings/IO-module; de F5/F6-toetsen
    sturen het FSR1-renderprofiel; `textures.cfg` bewaart de rendermodus.
    `THIRD_PARTY_NOTICES.md` is opgeschoond (xBRZ, FreeType en de
    Vulkan-loader staan er niet meer in).
26. **GitHub Actions uitgebreid.** `workflow_dispatch` voor test-artifacts;
    naast de AppImage nu ook `windows-x64` (MSYS2 MinGW64, DLL-bundling via
    `ntldd`) en `macos` (spirv-cross → MSL, ingebedde dylibs, ad-hoc
    codesign, TV/-launcher); een `release`-job combineert de archieven bij
    tags.
27. **GPU-tests uitgebreid.** `tests/gpu_scene_test.c` dekt nu de post-fog
    particles (eigen kleur ná fog, dieptetest tegen de scene) en de
    sharp-bilinear UI-pass (dst-clip, clear_outside, achtergrondbehoud).
    106/106 tests groen met `-DTV_ENABLE_VULKAN_TESTS=ON`.
28. **Sharp-bilinear UI-pass gebouwd, aangesloten en verworpen.** De pass
    (`ui_sharp.frag` + `tv_gpu_ui_begin`/`tv_gpu_ui_end`) is aangesloten op
    de HUD/notices en de frontend-artwork, en werkte: het menu onder Vulkan
    met de GPU-scene rendert correct. Bevindingen: (a) het zichtbare
    verschil met de gewone renderer-schaal is verwaarloosbaar; (b) de
    4x-Catmull-Rom-variant blies de dithering-ruis van de artwork op tot
    grove spikkels (de handmatige rand-bewarende denoise dempt ze
    grotendeels, maar niet volledig); (c) de pass vereist een per-frame
    target-readback (SDL's GPU-renderer stelt 2D-geschreven target-content
    niet bloot aan handmatig gesubmitte command buffers — de
    readback+upload-route werkt, maar gaf bij laag vliegen glitches).
    Conclusie: de UI-elementen krijgen een AI-upscale bij het laden (punt A
    hierboven); de UI-pass-code blijft ongebruikt in `gpu_scene.c` voor de
    definitieve keuze.

## Opgelost in de derde vervolgsessie

12. **GPU-pad verwijderd (was item 5).** De beslissing uit
    docs/xbrz-handoff.md is uitgevoerd: `upscale.frag`, `rcas.frag`,
    `tv_gpu_texture_enhance` en de `TV_GPU_UPSCALE`-branch zijn weg
    (shaders, gpu_scene, texture-pipeline, CMake). De CPU-xBRZ-chain is
    het enige texture-pad.
13. **Diagnostisch tool verwijderd (was item 9).** `tools/enhance_probe.c`
    is samen met het GPU-pad verwijderd.
14. **Witte navigatiepijl gefixt.** De nav-marker-vertices droegen een
    vertexkleur van 255 per kanaal (ongenormaliseerde floatkleur). De
    GPU-renderer vermenigvuldigt textuur × kleur zonder te klemmen, dus
    elke lichte texel satureerde naar wit (de speler zag een witte pijl
    zonder 3D-texture-effect); de software-renderer klemtte wel. De kleur
    is 1/1/1/1 en de pijl toont zijn textuur op elke backend
    (`src/TV/ui/hud.c`). Geverifieerd met `tools/hud_shot` onder de
    offscreen-Vulkan-renderer t.o.v. de software-renderer.
15. **Explosies buiten de scaler bevestigd.** De Blender-PNG-frames worden
    direct geüpload (`load_png_frames` → `tv_gpu_texture_from_surface`) en
    gaan nooit door de xBRZ-scaler; alleen de klassieke 64x64-POD-frames
    lopen via het enhanced-pad. Niets veranderd.
16. **Originele game-fonts overal in het menu.** Het Anton-TTF-verbatim is
    verwijderd (font_ttf-module, FreeType-afhankelijkheid, de font-asset);
    frontend, briefing en notices gebruiken allemaal de eigen glyphs uit
    `STARTUP\FONT.BIN`, gladgemaakt met de Catmull-Rom 4x-resample.
    Screenshots bevestigen dat de originele letters dichter bij de
    DOS-frontend staan. POD-inventarisatie: `FONT.BIN/NDX` is de enige
    font-data in het spel; de kleine statusbalk-letters en het menu-kader
    zijn procedureel (de originele engine had daar ook geen data-resource
    voor — geen frame-, panel- of kleine-font-artwork in de POD).
17. **`textures.cfg` + AI-opruiming.** De instelling heet `textures.cfg`;
    een legacy-`textures-ai.cfg` wordt bij de volgende start hernoemd
    (de gekozen factor blijft bewaard), en resten van de ClearReality-
    pipeline (`ai-clearreality-v2-*.bin`, `ai-clearreality/`,
    `ai-consent.cfg`, `ai-inference.log`, `ai-work-*`) worden automatisch
    verwijderd zodra ze worden gevonden (`tv_texture_init`). Testdekking
    in `tests/texture_test.c`.
18. **Dithering geanalyseerd + nieuwe texture-default.** De dithering is
    nergens gedocumenteerd en uit de data gedetecteerd met
    `tools/dither_analyze.c`: aperiodieke error-diffusion-jitter tussen
    nabije palet-rampkleuren (geen ordered/Bayer-patroon, dus niets om te
    inverteren). De enige werkende aanpak is rand-bewarende denoising.
    Nieuwe shipping-default in
    [`xbrz_enhance.cpp`](../src/photex/render/xbrz_enhance.cpp): de
    50%-denoise pre-pass vóór de scaler (`tv_texture_dedither` mode 3,
    drempel RGB-48) plus RCAS 0.25 stops ná de scaler. RCAS vóór de
    scaler is getest en verworpen: de slijping wordt door de upscale
    uitgesmeerd en geeft zachtere randen (FSR1's volgorde — slijpen op
    output-resolutie — is inderdaad de juiste). Vergelijkingen:
    `tools/dedither_compare.c` -> `build/dedither-compare.png` +
    `build/dedither-compare-zoom.png`; de RCAS-sterkte-vergelijking staat
    in `tools/rcas_compare.c`. Beide knoppen blijven instelbaar
    (`tv_texture_dedither`, `tv_texture_rcas_sharpness`).

19. **Volledig FSR1 op frame-niveau + MSAA + het texture-plan (speler).**
    De migratie is doorgevoerd: FSR1 is de default render-path (Quality =
    halve resolutie + MSAA 8x + AF 16x, Performance = kwart + 4x + 8x, met
    device-validatie en fallbacks), het TEXTURES-item is vervangen door
    "RENDER: OFF/PERFORMANCE/QUALITY" (persisted in textures.cfg, legacy
    gemapt), de per-texture xBRZ-enhance is uitgezet (de bitmap-letters
    blijven origineel en de laadtijd-enhance-kost is weg), de
    3D-geometry-textures hebben een mip-keten met bilinear + AF via de
    surface-sampler, en de particles tekenen in de scene-pass met neutrale
    MRT-outputs. Onderweg gefixt: de FSR1-target-grootte (segfault), de
    frontend-preview sub-viewport, de Blender-explosies bij factor 1, de
    preset-enum-bug en de schiet-glitches. Vergelijkingen:
    `build/fsr1-compare.png` + `-zoom.png` + `build/fsr1-msaa-zoom.png`.
    108/108 tests groen. Obsolete geworden door deze migratie: de
    terrain-tilecache op schijf, de dynamische terrain-tilegrootte en de
    RCAS-sterkte-experimenten -- de per-texture xBRZ-kost waarop ze
    reageerden bestaat niet meer.

## Opgelost in de tweede vervolgsessie

0. **HUD stuk (gemeld door de speler).** Gefixt. De oorzaak was dubbel:
   het 5-param-prototype (al eerder gefixt) én de nieuwe fix gebruikte
   de huidige factor voor de enhance maar een vaste 4x voor de surface
   (buffer-mismatch bij 2x/6x). Nu bouwt `tv_hud_reenhance`
   (`src/TV/ui/hud.c`) de balk op de huidige factor; 1x valt terug op
   de originele resolutie.
1. **Schip-model laadt niet goed in het menu (gemeld).** Gefixt. De
   preview-lading gebeurde vóórdat `front.movie_palette` naar
   `terrain->palette` was gekopieerd: de schiptexturen converteerden
   tegen een leeg (nul) palet. De lading is verplaatst naar na de
   palet-kopie (`src/TV/game.c`); het menupalet (VGA.ACT uit
   STARTUP.POD) is het juiste palet voor de schiptexturen.
2. **Laadtijden slechter geworden (gemeld).** Geprofileerd met het
   nieuwe `TV_PROFILE=1` (timestamps voor level-load, factorwissel en
   shutdown op stderr). Bij 6x: level-load ~14 s — terrain-atlas
   ~6,2 s, explosieframes ~4,8 s, objectmodellen ~1,8 s, pickups
   ~1,2 s. De kosten zitten in de xBRZ+procedurele pipeline zelf; de
   aanbevolen volgende stap staat onderaan.
2a. **Factorwissel (F5/F6) is enorm traag (gemeld).** Sterk verbeterd:
   - de atlas-herbouw is verwijderd uit de F5/F6-handler — de atlas is
     factor-onafhankelijk door de 4x-clamp, de herbouw produceerde
     exact dezelfde textuur (~6 s verspild per toetsdruk);
   - `grass_detail()` wordt eenmalig gegenereerd (`grass_cache` in
     `src/photex/render/texture.c`) i.p.v. 12000 grashalmen per
     vegetatietile per herbouw;
   - de HUD-balk en de wolken deck rebuilden nu mee (zie 6).
   Gemeten: 0,8 s bij 2x, 2,7 s bij 4x, 5,8 s bij 6x (25 pairs,
   gedomineerd door het grote menu-artwork). Eerder was de wissel
   ~12 s bij 6x.
2b. **Afsluiten duurt heel erg lang (gemeld).** Niet meer
   reproduceerbaar: de teardown is ~80 ms bij 6x (gemeten met
   TV_PROFILE). De oorzaak was de stale `reload_level`-vlag die bij het
   afsluiten een volledige level-herlaad triggerde (al eerder uit de
   F5-handler verwijderd) plus de atlas-herbouw in de wissel. De
   profilering kan dit op de speler-machine bevestigen.
2c. **Userfeedback bij lange acties.** De F5/F6-handler presenteert de
   statusnotice vóór het synchrone werk (een present vóór de
   re-enhancement) en een level-load toont een LOADING LEVEL-frame
   vóór het blokkerende werk (`src/TV/game.c`).
3. **Strepen bij 6x (gemeld, deels gefixt).** De clamp-fix (de
   terrain-tiles blijven 4x, ook bij 2x/6x voor de modellen) is gebouwd
   en de ctest-run is groen. De volledige oplossing (dynamische
   tilegrootte 64*factor inclusief de procedurele detailresampling en
   de edge-joins) blijft een later punt.
4. **Volledige ctest-run na de lazy-load ontbreekt.** Gedraaid:
   108/108 groen (`ctest --test-dir build`), inclusief de frontend-,
   startup- en flight-checks.
6. **F5/F6 volgt niet overal mee.** Opgelost: de HUD-statusbalk
   (`tv_hud_reenhance`) en de cloud-alpha-ramp-pair
   (`tv_effects_reenhance`, de dichtheidskaart wordt bewaard in
   `src/TV/render/effects.c`) rebuilden nu bij elke factorwissel; er
   zijn geen bekende texturen meer die de oude factor houden tot de
   volgende level-load.
7. **Atlas-herbouw hik.** Opgelost door de herbouw te verwijderen (zie
   2a); de atlas verandert niet met de factor.
8. **`reload_level`-vlag wordt pas ná de flight-lus geconsumeerd.**
   Nagekeken: alle overige setters (crash/level-wissel) springen direct
   naar `release_level`, de vlag wordt dus direct verbruikt; er is geen
   pad dat onnodig laat herlaadt.
10. **Documentatie.** Bijgewerkt: README.md (F5/F6-besturing, CPU-xBRZ
    als default met de options-instelling), TECHNICAL.md (HUD-factor,
    atlas-clamp, lazy load, `TV_PROFILE`, `TV_ENABLE_VULKAN_TESTS`, de
    Enhanced-textures-sectie) en docs/xbrz-handoff.md (sessieresultaten
    + metingen).
11. **Build-cache.** Gedocumenteerd in TECHNICAL.md:
    `TV_ENABLE_VULKAN_TESTS` is een test-optie; de release-workflow
    bouwt zonder, een development-build mag hem aan houden.



## Opgelost in eerdere sessies (ter referentie)

- Graphics stuk vóór de eerste level-load: de RCAS-pass kreeg de
  wrap-modulus van het origineel mee in plaats van de upscaled textuur
  (`gpu_scene.c`) — gefixt en visueel geverifieerd.
- F6-conflict: de enhanced/original-toggle onderschepte F6; F5 = scaling
  omlaag, F6 = omhoog nu.
- Options-toggle → default-scaling-instelling met persistente factor.
- Level-reload bij het afsluiten: de stale `reload_level`-vlag uit de
  F5-handler is verwijderd.
- Startup laadt ARTIC niet meer (lazy load); het level laadt pas wanneer
  een spel start.

# Buglijst — vervolgsessie

Status na de derde vervolgsessie: de GPU-passes en de probe zijn
verwijderd, de texture-instelling heet `textures.cfg` en ruimt AI-resten
automatisch op, het originele game-font is weer het menu-font overal
(Anton is verwijderd), de witte navigatiepijl is gefixt, de
Blender-explosies zijn bevestigd buiten de scaler, de dithering is
geanalyseerd (aperiodiek) en de texture-chain heeft nu de 50%-denoise
pre-pass + RCAS 0.25 als default, en de volledige ctest-run is groen
(108/108).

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

## Openstaand

- **Terrain-tilecache op schijf (nieuwe aanbeveling).** De 256px-tiles
   zijn factor-onafhankelijk en per level stabiel; een cache per level
   (~13 MB, sleutel: levelnaam + texture-inhoud + cache-versie) zou de
   grootste laadkosten (~6,2 s bij 6x) naar een snelle read vervangen.
- **Dynamische terrain-tilegrootte** (de volledige 3-oplossing): 64*
   factor inclusief de procedurele detailresampling en de edge-joins in
   `tv_texture_terrain`, `tv_texture_terrain_detail` en
   `terrain_atlas_enhanced`.
- **RCAS-sterkte bepalen (verbetering, laatste prioriteit).** De stops-
  conventie loopt omgekeerd: 0 stops is de FSR-maximum, hoger is milder
  (`sharp = 2^-stops`); (-1, 0) slijpt voorbij de FSR-default en ≤ -1
  schakelt de pass uit. De tool bestaat nu:
  `tools/rcas_compare.c` zet een gelabeld overzicht in
  `build/rcas-compare.png` (rijen mild -> scherp: uit / 1.00 / 0.75 /
  0.50-nu / 0.25 / 0.00-MAX / -0.50, met de gemeten gemiddelde verandering
  per kanaal in het label; `tools/terrain_textures.c` somt de geldige
  texture-namen op) plus een 2x-zoom (`build/rcas-compare-zoom.png`).
  Metingen (MARK0/ICEG0/MARK16, 4x): 1.00 D0.4, 0.75 D0.5, 0.50-nu D0.7,
  0.25 D1.0, 0.00 D1.6, -0.50 D12.6. Conclusie: binnen het FSR-bereik is
  het effect op xBRZ-output zeer subtiel (xBRZ is al crisp en de
  noise-detectie dempt ruisige textures extra); voorbij de limiet
  (-0.50) ontstaan overschrijdartefacten (spikkels/ringing). Te nemen
  beslissing: default houden op 0.5, verlagen naar 0.25, of de RCAS-pass
  helemaal schrappen (scheelt een volledige pass per texture in de
  laadtijd). De scherpte is instelbaar via `tv_texture_rcas_sharpness`
  ([`xbrz_enhance.cpp`](../src/photex/render/xbrz_enhance.cpp)).
- **Volledig FSR1 op frame-niveau + MSAA, volledig op de GPU (voorstellen
  speler, verfijnd).** EASU niet per texture maar op de **3D-output**:
  render de flight-view op een lage interne resolutie (320×200 zoals het
  origineel, of 640×400) met de originele textures en **MSAA op het
  color-target** (resolve na de scene-pass; depth/normal blijven 1x voor
  AO/fog), daarna EASU+RCAS naar de venstergrootte; de HUD wordt op native
  resolutie over de geupscalede frame gecompositeerd. Dit is FSR1's
  ontworpen gebruik plus de standaard moderne deployment (render laag + AA
  -> EASU -> RCAS), en het lost in één slag op: de laadtijd (geen
  texture-enhance meer — de tilecache en dynamische tilegrootte worden
  overbodig), F5/F6 (wordt interne-resolutie-wissel), de de-dither-vraag
  (EASU blend de dither weg zoals de CRT dat deed), de jaggies (MSAA
  anti-aliast de geometrie-randen; EASU krijgt schone zachte randen om
  mee te werken) en de performance (rasterizer 4-16x goedkoper, MSAA is
  op lage resolutie nagenoeg gratis, EASU+RCAS zijn triviale GPU-passes).
  Voors: authentieke 320x200-render, grote laadtijd-winst, GPU-breed
  haalbaar (ook Steam Deck), vereenvoudigd texture-systeem, MIT-licentie
  (xBRZ/GPL kan weg). Tegens/kanttekeningen: MSAA verzacht de retro
  pixel-look (test 320x200+MSAA4x vs 640x400 zonder), de CPU
  vertex-batch-building blijft onveranderd (resolutie-onafhankelijke
  kost), sample-counts moeten gqueryd worden, en het is een
  architectuur-wijziging die renderer, texture-systeem en options-model
  raakt; de software-renderer blijft de huidige native-resolutie-path als
  fallback. **Prototype-status**: gebouwd, werkend en met MSAA — de AMD
  FSR1-referentie (MIT) is gevendor in `assets/shaders/ffx/`, `easu.frag` +
  `rcas.frag` draaien als GPU-postprocess-passes in `gpu_scene.c` (alpha
  gaat via passthrough/bilinear mee voor de sky-compositing), de render-size
  volgt de view (identieke FOV), de 2D-layers schalen via
  SDL_SetRenderScale, en `TV_FSR1=performance|quality` kiest de modus
  (F5/F6 wisselt ze in-game). In FSR1-modus staat de texture-enhance uit
  (geen laadtijd). **MSAA 4x** op de scene-pass: de color/normal/depth
  targets zijn multisample met resolve; de diepte landt ook in een
  R32F-color-target (MRT) zodat AO/fog een samplebare diepte houden (MSAA
  textures zijn niet samplebaar); de particles tekenen in de scene-pass
  (MSAA) i.p.v. na de fog; de fog's portal-vlag checkt op exact 0 (de
  geresolveerde vlag bij randen is anders gemiddeld en spikkelt de
  silhouetten). Onderweg gefixte crashes/bugs: de FSR1-target-grootte werd
  overschreven door de output-size-setter vóór de recreate-check (segfault
  in VULKAN_BeginRenderPass), de frontend-preview's sub-viewport brak met
  de render-scale (nu alleen de full-window flight view), en de
  Blender-explosies vielen uit bij factor 1 (de PNG-frames laden nu altijd,
  ze omzeilen de scaler toch). Verificatie (offscreen Vulkan): quality
  wijkt op 5 van 12288 samples >40 af van de referentie; de volledige
  ctest-run is 108/108 groen. Vergelijkingen: `build/fsr1-compare.png` +
  `-zoom.png` + `build/fsr1-msaa-zoom.png`. **Migratie doorgevoerd
  (speler-beslissing: volledig FSR — de xBRZ-letters waren de reden)**:
  FSR1 is de default render-path (quality), het TEXTURES-menu-item is
  vervangen door "RENDER: OFF/PERFORMANCE/QUALITY" (persisted in
  textures.cfg met de legacy-waarden gemapt), F5/F6 wisselt in-flight, en
  de per-texture xBRZ-enhance is uitgezet (de factor blijft 1 — de
  laadtijd-enhance-kost is weg en de bitmap-letters blijven origineel; de
  dormante xBRZ-code blijft testbaar via de factor-API). De menu-check
  flow is aangepast aan de nieuwe optie (de stage 61 escape-handling).
  108/108 tests groen. **Texture-plan doorgevoerd (speler: bewezen
  technieken)**: de 3D-geometry-textures (terrain-atlas, sky, model- en
  tunnel-textures) uploaden met een volledige mip-keten en samplen via de
  nieuwe surface-sampler — bilinear + mipmaps + anisotropische filtering
  (Quality 16x, Performance 8x) — wat de verre oppervlakken scherp en
  shimmer-vrij houdt; de presets zijn nu Quality = halve resolutie + MSAA
  8x + AF 16x en Performance = kwart resolutie + MSAA 4x + AF 8x (met
  device-validatie en fallbacks). De 2D-layers (frontend-art, HUD-balk,
  notices) houden nearest zonder mipmaps zodat de bitmap-letters exact
  blijven; de sharp-bilinear UI-shader is een volgende stap (de 2D-layers
  renderen dan in een lage-resolutie target met een GPU-upscale-pass).
  De native path houdt nearest voor de pixel-exacte checks. **Naderhand
  gefixt**: de preset (MSAA/AF) volgde de TV_FSR1-env i.p.v. de persisted
  modus — de scene-preset volgt nu de render mode via
  `tv_gpu_scene_preset` (met de SDL_GPU_SAMPLECOUNT-enum-waarden; de ruwe
  counts waren ongeldige enums en lieten alles naar 0 vallen), en de
  particles kregen een eigen fragment-shader (`particle.frag`) met
  neutrale normal/depth-outputs — de AO/fog behandelen de particles niet
  meer als geometry (de schiet-glitches). 108/108 tests groen. Nog te
  doen: de sharp-bilinear UI-pass, eventueel een Lanczos/Kaiser
  mip-kernel i.p.v. de driver-generatie, en de GUI-herinrichting
  (speler).
  i.p.v. de driver-generatie.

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

# Buglijst — vervolgsessie

Status na de derde vervolgsessie: de render-path is gemigreerd naar
volledig FSR1 (frame-upscale met MSAA en anisotropische filtering; de
per-texture xBRZ-enhance is uitgezet en het TEXTURES-item is RENDER
geworden), de GPU-passes en de probe zijn verwijderd, de
texture-instelling heet `textures.cfg` en ruimt AI-resten automatisch op,
het originele game-font is weer het menu-font overal (Anton is
verwijderd), de witte navigatiepijl is gefixt, de Blender-explosies zijn
bevestigd buiten de scaler, de dithering is geanalyseerd (aperiodiek), en
de volledige ctest-run is groen (108/108).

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

## Openstaand

- **Particlesysteem herzien (speler: klopt nog niet helemaal — volgende
 sessie).** De FSR/MSAA-migratie heeft de particle-rendering veranderd en
 die heeft een eigen herziening nodig. Stand van nu: in MSAA-modus
 tekenen de particles (projectiel-tracers, impacts) **in de scene-pass**
 (vóór AO/fog, depth-getest) met de neutrale
 [`particle.frag`](../assets/shaders/particle.frag)-outputs; zonder MSAA
 tekenen ze na de fog in het 1x-target zoals voorheen. Aandachtspunten
 voor de herziening: de fog past nu wél over de particles heen (een
 visuele verandering t.o.v. het oude draw-after-fog), de AO/fog slaan de
 particle-pixels via de portal-vlag over maar de **diepte van de
 particles staat wel in de depth-color target** en kan de AO-berekening
 in de buurt beïnvloeden, en de deeltjesvolgorde/blend in de scene-pass
 verdient een check tegen het origineel (de tracers en impacts moeten
 exact zo lezen als in de native path). Vergelijk in-game: schieten in
 FSR-modus t.o.v. RENDER: OFF.
- **Sharp-bilinear UI-pass.** De 2D-layers (frontend-art, HUD-balk,
  notices) renderen dan in een 320x200-target met een GPU-upscale-pass --
  het UI-equivalent van de FSR-frame-chain; de UI houdt nu nearest zonder
  mipmaps zodat de bitmap-letters exact blijven.
- **Eventueel: Lanczos/Kaiser mip-kernel** i.p.v. de driver-generatie
  (`SDL_GenerateMipmapsForGPUTexture`) voor de 3D-geometry-textures.
- **GUI-herinrichting (speler ontwerpt zelf).** Het RENDER-item is een
  functionele placeholder.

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

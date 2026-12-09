# Buglijst — vervolgsessie

Status na de tweede vervolgsessie: de twee hangende fixes (terrain-clamp,
HUD-signatuur) zijn gebouwd en getest, de F5/F6-wissel is gehalveerd, het
schip-preview-palet is gefixt, de laad-feedback staat erin en de
laadtijden zijn geprofileerd. De volledige ctest-run is groen (108/108)
ná de lazy-load-wijziging en alle fixes van deze sessie.

## Opgelost deze sessie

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

5. **GPU-pass kwaliteit.** Het experimentele GPU-pad (`TV_GPU_UPSCALE=1`,
   `assets/shaders/upscale.frag` + `rcas.frag`) is zichtbaar slechter
   dan de CPU-xBRZ-reference. Beslissing (vastgelegd in
   docs/xbrz-handoff.md): de CPU-xBRZ-chain is de shipping-kwaliteit;
   verwijder de GPU-passes (`upscale.frag`, `rcas.frag`,
   `tv_gpu_texture_enhance`, de probe) tenzij een getrouwe xBRZ-GLSL-port
   wordt gebouwd.
9. **Diagnostisch tool.** `tools/enhance_probe.c` is een debug-tool voor
   de GPU-enhance; samen met de GPU-passes verwijderen vóór een release,
   of documenteren in TECHNICAL.md.
- **Terrain-tilecache op schijf (nieuwe aanbeveling).** De 256px-tiles
  zijn factor-onafhankelijk en per level stabiel; een cache per level
  (~13 MB, sleutel: levelnaam + texture-inhoud + cache-versie) zou de
  grootste laadkosten (~6,2 s bij 6x) naar een snelle read vervangen.
- **Dynamische terrain-tilegrootte** (de volledige 3-oplossing): 64*
  factor inclusief de procedurele detailresampling en de edge-joins in
  `tv_texture_terrain`, `tv_texture_terrain_detail` en
  `terrain_atlas_enhanced`.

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

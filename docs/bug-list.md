# Buglijst — vervolgsessie

Status na de xBRZ-sessie (AI-removal, GPL-3-switch, GPU-passes, F5/F6-scaling,
options-instelling, lazy level-load). De volledige ctest-run is nog niet
herhaald ná de lazy-load-wijziging; de check-menu smoke test is wel groen.

**Let op: de laatste twee fixes (terrain-factor clamp in
`src/photex/render/texture.c` en het HUD-signatuur in `src/TV/ui/hud.c`)
staan in de bron maar zijn NOG NIET gebouwd noch getest** — de sessie werd
gestopt vóór de build. Eerst bouwen en dan beoordelen.

## Openstaand

0. **HUD stuk (gemeld door de speler).** De HUD-statusbalk werkt momenteel
  niet goed. Twee kandidaat-oorzaken:
  - vóór de laatste fix: `src/TV/ui/hud.c` declareerde
    `tv_texture_xbrz_enhance` met een 5-param-prototype terwijl de functie
    er 6 heeft (factor) — de HUD-upscale faalde stil en de statusbalk viel
    terug op 1x;
  - de (nog niet gebouwde) fix geeft nu de factor via `tv_texture_scale(0)`
    door — controleren of de HUD daarmee weer 4x (of de huidige factor)
    upscalend werkt.
1. **Schip-model laadt niet goed in het menu (gemeld).** Het schip op het
  PILOT-scherm (ship-selectie) laadt in de menu-only-start met het
  menupalet (`front.movie_palette`) i.p.v. het levelpalet; de speler ziet
  het model niet goed. Nagaan: het menupalet is mogelijk niet het juiste
  palet voor de schiptexturen — alternatief is de schip-preview lazy
  laden bij het betreden van het PILOT-scherm, of de schiptexturen met
  hun eigen palet uit STARTUP.POD converteren.
2. **Laadtijden slechter geworden (gemeld).** De performance qua laadtijden
   is achteruit gegaan. Kandidaat-oorzaken om te meten:
   - de in-place re-enhancement bewaart de indexed bronnen van alle pairs
     (extra geheugen en xBRZ-werk bij elke factorwissel);
   - de F5/F6-atlas-herbouw loopt alle tiles met CPU xBRZ opnieuw;
   - de menu-only-start laadt nu de schip-preview-modellen bij opstarten;
   - de terrain-atlas wordt bij elke level-load opnieuw volledig gebouwd.
   Profilen waar de tijd naartoe gaat (level-load vs. factorwissel vs.
   startup) en de grootste kosten aanpakken.
2a. **Factorwissel (F5/F6) is enorm traag (gemeld).** Bij elke wissel
   draait nu synchroon in de toetsafhandeling:
   - `pair_reenhance` over álle sourced pairs (elke modeltextuur tot
     256x256 → xBRZ+RCAS tot 1536px bij 6x, ~67 texturen plus de
     menu-artwork), en
   - `terrain_atlas_enhanced`: alle tiles opnieuw met CPU xBRZ plus de
     procedurele detail — waar `grass_detail()` per vegetatietile
     opnieuw 12000 grashalmen genereert (`terrain_procedural`), hoewel de
     veld deterministisch is en cachebaar.
   Onderzoek morgen: profileer de split (modellen vs. atlas vs.
   grass_detail), en kies een aanpak: `grass_detail` cachen (eenmalig
   genereren), de atlas-herbouw asynchroon/lazy doen, per-factor
   resultaten cachen, of de re-enhancement via het GPU-pad laten lopen.
   De wacht zit vermoedelijk vooral in de atlas-herbouw plus de
   grass_detail-regeneratie per tile.
3. **Strepen bij 6x (gemeld, deels gefixt).** De terrain-atlas is
  ontwerpmatig 256px-per-tile (4x); bij een andere globale factor
  produceerden de tiles 128/384px → strepen. De nog niet gebouwde fix
  clampt de terrain-factor op 4 (de terrain blijft dus 4x, ook bij 2x/6x
  voor de modellen). Volledige oplossing voor later: de terrain-tilegrootte
  dynamisch maken (64*factor) inclusief de procedurele detailresampling en
  de edge-joins in `tv_texture_terrain`, `tv_texture_terrain_detail` en
  `terrain_atlas_enhanced`.
4. **Volledige ctest-run na de lazy-load ontbreekt.** De 108/108-run was vóór
   de lazy-load-wijziging in `src/TV/game.c`. Draai `ctest --test-dir build`
   en let op de frontend-, startup- en flight-checks.
5. **GPU-pass kwaliteit.** Het experimentele GPU-pad (`TV_GPU_UPSCALE=1`,
   `assets/shaders/upscale.frag` + `rcas.frag`) is zichtbaar slechter dan de
   CPU-xBRZ-reference: ruwe, ruisige randen op artwork. Beslissen: een
   getrouwe xBRZ-GLSL-port schrijven of de passes verwijderen
   (`upscale.frag`, `rcas.frag`, `tv_gpu_texture_enhance`, de probe).
6. **F5/F6 volgt niet overal mee.** De in-place re-enhancement dekt de
   modellen, pickups en menu-artwork (opgeslagen bronnen) en de
   terrain-atlas (herbouw in de F5/F6-handler), maar:
   - de HUD-statusbalk (CPU-xBRZ bij HUD-load) en
   - de cloud-alpha-ramp-pair (`src/TV/render/effects.c`, geen bron
     opgeslagen)
   houden de oude factor tot de volgende level-load.
7. **Atlas-herbouw hik.** De F5/F6-atlas-herbouw loopt alle tiles met CPU
   xBRZ opnieuw; dat geeft een korte bevriezing per toetsdruk. Overwegen
   te cachen per factor of asynchroon te bouwen.
8. **`reload_level`-vlag wordt pas ná de flight-lus geconsumeerd**
   (`src/TV/game.c`, release_level). De F5/F6-handler zet de vlag niet meer
   (de stale-reload-bij-afsluiten-bug is daarmee opgelost), maar de
   overige setters (crash/level-wissel) vertrouwen nog op het late verbruik;
   nagaan of dat paden onnodig laat herladen.
9. **Diagnostisch tool.** `tools/enhance_probe.c` is een debug-tool voor de
   GPU-enhance; houden (documenteren) of verwijderen vóór een release.
10. **Documentatie.** De lazy level-load, de F5/F6-semantiek (F5 omlaag,
   F6 omhoog, per-sessie) en de options-instelling ("TEXTURES: 1X/2X/4X/6X",
   persistent in `textures-ai.cfg` als `x1/x2/x4/x6`) moeten nog in
   `README.md`/`TECHNICAL.md`/`docs/xbrz-handoff.md` beschreven worden.
11. **Build-cache.** De lokale build staat met `TV_ENABLE_VULKAN_TESTS=ON`;
   de release-workflow bouwt zonder. Documenteren of gelijk trekken.

## Opgelost deze sessie (ter referentie)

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

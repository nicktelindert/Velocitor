## Bug list

1. **(onderhoud, niet een bug — opgelost)** Clean code volgens Martin Fowler: te grote stukken zijn op
   basis van gedrag opgesplitst. `game.c` (3979 regels) is verdeeld in:
   - [`terrain_atlas.c`](../src/TV/render/terrain_atlas.c) — de terrein-atlas + sky loader,
   - [`flight_view.c`](../src/TV/render/flight_view.c) — de 3D vluchtweergave en de render-instellingen,
   - [`render_check.c`](../src/TV/render/render_check.c) — de standalone checks en de tunnel-scene cache,
   - [`install.c`](../src/TV/install.c) — de installatie-flow.
   `game.c` zelf is nu ~2820 regels (hoofdlus + level-lading).
2. **Opgelost** — het vliegtuig schudt na een treffer, zoals in het origineel:
   [`TV_PLAYER_HIT_SHAKE`](../src/TV/gameplay/fighter.h) loopt af in
   [`tv_player_health_step()`](../src/TV/gameplay/fighter.c) en schokt het beeld met een uitdovende
   oscillatie in [game.c](../src/TV/game.c). Alle drie de schadebronnen (projectiel-treffer, tunnel-schraap,
   terrain/object-contact) zetten de timer.
3. **Opgelost** — MSAA en anisotropic filtering zijn instelbaar (voorheen alleen vast gekoppeld aan de FSR1
   presets): de opties **MSAA: 1/2/4/8x** en **ANISOTROPY: 0-16x** in het optiemenu, opgeslagen als regels 5
   en 6 van `textures.cfg`, en toegepast op de native-resolutie via
   [`tv_flight_view_scene_preset()`](../src/TV/render/flight_view.c). De FSR1-presets houden hun vaste paren
   (quality 8x/16x, performance 4x/8x).
4. **Opgelost** — `fopen assets/ai/level-x2.param failed`: de modellen heten
   `level-2x.param`/`level-2x.bin`; [`ai_scale.cpp`](../src/photex/render/ai_scale.cpp) gebruikt nu de
   echte bestandsnamen.

## Feature

### 2. Installatie flow — geïmplementeerd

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

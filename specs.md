# Beschrijving

Een opensource implementatie van Terminal Velocity(MS-DOS GAME uit 1995). Originele data bestanden zijn verplicht en daar moet de gebruiker zelf over beschikken.
We kunnen een installatie van Terminal Velocity doen met een ISO image.

## Instructies voor AI
De ontwikkelingomgeving zit in distrobox. Hierin draait Fedora.
VS-CODE draait in een flatpak sandbox... dus flatpak-spawn is nodig om distrobox te kunnen aanroepen. 
Alle ontwikkeling gebeurt in distrobox en niet lokaal.


## Bestandsformaten

Terminal Velocity gebruikt .WAV voor geluid. Dus heel algemeen.
Daarnaast heb je .VOX en .POD, en .TVI bestanden. Wat is de rol van deze bestanden?


### Technische details
- We moeten leren hoe we de .POD en .VOX en .TVI bestanden uit kunnen lezen
- In C eerst testen schrijven die de losse bestanden uit kunnen lezen
- Daarna stapsgewijs de game implementeren via SDL3 en C
- In een README.MD duidelijk maken dat de gebruiker ZELF de game moet aanleveren vanwege copyright.  Misschien zelfs een link plaatsen waar de game te koop is?
- In de README.MD vermelden dat het gebouwd is voor versie 1.2 

### DATA
De volledige game staat in de TV folder van het project. De TVI bestanden staan in een subdirectory van de TV map.


### distributie
Alle dependencies in een AppImage om dependency hell te voorkomen.

### Velocitor-branding
- Korte Velocitor-intro vervangt de uitgever-/ontwikkelaarlogoschermen.
- Eigen vliegtuig-actiescène als titelbeeld; planeet als menuachtergrond.
- Alleen deze branding-artwork vervangen. Merkloze briefing-/verhaalbeelden,
  HUD en gameplay-artwork behouden; originele credits blijven vermeld.
- Meegeleverde PNG-artwork naast de executable distribueren in `assets/`.

### Optionele extra doelen
- upscalen van huidige textures
- Kunnen we textures vervangen voor high resolution packs?
- Kunnen we raytracing implementeren?
- Compilen tegen de Steam Linux Runtime 2.0

### Texturestrategie
- ClearRealityV1 Normal (SPAN 4x) voor terrein, gebouwen en overige modellen,
  lokaal via de Upscayl NCNN Vulkan-runtime.
- Terrein krijgt daarbovenop 50% van het bestaande procedurele helderheidsdetail,
  geen 50/50-menging van complete textures. Tegelaansluitingen behouden.
- Terreintegels blijven 256x256 voor de bestaande atlas; native 256px-bronnen
  volledig door AI verwerken en het resultaat terugschalen naar 256px.
- Original blijft beschikbaar; de verbeterde modus combineert beide technieken.
- [x] De bestaande procedurele grastegel uitbreiden naar de overige
  terreinmaterialen in alle 26 campagnelevels.
  Originele terreinstructuren en markeringen behouden, native 256px-bronnen
  gebruiken en materiaalgericht detail toevoegen. Technische oppervlakken krijgen
  een subtiele korrel; foto-/teksttegels krijgen geen extra procedurele korrel.
- [x] ClearReality voor alle AI-textures met 50% procedureel terreindetail.
  Cache van het oude model niet hergebruiken; instellingen en toestemming behouden.

### TODO: modernere rendering
Doel: meer diepte en sfeer door renderingverbeteringen, met behoud van het
uiterlijk van de originele textures. Dit combineren met AI-upscaling voor
terrein, gebouwen en modellen en aanvullend procedureel detail voor het terrein.

- [x] Eerste buitenbelichting: hemisferisch hemel-/grondlicht afgeleid van de
  levelkleuren, met vlaknormalen voor terrein, gebouwen, vijanden en het vliegtuig.
  Werkt met Original en Enhanced; tunnels en tunnelmonden blijven ongemoeid.
  HUD, lucht, effecten, pickups, vertrekmarkering en menuvoorbeelden niet belichten.
  Bestaande terreinmist behoudt zijn verre kleuren; dit is nog geen AO, zonlicht
  of lokale dynamische belichting.
- [x] Gericht zonlicht als afzonderlijke eerste vervolgstap: een vaste schuine
  wereldrichting voor alle levels, gecombineerd met het bestaande hemellicht.
  Vlaknormalen bepalen de lichtinval; geen slagschaduwen. Tunnels, effecten en UI
  blijven ongewijzigd. Eerst in gameplay testen voordat de volgende stap begint.
- [x] Rechtstreeks naar SDL3 migreren, zonder bewuste wijzigingen aan beeld,
  gameplay, menu's, invoer, audio of tunnels; sdl2-compat verwijderen.
- [x] Eigen 3D-renderpad voor buitengeometrie: GPU-perspectiefinterpolatie en
  32-bits reverse-Z-dieptebuffer voor terrein, modellen en projectielen.
  Original/Enhanced, mist en belichting behouden. Transparante texels schrijven
  geen diepte; tunnelmonden behouden hun bestaande compositie op de openingsdiepte.
  Tunnelinterieurs en UI blijven op hun bestaande pad. Eerst in gameplay testen.
- [x] Screen-space ambient occlusion op het buitenrenderpad: echte reverse-Z-diepte
  en view-space vlaknormalen, 16 samples op halve resolutie met diepte-/normaalgericht
  filter op volledige resolutie. Subtiele contactdonkering, vervagend met de mist.
  Werkt met Original/Enhanced. Tunnels, tunnelmonden, lucht, HUD en onbelichte
  effecten/pickups/projectielen blijven uitgesloten. Geen geometrisch voorgebakken AO.
  Eerst in gameplay testen voordat de volgende stap begint.
- [ ] Lokale dynamische belichting toevoegen.
- [x] Echte volumetrische buitenmist ter vervanging van de GPU-paletmist:
  kijkstraalintegratie van dichtheid, uitdoving en enkelvoudige lichtverstrooiing,
  met hoogtemist, vaste ruimtelijke variatie en levelkleuren. Hemellicht en de
  bestaande zon belichten het volume; terrein, modellen en lucht delen dezelfde
  atmosfeer. AO wordt ervoor toegepast. Tunnels, tunnelmonden, HUD en achteraf
  samengestelde 2D-effecten blijven ongewijzigd. Nog geen afgeschermde zonnestralen
  zonder slagschaduwen. Eerst in gameplay testen voordat de volgende stap begint.
- [ ] Echte slagschaduwen als laatste aanpakken, na de overige renderingverbeteringen.

### TODO: performance (laagste prioriteit)
- [ ] Na alle bovenstaande verbeteringen de rendering profileren en optimaliseren.
  In gameplay is met Enhanced textures een daling van ruim 500 naar nog steeds
  meer dan 100 fps gemeld. Eerst de daadwerkelijke bottleneck meten; grotere
  textures zijn een mogelijke oorzaak, nog geen vastgestelde verklaring.
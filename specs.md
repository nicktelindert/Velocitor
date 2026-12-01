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
- Daarna stapsgewijs de game implementeren via SDL2 en C
- In een README.MD duidelijk maken dat de gebruiker ZELF de game moet aanleveren vanwege copyright.  Misschien zelfs een link plaatsen waar de game te koop is?
- In de README.MD vermelden dat het gebouwd is voor versie 1.2 

### DATA
De volledige game staat in de TV folder van het project. De TVI bestanden staan in een subdirectory van de TV map.


### distributie
Alle dependencies in een AppImage om dependency hell te voorkomen.

### Optionele extra doelen
- upscalen van huidige textures
- Kunnen we textures vervangen voor high resolution packs?
- Kunnen we raytracing implementeren?
- Compilen tegen de Steam Linux Runtime 2.0
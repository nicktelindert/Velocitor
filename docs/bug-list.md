## Bug list
1. Kijk goed of wij ons netjes houden aan de clean code principes van Martin Fowler, de code moet makkelijk te onderhouden zijn. Te grote stukken moeten netjes op basis van gedrag opgesplits worden.(geen bug maar meer onderhoud) 
2. Ik zie wat strepen op de tiling randen van de textures
3. In episode 3 eerste level bewegen de robots op de grond niet(Wat staat er in de gamedata over hun gedrag?).
4. Credits in het menu moeten uit de originele game komen
5. We accepteren nu alleen hoofdletters voor de bestandsnamen van de game, deze restrictie moet weg(makkelijkste is de bestandnames automatisch omzetten naar hoofdletter als dit nog niet het geval is).

## Feature

# 1. Optionele AI opschaling
De vorige opschaler was ik net tevreden over omdat het te ver van het origineel af kwam te staan.
Daarom heb ik nu gekozen voor de huidige default FSR/MSAA etc en de originele textures.

Ik wil wel opschalen beschikbaar maken maar niet promoten als default.  We gebruiken hiervoor dus de upscaler die wij al ingebouwd hebben. 

Hoe moet het er uit zien?
- Er moet een optie komen in het options menu genaamd: Textures met de optie: Original en AI upscaling
- Als de optie op AI upscaling is gezet wordt bij de eerste keer laden de upscaling van de textures van dat level uitgevoerd
- Dit wordt gecacht
- de rendering blijft dan nog zoals die is en veranderd niet.

# 2. Installatie flow
De game moet geïnstalleerd kunnen worden op 3 manieren. Deze flows gelden alleen als er nog GEEN game data gevonden is. 

1. Het programma vraagt hoe de game data geïnstalleerd moeten worden, je hebt dat 3 keuzes: van ISO, Selecteer een map, installeer van cd-rom.
2. Bij installer van cd-rom en ISO kopiëren wij de map tvinst naar een TV map die wij vervolgens gebruiken
3. Bij het selecteren van een map kopiëren wij de map naar onze TV map

De TV map staat nu naast de game zelf... deze gaan we verplaatsen naar ~/.local/share/Velocitor en het Windows en macOS equivalent van ~/.local/share

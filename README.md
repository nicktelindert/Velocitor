# Velocitor

**Velocitor** brings the 1995 game **Terminal Velocity** to modern systems.
Fly over alien worlds, fight enemy aircraft, destroy mission targets and explore
underground tunnels, with a refreshed interface and optional enhanced textures.

This is an independent, open-source project, not an official release or a
product endorsed by the original game's rights holders.

## Gameplay

[Watch gameplay footage on YouTube](https://www.youtube.com/watch?v=nKZ54SLXNcw).

## Screenshots

Captured with optional Enhanced textures enabled. Select an image to view it
at full size. The first row shows third-person view; the second shows cockpit
view.

| Arctic | Alien | Lava |
| --- | --- | --- |
| [![Flight over Arctic hills](docs/screenshots/arctic.webp)](docs/screenshots/arctic.webp) | [![Flight across the Alien landscape](docs/screenshots/alien.webp)](docs/screenshots/alien.webp) | [![Flight over a lava landscape](docs/screenshots/lava.webp)](docs/screenshots/lava.webp) |
| [![Cockpit view over Arctic hills](docs/screenshots/arctic-cockpit.webp)](docs/screenshots/arctic-cockpit.webp) | [![Cockpit view across the Alien landscape](docs/screenshots/alien-cockpit.webp)](docs/screenshots/alien-cockpit.webp) | [![Cockpit view over a lava landscape](docs/screenshots/lava-cockpit.webp)](docs/screenshots/lava-cockpit.webp) |

## Before you play

You need your own legally obtained copy of **Terminal Velocity**.
Compatibility currently targets **version 1.2**.

Original game files are copyrighted and are **not included**. Place your game
files in the `TV/` folder beside Velocitor, keeping the `TV/TVI/` movie folder
intact.

## Getting started

1. Keep the supplied `assets/` folder beside the `velocitor` application.
2. Start `velocitor` from the folder containing `TV/`.
3. Choose **Play Game > New Game**.
4. Select an episode and difficulty, then enter your pilot name and call sign.
5. Read the briefing and take flight.

Use the arrow keys and Enter to navigate menus, or point and click with the
mouse. Space continues the briefing; Esc skips it.

## Controls

Your aircraft moves forward automatically.

| Key | Action |
| --- | --- |
| Left / Right | Turn |
| Up / Down | Pitch down / up; pull back to climb |
| W / S | Increase / decrease speed |
| Alt | Afterburner, while fuel is available |
| Space | Fire |
| 1-7 | Select an available weapon |
| C | Switch cockpit / third-person view |
| X | Toggle the flight sight |
| F1 | Open controls and pause flight |
| F5 / F6 | Step the texture scaling down / up (1x, 2x, 4x, 6x) |
| F7 | Switch rounded / original terrain |
| Esc | Open the return-to-menu confirmation |
| Q | Quit immediately during flight |

You can also find the controls under **Instructions** or **Options > Controls**.
Follow the highlighted navigation marker and mission messages to find your
objectives. Keep an eye on shields, ammunition and afterburner fuel.
If your shields run out, **Game Over** lets you retry the level.

## Replaced AI upscaling with xBRZ scaling combined with RCAS sharpening
There is too much risk for hallucinations which make the game look wrong.
The game now upscales the original graphics with the CPU xBRZ scaler
followed by a mild RCAS sharpening pass. **Options** carries the default
scaling as TEXTURES: 1X/2X/4X/6X, and F5/F6 step the scaling down and up
during flight. The preference is stored in `textures.cfg`; any leftovers
from the old AI pipeline (cache files, runtime directory, consent/log files)
are deleted automatically at the next start.

## Brought back original artwork
I moved to changing the original artwork as little as possible and only add mild changes.
The explosions for example are replaced with explosions created in blender. The weapon effects are done with our own particle system.
The menu is slightly tweaked and sharper. 

## Work in progress

Velocitor is still in active development. Flight, combat, tunnels and campaign
progression are available, but a complete campaign playthrough has **not yet
been verified**. Enemy behavior, boss fights and some visuals still differ from
the original game.

I am still experimenting with how i want the game to work and look. For the first versions i replaced the menu with a more modern look.
With the new version i used a modified version of the original menu but upscaled for higher resolutions. 
The original explosions are replaced with explosions i created with blender. 
I now only use my own particle system for the shooting effect but the original explosions for now.

**Saving, loading saved games and high scores are not available yet.**
Returning to the menu lets you resume the current flight, but closing the game
ends that session.

When reporting a problem, include the episode and level, what happened, and
whether you used Original or Enhanced textures. Screenshots or a short video
are helpful.

## License

Velocitor's own code, including the re-implementation of Photex, is available under the
[GNU GPL-3.0](LICENSE). Original Terminal Velocity content remains the property
of its respective rights holders and is not covered by this license.
External software has its own terms; see
[third-party licenses](THIRD_PARTY_NOTICES.md).

For building, testing and optional component setup, see the short
[technical notes](TECHNICAL.md).

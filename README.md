# Velocitor

**Velocitor** brings the 1995 game **Terminal Velocity** to modern systems.
Fly over alien worlds, fight enemy aircraft, destroy mission targets and explore
underground tunnels, with improvements for modern hardware.


## Gameplay(old release)

[Watch gameplay footage on YouTube](https://www.youtube.com/watch?v=ljVVhmUBPt8&list=PLdHwmn0dPJMU).

## Screenshots

*Old builds, will add new screenshots soon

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

##  Wide screen HUD

I added a wide screen HUD which is the default, the original HUD can be enabled in the option menu.

## AI upscaling only used for UI elements, optional for textures

We only upscale UI artwork with some help of AI but keep the menu system 4/3.
A stretch option is available. You can however upscale it but i made it less front and center.

The **Options > Textures** switch (Original / AI upscaling) applies the optional
AI upscale to the level textures as well. It applies immediately and caches the
upscaled level atlas per level, so the inference only runs on the first load of
a level. The level textures use the general-purpose Real-ESRGAN x4plus model
(run at 4x and downsampled to the 2x the texture pipeline uses); the UI artwork
keeps the anime model. A user-supplied 2x model in `assets/ai/level-x2.param`
and `assets/ai/level-x2.bin` takes precedence for the level textures.

## Performance and Quality based upscaling

We added a FSR based upscaling combined met MSAA and Anisotropic filtering instead of AI upscaling.
The results are less spectacular but this avoid AI hallucination and reduces system requirements as AI upscaling for everything is way too heavy.
I use the original game data for everything except for explosions and some game effects.

## Optimized rendering paths 

Way higher FPS 

## Multiplatform

Linux and Windows are support. macOS can be build manually. ***Github actions is too unreliable for macOS building**

## Work in progress

**Saving, loading saved games and high scores are not available yet.**
Returning to the menu lets you resume the current flight, but closing the game
ends that session.
**A complete playthrough is not yet tested!** 


## License

Velocitor's own code, including the re-implementation of Photex, is available under the
[GNU GPL-3.0](LICENSE). Original Terminal Velocity content remains the property
of its respective rights holders and is not covered by this license.
External software has its own terms; see
[third-party licenses](THIRD_PARTY_NOTICES.md).

For building, testing and optional component setup, see the short
[technical notes](TECHNICAL.md).

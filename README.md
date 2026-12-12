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
AI upscale to the level textures as well.

**Warning, the AI upscaling for textures is experimental, i am still working on improving it and experimenting which model works best** 

## Added MSAA and Anisotropic texture filtering
Instead of relying on upscaling i decided to add MSAA and Anisotropic texture filtering.

## Easier install for linux
If you run Velocitor the first time you can point it to a ISO or directory and it will configure velocitor automatically.

## Optimized rendering paths 

Way higher FPS 

## Multiplatform

Linux and Windows are support. macOS can be build manually. ***Github actions is too unreliable for macOS building**

### macOS: build an app bundle locally

On a Mac with [Homebrew](https://brew.sh) and the Xcode Command Line Tools:

```sh
brew install cmake ninja pkg-config libopenmpt libpng glslang spirv-cross
packaging/make-app-bundle.sh            # builds Velocitor.app + velocitor-<version>-macos.zip
```

The script configures and builds the game (with the Metal shaders through `spirv-cross`),
assembles `Velocitor.app` with the assets in `Contents/Resources`, embeds every non-system
dynamic library (SDL3, openmpt, png) into `Contents/Frameworks` so the app does not depend on
the Homebrew prefix, and ad-hoc code-signs the bundle. The game data itself is not bundled
(commercial content): on first run the in-game install flow copies it from an ISO image or
folder into `~/Library/Application Support/Velocitor`. Re-sign with a Developer ID for
distribution outside your own machine.

## Work in progress

**Saving, loading saved games and high scores are not available yet.**
Returning to the menu lets you resume the current flight, but closing the game
ends that session.
**A complete playthrough is not yet tested!** 

**I am still working on correctly implementing the original AI, although it should be mostly correct**


## License

Velocitor's own code, including the re-implementation of Photex, is available under the
[GNU GPL-3.0](LICENSE). Original Terminal Velocity content remains the property
of its respective rights holders and is not covered by this license.
External software has its own terms; see
[third-party licenses](THIRD_PARTY_NOTICES.md).

I used MIT before but GPL-3.0 gives me the freedom to borrow otherwise restricted source code.

For building, testing and optional component setup, see the short
[technical notes](TECHNICAL.md).

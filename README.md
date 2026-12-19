# Velocitor

**Velocitor** brings the 1995 game **Terminal Velocity** to modern systems.
Fly over alien worlds, fight enemy aircraft, destroy mission targets and explore
underground tunnels, with improvements for modern hardware.

## Future plan
Now that the game itself is pretty solid, i can finally begin with completing my whole vision for this project.
I will integrate a full easy to use level/terrain editor and let people make there own episodes. 
The end goal is that people can share custom episodes with each other and that people can download episodes from within the game.
I have the technical details ready to build it. The only thing i am sure about is how people will get access to the custom episodes.

### A few ideas
- I will ship custom episodes people submitted?
- I will make a curated list to which i add download urls which people submit

_I will probably include the best custom episodes as a showcase(with permission of course)_

## Gameplay footage

[Watch gameplay footage on YouTube](https://youtube.com/playlist?list=PLdHwmn0dPJMU&si=UOaB2a1GhcxGELHU).

## Compatibility
- Terminal Velocity 1.2 MS-DOS CD-ROM
- Terminal Velocity Boosted Edition

You need your own legally obtained copy of **Terminal Velocity**.

## Getting started
We now added an easy installation step in which you can select in ISO or a folder with the game data.
We copy the correct files automatically to make it as convenient as possible.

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

You can also find the controls under **Instructions** or **Options > Controls**.
Follow the highlighted navigation marker and mission messages to find your
objectives. Keep an eye on shields, ammunition and afterburner fuel.
If your shields run out, **Game Over** lets you retry the level.

## Enemy AI is feature complete
Fixed all enemy ai and animations and everything should work as expected.

##  Wide screen HUD

I added a wide screen HUD which is the default, the original HUD can be enabled in the option menu.

## AI upscaling only used for UI elements, optional for textures

We only upscale UI artwork with some help of AI but keep the menu system 4/3.
A stretch option is available. You can however upscale it but i made it less front and center.

The **Options > Textures** switch (Original / AI upscaling) applies the optional
AI upscale to the level textures as well.

AI upscaling should work correctly out of the box now

## Rewritten rendering system

The rendering system is rewritten to support higher quality textures.
I also added a modern lighting system and shadowing system which looks great on the original textures as on the upscaled ones.
We now have reflections and real terrain roughness, the DOS game was originally not made for this so some parts might not look perfect.

## Added MSAA and Anisotropic texture filtering
Instead of relying on upscaling i decided to add MSAA and Anisotropic texture filtering.

## Easier install for linux
If you run Velocitor the first time you can point it to a ISO or directory and it will configure velocitor automatically.

## Optimized rendering paths 

Way higher FPS 

## Multiplatform

Linux and Windows are supported. **macOS support was removed**: the Metal/MSL shader path,
the local app-bundle script and the CI attempts cost too much for what it delivered.
The renderer is Vulkan (SPIR-V) only.

**macOS support might come back later, but has no priority at the moment**

## Feature complete
The game is now feature complete since 0.5.1 but you might encounter some bugs. If you do let me no.
# Velocitor Architecture Documentation

This directory holds the core technical specifications for **Velocitor**, an open-source (GPLv3) modern reimplementation of the 1995 DOS CD-ROM version of *Terminal Velocity*. These documents serve as the source of truth for design, refactoring, and sprint planning.

## Specification Index

| Document | Scope |
| :--- | :--- |
| [`pod-format.md`](docs/pod-format.md) | `.POD` archive structure, directory layout, and native resource formats. |
| [`texture-caching.md`](docs/texture-caching.md) | Shared BC7/DDS texture-cache pool (`schema_v<N>/<preset>/<asset_key>_<source_hash>`), lookup/generation flow, atomic writes, and episode-select warm-up. |
| [`level-editor.md`](docs/level-editor.md) | Integrated Terrain & Episode Builder (`custom.pod`), refactored module layout, theme-aware terrain guardrails, Tunnel & Cave Editor Mode, custom texture flow, and UX rules. |

---

## Core Architectural Principles

- **Native Format Compatibility:** Custom episodes and mods use original *Terminal Velocity* file formats (`.POD`, `.VOX`, `.LVL`, `.RAW`, `.ACT`, `.CLR`, `.TEX`, `.DEF`, `.NAV`, `.TDF`, `.TNL`, `.PUP`, `.TXT`) so archives stay compact and do not redistribute unmodified base assets.
- **VFS / POD Overlay:** All loaders resolve assets through a unified stack (`active_mod.pod` → `CDROM.POD` → `STARTUP.POD`), keeping mod overrides transparent to individual systems.
- **Shared, Content-Addressed Texture Cache:** Textures are cached once in a cross-platform pool resolved via SDL3 (`SDL_GetPrefPath`). Keys incorporate a 64-bit content hash over `RAW + ACT` bytes plus quality preset and schema version, preventing collisions with custom `.POD` overrides and avoiding per-level duplication.
- **Safe Concurrency & Persistence:** Cache entries are written to temporary files and atomically renamed into place, paired with lightweight DDS validation and single-flight locking to support scoped background warm-up on episode selection.
- **Modular Editor Design:** The in-engine editor separates core state, input, terrain generation, entities, tunnels/caves, `.POD` I/O, texture flow, and Nuklear UI—keeping terrain wrapping disabled in Editor Mode while preserving authentic wrapping during gameplay and Playtest.

## Contributions
- **Contributions:** This is a solo hobby project maintained under GPLv3. Please read [`CONTRIBUTORs.md`](contributors.md) before opening issues or pull requests.

## License

Velocitor's own code, including the game engine, is available under the
[GNU GPL-3.0](LICENSE). Original Terminal Velocity content remains the property
of its respective rights holders and is not covered by this license.
External software has its own terms; see
[third-party licenses](THIRD_PARTY_NOTICES.md).

I used MIT before but GPL-3.0 gives me the freedom to borrow otherwise restricted source code.

For building, testing and optional component setup, see the short
[technical notes](TECHNICAL.md).

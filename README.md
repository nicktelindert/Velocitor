# Velocitor

**Velocitor** is an independent open-source game engine and data
compatibility project for the 1995 MS-DOS game Terminal Velocity. It is
written in C and uses SDL2.

Velocitor is an independent project name. It is not the name of the original
game or an official release. The project is not affiliated with or
endorsed by the game's rights holders.

## Required game data

The original game data is not included and is not reproduced here.
You must provide a legally obtained copy of Terminal Velocity. The
initial compatibility target is version 1.2 data.

Place the game files in `TV/` and keep the `TV/TVI/` subdirectory.

## Development environment

Development is performed inside the Fedora `my-distrobox` container.
When invoking it from the VS Code Flatpak, use `flatpak-spawn`:

```sh
flatpak-spawn --host distrobox enter my-distrobox
```

## Build and test

Dependencies: a C11 compiler, CMake, pkg-config, and SDL2 2.0.18 or newer.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

The synthetic POD and terrain-loading tests run without game data. When the
relevant original files are present at configure time, CTest also checks the
real archives and performs a headless terrain-rendering test.

## Experimental terrain viewer

From the project directory, after building:

```sh
./build/terrain_viewer
```

Press Escape or Q to close the window. Use `+`/`-` to zoom, the arrow keys
to pan, and `0` to reset the view. To select a different archive, pass
`--pod /path/to/CDROM.POD`. To render without displaying a window:

```sh
SDL_VIDEODRIVER=dummy ./build/terrain_viewer --output terrain.bmp
```

The experiment reads `LEVELS\ARTIC.LVL` and its referenced 256-by-256
`DATA\ARTIC.RAW` resource from the archive, together with the level's
texture-index map, texture list, and palette. It renders a textured,
isometric height mesh. Textures stored as 256×256 are downsampled to
64×64 for this experiment. The view is not a faithful in-game scene:
camera, fog, objects, and gameplay are not implemented. The heightmap
interpretation is informed by the independent
[original-engine notes](https://github.com/AdmiralLordM/tv/blob/1db605c2afeeae2f8cd3715e6297e10f1172f7e4/docs/original-engine.md);
the viewer is an exploratory approximation, not a reproduction of those notes.

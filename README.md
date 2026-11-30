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

The synthetic POD, terrain-loading, and model-parser tests run without game data. When the
relevant original files are present at configure time, CTest also checks the
real archives and performs a headless terrain-rendering test.

## Experimental terrain viewer

From the project directory, after building:

```sh
./build/terrain_viewer
```

Press Escape or Q to close the window. Use `+`/`-` to zoom, the arrow keys
to pan, and `0` to reset the view. To select a different archive, pass
`--pod /path/to/CDROM.POD`. Press `O` to toggle all active object markers;
the `--show-objects` option enables them at startup. Press `M` to toggle all
markers. To center the view on an object from the terminal legend, start with
`--focus-object ID` (for example `--focus-object 5`). To render without displaying a window:

```sh
SDL_VIDEODRIVER=dummy ./build/terrain_viewer --output terrain.bmp
```

For a model close-up without markers:

```sh
SDL_VIDEODRIVER=dummy ./build/terrain_viewer --focus-object 5 --hide-markers --output model.bmp
```

The experiment reads `LEVELS\ARTIC.LVL` and its referenced 256-by-256
`DATA\ARTIC.RAW` resource from the archive, together with the level's
texture-index map, texture list, palette, briefing, navigation and object data.
It prints the briefing and numbered navigation-point legend to the terminal,
including referenced target object models and descriptions. Yellow markers
are the stored NAV coordinates; red outlines mark active referenced target
objects and cyan outlines mark other active object slots when enabled.
Object markers include definition X/Z offsets, but are approximate: they
sample terrain height rather than positioning the original 3D models. They do
not represent playable objectives. The map wraps at its edges, so adjacent
points can appear on opposite edges.

The viewer renders a textured, isometric height mesh and the original object
models and textures. Animation uses the first frame only. Object placement,
lighting, face ordering, altitude, and rotation are approximate; models are
drawn on top of the terrain, without terrain occlusion, and only yaw is applied.
Textures stored as 256×256 are downsampled to 64×64 for the terrain. The view
is not a faithful in-game scene: camera, fog, sky and gameplay are not
implemented. The heightmap
interpretation is informed by the independent
[original-engine notes](https://github.com/AdmiralLordM/tv/blob/1db605c2afeeae2f8cd3715e6297e10f1172f7e4/docs/original-engine.md);
the model format was also researched using the independent
[model format reader](https://github.com/AdmiralLordM/tv/blob/1db605c2afeeae2f8cd3715e6297e10f1172f7e4/src/bin.js).
The viewer is an exploratory approximation.
The mission parser currently supports navigation types 0, 1, 2, 3, 4, and 6;
other types, including boss objectives, are reported as unsupported. The
object parser supports the definition record layout observed in Arctic and
rejects other layouts. The viewer currently loads Arctic only.

## Experimental flight view

Run `./build/flight_viewer` inside Distrobox. The camera starts near the Arctic
mission's start location and moves forward automatically.

- Left/right arrows: turn.
- Up/down arrows: pitch up/down.
- W/S: increase/decrease speed, down to a stop.
- Escape or Q: quit.

For a headless snapshot, run
`SDL_VIDEODRIVER=dummy ./build/flight_viewer --output flight.bmp`.
The original level's sky texture and palette are used for an approximate
rotating background, not the original sky-plane renderer. Flight controls,
terrain collision, object heights, rendering order, and the 18-tile view range
are experimental. Terrain and objects are drawn approximately back-to-front;
without a depth buffer some overlap artifacts remain. Objects are static; AI, combat and mission progression are
not implemented. The raw `.DEF` logic value is stored with each loaded
definition-specific model; it is not yet a verified enemy/friendly classification.

The object loader also preserves the numeric definition records, including
movement and weapon parameters, attack/retreat parameters, hit data, firing
vertices, and secondary-weapon parameters, as well as both sound names. The
movement/weapon field names follow the independent
[enemy AI analysis](https://github.com/AdmiralLordM/tv/blob/1db605c2afeeae2f8cd3715e6297e10f1172f7e4/docs/original-engine.md#9-enemy-ai-srcaijs);
the other records retain their original integer values and ordering without
assuming every field's meaning. They are not yet used to simulate behavior.
Tests check the SnowScout and IceRider definitions against the original Arctic
data when available. The loader currently accepts the Arctic-style record
layout only, and reports unsupported layouts rather than guessing.

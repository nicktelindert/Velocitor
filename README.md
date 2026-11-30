# Velocitor

**Velocitor** is an independent open-source game engine and data
compatibility project for the 1995 MS-DOS game Terminal Velocity. It is
written in C and uses SDL2.

Velocitor is an original project name. It is not the name of the original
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

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

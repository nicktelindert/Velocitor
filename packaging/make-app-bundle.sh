#!/bin/sh
# Builds Velocitor.app locally on macOS (bug list 2's test path).
#
#   packaging/make-app-bundle.sh [output.zip]
#
# The game data itself is NOT bundled: Terminal Velocity is commercial
# content. The bundle boots without it and the in-game install flow
# (ISO image or folder) copies it into ~/Library/Application
# Support/Velocitor on first run. A TV/ folder next to the app keeps
# working as the legacy fallback.
#
# Dependencies come from Homebrew (the local macOS layout):
#   brew install cmake ninja pkg-config libopenmpt libpng glslang spirv-cross
# SDL3 builds from source when pkg-config cannot find sdl3 >= 3.4.0,
# with an absolute install name so the embed step below can find it.
#
# What the bundle fixes against the bare binary:
#   - the launcher switches the working directory to the app's Resources
#     folder, so the relative "assets/hud/wide-hud.png" style paths and
#     version.txt resolve without a terminal;
#   - every non-system dylib (SDL3, openmpt, png) is copied into
#     Contents/Frameworks and the load commands are rewritten to
#     @executable_path/../Frameworks, so the app does not depend on the
#     Homebrew prefix it was built against;
#   - an ad-hoc signature lets the app run unsigned Gatekeeper-free on
#     this machine (re-sign with a Developer ID for distribution).
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
APP="Velocitor.app"
BUILD="$ROOT/build-macos"
ZIP=${1:-"velocitor-$(tr -d ' \r\n' < "$ROOT/src/version.txt")-macos.zip"}

say() { printf '%s\n' "$*"; }
die() { printf '%s\n' "$*" >&2; exit 1; }

command -v cmake >/dev/null || die "cmake is missing: brew install cmake ninja pkg-config libopenmpt libpng glslang spirv-cross"
command -v otool >/dev/null || die "otool is missing: install Xcode Command Line Tools"
command -v install_name_tool >/dev/null || die "install_name_tool is missing: install Xcode Command Line Tools"
command -v codesign >/dev/null || die "codesign is missing: install Xcode Command Line Tools"
command -v ditto >/dev/null || die "ditto is missing"
command -v glslangValidator >/dev/null || die "glslangValidator is missing: brew install glslang (the 3D shaders compile through it)"
command -v spirv-cross >/dev/null || die "spirv-cross is missing: brew install spirv-cross (the Metal shaders cross-compile through it)"

# Homebrew's pkg-config entries (sdl3, openmpt, png) are not always on the
# default search path, especially on arm64 (/opt/homebrew).
if command -v brew >/dev/null; then
    BREW_PREFIX=$(brew --prefix)
    export PKG_CONFIG_PATH="${BREW_PREFIX}/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
else
    BREW_PREFIX=""
fi

# --- SDL3 from source when Homebrew does not provide new-enough pkg data ---
SDL3_PREFIX=""
if ! pkg-config --exists 'sdl3 >= 3.4.0'; then
    say "pkg-config cannot find SDL3 >= 3.4.0; building it from source"
    SDL_VERSION=3.4.0
    SDL3_PREFIX="$ROOT/SDL3-install"
    if [ ! -f "$SDL3_PREFIX/lib/pkgconfig/sdl3.pc" ]; then
        curl -fL -o "$ROOT/SDL.tar.gz" \
            "https://github.com/libsdl-org/SDL/releases/download/release-${SDL_VERSION}/SDL3-${SDL_VERSION}.tar.gz"
        tar xzf "$ROOT/SDL.tar.gz" -C "$ROOT"
        # An absolute install name: the embed step below skips @rpath
        # libraries, so a default @rpath install name would leave SDL3
        # out of the bundle entirely.
        cmake -S "$ROOT/SDL3-${SDL_VERSION}" -B "$ROOT/SDL-build" \
            -DCMAKE_BUILD_TYPE=Release \
            -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
            -DSDL_SHARED=ON -DSDL_STATIC=OFF \
            -DCMAKE_INSTALL_PREFIX="$SDL3_PREFIX" \
            -DCMAKE_INSTALL_NAME_DIR="$SDL3_PREFIX/lib"
        cmake --build "$ROOT/SDL-build" --parallel
        cmake --install "$ROOT/SDL-build"
    fi
    export PKG_CONFIG_PATH="$SDL3_PREFIX/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
fi

# --- Configure and build (spirv-cross turns SPIR-V into Metal source;
#     the CMake build picks it up and compiles tvgpu with
#     TV_ENABLE_MSL_SHADERS, which macOS runs on Metal). ---
say "Configuring and building Velocitor"
cmake -S "$ROOT" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD" --parallel 2
[ -x "$BUILD/velocitor" ] || die "the build did not produce a velocitor binary"

# --- Verify the Metal shaders: CMakeLists.txt only cross-compiles the GLSL
#     through glslang + spirv-cross when spirv-cross was found (TV_MSL_SHADERS),
#     and gpu_scene.c then compiles with TV_ENABLE_MSL_SHADERS. A bundle
#     without them cannot render on Metal, so fail loudly instead. ---
if [ -f "$BUILD/CMakeCache.txt" ] && grep -q "TV_ENABLE_MSL_SHADERS:BOOL=ON" "$BUILD/CMakeCache.txt"; then
    say "Metal shaders: TV_ENABLE_MSL_SHADERS is set"
else
    say "CMakeCache:"
    grep -i "msl\|spirv" "$BUILD/CMakeCache.txt" || true
    die "the build did not enable the Metal (MSL) shaders: is spirv-cross on PATH?"
fi
for header in flight_vertex flight_fragment terrain_vert terrain_frag cloud_vert cloud_frag \
              ao_vert ao_frag ao_composite_frag fog_frag particle_frag; do
    [ -f "$BUILD/${header}_msl.h" ] \
        || die "the generated Metal shader header ${header}_msl.h is missing"
done
say "Metal shader headers verified"

VERSION=$(tr -d ' \r\n' < "$ROOT/src/version.txt")
BREW_LIB="$(brew --prefix)/lib"
if [ -n "${BREW_PREFIX:-}" ]; then BREW_LIB="${BREW_PREFIX}/lib"; fi

# --- Assemble the bundle ---
say "Assembling $APP"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources" "$APP/Contents/Frameworks"
cp "$BUILD/velocitor" "$APP/Contents/MacOS/velocitor-bin"
cp -R "$ROOT/assets" "$APP/Contents/Resources/assets"
cp "$ROOT/src/version.txt" "$APP/Contents/Resources/version.txt"
cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleExecutable</key><string>velocitor</string>
  <key>CFBundleIdentifier</key><string>nl.velocitor.terminalvelocity</string>
  <key>CFBundleName</key><string>Velocitor</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>$VERSION</string>
  <key>CFBundleVersion</key><string>$VERSION</string>
  <key>NSHighResolutionCapable</key><true/>
</dict>
</plist>
PLIST
# The launcher runs the game with Resources as the working directory, so
# the relative asset paths (assets/hud/wide-hud.png and friends) resolve
# exactly like a build from source.
cat > "$APP/Contents/MacOS/velocitor" <<'LAUNCHER'
#!/bin/sh
RESOURCES="$(cd "$(dirname "$0")/../Resources" && pwd)"
cd "$RESOURCES" || exit 1
exec "$(dirname "$0")/velocitor-bin" "$@"
LAUNCHER
chmod 755 "$APP/Contents/MacOS/velocitor"

# --- Embed every non-system dynamic library: the load commands are
#     rewritten to @executable_path/../Frameworks so the app runs without
#     the Homebrew prefix. Fails loudly instead of shipping a bundle that
#     cannot start. ---
say "Embedding the dynamic libraries"
BIN="$APP/Contents/MacOS/velocitor-bin"
FRAMEWORKS="$APP/Contents/Frameworks"
otool -L "$BIN" | grep -q libSDL3 \
    || die "the binary does not link SDL3; the build above went wrong"

rpaths() { otool -l "$1" | awk '/LC_RPATH/{getline; print $2}'; }
resolve() {
    # $1 = a load command, $2 = the referencing image. Absolute paths are
    # taken as they are; @rpath is resolved against each LC_RPATH of the
    # referencing image, then the from-source SDL3 prefix and Homebrew.
    case "$1" in
        @rpath/*)
            rest=${1#@rpath/}
            for rp in $(rpaths "$2"); do
                if [ -f "$rp/$rest" ]; then printf '%s' "$rp/$rest"; return 0; fi
            done
            for extra in "$SDL3_PREFIX/lib" "$BREW_LIB"; do
                if [ -n "$extra" ] && [ -f "$extra/$rest" ]; then
                    printf '%s' "$extra/$rest"; return 0
                fi
            done
            ;;
        /*)
            if [ -f "$1" ]; then printf '%s' "$1"; return 0; fi
            for extra in "$SDL3_PREFIX/lib" "$BREW_LIB"; do
                if [ -n "$extra" ] && [ -f "$extra/$(basename "$1")" ]; then
                    printf '%s' "$extra/$(basename "$1")"; return 0
                fi
            done
            ;;
    esac
    return 1
}
copy_dylib() {
    # Copies one dylib into Frameworks and recurses into its own
    # dependencies (system libraries excluded).
    name=$(basename "$1")
    [ -f "$FRAMEWORKS/$name" ] && return 0
    cp "$1" "$FRAMEWORKS/$name"
    otool -L "$FRAMEWORKS/$name" | awk 'NR>1 {print $1}' | while read -r dep; do
        case "$dep" in
            /usr/lib/*|/System/*|@*) ;;
            *) resolved=$(resolve "$dep" "$FRAMEWORKS/$name") || true
               [ -n "$resolved" ] && copy_dylib "$resolved" || die "cannot resolve $dep" ;;
        esac
    done
}
otool -L "$BIN" | awk 'NR>1 {print $1}' | while read -r lib; do
    case "$lib" in
        /usr/lib/*|/System/*) ;;
        @*)
            resolved=$(resolve "$lib" "$BIN") || die "cannot resolve $lib"
            copy_dylib "$resolved"
            install_name_tool -change "$lib" \
                "@executable_path/../Frameworks/$(basename "$resolved")" "$BIN"
            ;;
        /*)
            resolved=$(resolve "$lib" "$BIN") || die "cannot resolve $lib"
            copy_dylib "$resolved"
            install_name_tool -change "$lib" \
                "@executable_path/../Frameworks/$(basename "$resolved")" "$BIN"
            ;;
    esac
done
# The embedded dylibs are their own copies now: fix the install id and any
# remaining absolute dependency paths inside them.
for embedded in "$FRAMEWORKS"/*; do
    name=$(basename "$embedded")
    install_name_tool -id "@executable_path/../Frameworks/$name" "$embedded"
    otool -L "$embedded" | awk 'NR>1 {print $1}' | while read -r dep; do
        case "$dep" in
            /usr/lib/*|/System/*|@*) ;;
            *) install_name_tool -change "$dep" \
                   "@executable_path/../Frameworks/$(basename "$dep")" "$embedded" ;;
        esac
    done
done

# --- Ad-hoc code-sign the bundle so it starts on this machine ---
say "Ad-hoc code-signing $APP"
test -f "$APP/Contents/Frameworks/libSDL3.dylib" \
    || die "SDL3 was not embedded into the bundle"
codesign --force --deep -s - "$APP"

say "Creating $ZIP"
ditto -c -k --sequesterRsrc --keepParent "$APP" "$ZIP"
say "Done: $APP (archive: $ZIP)"
#!/bin/bash
# Builds the FabGL Emulator app: build_emulator/FabGL Emulator.app (in the repository root).
#   Extras/FabGLEmulator/build.sh               build (Release, architecture of this Mac)
#   Extras/FabGLEmulator/build.sh -r            build and run
#   Extras/FabGLEmulator/build.sh -c            clean build
#   Extras/FabGLEmulator/build.sh -p <zip>      build the app for distribution (universal: Apple silicon + Intel,
#                                               in build_emulator_dist) and pack it into <zip>
#                                               (tools/build_docs.sh uses it to put the app on the site)
# Requires the Xcode command line tools and CMake; Ninja is used when installed.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
BUILD="$ROOT/build_emulator"
RUN=0
CLEAN=0
PACKAGE=""
while [ $# -gt 0 ]; do
  case "$1" in
    -r) RUN=1 ;;
    -c) CLEAN=1 ;;
    -p) shift; [ -n "${1:-}" ] || { echo "usage: $0 -p <zip>"; exit 1; }
        PACKAGE="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")" ;;
    *) echo "usage: $0 [-r] [-c] [-p <zip>]"; exit 1 ;;
  esac
  shift
done

CMAKE_ARGS=(-DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=/usr/bin/clang -DCMAKE_CXX_COMPILER=/usr/bin/clang++)
if [ -n "$PACKAGE" ]; then
  BUILD="$ROOT/build_emulator_dist"
  CMAKE_ARGS+=("-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64")
fi
[ $CLEAN = 1 ] && rm -rf "$BUILD"

GEN=()
command -v ninja >/dev/null && GEN=(-G Ninja)
if [ ! -f "$BUILD/CMakeCache.txt" ]; then
  cmake -S "$HERE" -B "$BUILD" "${GEN[@]}" "${CMAKE_ARGS[@]}"
fi
cmake --build "$BUILD" --parallel
APP="$BUILD/FabGL Emulator.app"
echo "Built: $APP"

if [ -n "$PACKAGE" ]; then
  # ad-hoc signature of the whole bundle (boards included), then a zip that keeps the bundle intact
  codesign --force --deep --sign - "$APP"
  rm -f "$PACKAGE"
  ditto -c -k --sequesterRsrc --keepParent "$APP" "$PACKAGE"
  echo "Packed: $PACKAGE ($(du -h "$PACKAGE" | cut -f1))"
fi

[ $RUN = 1 ] && open "$APP"
exit 0

#!/usr/bin/env bash
set -e

BUILD_DIR="build"
BUILD_TYPE="Debug"
TARGET="nuklear_demo"

if [ ! -f "$BUILD_DIR/CMakeCache.txt" ]; then
    cmake -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE="$BUILD_TYPE"
fi

cmake --build "$BUILD_DIR" --config "$BUILD_TYPE" --parallel

# run
"./$BUILD_DIR/$BUILD_TYPE/$TARGET" "$@"

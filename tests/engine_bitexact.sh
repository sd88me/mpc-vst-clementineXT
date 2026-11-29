#!/usr/bin/env bash
# The SDK build compiles the engine's C files as C++ (src/c_*.cpp). Prove it changed nothing: render the same notes through the released
# tag's engine built as C (gcc) and through the current engine built as C++ (g++), and compare every sample.
set -euo pipefail
cd "$(dirname "$0")/.."
TAG=${TAG:-clementine-xt-v0.9.7}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
git archive "$TAG" src | tar -x -C "$T"
cp ~/mpc-vst-plugins/wrapper/engine.h "$T/src/engine.h" 2>/dev/null || cp src/vendor/engine.h "$T/src/engine.h"
gcc -O2 -w -I"$T/src" -o "$T/ref" tests/render_hash.c $(ls "$T"/src/*.c) -lm
g++ -O2 -w -std=c++17 -Isrc -o "$T/new" -x c++ tests/render_hash.c src/c_*.cpp -lm
a=$("$T/ref"); b=$("$T/new")
echo "released (C):   $a"; echo "current (C++):  $b"
[ "$a" = "$b" ] && echo "BIT-EXACT" || { echo "DIFFERENT"; exit 1; }

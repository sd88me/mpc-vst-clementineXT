#!/usr/bin/env bash
# Offline host test of the SDK front end with the real engine, under ASan + UBSan (g++; no device, no ROM needed).
set -euo pipefail
cd "$(dirname "$0")/.."
SDK="${MPC_SDK:-$HOME/mpc-vst-plugins/vendor/mpc-plugin-builder-sdk}"
python3 tools/gen_sdk_params.py --check || python3 tools/gen_sdk_params.py
mkdir -p build/t
g++ -std=c++17 -O1 -g -fsanitize=address,undefined -fno-sanitize=shift,float-cast-overflow -fno-omit-frame-pointer -w \
    -I"$SDK/framework" -Isrc -DCLEM_TEST -o build/t/host_test tests/host_test.cpp src/*.cpp -lpthread -ldl -lm
ASAN_OPTIONS=detect_leaks=0 build/t/host_test tests/legacy

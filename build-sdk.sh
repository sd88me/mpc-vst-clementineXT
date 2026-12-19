#!/usr/bin/env bash
# Build Clementine-XT 2 on the Akai MPC Plugin SDK: native test build + arm32 (Force) + arm64 (Live III), into
# build/sd88me - VST - Clementine-XT/ (the 1.x folder name, so an in-place upgrade keeps the user's ROMS and favourites).
# MPC_SDK: the SDK checkout (default: the copy vendored in ../mpc-vst-plugins).
#   ./build-sdk.sh          build all targets
#   ./build-sdk.sh test     offline ASan/UBSan host test (tests/run.sh), then build + the SDK's host simulator
#   ./build-sdk.sh beta     a "Clementine-XT 2 Beta" (uid ClmB) that installs next to the release
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
SDK="${MPC_SDK:-$HOME/mpc-vst-plugins/vendor/mpc-plugin-builder-sdk}"
[ -f "$SDK/tools/build.py" ] || { echo "MPC_SDK has no tools/build.py" >&2; exit 1; }
python3 "$here/tools/freeze_params.py"
python3 "$here/tools/gen_sdk_params.py"
if [ -f "$here/tools/make_tui.py" ]; then python3 "$here/tools/make_tui.py"; fi
UI=(--no-ui); [ -d "$here/skins" ] && UI=()
if [ "${1:-}" = beta ]; then
  # "Clementine-XT 2 Beta" (uid ClmB): a staging project with its own plugin.json, so it installs next to the release.
  stage="$here/build/beta-project"; rm -rf "$stage"; mkdir -p "$stage"
  ln -s "$here/src" "$stage/src"; [ -d "$here/skins" ] && ln -s "$here/skins" "$stage/skins"
  python3 - "$here/plugin.json" "$stage/plugin.json" <<'PY'
import json, sys
m = json.load(open(sys.argv[1]))
m.update(name="Clementine-XT 2 Beta", uid="ClmB", file32="VST/clementine2beta-arm32.so", file64="VST/clementine2beta-arm64.so")
json.dump(m, open(sys.argv[2], "w"), indent=2)
PY
  python3 "$SDK/tools/build.py" "$stage" "${UI[@]}" --define 'CLEM_NAME="Clementine-XT 2 Beta"' --define "CLEM_UID='C','l','m','B'"
  exit
fi
if [ "${1:-}" = test ]; then "$here/tests/run.sh"; fi
python3 "$SDK/tools/build.py" "$here" "${UI[@]}"
# Sounds mode tile + Track Edit icon (MPC Plugin SDK 1.2, docs/plugin-images.md): browser_images/ -> Plugin Skins/browser_images/ (older SDK build.py does not copy them)
if [ -d "$here/browser_images" ]; then
  sk="$here/build/$(python3 -c 'import json,sys;m=json.load(open(sys.argv[1]));print(m["manufacturer"]+" - VST - "+m["name"])' "$here/plugin.json")/Plugin Skins"
  mkdir -p "$sk/browser_images"; cp "$here"/browser_images/*.png "$sk/browser_images/"
fi
if [ "${1:-}" = test ]; then
  # a scratch plugin folder: the test's RANDOM and +FAV write next to the plugin
  scratch="$(mktemp -d)"; trap 'rm -rf "$scratch"' EXIT
  native="$(ls "$here"/build/native/*.so | head -1)"
  MPC_PLUGIN_FOLDER="$scratch" "$SDK/.sdk-tools/host_sim" "$native" test --notes 60,64,67 --wav "$here/build/test.wav"
fi

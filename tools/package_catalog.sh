#!/usr/bin/env bash
# The release zips, from the release build (build/sd88me - VST - Clementine-XT, made by ./build-sdk.sh):
#   dist/Clementine-XT-<ver>-mpc-armv7.zip, -mpc-aarch64.zip   install.sh / uninstall.sh per CPU (mpc-vst-plugins tools/release.py); the .so
#                                      keeps its 1.x name clementine_xt.so at the folder root, so an install upgrades 0.9.x in place
#   dist/Clementine-XT-<ver>-mpc-sdk.zip   the one plugin folder for "VST2 Plugins" (tools/sdk_zip.py)
#   dist/Clementine-XT-<ver>-SHA256SUMS.txt
# User data, kept on upgrade and uninstall: ROMS/ (your ROM and sound banks) and favourites.dat. No ROM or bank is ever packed.
# MPC_VST: an mpc-vst-plugins checkout with tools/release.py, catalog_check.py and sdk_zip.py.
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
MPC_VST="${MPC_VST:-$HOME/mpc-vst-plugins}"
[ -f "$MPC_VST/tools/release.py" ] && [ -f "$MPC_VST/tools/sdk_zip.py" ] || { echo "need mpc-vst-plugins with tools/sdk_zip.py (MPC_VST)" >&2; exit 1; }
DIR="sd88me - VST - Clementine-XT"; SRC="$here/build/$DIR"
[ -f "$SRC/VST/clementine_xt-arm32.so" ] && [ -f "$SRC/VST/clementine_xt-arm64.so" ] || { echo "missing $SRC: run ./build-sdk.sh first" >&2; exit 1; }
VER=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["version"])' "$SRC/plugin.json")
python3 -c 'import json,sys; m=json.load(open(sys.argv[1])); sys.exit(0 if m["uid"]=="ClmT" and m["name"]=="Clementine-XT" else "not the release identity")' "$SRC/plugin.json"
out="$here/dist"; mkdir -p "$out"; rm -f "$out/Clementine-XT-$VER"-*
for pair in "arm32:armv7:file32" "arm64:aarch64:file64"; do
  IFS=: read -r so arch key <<<"$pair"
  st="$here/build/catalog/$arch"; rm -rf "$st"; mkdir -p "$st/$DIR"
  cp -r "$SRC/Plugin Skins" "$SRC/version.xml" "$st/$DIR/"
  cp "$here/LICENSE" "$st/$DIR/"
  python3 - "$SRC/plugin.json" "$st/$DIR/plugin.json" "$key" <<'PY'
import json, sys
m = json.load(open(sys.argv[1]))
m.pop("file32", None); m.pop("file64", None)
m[sys.argv[3]] = "clementine_xt.so"
json.dump(m, open(sys.argv[2], "w"), indent=2)
PY
  cp "$SRC/VST/clementine_xt-$so.so" "$st/clementine_xt.so"
  printf '<PLUGIN name="Clementine-XT" descriptiveName="Clementine-XT" format="VST" category="Synth" manufacturer="sd88me" version="%s" file="clementine_xt.so" uid="436c6d54" isInstrument="1" fileTime="0" infoUpdateTime="0" numInputs="0" numOutputs="2" isShell="0"/>\n' "$VER" > "$st/entry.xml"
  # nothing of the user's or the instrument maker's may ride along
  if find "$st" -type f | grep -i -E '/roms/|\.(bin|syx|mid|rom)$|favourites'; then echo "refusing: user files in the package" >&2; exit 1; fi
  python3 "$MPC_VST/tools/release.py" --so "$st/clementine_xt.so" --skin "$st/$DIR" --entry "$st/entry.xml" --version "$VER" \
    --user-data ROMS --user-data favourites.dat --user-files "$here/userfiles.json" \
    --repo sd88me/mpc-vst-clementineXT --license GPL-3.0-only --id clementine-xt \
    --about "Wavetable synthesizer in the style of the Microwave II/XT, with your own ROM and sound banks." \
    -o "$st/dist"
  cp "$(ls "$st/dist"/*.zip)" "$out/Clementine-XT-$VER-mpc-$arch.zip"
  python3 "$MPC_VST/tools/catalog_check.py" "$out/Clementine-XT-$VER-mpc-$arch.zip" --catalog --require-portable \
    --expect-id clementine-xt --expect-repo sd88me/mpc-vst-clementineXT
done
python3 "$MPC_VST/tools/sdk_zip.py" "$out/Clementine-XT-$VER-mpc-sdk.zip" "$out/Clementine-XT-$VER-mpc-armv7.zip" "$out/Clementine-XT-$VER-mpc-aarch64.zip"
(cd "$out" && sha256sum Clementine-XT-"$VER"-mpc-*.zip > "Clementine-XT-$VER-SHA256SUMS.txt")
ls -la "$out"/Clementine-XT-"$VER"-*

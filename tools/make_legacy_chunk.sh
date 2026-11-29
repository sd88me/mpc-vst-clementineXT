#!/usr/bin/env bash
# Writes tests/legacy/*.chunk: the state text the RELEASED build (tag clementine-xt-v0.9.7) saves in a project, made by that tag's own
# engine through the same calls the wrapper makes (get_param "state"). Only the built-in ROM-free presets are used, so the files are safe to
# commit. Needs gcc; the tag must be present locally.
set -euo pipefail
cd "$(dirname "$0")/.."
TAG=${TAG:-clementine-xt-v0.9.7}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
git archive "$TAG" src | tar -x -C "$T"
cat > "$T/mk.c" <<'C'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "engine.h"
int main(int argc, char **argv) {
    const mpc_engine_t *e = mpc_engine(); char buf[2048];
    for (int i = 1; i + 1 < argc; i += 2) {              /* program, then key=value edits separated by ',' */
        void *h = e->create(NULL); e->set_param(h, "program", argv[i]);
        char *ed = strdup(argv[i + 1]);
        for (char *t = strtok(ed, ","); t; t = strtok(NULL, ",")) { char *q = strchr(t, '='); if (q) { *q = 0; e->set_param(h, t, q + 1); } }
        if (e->get_param(h, "state", buf, sizeof buf) > 0) printf("%s\n", buf);
        e->destroy(h);
    }
    return 0;
}
C
gcc -O1 -w -I"$T/src" -I"${MPC_VST:-../mpc-vst-plugins}/wrapper" -o "$T/mk" "$T/mk.c" $(ls "$T"/src/*.c) -lm
mkdir -p tests/legacy
"$T/mk" 0 "" > tests/legacy/preset0.chunk
"$T/mk" 3 "f1_cutoff=90,f1_reso=40,osc1_detune=20,arp_on=1" > tests/legacy/preset3_edited.chunk
"$T/mk" 11 "volume=100,fx_type=2,glide_on=1" > tests/legacy/preset11_edited.chunk
wc -c tests/legacy/*.chunk

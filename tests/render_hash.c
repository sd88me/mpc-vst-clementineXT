/* Renders the 12 built-in sounds (notes, a chord, a few parameter edits) through the engine's own API and prints a hash of every sample.
 * Built twice by tests/engine_bitexact.sh: the released tag's engine as C, and the current engine as C++ (the SDK build): the hashes must match. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "engine.h"
int main(void) {
    const mpc_engine_t *e = mpc_engine(); uint64_t h = 1469598103934665603ULL; long n = 0; char pg[16];
    for (int p = 0; p < 12; p++) {
        void *s = e->create(NULL); snprintf(pg, sizeof pg, "%d", p); e->set_param(s, "program", pg);
        uint8_t on[3][3] = {{0x90, 48, 100}, {0x90, 55, 90}, {0x90, 64 + p, 110}};
        for (int k = 0; k < 3; k++) e->midi(s, on[k], 3);
        int16_t out[256];
        for (int b = 0; b < 400; b++) {
            if (b == 100) e->set_param(s, "f1_cutoff", "40");
            if (b == 200) e->set_param(s, "osc1_detune", "100");
            if (b == 300) { uint8_t off[3] = {0x80, 48, 0}; e->midi(s, off, 3); }
            e->render(s, out, 128);
            for (int i = 0; i < 256; i++) { h ^= (uint16_t)out[i]; h *= 1099511628211ULL; n++; }
        }
        e->destroy(s);
    }
    printf("%ld samples, hash %016llx\n", n, (unsigned long long)h);
    return 0;
}

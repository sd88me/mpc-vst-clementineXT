# Vendored code

Third-party source committed into this repo (never fetched at build time; mpc-vst-plugins docs/PORTING.md).
For each entry: upstream URL, exact commit, licence, and every local change.

| Component | Upstream | Commit | Licence | Local changes |
|---|---|---|---|---|
| src/vendor/engine.h | https://github.com/sd88me/mpc-vst-plugins `wrapper/engine.h` (our own file) | 8d53aa8 | same licence as that repo | none; `src/engine.h` forwards to it so the engine C files build without the wrapper's include path |

Candidates (docs/DESIGN.md section 10): sst-filters / sst-basic-blocks (GPL-3.0), simde (MIT),
schwung-tablor pieces (BSD-3-Clause), gearmulator ROM/OS parsing and parameter value texts (GPL-3.0).

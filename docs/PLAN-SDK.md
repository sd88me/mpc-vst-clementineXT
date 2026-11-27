# Clementine-XT 2: port to the Akai MPC Plugin SDK (branch rev-sdk)

Method: ~/mpc-vst-plugins-postlaunch/docs/SDK-PORTING.md. Examples: Welle, Acid, Crate Digger (branch rev-sdk).

## Identity (frozen from the released build, clementine-xt 0.9.7, tag clementine-xt-v0.9.7)
- Name `Clementine-XT`, uid `ClmT`. `plugin.json` is version 2.0.0 (the release is held).
- 334 VST parameters: 261 engine parameters (`vst/params.json`, `vst/params.lock`) then 73 popup flags `<key>__open` appended by the
  1.x wrapper for the layout's pick-lists. `params.lock` (repo root) holds all 334 in order; `tools/freeze_params.py` checks it.
  New parameters are only appended after them. The popup flags stay as inert, hidden, non-automatable slots (a saved project refers to
  parameters by index); the SDK skin uses one new `ui_open` instead.
- A project saves the engine state text `P<program> <512 hex digits of the 256-byte SDATA block>` (wrapper effGetChunk, engine key
  `state`) plus the host's parameter values. `tests/legacy/*.chunk` are real chunks made by the 0.9.7 engine
  (`tools/make_legacy_chunk.sh`, built-in ROM-free presets only). The new build must load all three.

## Status log
- 2026-11-27: branch rev-sdk from origin/main (f2d55e1 = 0.9.7 + README); params frozen; legacy chunks written.

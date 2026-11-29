# Controls review against JV-880 PR #22 (2026-11-13)

Lessons from sd88me/mpc-vst-jv880 PR #22 (patch/bank controls), checked against this port. Not yet fixed or tested on hardware.

Background, measured on an MPC One+: a Q-Link tick moves the host value by 1/128 of the range. While the host keeps moving a param the worker holds its read-back for 300 ms, so the host value can run ahead of the engine. After a read-back the Q-Link sometimes carries on from its own old value (about 30% of the time).

## Findings

Clementine-XT is on the 1.x wrapper route (vst/params.json and layout.conf, built by mpc-vst-plugins' build_port.sh), so the control logic lives in the shared wrapper, not in this repo. Review the wrapper (mpc-vst-plugins) for these, then re-test here:

1. **Tile held state:** do bank/patch tiles that the engine switches off keep a held flag and drop the next tap?
2. **Stepped values:** `bank` is 0..23 (fine). Does the patch/program param span a large range that a Q-Link skips through?
3. When this port moves to the SDK route, start from JV-880's front end after PR #22 (`ahead_`/`stale_` turn logic, `preset_step`, tile read-back), not Xenia's older copy.

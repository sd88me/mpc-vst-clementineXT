# Clementine-XT

💬 Questions or feedback? Join the [Open MPC Discord](https://discord.gg/sRRysZSgu3).

> **MPC OS.** 2.x of the plugin needs **MPC OS 3.x**; its screen does not work on MPC OS 2.x. The
> [catalog](https://sd88me.github.io/mpc-vst-plugins/) shows which MPC OS each release works on.

A wavetable synthesizer for Akai MPC OS standalone devices (Force, MPC Live / Live II, One, X, Key 61), built as a native VST2
instrument with its own screen skin and Q-Link pages. It plays the way the Waldorf Microwave II and Microwave XT did: two wavetable
oscillators with FM, sync and ring modulation, thirteen filter types, a 16-slot modulation matrix with modifiers, an arpeggiator and a
chain of effects, in ten voices at the original's 40 kHz internal rate. It loads the instrument's own `.syx` sound banks.

*Clementine-XT is an independent project. The XT in the name is a nod to the Microwave XT (and, like Surge XT, reads as "extended").
It is not affiliated with or endorsed by Waldorf. See [Acknowledgements](#acknowledgements-and-legal).*

<img width="820" alt="Clementine-XT, the PLAY page" src="docs/img/clementine-xt.png" />

| | |
|---|---|
| <img width="400" alt="SOUNDS page: bank and sound tiles" src="docs/img/sounds.png" /> | <img width="400" alt="ENV page: the wave envelope picture" src="docs/img/envelope.png" /> |
| <img width="400" alt="WAVE page" src="docs/img/wave.png" /> | <img width="400" alt="FILTER page" src="docs/img/filter.png" /> |
| <img width="400" alt="Modulation matrix, slots 1-8" src="docs/img/mod.png" /> | <img width="400" alt="Naming a favourite on the on-screen keyboard" src="docs/img/save-keyboard.png" /> |

*Screenshots from an MPC Live III, with the owner's own ROM loaded.*

## What you need

- An MPC OS standalone device: Force, MPC Live / Live II / Live III, One, X or Key.
- The OpenMPC Plugin Manager, root (SSH) access, or an MPC OS that loads plugin folders from `VST2 Plugins`. Installing plugins this
  way is unofficial, so back up first and use it at your own risk. 2.0 has been tested on a Force and an MPC Live III; the other
  models are untested.
- **Optional but recommended: your own copy of the Microwave II ROM.** The plugin does not include one (see below). Without it you get
  12 built-in sounds on an original set of wave tables; with it you get the real waves and can load the instrument's factory banks.

## Install

Pick one way:

- **OpenMPC Plugin Manager:** install Clementine-XT from it. Its **Your ROMs and files** step can then add your ROM and sound banks.
- **Install script over SSH:** download the zip for your device (`-mpc-armv7.zip` for Force, Live, Live II, One, X and Key;
  `-mpc-aarch64.zip` for 64-bit MPCs such as the Live III), unzip it, copy the folder to the device and run
  `sh install.sh` there. It stops MPC (save your project first), keeps your own files, and starts MPC again. `INSTALL.md` in the zip
  has the details and how to uninstall.
- **By hand, on an MPC OS that reads `VST2 Plugins`:** unzip `-mpc-sdk.zip` and copy the folder `sd88me - VST - Clementine-XT` into
  `VST2 Plugins` at the root of a drive, then restart the MPC. When upgrading by hand, keep your `ROMS` folder and `favourites.dat`.

Then, on a track, add **Clementine-XT** from the plugin browser.

**Upgrading from 0.9.x.** It is the same plugin to the MPC, so projects keep their track and sound, and the installers keep your
`ROMS` folder. The new screen groups sound banks differently (see below), so automation recorded on the **Bank** control in 0.9.x
may select another bank.

## Your ROM and sound banks

The plugin makes a folder called `ROMS` inside its own folder (`sd88me - VST - Clementine-XT/ROMS/`) on first load. Everything of
your own goes there; the installers leave it alone. The Plugin Manager's **Your ROMs and files** step checks each file before
copying it (the rules are in `userfiles.json`).

- **Waves and wave tables:** your Microwave II ROM dump, either the two 128 KB chip images (any `.bin` names) or one 256 KB image.
  Add a fresh instance and the 506 original waves and the factory wave tables load. Tables 28–51 are computed by the plugin itself.
- **Factory sounds:** with the ROM in place the plugin decodes the 256 factory sounds from it and offers them as **XT Factory**.
- **Sound banks:** any Microwave II/XT `.syx` file (one sound or a whole bank dump), named after the file. As on the instrument, a
  file is two banks of 128 sounds, **A** and **B**.
- **No ROM:** the built-in bank (12 sounds) plays on an original open set of wave tables.

You must own the instrument or have the right to use its ROM. The project does not provide it and will not help find it.

## Using it

Each tab has sub-pages of four Q-Link groups; the Q-Links always control the page you are looking at.

| Tab | What is on it |
|---|---|
| **PLAY** | The sound display, the four Play knobs and what each controls, effect, voice mode, glide, volume, pan, chorus, **Random**, **Save** and **Delete** |
| **SOUNDS** | Bank tiles (with a bank pager) and 28 sound tiles a page; **Random**, **Save**, **Delete** |
| **OSC** | Oscillators 1 and 2, wave table, aliasing, time quantisation, clipping, accuracy |
| **WAVE** | Wave 1 and Wave 2 and the mixer |
| **FILTER** | Filter 1 (13 types), Filter 2, filter envelope, amp envelope |
| **ENV** | Pictures of the wave envelope and the free envelope with their times, levels and loops |
| **LFO ARP** | Two LFOs and the arpeggiator |
| **MOD 1-8, MOD 9-16** | The modulation matrix |
| **MODIFIERS** | The four modifiers and the control delay |

**Sounds and favourites.** A bank has sounds 1-128, one per Q-Link step. **Sound** can be automated. **Random** picks a bank and a
sound. **Save** opens a keyboard: name the sound you are playing (up to 16 characters) and it joins the MPC's **Preset** list, which
holds 64 favourites. **Delete** removes the favourite picked in that list. Favourites are kept in `favourites.dat` in the plugin folder.

**Play knobs.** Every sound chooses four parameters to put under four knobs, as on the instrument. The four parameter pop-ups choose
them, and the knobs turn whichever parameter you picked. Controls W–Z can be assigned too; they feed the modulation matrix.

**MIDI.** Notes, pitch bend, mod wheel, aftertouch, sustain, breath and foot follow the XT's controller map; most sound parameters
answer to their controller numbers. With the arpeggiator tempo set to extern it follows the MPC's tempo.

**Saving.** The sound you are playing is stored with the project, so a project reloads as you left it.

## How it is built, and how close it is to the original

Clementine-XT is **not an emulation of the instrument's firmware or ROM**. It is a new engine in portable C (no JUCE, no 64-bit-only
code, so it runs on the 32-bit ARM devices) built around the Microwave XT's own data model, then tuned against the real firmware's output.

**Design**

- **The XT's sound format.** A sound is the XT's 256-byte parameter block (`.syx` single sounds and bank dumps load and save as they are),
  so every parameter has the original's range, meaning and MIDI controller number.
- **Waves as the instrument holds them.** A wave is 128 signed 8-bit samples, read through the instrument's mip levels and 64-slot wave
  tables, so the stepped, slightly aliased character comes from the same data rather than from an imitation of it. The 506 original waves and the
  factory tables are read at runtime from *your* ROM dump; without one, 12 open wave tables stand in.
- **The original's rate.** Voices run at the XT's 40 kHz internal rate and are resampled to the host's 44.1 kHz, so aliasing falls where it did on
  the hardware. Ten voices, as on the XT.
- **Signal path in the XT's order.** Two wavetable oscillators (FM, sync, ring modulation, noise, external input) into the mixer, Filter 1
  (13 types) and Filter 2, amplifier, pan, then the effect and chorus; four envelopes (filter, amplifier, wave, free), two LFOs, the
  16-slot matrix with four modifiers and the control delay, glide, poly / mono / dual / unison allocation, and the arpeggiator.
- **Real-time friendly.** Slow-moving values are computed every 8 samples per voice and every table is built when the plugin is created, never
  on the audio thread. [docs/DESIGN.md](docs/DESIGN.md) has the details.

**How the accuracy was checked**

The original firmware was run offline on a desktop computer, with its own ROM, as a reference rig. Test sounds were rendered through both it
and this engine at 40 kHz and compared: pitch, spectrum, level, envelope timing and modulation. That rig is a development tool only; it is
never shipped and none of its output is in this repository. What the measurements found
([docs/CALIBRATION.md](docs/CALIBRATION.md) has each one):

- Oscillator pitch matches to 0.0 cents, and the harmonic content of a wave follows the original's.
- Of the 248 comparable factory sounds, 183 are within 3 dB of the original's level and 221 within 6 dB (mean spectral band error 13 dB).
- The modulation matrix and LFOs, mixer sources, wave and free envelopes, voice allocation, glide, the arpeggiator and the effects were each
  measured and fitted. Filter 1 types 0-4, 7, 10 and 11 are fitted to the original's responses; 20 of the 24 computed wave tables reproduce it.

So it is faithful in structure and close in sound, not identical. The remaining differences are listed under
[Known limitations](#known-limitations), and none of this has been judged by anything but measurement and a few ears.

**Numbers**

| | |
|---|---|
| Polyphony | 10 voices (mono, dual and unison modes use them) |
| Internal rate | 40 kHz, resampled to 44.1 kHz; MPC block size 128 |
| Oscillators | 2 wavetable oscillators, 506 waves, 64-slot tables, 8-bit stepped waves, FM, sync, ring mod, noise, external input |
| Filters | Filter 1: 13 types; Filter 2: 6 dB low or high pass |
| Modulation | 16 matrix slots, 4 modifiers, 2 LFOs, 4 envelopes, control delay |
| Effects | the XT's ten effect types plus chorus |
| CPU on a Force | about 14-16 % (p99) with 8-16 voices held, about 25 % sweeping the Q-Links ([docs/PERFORMANCE.md](docs/PERFORMANCE.md), measured with 0.9.7; the engine is unchanged) |
| Code | C engine, C++ front end, GPL-3.0-only, in `src/` |

## Performance

On a Force, a dense-chord benchmark used about 15 % of the CPU at its busiest moments (about 22 % while sweeping the Q-Links), which
the benchmark script rates as a warning, not a problem (measured with 0.9.7; the engine is unchanged). See [docs/PERFORMANCE.md](docs/PERFORMANCE.md).

## Known limitations

- Four of the 24 computed wave tables (43, 46, 50 and 51) and the user tables are stand-ins, and some of the filter types
  (waveshaper, FM, S&H, band stop) are approximations. About three quarters of the factory sounds are within 3 dB of the original in level.
  The measurements are in [docs/CALIBRATION.md](docs/CALIBRATION.md).
- Several effects are approximate (wah sensitivity, mod delay depth), and the arpeggiator's hold mode, user pattern and a few edge cases
  differ from the original.
- Free-running oscillator phase makes two oscillators at the same pitch add up differently from note to note, as on the original, but not
  the same way in every sound.
- VST2 only.

## Troubleshooting

- **The plugin doesn't appear after install:** restart MPC and run the installer again.
- **The waves sound plain / the factory banks are missing:** the ROM or `.syx` files are not in `ROMS`, or the ROM files are not the
  expected size (128 KB each, or 256 KB combined). Add a fresh instance of the plugin after copying them.

## Acknowledgements and legal

Clementine-XT exists because of the Waldorf Microwave II and Microwave XT. Its sound engine is original C code, measured against the
instrument's behaviour, and it reads the instrument's waves from your own ROM at runtime. **No ROM, wave, sound bank, logo or panel art
of the original is included in this repository or its releases.** Waldorf and Microwave are trademarks of their owners. This project
is independent and not affiliated with or endorsed by Waldorf.

Packaged with the [mpc-vst-plugins](https://github.com/sd88me/mpc-vst-plugins) tools for native MPC OS plugins.

## Other platforms

A Schwung (Ableton Move) version lives in its own repo, [sd88me/schwung-clementineXT](https://github.com/sd88me/schwung-clementineXT). It reuses this engine (a copy, refreshed from here) and has not run on a Move yet.

## Building from source

You need Python 3 with Pillow and a checkout of the MPC plugin builder (`MPC_SDK`, by default the copy vendored in
`../mpc-vst-plugins`). `./build-sdk.sh test` runs the offline tests and builds both CPUs; `tools/package_catalog.sh` makes the release
zips. [docs/PLAN-SDK.md](docs/PLAN-SDK.md), [docs/DESIGN.md](docs/DESIGN.md) and [docs/CALIBRATION.md](docs/CALIBRATION.md) have the rest.

## Licence

GPL-3.0-only (see `LICENSE`). Vendored third-party code, if any, is listed in `src/VENDORED.md`.

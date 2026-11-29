# mda VIBE

![mda VIBE](firmware/mda-vibe/icon.png)

An mda-inspired keyboard and effects rack for [VIBE FM](https://github.com/Vibe-FM-SDK/vibe-fm-sdk). It ships the original mda Piano and ePiano sample ROMs, ports the mda Piano, ePiano, DX10, subSynth and JX10 DSP, and adds a Leslie-style two-rotor cabinet, a fixed-memory colour rack plus mda vocoder and talkbox processors. Keys, MIDI notes, pads and the built-in demo play immediately; every parameter is automatable and every display control is reachable with DATA + ENTER.

The audio runs in its own flow (`VIBE_PARALLEL_AUDIO`). Control changes are published as atomic integer snapshots and notes cross a single-writer/single-reader queue. The audio path uses no libc maths, no heap, no storage and no host calls.

## Sound

- **GRAND** — the original mda Piano ROM, with decay, release, hardness, muffle, velocity curves, stereo spread, polyphony, fine, random and stretch.
- **E.PIANO** — the original mda ePiano ROM, with its baked-in constructor crossfade, plus tremolo, modulation and overdrive.
- **SUB BASS** — the mda DX10 voice one octave down through the mda subSynth effect (distort, divide, invert or key oscillator).
- **FM DX** — the mda DX10 two-operator FM synthesiser with its 32 factory programs.
- **JX10** — the mda JX10 eight-voice sinc-oscillator synth: oscillator mix and detune, glide, state-variable filter, amplifier envelope, LFO/vibrato and 64 program slots. All 52 original mda patches are kept; the 12 slots the original left blank are filled with derived variants. Note on is immediate; CC 64 sustain, pitch bend and aftertouch are routed to the engine.
- **Rack FX** — fixed-memory Schroeder room, saturation, two-rotor Leslie, phaser, chorus, flanger, tremolo, auto-pan, ring mod, bit crush and ping-pong/tape echo.
- **Vocoder / Talkbox** — the mda 8/16-band vocoder and LPC talkbox, grouped on their own **VOX FX** tab in the Editor. `Voc Mod In` / `Talk Mod In` choose **IN 1** or **IN 2**; if the host supplies no audio input, the instrument output is used instead so the effects remain audible. Both default to a completely neutral mix.
- **136 factory programs** — 8 mda Piano, 24 mda ePiano (5 originals plus 19 derived examples), 8 sub bass, 32 mda DX10 and 64 mda JX10 slots, stored as read-only generated C tables. Applying a preset copies values into the published parameters; the original tables are never edited.

There are no runtime sample loads, media dependencies or impulse responses: the sample sets are embedded in the firmware (about 1.97 MiB of int16 data).

The rack is active with neutral wet defaults, so the tuned dry engines are unchanged until an effect is turned up. Rotor, phaser and chorus rates are published controls; the original FX parameter ids 55–72 are unchanged. The JX10 controls occupy ids 76–99, the vocoder 100–108 and the talkbox 109–113. With only the input processors enabled, the colour stages and their final limiter are skipped, so the dry instrument path is left alone.

## Controls

| Control | Action |
|---|---|
| 25 keys / MIDI notes | Play the selected engine; keys are heard immediately |
| Pads 1–16 | Audition a note and choose a factory program in the current engine |
| K1–K6 | SOUND · ENV · LFO · ARP · FX · SEQ pages |
| Encoders 1–4 | The four values shown in the panels on the open page |
| Encoders A / B | Change page / step program |
| F1 / F6 | Next page / save the current state into the DAW project |
| F2 / F4 | Previous / next factory program |
| F3 / PLAY | Start or stop the built-in demo; loops by default |
| F5 / HOME | Show the controls overview; press again to close |
| DATA + ENTER | FOCUS: turn DATA to walk the displayed values, press ENTER to select |
| REC / STOP | Panic: all notes off |

State is saved as a fixed array of published parameter values under `mda-vibe-state`. `VIBE_EV_SAVE` writes it immediately when the DAW saves a project.

## Editor

The standard declarative Editor has seven tabs — PRESETS, PERFORMANCE, VOICE, ENVELOPE, MODULATION, JX10 and RACK FX; the SDK allows up to eight. RACK FX is split into seven category cards: SPACE (room), DRIVE (saturation and bit crush), ROTARY (Leslie), MOD (phase, chorus, flange, trem, pan and ring), TIME (echo), VOCODER and TALKBOX. JX10 controls are grouped on their own tab under OSC, GLIDE, VCF, ENV and LFO cards. The firmware also ships an optional custom page in `firmware/mda-vibe/editor/`. It talks only through `window.vibe` and is never required to play: it adds a per-engine program browser (including all 64 JX10 slots), two-octave keyboard, live device display and one-click demo/FX/panic/save commands.

On the hardware, everything works without the page. In the plugin, **CUSTOM · STANDARD** always restores the standard cards.

## Build and validate

From Windows PowerShell:

```powershell
./scripts/build.ps1
```

Or from a POSIX shell with Zig 0.13.0 on the PATH:

```sh
sh sdk/tools/build.sh ../firmware/mda-vibe
node sdk/tools/vibe-check.mjs sdk/build/mda-vibe.wasm --manifest firmware/mda-vibe/firmware.json
```

Drop `sdk/build/mda-vibe.zip` onto the VIBE FM VST window. The zip contains the `.wasm`, `firmware.json`, the icon and the `mda-vibe.editor/` page.

Scripted renders are in `firmware/mda-vibe/wasmtest*.json`. `wasmtest` writes into an existing folder; generate the modulation fixtures and make every output folder first:

```sh
python3 tools/make_test_inputs.py
for t in test engines fx demo keys dx-vibrato pitch midi-grand midi-epiano \
         jx10 vocoder talkbox input-fallback; do
  mkdir -p sdk/build/mda-vibe-$t
  node sdk/tools/wasmtest.mjs sdk/build/mda-vibe.wasm \
    firmware/mda-vibe/wasmtest-$t.json sdk/build/mda-vibe-$t
done
```

`wasmtest-fx.json` plays the rack one effect at a time — dry reference, room, solid/tube drive, bit crush, ring, phaser, chorus, flanger, tremolo, auto-pan, both rotor speeds, both echo types — then a combined rack pass. It also drives the appended `fx_rotary_drive`, `fx_phaser_rate` and `fx_chorus_rate` parameters.

`wasmtest-keys.json` exercises the real 25-key path: key 0 is MIDI 48 / C3 and key 12 is MIDI 60 / C4.

`wasmtest-jx10.json` plays four factory JX10 programs and exercises sustain CC 64. `wasmtest-vocoder.json` and `wasmtest-talkbox.json` feed the generated IN 1 / IN 2 fixtures through both processors and return to neutral; `wasmtest-input-fallback.json` runs both processors with no inputs at all. `check_new_fx.py` compares their stable sustained windows for level, spectrum and a neutral return:

```sh
python3 tools/check_new_fx.py sdk/build
```

`wasmtest-dx-vibrato.json` plays the same isolated DX voice with `dx_vibrato` at 0 and then at 1. `check_dx_vibrato.py` compares their zero-crossing rates: the mda DX10 scales that parameter by `0.001 * value²`, so even the maximum setting must stay in the same pitch region as the off setting. This catches the old bug where the raw 0..1 value made the carrier buzz near Nyquist.

```sh
python3 tools/check_dx_vibrato.py sdk/build/mda-vibe-dx-vibrato/audio.wav
```

A focused pitch check renders MIDI 48, 60 and 72 on both ROM engines with fine/random/stretch neutralised:

```sh
python3 tools/check_pitch.py sdk/build/mda-vibe-pitch/audio.wav
```

All six notes report 0 cents (GRAND 48 within the 10-cent scan step) at 44.1, 48 and 96 kHz. A full MIDI-keyboard check plays every note through the SDK's real MIDI note-on/note-off path (event type 5) with factory program 0 and octave/transpose at zero. It compares GRAND and E.PIANO against equal temperament, note by note:

```sh
python3 tools/check_all_notes.py sdk/build/mda-vibe-midi-grand/audio.wav
python3 tools/check_all_notes.py sdk/build/mda-vibe-midi-epiano/audio.wav
```

`check_all_notes.py` checks MIDI 9–127 by default; MIDI 0–8 have no usable grand ROM sample.

`vibe-check` does not vary the sample rate or block size in its first stage. `check_blocks.mjs` fills that gap: it cycles through 1–256 frame blocks at 44.1, 48 and 96 kHz, with and without live IN 1 / IN 2, and fails on any non-finite or silent output.

```sh
node tools/check_blocks.mjs sdk/build/mda-vibe.wasm
```

## Layout

```text
firmware/mda-vibe/       the firmware: C, generated ROMs, presets, icon, Editor page
tools/make_data.py       regenerates the two sample arrays from _mda-reference
tools/make_presets.py    regenerates the read-only factory preset tables, including 19 ePiano variants and 64 JX10 slots
tools/make_test_inputs.py generates the 48 kHz IN 1 / IN 2 fixtures used by wasmtest
tools/make_icon.py       regenerates icon.png with the Python standard library
tools/check_pitch.py     checks the dry ROM pitch render from wasmtest-pitch.json
tools/check_all_notes.py checks every MIDI note in the raw-MIDI GRAND/E.PIANO renders
tools/check_dx_vibrato.py checks the DX vibrato range from wasmtest-dx-vibrato.json
tools/check_new_fx.py    checks JX10, vocoder, talkbox and no-input fallback renders
tools/check_blocks.mjs   checks 44.1/48/96 kHz and 1..256 frame blocks with and without inputs
sdk/                     vendored VIBE FM SDK, pinned by scripts/fetch-sdk.sh
_mda-reference/          local mda source checkout; ignored, not needed to build
```

No git history, release, push or review is included here; this is a working firmware tree.

## Credits and licence

DSP, sample ROMs and factory presets are copyright (c) 1999–2008 **Paul Kellett** and used under the MIT licence in [`firmware/mda-vibe/LICENSE-MDA.txt`](firmware/mda-vibe/LICENSE-MDA.txt). The VIBE FM port, the parameter mapping, the fixed-memory rack extensions and the Editor page are Apache-2.0. The VIBE FM SDK is Apache-2.0, copyright Sven Trogus.

Built with the VIBE FM SDK; VIBE FM is a trademark of its owner.

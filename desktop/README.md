# Sixteen04 for the desktop (CLAP)

The same Sixteen04 engine as the MPC plugin — sequencer, eight voices, patchbay, presets — as a CLAP plugin for
Bitwig Studio, MorningDAW, Reaper and other CLAP hosts, with the Surge synth team's open-source filters and effects.

## Build and install (Linux, x86-64)

```sh
git submodule update --init --recursive     # first time: clap + the sst libraries
sh desktop/build.sh install                 # -> desktop/build/Sixteen04.clap, copied to ~/.clap
```

Everything is header-only, so it's one compiler call (g++ 13+ or clang 16+, C++20). In Bitwig: *Settings →
Locations → Plug-ins*, make sure `~/.clap` is scanned, then **Sixteen04** shows up under Instruments.

## What it does

| | |
|---|---|
| **Sequencer** | Identical to the MPC version, locked to the host's tempo and song position (press Play in the DAW). |
| **Presets** | The **Preset** parameter: Init, Prelude, Mission, Canon, Elise, Mountain King, Patchbay Madness, Dream Wings, plus desktop-only **Dream Wings Analog**, **Mountain King Analog** and **Acid Wings**. |
| **Filter Model** (per bus) | **CLEAN** = the MPC's filter (default, so presets sound as designed). **OB 12 / OB 24** (Oberheim, from OB-Xd), **LADDER** (Moog-style vintage ladder), **DIODE** (303-style), **K35** (MS-20), **WARM** (saturating), **SURGE** (Surge's classic 24 dB). All level-matched to CLEAN, and all work with the MODE morph, resonance and the patchbay. |
| **Effects** | REVERB = Surge's **Reverb 2**; DELAY = Surge's **Delay** (tempo-synced ping-pong, with a hint of tape wow); DRIVE and CHORUS = Sixteen04's own. The FX page's knobs drive them as before. |
| **Outputs** | 12 stereo: 1 = main mix, 2–8 = buses 2–8 (in SEPARATE), 9–12 = the four sends (FX MODE = OUTPUTS). |
| **Notes in** | Pads / keys: Follow, pad bus and the PADS jacks, as on the MPC. |
| **Notes out** | The sequence (OUTPUT on): route it to any other instrument in the DAW. |
| **State** | Saved with the project: patterns, voices, the whole patchbay. |

There is **no editor window yet**: the DAW shows its generic parameter list (automatable parameters only —
the patchbay's cables and jack roles live in the saved state and the presets). The desktop editor, with all four
pages at once and real patch cables, is the next step.

## Testing without a DAW

```sh
g++ -std=c++20 -O1 -Idesktop/external/clap/include desktop/tools/clap_host.cpp -o desktop/build/clap_host -ldl
desktop/build/clap_host desktop/build/Sixteen04.clap "Dream Wings" out.wav 30 138 "B1 Filter Model=LADDER"
```

`clap_host` loads the plugin, picks a preset, sets any parameters by name, plays the transport and writes a WAV
(plus a state round-trip check). `tools/calibrate.py` re-measures the filter models' level trims;
`tools/filter_levels.cpp` and `tools/fmodels.cpp` / `tools/fxparams.cpp` list what the sst libraries offer.
Checked with **clap-validator** (free-audio): 35 passed, 0 failed, 9 skipped (extensions Sixteen04 doesn't use).

## How it's put together

* `clap_entry.cpp` wraps the MPC SDK's `mpc::Plugin` interface in CLAP. The engine is the MPC's
  `plugins/Sixteen04/src/Sixteen04.cpp`, compiled with `SIXTEEN04_DESKTOP`.
* `hq_dsp.h` puts the sst libraries behind the same small interfaces the MPC build uses (`Filter`, `Reverb`,
  `Delay`), so the engine stays one code base. Without `SIXTEEN04_DESKTOP` (the MPC build) nothing changes.
* CPU (desktop, Patchbay Madness, all eight buses on one model): CLEAN 1.3 %, OB 24 / DIODE ~2 %, LADDER ~7 % of
  one core.

## Licence

The sst libraries (sst-filters, sst-effects, sst-basic-blocks, sst-waveshapers) are **GPL-3.0**, so the desktop
build of Sixteen04 is GPL-3.0 as a whole. CLAP is MIT; the MPC SDK is MIT (inMusic). Credits:

* [CLAP](https://github.com/free-audio/clap) — free-audio, MIT
* [sst-filters](https://github.com/surge-synthesizer/sst-filters), [sst-effects](https://github.com/surge-synthesizer/sst-effects),
  [sst-basic-blocks](https://github.com/surge-synthesizer/sst-basic-blocks), [sst-waveshapers](https://github.com/surge-synthesizer/sst-waveshapers)
  — the Surge Synth Team, GPL-3.0 (filters ported from OB-Xd, Odin 2 and others; see their repositories)

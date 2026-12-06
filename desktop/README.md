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

### The editor window: the MPC version's own screen

The editor **is the MPC skin**: `skin/tui.h` interprets the same `TUI.json`, `Q-Links.json` and PNGs the MPC loads
(the MPC's "scripted UI" format, see `sdk/docs/ui-reference.md`), so every page looks and works as on the MPC:
SEQ 1-4, VOICE 1-8, FX, PATCH and SET, with the same faders, switches, value boxes, conditional controls and
pop-ups. Around it, the MPC's screen chrome, 1280 x 800:

* **Header**: the preset (arrows, or tap the name for the list; the wheel steps through them).
* **Function keys** along the bottom: SEQ / VOICE / FX / SET. Press a key again for its next page (SEQ 1 > 2 > 3 > 4,
  VOICE 1 > ... > 8, FX > PATCH), exactly like the MPC's buttons under the screen. F1-F4 on the keyboard do the same.
* **Touch = mouse**: drag faders and switches, tap buttons and value boxes. Double-click (or right-click) = the
  MPC's double tap (the big knob pop-up). Touching a control frames its **Q-Link group**, as on the MPC.
* **Data wheel = mouse wheel**, on the control under the pointer (shift = fine). Escape closes a pop-up.
* **Q-Links = the DAW's knobs**: the first two remote-control pages ("Q-Links ... top / bottom") follow the page
  that is open, with its 16 Q-Link assignments, so a controller's knobs act like the MPC's.
* The window can be resized (it keeps the MPC's 16:10 shape).

Desktop additions live in a skin variant (`tools/make_skin04.py --desktop` -> `desktop/skin_desktop/`, laid over the
MPC skin when packing; the MPC skin itself is unchanged): each VOICE page has a **FILTER MODEL** box and an
**ANALOG** slider under the LFO, and the stack goes up to **16 voices**.

**The stack, analog style** (desktop): every stack voice has its own low cut and main filter (the chosen model;
the Surge models run four voices per SIMD instance), panned after the filter, like a polysynth in unison.
ANALOG (0-100 % per bus) borrows the rest from the analog world: each voice gets fixed "voice card" tolerances
(tuning +-4 cents, cutoff +-0.12 octave, level +-1 dB at 100 %, the same every time the plugin loads), a slow random
pitch drift (+-6 cents, a new target every 0.3-1.5 s), the oscillators run free (random start phases), the stack
sums louder (up to +6 dB with 16 voices) and the sum saturates softly. ANALOG 0 = the clean stack. With ANALOG up,
voices on one pitch (DETUNE 0) are no longer copies: drift alone thickens them. Preset: **Sixteen Voices**.
The skin and the MPC's own font (Titillium Web, SIL OFL) are linked into the plugin, so `Sixteen04.clap` is one
self-contained file. Controls behave as the MPC's JUCE widgets do by default: faders and bars jump to the touch
point, switch knobs follow a vertical drag (250 px = the full range).

### Portability

Built with GCC 16 / glibc 2.44, but loads in older runtimes: libstdc++ is linked statically and two libm symbols
are pinned to their original versions (`glibc_compat.c`). Checked inside Bitwig's Flatpak runtime
(freedesktop 25.08, glibc 2.42): the plugin loads, plays and opens its editor there.

## Testing without a DAW

```sh
g++ -std=c++20 -O1 -Idesktop/external/clap/include desktop/tools/clap_host.cpp -o desktop/build/clap_host -ldl
desktop/build/clap_host desktop/build/Sixteen04.clap "Dream Wings" out.wav 30 138 "B1 Filter Model=LADDER"
```

`tools/gui_test.cpp` opens the editor in a real X11 window through the CLAP gui extension, plays 3 s, clicks a
control and saves a screenshot; `tools/skin_png.cpp` renders the editor to PNGs with no window, following a small
script of key presses, clicks, drags and wheel turns (`sh desktop/build.sh tools` builds all three).

`clap_host` loads the plugin, picks a preset, sets any parameters by name, plays the transport and writes a WAV
(plus a state round-trip check). `tools/calibrate.py` re-measures the filter models' level trims;
`tools/filter_levels.cpp` and `tools/fmodels.cpp` / `tools/fxparams.cpp` list what the sst libraries offer.
Checked with **clap-validator** (free-audio): 35 passed, 0 failed, 9 skipped (extensions Sixteen04 doesn't use).

## How it's put together

* `skin/tui.h` (+ `skin/json.h`) is the MPC scripted-UI interpreter; `gui_x11.h` hosts it in an X11 window.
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
* [Titillium Web](https://fonts.google.com/specimen/Titillium+Web) — Accademia di Belle Arti di Urbino, SIL OFL 1.1 (`fonts/OFL-TitilliumWeb.txt`)
* [Fira Sans](https://github.com/mozilla/Fira) (Light only) — Mozilla / Carrois, SIL OFL 1.1 (`fonts/OFL-FiraSans.txt`)
* [sst-filters](https://github.com/surge-synthesizer/sst-filters), [sst-effects](https://github.com/surge-synthesizer/sst-effects),
  [sst-basic-blocks](https://github.com/surge-synthesizer/sst-basic-blocks), [sst-waveshapers](https://github.com/surge-synthesizer/sst-waveshapers)
  — the Surge Synth Team, GPL-3.0 (filters ported from OB-Xd, Odin 2 and others; see their repositories)

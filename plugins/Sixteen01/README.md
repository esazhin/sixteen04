# Sixteen01

An instrument plugin for Akai MPC standalone hardware, by esazhin.

_Describe what the plugin does here. This file is included in the distributable zip._

## Build

```
python tools/build.py plugins/Sixteen01
python tools/package.py plugins/Sixteen01
```

## Project layout

- `plugin.json` - manifest (name, manufacturer, uid). The `uid` must match the C++ `uniqueId`.
- `src/Sixteen01.cpp` - the plugin source (parameters, MIDI handling, DSP).
- `ui.json` - which parameters appear on the MPC screen, in which order.
- `build/` - build output (the deployable `esazhin - VST - Sixteen01` folder lives here).
- `dist/` - zips produced by `package.py`.

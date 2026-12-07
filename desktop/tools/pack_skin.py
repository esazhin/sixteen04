#!/usr/bin/env python3
"""pack_skin.py - packs the MPC skin (plugins/Sixteen04/skins: TUI.json, Q-Links.json, PNGs) and the desktop fonts
into one blob that build.sh links into Sixteen04.clap (so the plugin is a single self-contained file).
Format: b"S04SKIN1", u32 count, then per file: u16 name length, name (utf-8), u32 size, bytes. Little endian."""
import os, struct, sys
D = os.path.dirname(os.path.abspath(__file__)) + "/.."
SKIN = os.path.join(D, "..", "plugins", "Sixteen04", "skins")
out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(D, "build", "skin.bin")
DESK = os.path.join(D, "skin_desktop")       # the desktop variant's files (tools/make_skin04.py --desktop) win
if os.environ.get("MPC_SKIN"): DESK = ""      # MPC_SKIN=1: the MPC skin alone (build.sh tools: skin_png_mpc, to look at it)
over = {n: os.path.join(DESK, n) for n in os.listdir(DESK)} if os.path.isdir(DESK) else {}
names = sorted(set(n for n in os.listdir(SKIN) if n.endswith((".json", ".png"))) | set(over))
files = [(n, over.get(n, os.path.join(SKIN, n))) for n in names]
files += [("fonts/" + n, os.path.join(D, "fonts", n)) for n in sorted(os.listdir(os.path.join(D, "fonts"))) if n.endswith(".ttf")]
blob = bytearray(b"S04SKIN1" + struct.pack("<I", len(files)))
for name, path in files:
    data = open(path, "rb").read(); nb = name.encode()
    blob += struct.pack("<H", len(nb)) + nb + struct.pack("<I", len(data)) + data
os.makedirs(os.path.dirname(out), exist_ok=True)
open(out, "wb").write(blob)
print(f"packed {len(files)} files, {len(blob) / 1e6:.1f} MB -> {out}")

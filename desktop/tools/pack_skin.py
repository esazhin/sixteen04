#!/usr/bin/env python3
"""pack_skin.py - packs the MPC skin (plugins/Sixteen04/skins: TUI.json, Q-Links.json, PNGs) and the desktop fonts
into one blob that build.sh links into Sixteen04.clap (so the plugin is a single self-contained file).
Format: b"S04SKIN1", u32 count, then per file: u16 name length, name (utf-8), u32 size, bytes. Little endian."""
import os, struct, sys
D = os.path.dirname(os.path.abspath(__file__)) + "/.."
SKIN = os.path.join(D, "..", "plugins", "Sixteen04", "skins")
args = sys.argv[1:]
asm_out = None
coff = False
pos = []
i = 0
while i < len(args):
    if args[i] == "--asm" and i + 1 < len(args):
        asm_out = args[i + 1]; i += 2
    elif args[i] == "--coff":
        coff = True; i += 1
    else:
        pos.append(args[i]); i += 1
out = pos[0] if pos else os.path.join(D, "build", "skin.bin")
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
os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
open(out, "wb").write(blob)
if asm_out:
    os.makedirs(os.path.dirname(os.path.abspath(asm_out)), exist_ok=True)
    bin_abs = os.path.abspath(out).replace("\\", "/")
    if coff:
        asm = ('.section .rdata,"dr"\n.balign 16\n.global s04_skin_blob\ns04_skin_blob:\n'
               f'.incbin "{bin_abs}"\n.global s04_skin_blob_end\ns04_skin_blob_end:\n')
    else:
        asm = ('.section .rodata\n.balign 16\n.global s04_skin_blob\n.hidden s04_skin_blob\ns04_skin_blob:\n'
               f'.incbin "{bin_abs}"\n.global s04_skin_blob_end\n.hidden s04_skin_blob_end\ns04_skin_blob_end:\n'
               '.section .note.GNU-stack,"",@progbits\n')
    open(asm_out, "w").write(asm)
print(f"packed {len(files)} files, {len(blob) / 1e6:.1f} MB -> {out}")

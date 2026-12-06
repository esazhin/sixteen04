#!/usr/bin/env python3
"""Render an approximate picture of the SEQ tab from the generated skin images (no MPC needed).

    python3 tools/preview_skin.py [layer 0|1|2] [out.png]

Uses the positions in make_skin.py, so it always matches the current skin. Values shown are the defaults
(Bach pattern, step 5 lit as the playhead, a few CONTROL steps on). The blue frame is the Q-Link pop-up zone.
"""
import os, sys
from PIL import Image, ImageDraw
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_skin as M

layer = int(sys.argv[1]) if len(sys.argv) > 1 else 2
out = sys.argv[2] if len(sys.argv) > 2 else "skin_preview.png"
sk = M.OUT + "/"
img = lambda n: Image.open(sk + n).convert("RGBA")

im = img("bg_seq.png"); im.alpha_composite(img("ticks_2.png"))
top, bot = M.FAD_Y + M.CAP_H // 2, M.FAD_Y + M.FAD_H - M.CAP_H // 2
pattern = [0, 4, 7, 12, 16, 7, 12, 16] * 2
names = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
d = ImageDraw.Draw(im)
for i in range(16):
    cap = img("cap_blue.png" if i == 4 else "cap_white.png")
    y = bot - pattern[i] / 24 * (bot - top)
    im.alpha_composite(cap, (int(M.step_x(i) - cap.width / 2), int(y - cap.height / 2)))
    n = 60 + pattern[i]
    M.text_c(d, (M.step_x(i), M.NOTE_Y + 3), names[n % 12] + str(n // 12 - 2), M.font(13, bold=False), (207, 202, 192))
ctl_on = {2: 1, 6: 0, 12: 2}
strip = img(["sw_bus.png", "sw_play.png", "sw_ctl_on.png"][layer])
for i in range(16):
    f = ctl_on.get(i, 1) if layer == 2 else 2
    im.alpha_composite(strip.crop((0, f * 60, 40, f * 60 + 60)), (int(M.step_x(i) - 20), M.SW_Y))
    if layer == 2:
        im.alpha_composite(img(f"num{i+1}_{'on' if i in ctl_on else 'off'}.png"), (int(M.step_x(i) - 22), 119))
if layer == 0:
    small = img("stagebus_s.png")
    for s in range(2):
        im.alpha_composite(small.crop((0, 34 * s, 48, 34 * s + 34)), (int(M.stage_box_x(s) - 24), M.BUS_Y[2] - 17))
for L, nm in enumerate(["buses", "play", "control"]):
    im.alpha_composite(img(f"layer_{nm}_{'on' if L == layer else 'off'}.png"), (392 + L * 86, 14))
im.alpha_composite(img(f"lines_{layer}.png"), (M.PX, M.BUS_Y[0] - 12))
im.alpha_composite(img(f"hint_{layer}.png"), (24, M.HINT_Y))
if layer == 2:
    im.alpha_composite(img("hint_pill.png"), (10, 124))
for s in range(2):
    cx = (M.step_x(3 + 8 * s) + M.step_x(4 + 8 * s)) / 2
    im.alpha_composite(img(f"stage{s+1}_off.png"), (int(cx - 65), M.STAGE_Y))
sel = {"order": 0, "wave": 1, "quant": 2, "follow": 0}
for key, labels in M.PANEL_LABELS.items():
    if key not in M.PANEL_ROWS: continue
    n = len(labels); w = (M.PW - 8 * (n - 1)) / n
    for k in range(n):
        im.alpha_composite(img(f"pn{n}_{key}{k}_{'on' if sel[key] == k else 'off'}.png"), (int(M.PX + k * (w + 8)), M.PANEL_ROWS[key] + 16))
for k, nm in enumerate(("voice", "port")):
    im.alpha_composite(img(f"tg_{nm}_on.png"), (M.PX + k * 116, M.PANEL_ROWS["out"] + 16))
for k, t in enumerate(("C3", "1/16")):
    im.alpha_composite(img("drop_box.png"), (M.PX + k * 116, M.PANEL_ROWS["drop"] + 16))
    d.text((M.PX + k * 116 + 30, M.PANEL_ROWS["drop"] + 24), t, font=M.font(16), fill="white")
for k, (frac, txt) in enumerate(((99 / 126, "100"), (0.0, "0 %"))):
    x, y = M.PX + k * 116, M.PANEL_ROWS["vel"] + 16
    im.alpha_composite(img("hslider_track.png"), (x, y))
    im.alpha_composite(img("hslider_thumb.png"), (int(x + frac * (108 - 16)), y + 3))
    tw = d.textlength(txt, font=M.font(13)); d.text((x + 108 - tw, M.PANEL_ROWS["vel"] - 2), txt, font=M.font(13), fill="white")
for k, nm in enumerate(("step", "reset")):
    im.alpha_composite(img(f"big_{nm}_off.png"), (M.STEPBTN_X + k * (M.STEPBTN_W + 6), M.STEPBTN_Y))
d = ImageDraw.Draw(im)
for g in range(4):
    x0 = M.step_x(4 * g) - 26
    d.rectangle([x0, 116, x0 + M.step_x(4 * g + 3) - M.step_x(4 * g) + 52, M.NOTE_Y + 24], outline=(120, 120, 120))
d.rectangle([1025, 0, 1279, 627], outline=(80, 160, 255), width=2)
im.save(out)
print(out)


def fader_page(bg, layout, values, extras, out_path):
    """values: key -> (normalised 0..1, text). extras: list of (image name, x, y)."""
    pim = Image.open(M.OUT + "/" + bg).convert("RGBA"); pd = ImageDraw.Draw(pim)
    t, b = M.VF_Y + M.CAP_H // 2, M.VF_Y + M.VF_H - M.CAP_H // 2
    for key, nm, gi, x in layout[0]:
        norm, txt = values[key]
        cap = Image.open(M.OUT + f"/cap_led{gi}.png").convert("RGBA")
        pim.alpha_composite(cap, (int(x - cap.width / 2), int(b - norm * (b - t) - cap.height / 2)))
        M.text_c(pd, (x, 510), txt, M.font(12, bold=False), (207, 202, 192))
    for name, x, y in extras:
        pim.alpha_composite(Image.open(M.OUT + "/" + name).convert("RGBA"), (x, y))
    ImageDraw.Draw(pim).rectangle([1025, 0, 1279, 627], outline=(80, 160, 255), width=2)
    pim.save(out_path)

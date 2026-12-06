#!/usr/bin/env python3
"""Approximate picture of a Sixteen04 SEQ page from the generated skin images (no MPC needed).

    python3 tools/preview_skin04.py [page 1-4] [out.png] [--alone S,S] [--lane]
Defaults: Bach pattern, BUSES layer, playhead on step 5; the blue frame is the Q-Link pop-up zone.
"""
import os, sys
from PIL import Image, ImageDraw
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_skin04 as M

args = [a for a in sys.argv[1:] if not a.startswith("--")]
page = int(args[0]) - 1 if args else 0
out = args[1] if len(args) > 1 else "seq04_preview.png"
alone = set()
for a in sys.argv[1:]:
    if a.startswith("--alone="): alone = {int(x) - 1 for x in a.split("=")[1].split(",")}
lane = "--lane" in sys.argv
img = lambda n: Image.open(os.path.join(M.OUT, n)).convert("RGBA")
im = img(f"bg_seq{page+1}.png"); im.alpha_composite(img("ticks_2.png")); d = ImageDraw.Draw(im)
top, bot = M.FAD_Y + M.CAP_H // 2, M.FAD_Y + M.FAD_H - M.CAP_H // 2
pattern = [0, 4, 7, 12, 16, 7, 12, 16] * 2
for i in range(16):
    cap = img("cap_blue.png" if i in (4, 9 if 2 * page + 1 in alone else -1) else "cap_white.png")
    y = bot - pattern[i] / 24 * (bot - top)
    im.alpha_composite(cap, (int(M.step_x(i) - cap.width / 2), int(y - cap.height / 2)))
    M.text_c(d, (M.step_x(i), M.NOTE_Y + 3), M.note_name(60 + pattern[i]), M.font(13, bold=False), (207, 202, 192))
    im.alpha_composite(img("sw_bus.png").crop((0, 120, 40, 180)), (int(M.step_x(i) - 20), M.SW_Y))
big = img("stagebus_l.png")
for k in range(2):
    st = 2 * page + k
    im.alpha_composite(big.crop((0, 34 * st, 48, 34 * st + 34)), (int(M.stage_box_x(k) - 24), M.BUS_Y[2] - 17))
    x0 = (M.step_x(3 + 8 * k) + M.step_x(4 + 8 * k)) / 2 - 152
    im.alpha_composite(img(f"stage{st+1}_rnd_off.png"), (int(x0), M.STAGE_Y))
    im.alpha_composite(img(f"alone_{'on' if st in alone else 'off'}.png"), (int(x0 + 98), M.STAGE_Y))
    if st in alone: im.alpha_composite(img("slen_strip.png").crop((0, 24 * 3, 76, 24 * 4)), (int(x0 + 166), M.STAGE_Y))
    im.alpha_composite(img(f"mute_{'on' if st == 1 else 'off'}.png"), (int(x0 + 248), M.STAGE_Y))
for k in range(4):
    im.alpha_composite(img(f"pagebtn{k+1}_{int(k == page)}.png"), (226 + k * 44, 14))
for L, nm in enumerate(["buses", "play", "control"]):
    im.alpha_composite(img(f"layer_{nm}_{'on' if L == 0 else 'off'}.png"), (466 + L * 86, 14))
im.alpha_composite(img("lines_0.png"), (M.PX, M.BUS_Y[0] - 12))
im.alpha_composite(img("hint_0.png"), (24, M.HINT_Y))
sel = {"order": 0, "quant": 2, "follow": 0, "mode": int(lane), "pages": -1}
for key, labels in M.PANEL_LABELS.items():
    if key not in M.PANEL_ROWS or key == "pages": continue
    n = len(labels); w = (M.PW - 8 * (n - 1)) / n
    for k in range(n):
        im.alpha_composite(img(f"pn{n}_{key}{k}_{'on' if sel[key] == k else 'off'}.png"), (int(M.PX + k * (w + 8)), M.PANEL_ROWS[key] + 16))
im.alpha_composite(img(f"modelabel{page+1}.png"), (M.PX, M.PANEL_ROWS["mode"]))
pw = (M.PW - 24) / 4                                     # PAGES IN USE switches: pages 1, 2 and 4 on; page 2 stage 3 ALONE, page 4 stage 8 muted
for k, (tag, on) in enumerate((("nn", 1), ("an", 1), ("nn", 0), ("nm", 1))):
    im.alpha_composite(img(f"pages{k+1}_{tag}_{'on' if on else 'off'}.png"), (int(M.PX + k * (pw + 8)), M.PANEL_ROWS["pages"] + 16))
im.alpha_composite(img("base_strip.png").crop((0, 36 * 36, 108, 36 * 37)), (M.PX, M.PANEL_ROWS["drop"] + 16))
im.alpha_composite(img("div_strip.png").crop((0, 36 * 5, 108, 36 * 6)), (M.PX + 116, M.PANEL_ROWS["drop"] + 16))
for k, (frac, txt) in enumerate(((99 / 126, "100"), (0.0, "0 %"))):
    x, y = M.PX + k * 116, M.PANEL_ROWS["vel"] + 16
    im.alpha_composite(img("hslider_track.png"), (x, y)); im.alpha_composite(img("hslider_thumb.png"), (int(x + frac * 92), y + 3))
    tw = d.textlength(txt, font=M.font(13)); d.text((x + 108 - tw, M.PANEL_ROWS["vel"] - 2), txt, font=M.font(13), fill="white")
for k, nm in enumerate(("step", "reset", "mute")):
    im.alpha_composite(img(f"big_{nm}_off.png"), (M.STEPBTN_X + k * (M.STEPBTN_W + 6), M.STEPBTN_Y))
d = ImageDraw.Draw(im)
for i in range(16):
    M.text_c(d, (M.step_x(i), 124), str(16 * page + i + 1), M.font(11), (0, 0, 0)) if False else None
d.rectangle([1025, 0, 1279, 627], outline=(80, 160, 255), width=2)
im.save(out); print(out)

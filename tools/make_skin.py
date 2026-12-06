#!/usr/bin/env python3
"""Generate the hand-written MPC skin for Sixteen01 (v0.1 device skin test).

Writes plugins/Sixteen01/skins/{TUI.json, Q-Links.json, *.png}. build.py copies that folder
verbatim to "Plugin Skins/". Layout follows mockup/index.html (SEQ page) at 1280 x 628.

Parameter indices must match src/Sixteen01.cpp.
"""
import json, os, sys
from PIL import Image, ImageDraw, ImageFont, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "sdk", "tools"))
from gen_ui import Obj, dump_json   # ordered JSON writer that keeps the overlay's duplicate "version" keys
OUT = os.path.join(HERE, "..", "plugins", "Sixteen01", "skins")

# ---- parameter indices (src/Sixteen01.cpp) ---------------------------------
P_VOLUME, P_LAYER, P_PLAYHEAD, P_ORDER, P_STEPBTN, P_RESETBTN, P_STAGE1, P_STAGE2 = range(8)
P_VOICE, P_PORT, P_BASE, P_QUANT, P_DIV, P_GATE, P_FOLLOW, P_ACCENT = range(8, 16)
P_PITCH, P_BUS, P_PLAY, P_CTL, P_CTLON = 16, 32, 48, 64, 80
P_STAGEBUS = 96
P_DIAG = 98
P_PADBUS = 100
P_VEL, P_HUM, P_LOOP = 101, 102, 103
P_BUSV0, KVP = 104, 22          # per-bus voice block: 104 + bus * 22 + k
(K_WAVE, K_ATT, K_DEC, K_SUS, K_REL, K_CUT, K_RES, K_ENV, K_KEY, K_VELF, K_GLIDE, K_LEVEL, K_ON,
 K_SEND1, K_SEND2, K_SEND3, K_SEND4, K_MODE, K_DRIVE, K_ACCENT, K_EQLO, K_EQHI) = range(22)
P_OUTMODE, P_FILTERPAGE = 280, 281
def pv(bus, k): return P_BUSV0 + bus * KVP + k
STEPS = 16

# ---- colours / geometry ----------------------------------------------------
PANEL = (18, 17, 18)
ORANGE = (240, 90, 30)
WHITE = (242, 240, 234)
GREY = (140, 135, 128)
BUS_Y = [64, 80, 96]           # the three switch lines
SW_Y, SW_H, SW_W = 50, 60, 40  # switch hit box (knob drawn in the middle 20 px)
FAD_Y, FAD_H, FAD_W = 144, 376, 52
NOTE_Y, ARROW_Y, STAGE_Y, HINT_Y = 524, 548, 568, 598
CAP_W, CAP_H = 40, 24
LINE_END = 1034                # lines run on to their names at the top of the side panel (faders stay left of x ~1025)
PX, PW = 1040, 224             # right panel: quick controls (may be covered while the Q-Link pop-up shows)
PANEL_ROWS = {"order": 124, "quant": 184, "follow": 244, "drop": 304, "vel": 364, "out": 424}
STEPBTN_X, STEPBTN_Y, STEPBTN_W, STEPBTN_H = 1122, 52, 68, 50   # right of the line names
QUANT_SEMIS = {0: 0, 1: 12, 2: 24}   # Quantize choice -> semitone stops (0 = smooth)

def step_x(i):
    return 50 + i * 59 + (24 if i >= 8 else 0)    # the first Q-Link frame lines up with the S of the title; step 16 at x 959

def stage_box_x(s):
    return (step_x(7) + step_x(8)) / 2 if s == 0 else step_x(15) + 36

def font(size, bold=True, serif=False):
    cands = (["/usr/share/fonts/TTF/DejaVuSerif.ttf", "/usr/share/fonts/liberation/LiberationSerif-Regular.ttf"] if serif else
             (["/usr/share/fonts/liberation/LiberationSans-Bold.ttf", "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf"] if bold else
              ["/usr/share/fonts/liberation/LiberationSans-Regular.ttf", "/usr/share/fonts/TTF/DejaVuSans.ttf"]))
    for c in cands:
        if os.path.exists(c):
            return ImageFont.truetype(c, size)
    return ImageFont.load_default(size)

# ---- artwork -----------------------------------------------------------------
def text_c(d, xy, s, f, fill):
    w = d.textlength(s, font=f)
    d.text((xy[0] - w / 2, xy[1]), s, font=f, fill=fill)

def make_background(path):
    im = Image.new("RGB", (1280, 628), PANEL)
    d = ImageDraw.Draw(im)
    d.rectangle([10, 8, 1270, 620], outline=ORANGE, width=2)
    d.text((24, 12), "Sixteen01", font=font(30, serif=True), fill=ORANGE)
    d.text((182, 24), "STEP SEQUENCER", font=font(11), fill=(200, 196, 188))
    for y in BUS_Y:
        d.line([step_x(0) - 12, y, LINE_END, y], fill=ORANGE, width=2)
    d.line([step_x(0) - 18, 118, step_x(15) + 18, 118], fill=ORANGE, width=1)
    f11 = font(11)
    top, bot = FAD_Y + CAP_H // 2, FAD_Y + FAD_H - CAP_H // 2
    for i in range(STEPS):
        x = step_x(i)
        text_c(d, (x, 124), str(i + 1), f11, WHITE)
        d.rectangle([x - 3, FAD_Y, x + 3, FAD_Y + FAD_H], fill=(0, 0, 0), outline=(60, 60, 60))
        d.line([x, ARROW_Y, x, ARROW_Y + 7], fill=ORANGE, width=2)
        d.polygon([(x - 5, ARROW_Y + 7), (x + 5, ARROW_Y + 7), (x, ARROW_Y + 12)], fill=ORANGE)
    d.line([step_x(0), ARROW_Y + 12, step_x(15) + 16, ARROW_Y + 12], fill=ORANGE, width=2)
    d.polygon([(step_x(15) + 16, ARROW_Y + 7), (step_x(15) + 16, ARROW_Y + 17), (step_x(15) + 23, ARROW_Y + 12)], fill=ORANGE)
    d.text((step_x(15) + 28, ARROW_Y + 4), "A", font=f11, fill=ORANGE)
    d.text((334, 22), "TOP ROW", font=font(10), fill=ORANGE)
    d.line([PX - 10, 16, PX - 10, 612], fill=(70, 40, 30), width=1)
    f10 = font(10)
    for key, label in (("order", "ORDER"), ("quant", "QUANTIZE PITCH"), ("follow", "FOLLOW NOTES"), ("out", "OUTPUTS")):
        d.text((PX, PANEL_ROWS[key]), label, font=f10, fill=ORANGE)
    d.text((PX, PANEL_ROWS["drop"]), "BASE NOTE", font=f10, fill=ORANGE)
    d.text((PX + 116, PANEL_ROWS["drop"]), "STEP LENGTH", font=f10, fill=ORANGE)
    d.text((PX, PANEL_ROWS["vel"]), "VELOCITY", font=f10, fill=ORANGE)
    d.text((PX + 116, PANEL_ROWS["vel"]), "HUMANIZE", font=f10, fill=ORANGE)
    im.save(path)

def make_ticks(path, semis):
    """Transparent overlay with this Quantize mode's stops for all 16 faders (orange = octaves)."""
    im = Image.new("RGBA", (1280, 628), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    top, bot = FAD_Y + CAP_H // 2, FAD_Y + FAD_H - CAP_H // 2
    n = semis or 5
    for i in range(STEPS):
        x = step_x(i)
        for j in range(n + 1):
            y = bot - j * (bot - top) / float(n)
            if semis and j % 12 == 0:
                d.line([x - 20, y, x + 20, y], fill=ORANGE + (255,), width=1)
            elif semis:
                d.line([x - 13, y, x - 7, y], fill=(150, 145, 138, 255)); d.line([x + 7, y, x + 13, y], fill=(150, 145, 138, 255))
            else:
                d.line([x - 20, y, x + 20, y], fill=(150, 145, 138, 160))
    im.save(path)

def glow(im, colour, radius=5):
    """Soft halo under an RGBA image's opaque pixels."""
    a = im.split()[3].filter(ImageFilter.GaussianBlur(radius))
    halo = Image.new("RGBA", im.size, colour + (0,))
    halo.putalpha(a.point(lambda v: min(255, int(v * 1.6))))
    return Image.alpha_composite(halo, im)

def make_cap(path, lit):
    W, H = CAP_W + 16, CAP_H + 16
    im = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    box = [8, 8, 8 + CAP_W - 1, 8 + CAP_H - 1]
    if lit:
        d.rounded_rectangle(box, 3, fill=(70, 150, 255, 255), outline=(150, 200, 255, 255))
        d.rounded_rectangle([box[0] + 6, box[1] + 6, box[2] - 6, box[3] - 6], 2, fill=(200, 230, 255, 255))
        im = glow(im, (47, 139, 255), 6)
    else:
        d.rounded_rectangle(box, 3, fill=(222, 219, 212, 255), outline=(110, 110, 110, 255))
    d = ImageDraw.Draw(im)
    d.line([box[0] + 4, box[1] + CAP_H // 2, box[2] - 4, box[1] + CAP_H // 2], fill=(40, 40, 40, 160), width=2)
    im.save(path)

def make_switch_strip(path, colour, lit, frames=3, clear=False):
    """Vertical film strip, frame f = value f; value 2 (the highest) draws the knob at the TOP line."""
    W, H = SW_W, SW_H
    strip = Image.new("RGBA", (W, H * frames), (0, 0, 0, 0))
    if clear:
        strip.save(path); return
    for f in range(frames):
        fr = Image.new("RGBA", (W, H), (0, 0, 0, 0))
        d = ImageDraw.Draw(fr)
        d.rounded_rectangle([W // 2 - 8, 0, W // 2 + 8, H - 1], 3, fill=(5, 5, 5, 255), outline=(80, 80, 80, 255))
        slot = 2 - f
        y = BUS_Y[slot] - SW_Y - 8
        knob = Image.new("RGBA", (W, H), (0, 0, 0, 0))
        kd = ImageDraw.Draw(knob)
        if lit:
            kd.rounded_rectangle([W // 2 - 7, y, W // 2 + 7, y + 15], 2, fill=colour + (255,), outline=(255, 255, 255, 200))
            kd.rounded_rectangle([W // 2 - 3, y + 4, W // 2 + 3, y + 11], 1, fill=(255, 255, 240, 255))
            knob = glow(knob, colour, 4)
        else:
            kd.rounded_rectangle([W // 2 - 7, y, W // 2 + 7, y + 15], 2, fill=(60, 22, 18, 255), outline=(110, 45, 36, 255))
            for k in range(3):
                kd.line([W // 2 - 5, y + 4 + 3 * k, W // 2 + 5, y + 4 + 3 * k], fill=(30, 10, 8, 255))
        fr = Image.alpha_composite(fr, knob)
        strip.paste(fr, (0, f * H))
    strip.save(path)

def make_button(path, w, h, label, on, big=False):
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    if big:
        d.rounded_rectangle([0, 0, w - 1, h - 1], 5, fill=(170, 170, 165, 255) if on else (236, 236, 230, 255), outline=(120, 120, 120, 255))
    else:
        d.rounded_rectangle([0, 0, w - 1, h - 1], 3, fill=ORANGE + (255,) if on else (30, 29, 30, 255),
                            outline=ORANGE + (255,) if on else (90, 90, 90, 255))
        text_c(d, (w / 2, (h - 12) / 2), label, font(10), (255, 255, 255, 255) if on else (170, 170, 170, 255))
    im.save(path)

def make_box(path):
    im = Image.new("RGBA", (32, 18), (0, 0, 0, 255))
    ImageDraw.Draw(im).rectangle([0, 0, 31, 17], outline=ORANGE + (255,))
    im.save(path)

# ---- JSON helpers ------------------------------------------------------------
def bounds(rect, focus="No", hide=None, show="Show"):
    b = {"version": 1, "acceptsHWFocus": focus, "showWhenDataModelInvalid": show, "whenVisible": "Always",
         "boundsType": "Absolute", "bounds": " ".join(str(round(v, 1)) for v in rect)}
    if hide:
        b["version"] = 2
        b["additionalInvalidatingHandles"] = hide
    return b

def entry(name, typ, data, rect, focus="No", hide=None, remap=None, show="Show"):
    return {"version": 2,
            "componentData": {"version": 1, "name": name, "type": typ, "data": data},
            "handle remapping": {"version": 1, "map": remap or []},
            "bounds": bounds(rect, focus, hide, show)}

def bg_data(colour="0"):
    return {"version": 1, "focussed": {"version": 1, "colour": colour, "image": ""},
            "unfocussed": {"version": 1, "colour": colour, "image": ""}}

def component(children, actions=None, colour="0"):
    return {"version": 2, "actions": actions or [], "backgroundData": bg_data(colour),
            "ignoreMousePresses": False, "disableCoarseDataWheel": False, "componentsData": children}

def action(on, handler, handle, extra=""):
    return {"version": 1, "onAction": on, "handler": handler, "handleName": handle, "additionalData": extra}

def text_style(size, colour="ffffffff", style="SemiBold", just="horizontallyCentred verticallyCentred", case="Original"):
    return {"version": 1, "font": {"version": 1, "name": "Titillium Web", "style": style, "height": float(size)},
            "colour": colour, "justification": just, "case": case}

def image(img, frames=None, handle=None):
    if frames:
        return {"version": 2, "imageType": "FilmStrip", "colour": "0", "image": img, "numFrames": frames, "handleName": handle}
    return {"version": 2, "imageType": "Regular", "colour": "0", "image": img}

def layer_only(L):
    return [f"IndexedEnabling/{L}/3/Parameter {P_LAYER}"]

# ---- the SEQ tab -------------------------------------------------------------
def fader_handle(i, q):
    """One handle per Quantize mode so each gets its own replacementStrings (= its own number of stops)."""
    return {2: f"Parameter {P_PITCH + i}", 1: f"WithName[Step {i+1}]/Parameter {P_PITCH + i}",
            0: f"WithName[Step {i+1} ]/Parameter {P_PITCH + i}"}[q]

def quant_only(q):
    return [f"IndexedEnabling/{q}/3/Parameter {P_QUANT}"]

PANEL_LABELS = {"order": ["FW", "BW", "RND", "OSC"], "wave": ["SIN", "TRI", "SAW", "SQR", "PLS", "NSE"], "quant": ["FREE", "1 OCT", "2 OCT"],
                "follow": ["OFF", "HOLD", "GATE"]}

def dropdown_component():
    box = entry("box", "Image", image("drop_box.png"), (0, 0, 108, 36))
    val = entry("value", "Label", {"version": 1, "textStyle": text_style(17), "type": "Value", "handleName": "Data"}, (6, 0, 82, 36))
    foc = entry("focus", "Focus", {"version": 1, "backgroundColour": "19ffffff", "outlineColour": "ffffffff",
                                   "backgroundInset": 0.0, "outlineThickness": 2.0}, (0, 0, 108, 36))
    foc["bounds"]["whenVisible"] = "WhenFocussed"
    return component([box, val, foc], [action("Mouse Down", "Show Overlay", "Data", "menu overlay"),
                                       action("Enter Pressed", "Show Overlay", "Data", "menu overlay")])

def seq_tab(local_defs):
    local_defs.append({"key": "dropdown", "value": dropdown_component()})
    kids = [entry("background", "Image", image("bg_seq.png"), (0, 0, 1280, 628))]
    for q in (0, 1, 2):
        kids.append(entry(f"ticks {q}", "Image", image(f"ticks_{q}.png"), (0, 0, 1280, 628), hide=quant_only(q)))
    for i in range(STEPS):
        x = step_x(i)
        rect = (x - FAD_W / 2, FAD_Y - 8, FAD_W, FAD_H + 16)
        fader = lambda cap, h: {"version": 3, "sliderType": "TrackAndThumb", "direction": "Vertical", "thumbImage": cap,
                                "thumbTrackVisible": False, "revealedImage": "", "handleName": h}
        inner = []
        for q in (0, 1, 2):
            inner.append(entry(f"fader q{q}", "Slider", fader("cap_white.png", fader_handle(i, q)), (0, 0, rect[2], rect[3]),
                               hide=quant_only(q)))
            inner.append(entry(f"fader q{q} lit", "Slider", fader("cap_blue.png", fader_handle(i, q)), (0, 0, rect[2], rect[3]),
                               hide=quant_only(q) + [f"IndexedEnabling/{i+1}/17/Parameter {P_PLAYHEAD}"]))
        name = f"fad{i+1}"
        # touching a fader banks the Q-Links to its group of four
        local_defs.append({"key": name, "value": component(inner, [action("Mouse Down", "Q-Link", f"Parameter {P_PITCH + i}")])})
        kids.append(entry(f"fader {i+1}", name, {"version": 1, "handleName": "Data"}, rect, focus="Yes",
                          remap=[{"key": "Data", "value": f"Parameter {P_PITCH + i}"}]))
        kids.append(entry(f"note {i+1}", "Label",   # a handle without replacement strings shows the plugin's note name
                          {"version": 1, "textStyle": text_style(15, "ffcfcac0", "Regular"), "type": "Value",
                           "handleName": f"WithPrefix[]/Parameter {P_PITCH + i}"},
                          (x - 24, NOTE_Y, 48, 20)))
    sw = lambda i: (step_x(i) - SW_W / 2, SW_Y, SW_W, SW_H)
    knob_strip = lambda img, p, frames=3: {"version": 4, "knobType": "FilmStrip", "filmStrip": img, "numFrames": frames, "invert": False,
                                           "dragOrientation": "Vertical", "handleName": f"Parameter {p}"}
    for i in range(STEPS):   # BUSES and PLAY layers: plain film-strip knobs (drag moves the knob)
        kids.append(entry(f"bus {i+1}", "Knob", knob_strip("sw_bus.png", P_BUS + i), sw(i), focus="Yes", hide=layer_only(0)))
        kids.append(entry(f"play {i+1}", "Knob", knob_strip("sw_play.png", P_PLAY + i), sw(i), focus="Yes", hide=layer_only(1)))
    for i in range(STEPS):   # CONTROL layer: the switch drags (like BUSES/PLAY) and is always lit red; the pill shows on/off
        on_h = f"Parameter {P_CTLON + i}"
        kids.append(entry(f"control {i+1}", "Knob", knob_strip("sw_ctl_on.png", P_CTL + i), sw(i), focus="Yes", hide=layer_only(2)))
        # ...and the step number above the fader is the on/off button in CONTROL view
        kids.append(entry(f"control {i+1} on", "Button",
                          {"version": 2, "onImage": f"num{i+1}_on.png", "offImage": f"num{i+1}_off.png", "buttonId": 1,
                           "numButtonsInGroup": 1, "handleName": on_h, "gestureBehaviour": "Instant"},
                          (step_x(i) - 22, 119, 44, 22), focus="Yes", hide=layer_only(2)))
    # stage bus number boxes (BUSES layer) on line 3: tap (or Enter) opens the MPC's pop-up list, the main
    # encoder scrolls it; the box itself is an 8-frame image showing the bus number
    for st in range(2):
        cx = stage_box_x(st)
        name = f"stagebus{st+1}"
        inner = [entry("number", "Image", image("stagebus_s.png", 8, "Data"), (0, 0, 48, 34)),
                 entry("number big", "Image", image("stagebus_l.png", 8, "Data"), (0, 0, 48, 34))]
        inner[0]["bounds"]["whenVisible"] = "WhenNotFocussed"   # small box normally ...
        inner[1]["bounds"]["whenVisible"] = "WhenFocussed"      # ... a bigger one while selected (encoder edits it)
        local_defs.append({"key": name, "value": component(inner, [action("Mouse Down", "Show Overlay", "Data", "menu overlay"),
                                                                    action("Double Click", "Show Overlay", "Data", "menu overlay"),
                                                                    action("Enter Pressed", "Show Overlay", "Data", "menu overlay")])})
        kids.append(entry(f"stage {st+1} bus", name, {"version": 1, "handleName": "Data"}, (cx - 24, BUS_Y[2] - 17, 48, 34),
                          focus="Yes", hide=layer_only(0), remap=[{"key": "Data", "value": f"Parameter {P_STAGEBUS + st}"}]))
    # layer selector: three radio buttons in the title row
    for L, nm in enumerate(["buses", "play", "control"]):
        kids.append(entry(f"layer {nm}", "Button",
                          {"version": 2, "onImage": f"layer_{nm}_on.png", "offImage": f"layer_{nm}_off.png", "buttonId": L,
                           "numButtonsInGroup": 3, "handleName": f"Parameter {P_LAYER}", "gestureBehaviour": "Instant"},
                          (392 + L * 86, 14, 80, 26), focus="Yes"))
    # names of the three positions for the current layer, on the left before the lines (baked images:
    # Text labels did not draw on the Live III, 2026-12-04)
    for L in range(3):
        kids.append(entry(f"line names {L}", "Image", image(f"lines_{L}.png"), (PX, BUS_Y[0] - 12, 76, 48), hide=layer_only(L)))
    # stage RND, SEQ/RND, STEP, RESET
    for st in range(2):
        cx = (step_x(3 + 8 * st) + step_x(4 + 8 * st)) / 2
        kids.append(entry(f"stage {st+1} rnd", "Button",
                          {"version": 2, "onImage": f"stage{st+1}_on.png", "offImage": f"stage{st+1}_off.png", "buttonId": 1,
                           "numButtonsInGroup": 1, "handleName": f"Parameter {P_STAGE1 + st}", "gestureBehaviour": "Instant"},
                          (cx - 65, STAGE_Y, 130, 24), focus="Yes"))
    # ---- right panel ----
    def radio(name, p, labels, y):
        n = len(labels); w = (PW - 8 * (n - 1)) / n
        for k, lab in enumerate(labels):
            kids.append(entry(f"{name} {lab}", "Button",
                              {"version": 2, "onImage": f"pn{n}_{name}{k}_on.png", "offImage": f"pn{n}_{name}{k}_off.png",
                               "buttonId": k, "numButtonsInGroup": n, "handleName": f"Parameter {p}", "gestureBehaviour": "Instant"},
                              (PX + k * (w + 8), y + 16, w, 36), focus="Yes"))
    radio("order", P_ORDER, PANEL_LABELS["order"], PANEL_ROWS["order"])
    radio("quant", P_QUANT, PANEL_LABELS["quant"], PANEL_ROWS["quant"])
    radio("follow", P_FOLLOW, PANEL_LABELS["follow"], PANEL_ROWS["follow"])
    for k, (p, nm) in enumerate(((P_VOICE, "voice"), (P_PORT, "port"))):      # on/off toggles
        kids.append(entry(f"out {nm}", "Button",
                          {"version": 2, "onImage": f"tg_{nm}_on.png", "offImage": f"tg_{nm}_off.png", "buttonId": 1,
                           "numButtonsInGroup": 1, "handleName": f"Parameter {p}", "gestureBehaviour": "Instant"},
                          (PX + k * 116, PANEL_ROWS["out"] + 16, 108, 36), focus="Yes"))
    # velocity and humanize: number boxes that drag (or follow the encoder when selected)
    for k, p in enumerate((P_VEL, P_HUM)):
        x, y = PX + k * 116, PANEL_ROWS["vel"] + 16
        kids.append(entry(f"track {p}", "Image", image("hslider_track.png"), (x, y, 108, 36)))
        kids.append(entry(f"slider {p}", "Slider", {"version": 3, "sliderType": "TrackAndThumb", "direction": "Horizontal",
                                                    "thumbImage": "hslider_thumb.png", "thumbTrackVisible": False, "revealedImage": "",
                                                    "handleName": f"Parameter {p}"}, (x, y, 108, 36), focus="Yes"))
        kids.append(entry(f"readout {p}", "Label", {"version": 1, "textStyle": text_style(13, "ffffffff", "SemiBold", "right verticallyCentred"),
                                                    "type": "Value", "handleName": f"WithPrefix[]/Parameter {p}"}, (x + 52, PANEL_ROWS["vel"] - 2, 56, 16)))
    # drop-downs: tap / Enter opens the MPC pop-up list, the encoder scrolls it
    for k, p in enumerate((P_BASE, P_DIV)):
        kids.append(entry(f"drop {p}", "dropdown", {"version": 1, "handleName": "Data"},
                          (PX + k * 116, PANEL_ROWS["drop"] + 16, 108, 36), focus="Yes",
                          remap=[{"key": "Data", "value": f"Parameter {p}"}]))
    for k, (p, nm) in enumerate(((P_STEPBTN, "step"), (P_RESETBTN, "reset"))):
        kids.append(entry(nm, "Button",
                          {"version": 2, "onImage": f"big_{nm}_on.png", "offImage": f"big_{nm}_off.png", "buttonId": 1, "numButtonsInGroup": 1,
                           "handleName": f"ResetOnGestureEnd/Parameter {p}", "gestureBehaviour": "Instant"},
                          (STEPBTN_X + k * (STEPBTN_W + 6), STEPBTN_Y, STEPBTN_W, STEPBTN_H), focus="Yes"))
    # how-to line per layer, and the pointer at the pill row in CONTROL view
    for L in range(3):
        kids.append(entry(f"hint {L}", "Image", image(f"hint_{L}.png"), (24, HINT_Y, 990, 22), hide=layer_only(L)))
    kids.append(entry("pill pointer", "Image", image("hint_pill.png"), (10, 124, 12, 12), hide=layer_only(2)))
    qlb = [f"{step_x(4*g)-26} 116 {step_x(4*g+3)-step_x(4*g)+52} {NOTE_Y + 24 - 116}" for g in range(4)]
    return {"version": 1, "tabName": "SEQ", "fnKeyIndex": 0, "fnKeySubIndex": 0,
            "componentDefinition": component(kids, colour="ff121112"), "qlinkBoundsData": qlb}

# ---- the SET tab (generic MPC sliders) -----------------------------------------
SET_GRID = [[P_VOLUME, P_VOICE, P_PORT, P_FOLLOW], [P_BASE, P_QUANT, P_DIV, P_GATE], [P_ACCENT, P_PADBUS, P_VEL, P_HUM], [P_DIAG, P_DIAG + 1, P_LOOP, P_OUTMODE]]
GX, GY = [23, 343, 663, 983], [45, 196, 346, 497]

SET_CHOICES = {P_VOICE, P_PORT, P_BASE, P_QUANT, P_DIV, P_FOLLOW, P_PADBUS, P_LOOP, P_OUTMODE}   # have replacementStrings -> pop-up list
SET_DISPLAY = {P_DIAG, P_DIAG + 1}                                 # read-only diagnostics

def set_slot(overlay):
    """A selectable slot like the MPC's own: touch = focus (encoder edits it) + its Q-Link bank;
    double tap / Enter = the pop-up list or the big knob."""
    focus = entry("focus", "Focus", {"version": 1, "backgroundColour": "19ffffff", "outlineColour": "fff05a1e",
                                     "backgroundInset": 4.0, "outlineThickness": 2.0}, (0, 0, 278, 107))
    focus["bounds"]["whenVisible"] = "WhenFocussed"
    slider = entry("slider", "Slider", {"version": 1, "handleName": "Data"}, (15, 15, 248, 77))
    acts = [action("Mouse Down", "Q-Link", "Data"), action("Double Click", "Show Overlay", "Data", overlay),
            action("Enter Pressed", "Show Overlay", "Data", overlay)]
    return component([focus, slider], acts)

def set_tab(local_defs):
    local_defs.append({"key": "setChoice", "value": set_slot("menu overlay")})
    local_defs.append({"key": "setValue", "value": set_slot("knob overlay")})
    kids = []
    for r, row in enumerate(SET_GRID):
        for c, p in enumerate(row):
            if p is None:
                continue
            rect = (GX[c], GY[r], 278, 107)
            if p in SET_DISPLAY:
                kids.append(entry(f"set {p}", "Slider", {"version": 1, "handleName": f"Parameter {p}"},
                                  (GX[c] + 15, GY[r] + 15, 248, 77), show="Hide"))
            else:
                kids.append(entry(f"set {p}", "setChoice" if p in SET_CHOICES else "setValue", {"version": 1, "handleName": "Data"},
                                  rect, focus="Yes", show="Hide", remap=[{"key": "Data", "value": f"Parameter {p}"}]))
    qlb = ["13 35 1254 127", "13 186 1254 127", "13 336 1254 127", "28 487 1239 127"]
    return {"version": 1, "tabName": "SET", "fnKeyIndex": 2, "fnKeySubIndex": 0,
            "componentDefinition": component(kids, colour="ff1e1d1e"), "qlinkBoundsData": qlb}

# ---- fader pages (VOICE per bus, FX): 2600-style LED-cap faders in boxed groups -----------
# Four sections of four = the four Q-Link banks. FILTER has a second page (same places, < > button).
VOICE_GROUPS = [("ENVELOPE", (255, 176, 32), [(K_ATT, "ATTACK"), (K_DEC, "DECAY"), (K_SUS, "SUSTAIN"), (K_REL, "RELEASE")]),
                ("FILTER", (255, 42, 26), [(K_CUT, "CUTOFF"), (K_RES, "RESO"), (K_ENV, "ENV AMT"), (K_KEY, "KEY TRK")]),
                ("OUTPUT", (86, 240, 106), [(K_GLIDE, "GLIDE"), (K_LEVEL, "LEVEL"), (K_EQLO, "EQ LOW"), (K_EQHI, "EQ HIGH")]),
                ("SENDS", (90, 160, 255), [(K_SEND1, "SEND 1"), (K_SEND2, "SEND 2"), (K_SEND3, "SEND 3"), (K_SEND4, "SEND 4")])]
FILTER_PAGE2 = [(K_VELF, "VEL>FLT"), (K_MODE, "MODE"), (K_DRIVE, "DRIVE"), (K_ACCENT, "ACCENT")]
VF_Y, VF_H, VF_W = 136, 360, 52
GROUP_COLOURS = [(255, 176, 32), (255, 42, 26), (86, 240, 106), (90, 160, 255)]

def page_layout(groups, x0, pitch, gap):
    """[(key, name, colour index, x)] and [(group name, colour, first x, last x)]."""
    out, boxes, x = [], [], x0
    for gname, col, items in groups:
        xa = x
        for key, nm in items:
            out.append((key, nm, GROUP_COLOURS.index(col), x)); x += pitch
        boxes.append((gname, col, xa, x - pitch)); x += gap
    return out, boxes

VOICE_LAYOUT = page_layout(VOICE_GROUPS, 52, 58, 18)

def make_fader_background(path, title, layout, hint):
    im = Image.new("RGB", (1280, 628), PANEL); d = ImageDraw.Draw(im)
    d.rectangle([10, 8, 1270, 620], outline=ORANGE, width=2)
    d.text((24, 12), "Sixteen01", font=font(30, serif=True), fill=ORANGE)
    d.text((182, 24), title, font=font(11), fill=(200, 196, 188))
    faders, boxes = layout
    for gname, col, xa, xb in boxes:
        d.rounded_rectangle([xa - 31, 92, xb + 31, 536], 6, outline=col, width=1)
        text_c(d, ((xa + xb) / 2, 99), gname, font(11), col)
    top, bot = VF_Y + CAP_H // 2, VF_Y + VF_H - CAP_H // 2
    for key, nm, gi, x in faders:
        if not (title.startswith("VOICE") and gi == 1):    # FILTER names: per-page overlay images
            text_c(d, (x, 117), nm, font(10), WHITE)
        d.rectangle([x - 3, VF_Y, x + 3, VF_Y + VF_H], fill=(0, 0, 0), outline=(60, 60, 60))
        for j in range(11):
            y = bot - j * (bot - top) / 10.0
            w = 18 if j % 5 == 0 else 11
            d.line([x - w, y, x - 7, y], fill=(150, 145, 138)); d.line([x + 7, y, x + w, y], fill=(150, 145, 138))
    d.text((24, 598), hint, font=font(12, bold=False), fill=GREY)
    im.save(path)

def make_led_cap(path, colour):
    W, H = CAP_W + 16, CAP_H + 16
    im = Image.new("RGBA", (W, H), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
    box = [8, 8, 8 + CAP_W - 1, 8 + CAP_H - 1]
    d.rounded_rectangle(box, 3, fill=colour + (255,), outline=(255, 255, 255, 200))
    d.rounded_rectangle([box[0] + 6, box[1] + 7, box[2] - 6, box[3] - 7], 2, fill=(255, 250, 235, 255))
    im = glow(im, colour, 6)
    im.save(path)

def led_fader_component(gi):
    inner = [entry("fader", "Slider", {"version": 3, "sliderType": "TrackAndThumb", "direction": "Vertical",
                                        "thumbImage": f"cap_led{gi}.png", "thumbTrackVisible": False,
                                        "revealedImage": "", "handleName": "Data"}, (0, 0, VF_W, VF_H + 16))]
    return component(inner, [action("Mouse Down", "Q-Link", "Data"), action("Double Click", "Show Overlay", "Data", "knob overlay"),
                              action("Enter Pressed", "Show Overlay", "Data", "knob overlay")])

def page_qlb(layout):
    return [f"{xa - 30} 93 {xb - xa + 60} 442" for _g, _c, xa, xb in layout[1]]   # one bank per section box

def voice_tab(local_defs, bus):
    kids = [entry("background", "Image", image(f"bg_voice{bus+1}.png"), (0, 0, 1280, 628))]
    page = lambda n: [f"IndexedEnabling/{n}/2/Parameter {P_FILTERPAGE}"]
    filter_x = [x for _k, _n, gi, x in VOICE_LAYOUT[0] if gi == 1]
    def fader(key, nm, gi, x, hide=None):
        p = pv(bus, key)
        rect = (x - VF_W / 2, VF_Y - 8, VF_W, VF_H + 16)
        kids.append(entry(f"fader {nm}", f"ledFader{gi}", {"version": 1, "handleName": "Data"}, rect, focus="Yes", hide=hide,
                          remap=[{"key": "Data", "value": f"Parameter {p}"}]))
        kids.append(entry(f"value {nm}", "Label", {"version": 1, "textStyle": text_style(13, "ffcfcac0", "Regular"), "type": "Value",
                                                   "handleName": f"WithPrefix[]/Parameter {p}"}, (x - 29, 508, 58, 20), hide=hide))
    for key, nm, gi, x in VOICE_LAYOUT[0]:
        fader(key, nm, gi, x, page(0) if gi == 1 else None)
    for (key, nm), x in zip(FILTER_PAGE2, filter_x):
        fader(key, nm, 1, x, page(1))
    for n in (0, 1):                                      # the FILTER names for each page
        kids.append(entry(f"filter names {n}", "Image", image(f"filter_names{n}.png"), (filter_x[0] - 29, 110, filter_x[-1] - filter_x[0] + 58, 16), hide=page(n)))
    kids.append(entry("filter page", "Button", {"version": 2, "onImage": "fpage_2.png", "offImage": "fpage_1.png", "buttonId": 1,
                                                "numButtonsInGroup": 1, "handleName": f"Parameter {P_FILTERPAGE}", "gestureBehaviour": "Instant"},
                      (filter_x[-1] + 31 - 50, 94, 48, 18), focus="Yes"))
    for k, lab in enumerate(PANEL_LABELS["wave"]):        # this bus's wave
        kids.append(entry(f"wave {lab}", "Button",
                          {"version": 2, "onImage": f"layer_w{k}_on.png", "offImage": f"layer_w{k}_off.png", "buttonId": k,
                           "numButtonsInGroup": 6, "handleName": f"Parameter {pv(bus, K_WAVE)}", "gestureBehaviour": "Instant"},
                          (588 + k * 57, 52, 52, 30), focus="Yes"))
    kids.append(entry("voice on", "Button", {"version": 2, "onImage": "tg_busvoice_on.png", "offImage": "tg_busvoice_off.png", "buttonId": 1,
                                             "numButtonsInGroup": 1, "handleName": f"Parameter {pv(bus, K_ON)}", "gestureBehaviour": "Instant"},
                      (940, 52, 70, 30), focus="Yes"))
    # bus jump buttons: touching one selects that bus's Q-Link bank (Q-Link action on its ATTACK). Whether the
    # MPC also turns to that sub-tab is to be seen on the device.
    for k in range(8):
        kids.append(entry(f"bus {k+1}", f"busJump{k}_{int(k == bus)}", {"version": 1, "handleName": "Data"}, (70 + k * 58, 50, 52, 34),
                          remap=[{"key": "Data", "value": f"Parameter {pv(k, K_ATT)}"}]))
    return {"version": 1, "tabName": f"VOICE {bus+1}", "fnKeyIndex": 1, "fnKeySubIndex": bus,
            "componentDefinition": component(kids, colour="ff121112"), "qlinkBoundsData": page_qlb(VOICE_LAYOUT)}

def fader_defs(local_defs):
    for gi in range(len(GROUP_COLOURS)):
        local_defs.append({"key": f"ledFader{gi}", "value": led_fader_component(gi)})
    for k in range(8):
        for lit in (0, 1):
            img = entry("img", "Image", image(f"busbtn{k+1}_{lit}.png"), (0, 0, 52, 34))
            local_defs.append({"key": f"busJump{k}_{lit}", "value": component([img], [action("Mouse Down", "Q-Link", "Data")])})

def qlinks():
    seq = {}
    for i in range(STEPS):            # row r of steps (4 per row) sits by knob row r: Q-Link 13 + c - 4r
        r, c = divmod(i, 4)
        seq[f"Q-Link {13 + c - 4*r}"] = P_PITCH + i
    st = {f"Q-Link {n}": -1 for n in range(1, 17)}
    for r, row in enumerate(SET_GRID):
        for c, p in enumerate(row):
            if p is not None:
                st[f"Q-Link {13 + c - 4*r}"] = p
    def knobs(params):
        m = {f"Q-Link {n}": -1 for n in range(1, 17)}
        for i, p in enumerate(params[:16]):
            r, c = divmod(i, 4)
            m[f"Q-Link {13 + c - 4*r}"] = p
        return m
    voice = [knobs([pv(b, k) for k, _n, _g, _x in VOICE_LAYOUT[0]]) for b in range(8)]   # ENV / FILTER p1 / OUTPUT / SENDS
    order = lambda m: {f"Q-Link {n}": m[f"Q-Link {n}"] for n in range(1, 17)}
    return {"version": 4, "info": {"version": 1, "type": "CompleteDescription"},
            "Screen Mode Q-Links": {"version": 4, "map": [
                {"Tab": 1, "SubTab": 1, "Bank Direction": "RowTopDown", "Q-Links": order(seq)},
                *[{"Tab": 2, "SubTab": b + 1, "Bank Direction": "RowTopDown", "Q-Links": order(voice[b])} for b in range(8)],
                {"Tab": 3, "SubTab": 1, "Bank Direction": "RowTopDown", "Q-Links": order(st)}]},
            "Program Mode Q-Links": {f"Q-Link {n}": P_PITCH + n - 1 for n in range(1, 17)}}

def replacement_strings():
    note = lambda n: ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"][n % 12] + str(n // 12 - 2)   # MPC naming: 60 = C3
    rs = [(P_LAYER, ["BUSES", "PLAY", "CONTROL"]), (P_ORDER, ["FW", "BW", "RND", "OSC"]),
          (P_STAGE1, ["Off", "On"]), (P_STAGE2, ["Off", "On"]), (P_VOICE, ["Off", "On"]), (P_PORT, ["Off", "On"]),
          (P_BASE, [note(n) for n in range(24, 85)]), (P_QUANT, ["Free", "1 Oct", "2 Oct"]),
          (P_DIV, ["1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32"]), (P_FOLLOW, ["Off", "Hold", "Gate"]), (P_PADBUS, ["Bus %d" % n for n in range(1, 9)]), (P_LOOP, ["Free", "Restart"]), (P_OUTMODE, ["Mix", "Separate"])]
    rs += [(pv(b, K_WAVE), ["Sine", "Triangle", "Saw", "Square", "Pulse", "Noise"]) for b in range(8)] + [(pv(b, K_MODE), ["LP", "BP", "HP"]) for b in range(8)] + [(pv(b, K_ON), ["Off", "On"]) for b in range(8)]
    for i in range(STEPS):
        rs += [(P_BUS + i, ["Stage Bus", "Bus 2", "Bus 1"]), (P_PLAY + i, ["Tie", "Accent", "Play"]),
               (P_CTL + i, ["Reset", "Skip", "Rest"]), (P_CTLON + i, ["Off", "On"])]
    rs += [(P_STAGEBUS, ["Bus %d" % n for n in range(1, 9)]), (P_STAGEBUS + 1, ["Bus %d" % n for n in range(1, 9)])]
    out = [{"key": f"Parameter {p}", "value": v} for p, v in rs]
    for i in range(STEPS):   # distinct fader stops: 25 for 2 OCT (the plain handle), 13 for 1 OCT (its own handle)
        out.append({"key": fader_handle(i, 2), "value": ["+%d" % k for k in range(25)]})
        out.append({"key": fader_handle(i, 1), "value": ["+%d" % k for k in range(13)]})
    return out

def main():
    os.makedirs(OUT, exist_ok=True)
    o = lambda n: os.path.join(OUT, n)
    make_background(o("bg_seq.png"))
    make_cap(o("cap_white.png"), False); make_cap(o("cap_blue.png"), True)
    for b in range(8):
        make_fader_background(o(f"bg_voice{b+1}.png"), f"VOICE  -  BUS {b+1}", VOICE_LAYOUT,
                              "Each bus has its own voice. Tap 1-8 (or press VOICE again) for another bus.  SEND 1-4 feed the plugin's send outputs 9-12.")
        ImageDraw.Draw(img_ := Image.open(o(f"bg_voice{b+1}.png"))).text((24, 58), "BUS", font=font(13), fill=ORANGE)
        d_ = ImageDraw.Draw(img_); d_.text((548, 61), "WAVE", font=font(10), fill=ORANGE); img_.save(o(f"bg_voice{b+1}.png"))
    for gi, col in enumerate(GROUP_COLOURS):
        make_led_cap(o(f"cap_led{gi}.png"), col)
    for k in range(8):                                   # bus jump buttons: _1 = the bus this page shows
        for lit in (0, 1):
            fr = Image.new("RGBA", (52, 34), (0, 0, 0, 0)); d = ImageDraw.Draw(fr)
            d.rounded_rectangle([0, 0, 51, 33], 4, fill=ORANGE + (255,) if lit else (30, 29, 30, 255), outline=ORANGE + (255,) if lit else (90, 90, 90, 255))
            text_c(d, (26, 8), str(k + 1), font(15), (255, 255, 255, 255) if lit else (190, 190, 190, 255))
            fr.save(o(f"busbtn{k+1}_{lit}.png"))
    make_button(o("tg_busvoice_on.png"), 70, 30, "VOICE ON", True); make_button(o("tg_busvoice_off.png"), 70, 30, "VOICE OFF", False)
    xs = [x for _k, _n, gi, x in VOICE_LAYOUT[0] if gi == 1]
    for n, names in enumerate(([nm for _k, nm in VOICE_GROUPS[1][2]], [nm for _k, nm in FILTER_PAGE2])):
        im = Image.new("RGBA", (xs[-1] - xs[0] + 58, 16), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
        for nm, x in zip(names, xs): text_c(d, (x - xs[0] + 29, 1), nm, font(10), WHITE)
        im.save(o(f"filter_names{n}.png"))
    for n, lab in ((1, "1/2  >"), (2, "<  2/2")):
        make_button(o(f"fpage_{n}.png"), 48, 18, lab, n == 2)
    for k, lab in enumerate(PANEL_LABELS["wave"]):
        make_button(o(f"layer_w{k}_on.png"), 52, 30, lab, True); make_button(o(f"layer_w{k}_off.png"), 52, 30, lab, False)
    make_switch_strip(o("sw_bus.png"), (255, 176, 32), True)
    make_switch_strip(o("sw_play.png"), (86, 240, 106), True)
    make_switch_strip(o("sw_ctl_on.png"), (255, 42, 26), True)
    make_switch_strip(o("sw_clear.png"), (0, 0, 0), False, clear=True)
    for nm in ("step", "reset"):
        for on in (True, False):
            W, H = STEPBTN_W, STEPBTN_H
            im = Image.new("RGBA", (W, H), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
            d.rounded_rectangle([0, 0, W - 1, H - 1], 5, fill=(170, 170, 165, 255) if on else (236, 236, 230, 255), outline=(120, 120, 120, 255))
            text_c(d, (W / 2, H / 2 - 8), nm.upper(), font(13), (30, 30, 30, 255))
            im.save(o(f"big_{nm}_{'on' if on else 'off'}.png"))
    for key, labels in PANEL_LABELS.items():
        n = len(labels); w = round((PW - 8 * (n - 1)) / n)
        for k, lab in enumerate(labels):
            make_button(o(f"pn{n}_{key}{k}_on.png"), w, 36, lab, True); make_button(o(f"pn{n}_{key}{k}_off.png"), w, 36, lab, False)
    for nm, lab in (("voice", "VOICE"), ("port", "MIDI OUT")):
        make_button(o(f"tg_{nm}_on.png"), 108, 36, lab, True); make_button(o(f"tg_{nm}_off.png"), 108, 36, lab, False)
    im = Image.new("RGBA", (108, 36), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
    d.rounded_rectangle([0, 0, 107, 35], 4, fill=(0, 0, 0, 255), outline=ORANGE + (255,), width=1)
    d.polygon([(88, 14), (100, 14), (94, 22)], fill=ORANGE + (255,))
    im.save(o("drop_box.png"))
    im = Image.new("RGBA", (108, 36), (0, 0, 0, 0)); d = ImageDraw.Draw(im)       # horizontal slider: track box ...
    d.rounded_rectangle([0, 0, 107, 35], 4, fill=(0, 0, 0, 255), outline=ORANGE + (255,), width=1)
    d.line([10, 18, 97, 18], fill=(90, 90, 90, 255), width=3)
    im.save(o("hslider_track.png"))
    im = Image.new("RGBA", (16, 30), (0, 0, 0, 0)); d = ImageDraw.Draw(im)        # ... and its thumb
    d.rounded_rectangle([0, 0, 15, 29], 3, fill=ORANGE + (255,), outline=(255, 220, 200, 255))
    d.line([8, 6, 8, 23], fill=(255, 255, 255, 255), width=2)
    im.save(o("hslider_thumb.png"))
    hints = ["BUSES: drag a switch - BUS 1 / BUS 2 / stage bus.  Tap the box after a stage to pick its bus.",
             "PLAY: drag a switch - PLAY / ACCENT / TIE.",
             "CONTROL: TAP a step number to switch its control on (red), then drag the switch - REST / SKIP / RESET."]
    for L, t in enumerate(hints):
        im = Image.new("RGBA", (990, 22), (0, 0, 0, 0)); ImageDraw.Draw(im).text((0, 4), t, font=font(12, bold=False), fill=GREY + (255,))
        im.save(o(f"hint_{L}.png"))
    im = Image.new("RGBA", (12, 12), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
    d.polygon([(1, 1), (11, 6), (1, 11)], fill=(255, 90, 70, 255))
    im.save(o("hint_pill.png"))
    for s in (1, 2):
        make_button(o(f"stage{s}_on.png"), 130, 24, f"STAGE {s} · RND", True); make_button(o(f"stage{s}_off.png"), 130, 24, f"STAGE {s} · RND", False)
    make_box(o("box.png"))
    for size, (bw, bh, fs, outline, width) in (("s", (30, 22, 15, ORANGE + (255,), 1)), ("l", (48, 34, 22, (255, 255, 255, 255), 2))):
        strip = Image.new("RGBA", (48, 34 * 8), (0, 0, 0, 0))
        for k in range(8):
            fr = Image.new("RGBA", (48, 34), (0, 0, 0, 0)); d = ImageDraw.Draw(fr)
            x0, y0 = (48 - bw) // 2, (34 - bh) // 2
            d.rounded_rectangle([x0, y0, x0 + bw - 1, y0 + bh - 1], 3, fill=(0, 0, 0, 255), outline=outline, width=width)
            text_c(d, (24, 17 - fs * 0.62), str(k + 1), font(fs), (255, 255, 255, 255))
            strip.paste(fr, (0, 34 * k))
        strip.save(o(f"stagebus_{size}.png"))
    for L, names in enumerate([["BUS 1", "BUS 2", "STAGE"], ["PLAY", "ACCENT", "TIE"], ["REST", "SKIP", "RESET"]]):
        im = Image.new("RGBA", (76, 48), (0, 0, 0, 0)); d = ImageDraw.Draw(im); f = font(12)
        for j, t in enumerate(names):
            d.text((2, BUS_Y[j] - BUS_Y[0] + 12 - 7), t, font=f, fill=(255, 255, 255, 255))
        im.save(o(f"lines_{L}.png"))
    for i in range(STEPS):   # step-number on/off pills for the CONTROL view
        for on in (True, False):
            im = Image.new("RGBA", (44, 22), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
            d.rounded_rectangle([6, 2, 37, 19], 8, fill=(255, 42, 26, 255) if on else (40, 14, 12, 255),
                                outline=(255, 140, 120, 255) if on else (110, 45, 36, 255))
            if on: im = glow(im, (255, 42, 26), 3); d = ImageDraw.Draw(im)
            text_c(d, (22, 4), str(i + 1), font(11), (255, 255, 255, 255) if on else (200, 150, 140, 255))
            im.save(o(f"num{i+1}_{'on' if on else 'off'}.png"))
    for q, semis in QUANT_SEMIS.items():
        make_ticks(o(f"ticks_{q}.png"), semis)
    for nm in ("buses", "play", "control"):
        make_button(o(f"layer_{nm}_on.png"), 80, 26, nm.upper(), True); make_button(o(f"layer_{nm}_off.png"), 80, 26, nm.upper(), False)
    local_defs = []
    fader_defs(local_defs)
    tabs = [seq_tab(local_defs)] + [voice_tab(local_defs, b) for b in range(8)] + [set_tab(local_defs)]
    menu = Obj([("version", 1), ("version", 1),
                ("actions", [action("Focus Lost", "Focus Lost", "Focus Lost")]),
                ("withNumbers", False), ("handleName", "Data")])
    overlay = component([entry("overlay", "MenuOverlay", menu, (0, 0, 1280, 800), focus="Yes")])   # exactly as the SDK reference
    overlay["ignoreMousePresses"] = True
    local_defs.append({"key": "menu overlay", "value": overlay})
    knob = Obj([("version", 2), ("version", 1), ("actions", [action("Focus Lost", "Focus Lost", "Focus Lost")]),
                ("overlayType", "Knob With Header"), ("scaleType", "Linear"), ("polarityType", "Unipolar"),
                ("showMinusSign", True), ("handleName", "Data")])
    kov = component([entry("overlay", "KnobOverlay", knob, (0, 0, 1280, 800), focus="Yes")])
    kov["ignoreMousePresses"] = True
    local_defs.append({"key": "knob overlay", "value": kov})
    tui = {"pageData": {"version": 1,
                        "componentDefinitions": {"version": 2, "importFiles": [], "localComponentDefinitions": local_defs},
                        "replacementStrings": replacement_strings(),
                        "info": {"version": 1, "type": "CompleteDescription"},
                        "tabs": tabs}}
    with open(o("TUI.json"), "w") as f:
        f.write(dump_json(tui) + "\n")
    with open(o("Q-Links.json"), "w") as f:
        json.dump(qlinks(), f, indent=1)
    print("wrote", OUT)

if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Generate the hand-written MPC skin for Sixteen04 (4 SEQ pages, lanes, standalone stages).

Writes plugins/Sixteen04/skins/{TUI.json, Q-Links.json, *.png}. build.py copies that folder
verbatim to "Plugin Skins/". Layout follows mockup/index.html (SEQ page) at 1280 x 628.

Parameter indices must match src/Sixteen04.cpp (tests print them).
The MPC's menu overlay opens EMPTY for VST2 plugins, so every choice is a drag/encoder box or buttons.
"""
import json, os, sys
from PIL import Image, ImageDraw, ImageFont, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "sdk", "tools"))
from gen_ui import Obj, dump_json   # ordered JSON writer that keeps the overlay's duplicate "version" keys
OUT = os.path.join(HERE, "..", "plugins", "Sixteen04", "skins")
# --desktop: the desktop (CLAP) build's variant - the same skin plus its extra controls (FILTER MODEL, ANALOG per bus; 16 stack voices).
# Only the files that differ are kept, in desktop/skin_desktop/ (laid over the MPC skin by desktop/tools/pack_skin.py).
DESKTOP = "--desktop" in sys.argv
DESKTOP_OUT = os.path.join(HERE, "..", "desktop", "skin_desktop")
DESKTOP_FILES = ["TUI.json", "Q-Links.json", "fmodel_strip.png", "voices16_strip.png",
                 "bg_patch.png", "backpanel.png", "jack.png"] + [f"bg_voice{b+1}.png" for b in range(8)]
P_FMODEL0 = 1252                  # desktop only: per bus FILTER MODEL (src/Sixteen04.cpp kFModel0)
FMODELS = ["CLEAN", "OB 12", "OB 24", "LADDER", "DIODE", "K35", "WARM", "SURGE"]          # = sixteen04hq::kModels
FMODEL_SHORT = ["CLEAN", "OB-X 12", "OB-X 24", "LADDER", "DIODE", "K35", "WARM", "SURGE"]   # the half-width box (the list: FMODELS)
P_ANALOG0 = 1260 if DESKTOP else 1252   # per bus ANALOG 0-100 % (src/Sixteen04.cpp kAnalog0: after FILTER MODEL on the desktop)
FMODEL_Y = 522                    # VOICE right column, under the LFO: FILTER MODEL | ANALOG

# ---- parameter indices (src/Sixteen04.cpp) ---------------------------------
(P_VOLUME, P_LAYER, P_ORDER, P_STEPBTN, P_RESETBTN, P_VOICE, P_PORT, P_BASE, P_QUANT, P_DIV, P_GATE, P_FOLLOW,
 P_ACCENT, P_PADBUS, P_VEL, P_HUM, P_LOOP, P_OUTMODE, P_FILTERPAGE, P_DIAG, _P_DIAG2, P_PAGES) = range(22)
P_PAGELANE, P_PAGEORDER, P_PAGEDIV = 22, 26, 30              # per page
P_STAGERND, P_ALONE, P_STAGEDIV, P_STAGEBUS, P_PH = 34, 42, 50, 58, 66   # per stage
P_PITCH, P_BUS, P_PLAY, P_CTL, P_CTLON = 74, 138, 202, 266, 330          # per step (64)
P_BUSV0, KVP = 394, 22          # per-bus voice block: 394 + bus * 22 + k
P_FXMODE = 570                  # built-in send effects: 571.. drive, chorus, delay, reverb (4 each)
(P_DRV_AMT, P_DRV_TONE, P_DRV_LOW, P_DRV_RET, P_CH_RATE, P_CH_DEPTH, P_CH_DELAY, P_CH_RET,
 P_DL_TIME, P_DL_FB, P_DL_TONE, P_DL_RET, P_RV_SIZE, P_RV_DAMP, P_RV_PRE, P_RV_RET) = range(571, 587)
P_STACK0, KSP = 587, 5          # per-bus voice stack: 587 + bus * 5 + k (k: voices, detune, interval, blend wave, blend)
ST_VOICES, ST_DETUNE, ST_INTERVAL, ST_BLENDWAVE, ST_BLEND = range(5)
def ps(bus, k): return P_STACK0 + bus * KSP + k
P_PMUTE, P_SMUTE = 627, 631       # per page / per stage MUTE
P_PUSE = 639                      # per page: in the chain (PAGES IN USE switches)
P_PBASE, P_PRANGE = 643, 647       # per page: BASE NOTE, and its range as read-only text
P_SPREAD = 651                    # per bus: STACK stereo SPREAD 0-200 %
P_PLOCK = 659                     # per page: LOCK the range in Follow
P_SHARE = 663                     # per stage, read-only: 'SHARES BUS n' when another part uses its bus
P_ENVPAGE = 671                   # VOICE ENVELOPE section: 0 = AMP, 1 = FILTER
P_FENV0 = 672                     # per bus, FILTER envelope: attack, decay, sustain, release
def pfe(bus, k): return P_FENV0 + bus * 4 + k
P_LFO0 = 704                      # per bus: LFO shape, sync, rate, retrig
def plfo(bus, k): return P_LFO0 + bus * 4 + k
JACKS, COLS = 48, 12               # PATCH: 4 rows x 12 (Eugene 2026-12-06: the 16-wide text was far too small)
(P_CABLE0, P_CABLECOL0, P_COLMODE0, P_DEPTH0, P_OUTJACK0, P_INJACK0, P_COLVIEW0) = (736, 784, 832, 880, 928, 976, 1024)
(P_JACKTAP, P_PATCHARMED, P_PATCHMSG, P_PATCHSEL, P_PATCHINFO, P_SELDEPTH, P_SELMODE, P_SELCOLOUR, P_UNPATCH) = range(1072, 1081)
P_SHAPE0 = 1081                   # per bus: SHAPE
P_OUTROLE0, P_INROLE0, P_SELTYPE, P_SELITEM, P_SHOWSW = 1089, 1137, 1185, 1186, 1187   # PATCH: roles, TYPE / ITEM, back view
P_SHOWN0 = 1188                   # per step, UI: the cap you see (on the nearest tick while quantized)
# after ANALOG (both builds): NOTE ENTRY per page, its next step (display), COPY / PASTE / copy state per stage
P_NOTEIN0 = (1260 if "--desktop" in sys.argv else 1252) + 8
P_NOTESTEP, P_COPY0 = P_NOTEIN0 + 4, P_NOTEIN0 + 5
P_PASTE0, P_COPYSTATE0 = P_COPY0 + 8, P_COPY0 + 16
P_CELLVIEW0 = P_COPYSTATE0 + 8    # OUT matrix square per stage * 8 + bus: line-3 bus + 2 * (0 / played / shared)
P_DLSYNC, P_DLFREE = P_CELLVIEW0 + 64, P_CELLVIEW0 + 65   # DELAY SYNC / FREE and FREE TIME (0.3.0)
NUM_PARAMS = 1252
# A tap on a jack's name opens the full list of roles, by group (Eugene 2026-12-07: the list, not the knob pop-up).
# In 0.2.1 a DOUBLE tap on a 17 px name strip did nothing on the Live III; now one tap on the whole name box.
OUT_GROUPS = [("ENVELOPE", 0, 16), ("LFO", 16, 8), ("PADS", 24, 3), ("CLOCK", 27, 5), ("PAGES", 32, 16), ("STAGES", 48, 16),
              ("BUS GATE", 64, 8), ("BUS NOTE", 72, 8)]
def out_role_name(s): return jack_name(True, s) if s < 64 else ("GATE " if s < 72 else "NOTE ") + str(s % 8 + 1)
IN_GROUPS = [("VCA", 0, 8), ("CUTOFF", 8, 8), ("PITCH", 16, 8), ("SHAPE", 24, 8), ("RESO", 32, 8), ("LEVEL", 40, 8),
             ("LFO RATE", 48, 8), ("FX", 56, 4), ("GLOBAL", 60, 4), ("PAGES", 64, 16), ("STAGES", 80, 16), ("FILTER MODE", 96, 8)]
def in_role_name(d):
    if d < 56: return ["VCA ", "CUT ", "PITCH ", "SHAPE ", "RESO ", "LEVEL ", "RATE "][d // 8] + str(d % 8 + 1)
    if d < 64: return ["DRIVE", "CHORUS", "DLY FB", "REV SIZE", "TRANSP", "GATE", "HUMANIZE", "VOLUME"][d - 56]
    if d < 80: return "P%d" % ((d - 64) // 4 + 1) + [" STEP", " RESET", " TRANSP", " RND"][(d - 64) % 4]
    if d >= 96: return "MODE %d" % (d - 95)
    return "S%d" % ((d - 80) // 2 + 1) + [" STEP", " TRANSP"][(d - 80) % 2]
def role_list(out):
    """The full-screen list: every role with its group, in group order."""
    groups, n = (OUT_GROUPS, 80) if out else (IN_GROUPS, 96)
    names = []
    for i in range(n):
        g = [nm for nm, first, cnt in groups if first <= i < first + cnt][0]
        names.append(f"{g}  -  {out_role_name(i) if out else in_role_name(i)}")
    return names
LFO_SHAPES = ["SINE", "TRI", "SAW UP", "SAW DN", "SQUARE", "S&H"]
LFO_SYNCS = ["FREE", "4 BARS", "2 BARS", "1 BAR", "1/2", "1/4", "1/8", "1/16", "1/4T", "1/8T", "1/16T"]
# PATCH page (Eugene 2026-12-05): 4 rows x 16 columns; OUT on top, switch, IN below. 16 cable colours.
CABLE_COLOURS = [(230, 40, 40), (255, 120, 20), (255, 180, 30), (245, 235, 60), (170, 230, 40), (40, 180, 60), (110, 240, 170), (20, 150, 140),
                 (40, 215, 240), (110, 170, 255), (40, 80, 230), (110, 70, 200), (170, 80, 230), (235, 50, 200), (255, 150, 190), (150, 95, 50)]
def jack_name(out, k):
    n1 = str(k % 16 // 2 + 1)
    if k < 16: return (("FENV " if k % 2 else "AMP ") if out else ("CUT " if k % 2 else "VCA ")) + n1
    if k < 24: return ("LFO " if out else "PITCH ") + str(k - 15)
    if k < 32: return (["PAD NOTE", "PAD VEL", "PRESSURE", "RANDOM", "NOISE", "BEAT", "BAR", "PLAYING"] if out else
                       ["DRIVE", "CHORUS", "DLY FB", "REV SIZE", "TRANSP", "GATE", "HUMANIZE", "VOLUME"])[k - 24]
    if k < 48: return "P%d" % ((k - 32) // 4 + 1) + ([" CLK", " GATE", " CV", " END"] if out else [" STEP", " RESET", " TRANSP", " RND"])[(k - 32) % 4]
    return "S%d" % ((k - 48) // 2 + 1) + ([" GATE", " CV"] if out else [" STEP", " TRANSP"])[(k - 48) % 2]
def def_mode(k): return 2                 # INIT: every switch on T (Eugene 2026-12-05)
PATCH_ROWS = ["BUS 1-4", "BUS 5-8", "PAGES", "STAGES"]
PATCH_LIVE_ROWS = 4
# PATCH layout = configuration (Eugene 2026-12-07: the MPC's 7" screen needs bigger text than the desktop window).
# Always 4 rows x 12 columns (src/Sixteen04.cpp kCols: jack k sits at row k // 12, column k % 12); only the geometry
# and where the selected jack's controls go differ.
#   panel "side": controls in a column right of the bay (desktop);  "top": one strip above a full-width bay (MPC)
#   name_fs: the MPC font height (ascent + descent: 22 = capitals about 12 px); src_inline: an IN's source ('<LFO 2')
#   right of its jack instead of on a line of its own
#   role_tap: the gesture on a jack's name that opens role_popup (the MPC's menu overlay opens empty for plugins)
PATCH_LAYOUTS = {
    "desktop": dict(panel="side", x0=140, pitch=74, row_y0=86, row_h=133, jack=36, name_fs=13, src_fs=12, src_inline=False,
                    legend=110, right=1010, role_tap="Mouse Down", role_popup="menu overlay"),
    "mpc":     dict(panel="top", x0=136, pitch=97, row_y0=100, row_h=128, jack=28, name_fs=22, src_fs=15, src_inline=True,
                    legend=60, right=1256, role_tap="Mouse Down", role_popup="menu overlay"),
}
PL = PATCH_LAYOUTS["desktop" if DESKTOP else "mpc"]
PJ_X0, PJ_PITCH, PROW_Y0, PROW_H, JACK, NAME_FS = PL["x0"], PL["pitch"], PL["row_y0"], PL["row_h"], PL["jack"], PL["name_fs"]
ROLE_POPUP = PL["role_popup"]
PN_H = NAME_FS + 4                     # a name line
PB_H = JACK + 4                        # an OUT / IN band
PR_OUT, PR_IN = PN_H + 2, PN_H + 4 + PB_H        # band tops, from the row's top
PR_INNAME, PR_SRC = PR_IN + PB_H, PR_IN + PB_H + PN_H
BAY_L, BAY_R = 24, PL["right"]
def pj_x(c): return PJ_X0 + c * PJ_PITCH
def prow_y(r): return PROW_Y0 + r * PROW_H
STACK_ROWS = {"voices": 124, "detune": 194, "blend": 264}
LFO_ROWS = (352, 426)                                              # VOICE pages, under STACK: SHAPE / SYNC, RATE / RETRIG     # VOICE pages, right column (encoder-driven, no Q-Links)
(K_WAVE, K_ATT, K_DEC, K_SUS, K_REL, K_CUT, K_RES, K_ENV, K_KEY, K_VELF, K_GLIDE, K_LEVEL, K_ON,
 K_SEND1, K_SEND2, K_SEND3, K_SEND4, K_MODE, K_DRIVE, K_ACCENT, K_EQLO, K_EQHI) = range(22)
def pv(bus, k): return P_BUSV0 + bus * KVP + k
STEPS = 16                     # per page
PAGES = 4
TOTAL = 64
DIVS = ["1/1", "1/2", "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32", "1/32T", "1/64", "1/64T", "1/128"]
NOTE_NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
note_name = lambda n: NOTE_NAMES[n % 12] + str(n // 12 - 2)   # MPC naming: 60 = C3

# ---- colours / geometry ----------------------------------------------------
PANEL = (18, 17, 18)
ORANGE = (240, 90, 30)
BLUE = (47, 120, 255)          # plays separately: ALONE, LANE, the PAGES IN USE halves
WHITE = (242, 240, 234)
GREY = (140, 135, 128)
BUS_Y = [64, 80, 96]           # the three switch lines
SW_Y, SW_H, SW_W = 50, 60, 40  # switch hit box (knob drawn in the middle 20 px)
FAD_Y, FAD_H, FAD_W = 144, 376, 52
NOTE_Y, ARROW_Y, STAGE_Y, HINT_Y = 524, 548, 568, 598
CAP_W, CAP_H = 40, 24
LINE_END = 1034                # lines run on to their names at the top of the side panel (faders stay left of x ~1025)
PX, PW = 1040, 224             # right panel: quick controls (may be covered while the Q-Link pop-up shows)
# OUTPUTS (VOICE / MIDI OUT) live on the SET page only (Eugene 2026-12-05: free the SEQ panel); rows below move up
NOTEIN_Y = 548                 # NOTE ENTRY, under PAGES IN USE
PANEL_ROWS = {"order": 124, "quant": 184, "follow": 244, "drop": 304, "vel": 364, "mode": 424, "pages": 484}
STEPBTN_X, STEPBTN_Y, STEPBTN_W, STEPBTN_H = 1122, 52, 44, 50   # STEP / RESET / MUTE, right of the line names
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

def make_background(path, page=0):
    im = Image.new("RGB", (1280, 628), PANEL)
    d = ImageDraw.Draw(im)
    d.rectangle([10, 8, 1270, 620], outline=ORANGE, width=2)
    d.text((24, 12), "Sixteen04", font=font(30, serif=True), fill=ORANGE)
    d.text((190, 22), "PAGE", font=font(10), fill=ORANGE)
    for y in BUS_Y:
        d.line([step_x(0) - 12, y, LINE_END, y], fill=ORANGE, width=2)
    d.line([step_x(0) - 18, 118, step_x(15) + 18, 118], fill=ORANGE, width=1)
    f11 = font(11)
    top, bot = FAD_Y + CAP_H // 2, FAD_Y + FAD_H - CAP_H // 2
    for i in range(STEPS):
        x = step_x(i)
        text_c(d, (x, 124), str(16 * page + i + 1), f11, WHITE)
        d.rectangle([x - 3, FAD_Y, x + 3, FAD_Y + FAD_H], fill=(0, 0, 0), outline=(60, 60, 60))
        d.line([x, ARROW_Y, x, ARROW_Y + 7], fill=ORANGE, width=2)
        d.polygon([(x - 5, ARROW_Y + 7), (x + 5, ARROW_Y + 7), (x, ARROW_Y + 12)], fill=ORANGE)
    d.line([step_x(0), ARROW_Y + 12, step_x(15) + 16, ARROW_Y + 12], fill=ORANGE, width=2)
    d.polygon([(step_x(15) + 16, ARROW_Y + 7), (step_x(15) + 16, ARROW_Y + 17), (step_x(15) + 23, ARROW_Y + 12)], fill=ORANGE)
    d.text((step_x(15) + 28, ARROW_Y + 4), "A", font=f11, fill=ORANGE)
    d.text((410, 22), "TOP ROW", font=font(10), fill=ORANGE)
    d.line([PX - 10, 16, PX - 10, 612], fill=(70, 40, 30), width=1)
    f10 = font(10)
    for key, label in (("order", "ORDER"), ("quant", "QUANTIZE PITCH"), ("follow", "FOLLOW NOTES")):
        d.text((PX, PANEL_ROWS[key]), label, font=f10, fill=ORANGE)
    d.text((PX, PANEL_ROWS["drop"]), "BASE", font=f10, fill=ORANGE)         # BASE [x] LOCK   C1-C3
    d.text((PX + 116, PANEL_ROWS["drop"]), "STEP LENGTH", font=f10, fill=ORANGE)
    d.text((PX, PANEL_ROWS["vel"]), "VELOCITY", font=f10, fill=ORANGE)
    d.text((PX, PANEL_ROWS["pages"]), "PAGES IN USE", font=f10, fill=ORANGE)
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

def make_button(path, w, h, label, on, big=False, colour=None, fs=10):
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    if big:
        d.rounded_rectangle([0, 0, w - 1, h - 1], 5, fill=(170, 170, 165, 255) if on else (236, 236, 230, 255), outline=(120, 120, 120, 255))
    else:
        c = colour or ORANGE
        d.rounded_rectangle([0, 0, w - 1, h - 1], 3, fill=c + (255,) if on else (30, 29, 30, 255),
                            outline=c + (255,) if on else (90, 90, 90, 255))
        text_c(d, (w / 2, (h - fs - 2) / 2), label, font(fs), (255, 255, 255, 255) if on else (170, 170, 170, 255))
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
def fader_handle(g, q):
    """One handle per Quantize mode so each gets its own replacementStrings (= its own number of stops). g = 0..63."""
    return {2: f"Parameter {P_PITCH + g}", 1: f"WithName[Step {g+1}]/Parameter {P_PITCH + g}",
            0: f"WithName[Step {g+1} ]/Parameter {P_PITCH + g}"}[q]

def quant_only(q):
    return [f"IndexedEnabling/{q}/3/Parameter {P_QUANT}"]

def when(p, v, n):
    return [f"IndexedEnabling/{v}/{n}/Parameter {p}"]

PANEL_LABELS = {"order": ["FW", "BW", "RND", "OSC"], "wave": ["SIN", "TRI", "SAW", "SQR", "PLS", "NSE"], "quant": ["FREE", "1 OCT", "2 OCT"],
                "follow": ["OFF", "HOLD", "GATE"], "mode": ["CHAIN", "LANE"], "pages": ["1", "2", "3", "4"]}
knob_strip = lambda img, p, frames=3: {"version": 4, "knobType": "FilmStrip", "filmStrip": img, "numFrames": frames, "invert": False,
                                       "dragOrientation": "Vertical", "handleName": f"Parameter {p}"}
def tap_switch(name, p, rect, hide):
    """An invisible vertical slider over a 3-position switch: a tap jumps to the position touched (top / middle /
    bottom), a drag slides through them (Eugene 2026-12-06: the knob drag needed ~63 px per position, so a short
    flick did nothing). The film-strip knob under it only shows the position."""
    return entry(name, "Slider", {"version": 3, "sliderType": "TrackAndThumb", "direction": "Vertical", "thumbImage": "sw_thumb_clear.png",
                                  "thumbTrackVisible": False, "revealedImage": "", "handleName": f"Parameter {p}"}, rect, focus="Yes", hide=hide)
STAGE_CTL = [(0, 60, "copy"), (66, 56, "rnd"), (128, 62, "alone"), (196, 76, "len"), (278, 56, "mute")]   # x offset, width, kind (under each stage)
STAGE_CTL_W = 334

def hslider_slot(w=108, h=36, track="hslider_track.png", thumb="hslider_thumb.png"):
    """VELOCITY / HUMANIZE: a selectable slot like the SET page's (tap = select, main encoder turns it, white frame
    while selected), holding a horizontal fader that still drags. Double tap / Enter = the MPC's knob pop-up."""
    track = entry("track", "Image", image(track), (0, 0, w, h))
    slider = entry("slider", "Slider", {"version": 3, "sliderType": "TrackAndThumb", "direction": "Horizontal",
                                        "thumbImage": thumb, "thumbTrackVisible": False, "revealedImage": "",
                                        "handleName": "Data"}, (0, 0, w, h))
    foc = entry("focus", "Focus", {"version": 1, "backgroundColour": "19ffffff", "outlineColour": "ffffffff",
                                   "backgroundInset": 0.0, "outlineThickness": 2.0}, (0, 0, w, h))
    foc["bounds"]["whenVisible"] = "WhenFocussed"
    # Order matters: the focus frame goes UNDER the slider (as in Akai's sliderWithFocus). On top it caught every touch
    # once the slot was selected, so the thumb only dragged on the first touch (Live III 2026-12-05).
    return component([track, foc, slider], [action("Mouse Down", "Q-Link", "Data"), action("Double Click", "Show Overlay", "Data", "knob overlay"),
                                            action("Enter Pressed", "Show Overlay", "Data", "knob overlay")])

VALUE_BOXES = {"vbBus": ("stagebus_l.png", 8, 48, 34), "vbOutModeS": ("outmode_strip.png", 2, 130, 34), "vbBase": ("base_strip.png", 61, 108, 36), "vbPBase": ("pbase_strip.png", 73, 108, 36),
               "vbDiv": ("div_strip.png", 8, 108, 36), "vbSlen": ("slen_strip.png", 8, 76, 24),
               "vbVoices": ("voices_strip.png", 8, 108, 36), "vbInterval": ("interval_strip.png", 13, 108, 36),
               "vbBlendWave": ("blendwave_strip.png", 6, 108, 36), "vbLfoShape": ("lfoshape_strip.png", 6, 108, 36),
               "vbLfoSync": ("lfosync_strip.png", 11, 108, 36)}
VALUE_BOXES.update({"vbOnOffW": ("set_onoff.png", 2, 260, 48), "vbFollowW": ("set_follow.png", 3, 260, 48),
                    "vbPadBusW": ("set_padbus.png", 9, 260, 48), "vbLoopW": ("set_loop.png", 2, 260, 48),
                    "vbOutModeW": ("set_outmode.png", 2, 260, 48), "vbDivW": ("set_div.png", 8, 260, 48),
                    "vbQuantW": ("set_quant.png", 3, 260, 48), "vbKeyW": ("set_key.png", 61, 260, 48)})   # the SET page
if DESKTOP:
    VALUE_BOXES["vbFModel"] = ("fmodel_strip.png", len(FMODELS), 108, 36)
    VALUE_BOXES["vbVoices"] = ("voices16_strip.png", 16, 108, 36)      # the desktop stacks up to 16 voices

def value_box(img, frames, w, h):
    """A value box: shows the value (film strip), tap / Enter opens the MPC's KNOB pop-up (works for plugins; the
    list pop-up is empty for them), where the main encoder or a drag changes it. White frame while selected."""
    val = entry("value", "Image", image(img, frames, "Data"), (0, 0, w, h))
    foc = entry("focus", "Focus", {"version": 1, "backgroundColour": "19ffffff", "outlineColour": "ffffffff",
                                   "backgroundInset": 0.0, "outlineThickness": 2.0}, (0, 0, w, h))
    foc["bounds"]["whenVisible"] = "WhenFocussed"
    return component([val, foc], [action("Mouse Down", "Show Overlay", "Data", "knob overlay"),
                                  action("Enter Pressed", "Show Overlay", "Data", "knob overlay")])

def vbox(kids, name, kind, p, rect, hide=None):
    kids.append(entry(name, kind, {"version": 1, "handleName": "Data"}, rect, focus="Yes", hide=hide,
                      remap=[{"key": "Data", "value": f"Parameter {p}"}]))

def seq_tab(local_defs, page):
    if page == 0:
        local_defs.append({"key": "hsliderSlot", "value": hslider_slot()})
        for key, (img, fr, w, h) in VALUE_BOXES.items():
            local_defs.append({"key": key, "value": value_box(img, fr, w, h)})
    kids = [entry("background", "Image", image(f"bg_seq{page+1}.png"), (0, 0, 1280, 628))]
    for q in (0, 1, 2):
        kids.append(entry(f"ticks {q}", "Image", image(f"ticks_{q}.png"), (0, 0, 1280, 628), hide=quant_only(q)))
    for i in range(STEPS):
        g, x = 16 * page + i, step_x(i)
        stage = g // 8
        rect = (x - FAD_W / 2, FAD_Y - 8, FAD_W, FAD_H + 16)
        fader = lambda cap, h: {"version": 3, "sliderType": "TrackAndThumb", "direction": "Vertical", "thumbImage": cap,
                                "thumbTrackVisible": False, "revealedImage": "", "handleName": h}
        # the cap you see: display only (the engine puts it on the note that plays), lit while its step sounds
        # (Eugene 2026-12-06: the touched fader moved freely and the lit cap sat above / below it)
        caps = [entry("cap", "Slider", fader("cap_white.png", f"Parameter {P_SHOWN0 + g}"), (0, 0, rect[2], rect[3])),
                entry("cap lit", "Slider", fader("cap_blue.png", f"Parameter {P_SHOWN0 + g}"), (0, 0, rect[2], rect[3]),
                      hide=when(P_PH + stage, i % 8 + 1, 9))]
        cdef = component(caps); cdef["ignoreMousePresses"] = True
        local_defs.append({"key": f"caps{g+1}", "value": cdef})
        kids.append(entry(f"caps {g+1}", f"caps{g+1}", {"version": 1, "handleName": "Data"}, rect,
                          remap=[{"key": "Data", "value": f"Parameter {P_SHOWN0 + g}"}]))
        inner = []                                        # the fader you touch: invisible; the cap above shows the note
        for q in (0, 1, 2):
            inner.append(entry(f"fader q{q}", "Slider", fader("cap_ghost.png", fader_handle(g, q)), (0, 0, rect[2], rect[3]),
                               hide=quant_only(q)))
        name = f"fad{g+1}"
        local_defs.append({"key": name, "value": component(inner, [action("Mouse Down", "Q-Link", f"Parameter {P_PITCH + g}")])})
        kids.append(entry(f"fader {g+1}", name, {"version": 1, "handleName": "Data"}, rect, focus="Yes",
                          remap=[{"key": "Data", "value": f"Parameter {P_PITCH + g}"}]))
        kids.append(entry(f"note {g+1}", "Label",
                          {"version": 1, "textStyle": text_style(15, "ffcfcac0", "Regular"), "type": "Value",
                           "handleName": f"WithPrefix[]/Parameter {P_PITCH + g}"}, (x - 24, NOTE_Y, 48, 20)))
    sw = lambda i: (step_x(i) - SW_W / 2, SW_Y, SW_W, SW_H)
    for i in range(STEPS):   # BUSES and PLAY layers: plain film-strip knobs (drag moves the knob)
        g = 16 * page + i
        kids.append(entry(f"bus {g+1}", "Knob", knob_strip("sw_bus.png", P_BUS + g), sw(i), hide=layer_only(0)))
        kids.append(tap_switch(f"bus {g+1} tap", P_BUS + g, sw(i), layer_only(0)))
        kids.append(entry(f"play {g+1}", "Knob", knob_strip("sw_play.png", P_PLAY + g), sw(i), hide=layer_only(1)))
        kids.append(tap_switch(f"play {g+1} tap", P_PLAY + g, sw(i), layer_only(1)))
    for i in range(STEPS):   # CONTROL: the switch drags; the step number above the fader is its on/off pill
        g = 16 * page + i
        kids.append(entry(f"control {g+1}", "Knob", knob_strip("sw_ctl_on.png", P_CTL + g), sw(i), hide=layer_only(2)))
        kids.append(tap_switch(f"control {g+1} tap", P_CTL + g, sw(i), layer_only(2)))
        kids.append(entry(f"control {g+1} on", "Button",
                          {"version": 2, "onImage": f"num{g+1}_on.png", "offImage": f"num{g+1}_off.png", "buttonId": 1,
                           "numButtonsInGroup": 1, "handleName": f"Parameter {P_CTLON + g}", "gestureBehaviour": "Instant"},
                          (step_x(i) - 22, 119, 44, 22), focus="Yes", hide=layer_only(2)))
    # stage bus boxes on line 3 (BUSES layer): drag up/down, or select and turn the main encoder
    for k in range(2):
        st, cx = 2 * page + k, stage_box_x(k)
        vbox(kids, f"stage {st+1} bus", "vbBus", P_STAGEBUS + st, (cx - 24, BUS_Y[2] - 17, 48, 34), layer_only(0))
    # the PAGE 1-4 row is drawn into this page's background (indicator; the dots switch pages)
    for L, nm in enumerate(["buses", "play", "control"]):
        kids.append(entry(f"layer {nm}", "Button",
                          {"version": 2, "onImage": f"layer_{nm}_on.png", "offImage": f"layer_{nm}_off.png", "buttonId": L,
                           "numButtonsInGroup": 3, "handleName": f"Parameter {P_LAYER}", "gestureBehaviour": "Instant"},
                          (466 + L * 86, 14, 80, 26), focus="Yes"))
    for L in range(3):
        kids.append(entry(f"line names {L}", "Image", image(f"lines_{L}.png"), (PX, BUS_Y[0] - 12, 76, 48), hide=layer_only(L)))
    # under each stage: RND, ALONE and (while alone) its LENGTH box
    for k in range(2):
        st = 2 * page + k
        x0 = (step_x(3 + 8 * k) + step_x(4 + 8 * k)) / 2 - STAGE_CTL_W / 2
        for dx, w, kind in STAGE_CTL:
            r = (x0 + dx, STAGE_Y, w, 24)
            if kind == "copy":                                # COPY; lit on the copied stage; PASTE on every other stage meanwhile
                kids.append(button(f"stage {st+1} copy", P_COPY0 + st, 1, 1, "copy", r, when(P_COPYSTATE0 + st, 0, 3)))
                kids.append(button(f"stage {st+1} copied", P_COPY0 + st, 1, 1, "copied", r, when(P_COPYSTATE0 + st, 1, 3)))
                kids.append(button(f"stage {st+1} paste", P_PASTE0 + st, 1, 1, "paste", r, when(P_COPYSTATE0 + st, 2, 3)))
                continue
            if kind == "len":
                vbox(kids, f"stage {st+1} length", "vbSlen", P_STAGEDIV + st, r, when(P_ALONE + st, 1, 2))
                continue
            p = {"rnd": P_STAGERND, "alone": P_ALONE, "mute": P_SMUTE}[kind] + st
            if kind == "mute":                                # after MUTE: red "SHARES BUS n" when two parts use one bus
                kids.append(entry(f"stage {st+1} share", "Label",
                                  {"version": 1, "textStyle": text_style(14, "ffff3b30", "SemiBold", "left verticallyCentred"),
                                   "type": "Value", "handleName": f"WithPrefix[]/Parameter {P_SHARE + st}"}, (x0 + dx + w + 4, STAGE_Y - 2, 150 if k == 0 else 100, 28)))
            img = f"stage{st+1}_rnd" if kind == "rnd" else kind
            kids.append(entry(f"stage {st+1} {kind}", "Button",
                              {"version": 2, "onImage": f"{img}_on.png", "offImage": f"{img}_off.png", "buttonId": 1,
                               "numButtonsInGroup": 1, "handleName": f"Parameter {p}", "gestureBehaviour": "Instant"},
                              r, focus="Yes"))
    # NOTE ENTRY: the next 16 notes played (pads / keys) set this page's faders, step 1 to 16
    kids.append(button("note entry", P_NOTEIN0 + page, 1, 1, "notein", (PX, NOTEIN_Y, PW, 36)))
    kids.append(entry("note entry step", "Label", {"version": 1, "textStyle": text_style(17, "fff05a1e", "SemiBold"), "type": "Value",
                                                   "handleName": f"WithPrefix[]/Parameter {P_NOTESTEP}"}, (PX, NOTEIN_Y + 38, PW, 20),
                      hide=when(P_NOTEIN0 + page, 1, 2)))
    # ---- right panel ----
    def radio(name, p, labels, y, hide=None, tag=""):
        n = len(labels); w = (PW - 8 * (n - 1)) / n
        for k, lab in enumerate(labels):
            kids.append(entry(f"{name}{tag} {lab}", "Button",
                              {"version": 2, "onImage": f"pn{n}_{name}{k}_on.png", "offImage": f"pn{n}_{name}{k}_off.png",
                               "buttonId": k, "numButtonsInGroup": n, "handleName": f"Parameter {p}", "gestureBehaviour": "Instant"},
                              (PX + k * (w + 8), y + 16, w, 36), focus="Yes", hide=hide))
    lane = lambda v: when(P_PAGELANE + page, v, 2)
    # ORDER and STEP LENGTH belong to the line this page is on: the main line (CHAIN) or the page's own (LANE)
    radio("order", P_ORDER, PANEL_LABELS["order"], PANEL_ROWS["order"], lane(0), " main")
    radio("order", P_PAGEORDER + page, PANEL_LABELS["order"], PANEL_ROWS["order"], lane(1), " lane")
    radio("quant", P_QUANT, PANEL_LABELS["quant"], PANEL_ROWS["quant"])
    radio("follow", P_FOLLOW, PANEL_LABELS["follow"], PANEL_ROWS["follow"])
    radio("mode", P_PAGELANE + page, PANEL_LABELS["mode"], PANEL_ROWS["mode"])
    # PAGES IN USE: one on/off switch per page (which pages the main chain plays, in page order), colour-coded:
    # blue = plays separately. Left / right half blue = that stage is
    # ALONE; all blue = both stages ALONE, or the page is a LANE. One variant per state, shown by its condition.
    pw = (PW - 8 * 3) / 4
    for k in range(PAGES):
        # each half: n = in the chain, a = ALONE (blue), m = MUTED (red, wins); a whole muted page = all red
        def half(st, state):
            if state == "m": return when(P_SMUTE + st, 1, 2)
            return when(P_SMUTE + st, 0, 2) + when(P_ALONE + st, 1 if state == "a" else 0, 2)
        live = when(P_PMUTE + k, 0, 2)
        variants = [(f"{l}{r}", live + when(P_PAGELANE + k, 0, 2) + half(2 * k, l) + half(2 * k + 1, r))
                    for l in "nam" for r in "nam"]
        variants += [(f"L{l}{r}", live + when(P_PAGELANE + k, 1, 2) + (when(P_SMUTE + 2 * k, 1, 2) if l == "m" else when(P_SMUTE + 2 * k, 0, 2))
                      + (when(P_SMUTE + 2 * k + 1, 1, 2) if r == "m" else when(P_SMUTE + 2 * k + 1, 0, 2))) for l in "am" for r in "am"]
        variants += [("pm", when(P_PMUTE + k, 1, 2))]
        for tag, cond in variants:
            kids.append(entry(f"pages {k+1} {tag}", "Button",
                              {"version": 2, "onImage": f"pages{k+1}_{tag}_on.png", "offImage": f"pages{k+1}_{tag}_off.png",
                               "buttonId": 1, "numButtonsInGroup": 1, "handleName": f"Parameter {P_PUSE + k}", "gestureBehaviour": "Instant"},
                              (PX + k * (pw + 8), PANEL_ROWS["pages"] + 16, pw, 36), focus="Yes", hide=cond))
    kids.append(entry("mode label", "Image", image(f"modelabel{page+1}.png"), (PX, PANEL_ROWS["mode"], 220, 14)))
    for k, p in enumerate((P_VEL, P_HUM)):
        x, y = PX + k * 116, PANEL_ROWS["vel"] + 16
        kids.append(entry(f"slider {p}", "hsliderSlot", {"version": 1, "handleName": "Data"}, (x, y, 108, 36), focus="Yes",
                          remap=[{"key": "Data", "value": f"Parameter {p}"}]))
        kids.append(entry(f"readout {p}", "Label", {"version": 1, "textStyle": text_style(13, "ffffffff", "SemiBold", "right verticallyCentred"),
                                                    "type": "Value", "handleName": f"WithPrefix[]/Parameter {p}"}, (x + 52, PANEL_ROWS["vel"] - 2, 56, 16)))
    # value boxes (the MPC's pop-up list is empty for plugins): drag up/down, or select and turn the encoder
    y = PANEL_ROWS["drop"] + 16
    vbox(kids, "base note", "vbPBase", P_PBASE + page, (PX, y, 108, 36))   # this page's own base (bass / mid / high pages)
    kids.append(entry("range", "Label", {"version": 1, "textStyle": text_style(10, "ffffffff", "SemiBold", "right verticallyCentred"),
                                         "type": "Value", "handleName": f"WithPrefix[]/Parameter {P_PRANGE + page}"}, (PX + 70, PANEL_ROWS["drop"] - 2, 38, 16)))
    # LOCK (Follow): this page keeps its register; the key moves by octaves into the octave from BASE up
    kids.append(entry("lock", "Button", {"version": 2, "onImage": "lock_on.png", "offImage": "lock_off.png", "buttonId": 1, "numButtonsInGroup": 1,
                                         "handleName": f"Parameter {P_PLOCK + page}", "gestureBehaviour": "Instant"},
                      (PX + 28, PANEL_ROWS["drop"] - 2, 42, 16), focus="Yes"))
    vbox(kids, "step length main", "vbDiv", P_DIV, (PX + 116, y, 108, 36), lane(0))
    vbox(kids, "step length lane", "vbDiv", P_PAGEDIV + page, (PX + 116, y, 108, 36), lane(1))
    for k, (p, nm) in enumerate(((P_STEPBTN, "step"), (P_RESETBTN, "reset"))):
        kids.append(entry(nm, "Button",
                          {"version": 2, "onImage": f"big_{nm}_on.png", "offImage": f"big_{nm}_off.png", "buttonId": 1, "numButtonsInGroup": 1,
                           "handleName": f"ResetOnGestureEnd/Parameter {p}", "gestureBehaviour": "Instant"},
                          (STEPBTN_X + k * (STEPBTN_W + 6), STEPBTN_Y, STEPBTN_W, STEPBTN_H), focus="Yes"))
    kids.append(entry("page mute", "Button",                # mutes this page: its steps keep running, silent
                      {"version": 2, "onImage": "big_mute_on.png", "offImage": "big_mute_off.png", "buttonId": 1, "numButtonsInGroup": 1,
                       "handleName": f"Parameter {P_PMUTE + page}", "gestureBehaviour": "Instant"},
                      (STEPBTN_X + 2 * (STEPBTN_W + 6), STEPBTN_Y, STEPBTN_W, STEPBTN_H), focus="Yes"))
    for L in range(3):
        kids.append(entry(f"hint {L}", "Image", image(f"hint_{L}.png"), (24, HINT_Y, 990, 22), hide=layer_only(L)))
    kids.append(entry("pill pointer", "Image", image("hint_pill.png"), (10, 124, 12, 12), hide=layer_only(2)))
    qlb = [f"{step_x(4*g)-26} 116 {step_x(4*g+3)-step_x(4*g)+52} {NOTE_Y + 24 - 116}" for g in range(4)]
    return {"version": 1, "tabName": f"PAGE {page+1}", "fnKeyIndex": 0, "fnKeySubIndex": page,
            "componentDefinition": component(kids, colour="ff121112"), "qlinkBoundsData": qlb}

# ---- the SET tab: the 1601 panel (Eugene 2026-12-06: "restyle the SET screen into 1601 interface style") ----------
# Four framed sections like the VOICE page - OUTPUT / PLAY / NOTES / DYNAMICS, plus STATUS - with the panel's orange
# value boxes and slider slots, bigger (SET has room). The Q-Link rows still follow the screen rows (SET_GRID).
SET_GRID = [[P_VOLUME, P_FOLLOW, P_BASE, P_VEL], [P_VOICE, P_PADBUS, P_QUANT, P_ACCENT],
            [P_PORT, P_LOOP, P_GATE, P_HUM], [P_OUTMODE, P_DIV, P_DIAG, P_DIAG + 1]]
SET_NAMES = {P_VOLUME: "VOLUME", P_FOLLOW: "FOLLOW", P_BASE: "FOLLOW KEY", P_VEL: "VELOCITY", P_VOICE: "VOICE",
             P_PADBUS: "PAD BUS", P_QUANT: "QUANTIZE PITCH", P_ACCENT: "ACCENT VELOCITY", P_PORT: "MIDI OUT", P_LOOP: "LOOP SYNC",
             P_GATE: "GATE", P_HUM: "HUMANIZE", P_OUTMODE: "OUTPUTS", P_DIV: "STEP LENGTH", P_DIAG: "TRANSPORT", P_DIAG + 1: "ENGINE"}
SET_BOXES = {P_VOICE: "vbOnOffW", P_PORT: "vbOnOffW", P_FOLLOW: "vbFollowW", P_PADBUS: "vbPadBusW", P_LOOP: "vbLoopW",
             P_OUTMODE: "vbOutModeW", P_DIV: "vbDivW", P_QUANT: "vbQuantW", P_BASE: "vbKeyW"}      # choices: value boxes
SET_DISPLAY = {P_DIAG, P_DIAG + 1}                                 # read-only diagnostics
SET_SLIDERS = {P_VOLUME, P_GATE, P_VEL, P_ACCENT, P_HUM}           # continuous: slider slots
SET_W, SET_H = 260, 48
SET_X = [24 + 312 * c for c in range(4)]                           # section left edges (296 wide)
SET_ROW = [122 + 116 * r for r in range(4)]                         # label y; the control sits 20 below
SET_SECTIONS = [("OUTPUT", (86, 240, 106), 0, 0, 3), ("PLAY", (255, 42, 26), 1, 0, 3),
                ("NOTES", (255, 176, 32), 2, 0, 2), ("DYNAMICS", (90, 160, 255), 3, 0, 2)]   # (name, colour, column, rows)
def set_cell(c, r): return SET_X[c] + 18, SET_ROW[r] + 20

def make_set_background(path):
    im = Image.new("RGB", (1280, 628), PANEL); d = ImageDraw.Draw(im)
    d.rectangle([10, 8, 1270, 620], outline=ORANGE, width=2)
    d.text((24, 12), "Sixteen04", font=font(30, serif=True), fill=ORANGE)
    d.text((182, 24), "SET  -  SETUP", font=font(11), fill=(200, 196, 188))
    for name, col, c, r0, r1 in SET_SECTIONS:
        d.rounded_rectangle([SET_X[c], 86, SET_X[c] + 296, SET_ROW[r1] + 20 + SET_H + 18], 6, outline=col, width=1)
        text_c(d, (SET_X[c] + 148, 94), name, font(13), col)
    d.rounded_rectangle([SET_X[2], SET_ROW[3] - 14, SET_X[3] + 296, SET_ROW[3] + 20 + SET_H + 18], 6, outline=GREY, width=1)
    for r, row in enumerate(SET_GRID):
        for c, p in enumerate(row):
            x, y = set_cell(c, r)
            d.text((x, SET_ROW[r]), SET_NAMES[p], font=font(12), fill=GREY if p in SET_DISPLAY else ORANGE)
            if p in SET_DISPLAY:
                d.rounded_rectangle([x, y, x + SET_W - 1, y + SET_H - 1], 4, fill=(0, 0, 0), outline=(70, 66, 62), width=1)
    d.text((24, 598), "Tap a box or slider, turn the main encoder; double tap for the big knob.   Q-Links: the four rows, top to bottom.",
           font=font(12, bold=False), fill=GREY)
    im.save(path)

def set_tab(local_defs):
    local_defs.append({"key": "hsliderSlotW", "value": hslider_slot(SET_W, SET_H, "hslider_track_w.png", "hslider_thumb_w.png")})
    kids = [entry("background", "Image", image("bg_set.png"), (0, 0, 1280, 628))]
    for r, row in enumerate(SET_GRID):
        for c, p in enumerate(row):
            x, y = set_cell(c, r)
            if p in SET_DISPLAY:
                kids.append(entry(f"set {p}", "Label", {"version": 1, "textStyle": text_style(19, "ffffffff", "SemiBold", "left verticallyCentred"),
                                                         "type": "Value", "handleName": f"WithPrefix[]/Parameter {p}"}, (x + 12, y, SET_W - 20, SET_H)))
            elif p in SET_SLIDERS:
                kids.append(entry(f"set {p}", "hsliderSlotW", {"version": 1, "handleName": "Data"}, (x, y, SET_W, SET_H), focus="Yes",
                                  remap=[{"key": "Data", "value": f"Parameter {p}"}]))
                kids.append(entry(f"readout {p}", "Label", {"version": 1, "textStyle": text_style(19, "ffffffff", "SemiBold", "right verticallyCentred"),
                                                            "type": "Value", "handleName": f"WithPrefix[]/Parameter {p}"}, (x + SET_W - 120, SET_ROW[r] - 4, 120, 20)))
            else:
                vbox(kids, f"set {p}", SET_BOXES[p], p, (x, y, SET_W, SET_H))
    # Q-Link frames: 10 px round each row's controls (rows 1-3 include the value read-outs above their sliders)
    x0, x1 = SET_X[0] + 8, SET_X[3] + 18 + SET_W + 10
    qlb = [f"{x0} {SET_ROW[r] - 14} {x1 - x0} {SET_H + 44}" if r < 3 else f"{x0} {SET_ROW[r] + 10} {x1 - x0} {SET_H + 20}" for r in range(4)]
    return {"version": 1, "tabName": "SET", "fnKeyIndex": 3, "fnKeySubIndex": 0,
            "componentDefinition": component(kids, colour="ff121112"), "qlinkBoundsData": qlb}

# ---- OUT (Eugene 2026-12-07: the mock-up's OUT page + routing): where every part goes ---------------------------
# Three sections whose rows line up: STAGES -> BUSES (a stage's line 3 bus; lines 1 / 2 always play buses 1 / 2),
# BUSES -> OUTPUT (voice on, level, MIDI channel), PAGES (two stages each: base note, lock, in use, mute).
OUT_ROW0, OUT_ROWH = 136, 56                 # stage / bus rows; a page = two rows
OUT_A, OUT_B, OUT_C = (24, 560), (572, 920), (932, 1256)      # section x ranges
OUT_CELL_X, OUT_CELL_W, OUT_CELL_P = 84, 46, 50
OUT_COLS = [(255, 176, 32), (86, 240, 106), (90, 160, 255)]
def out_row_y(r): return OUT_ROW0 + r * OUT_ROWH

def make_out_images(o):
    im = Image.new("RGB", (1280, 628), PANEL); d = ImageDraw.Draw(im)
    d.rectangle([10, 8, 1270, 620], outline=ORANGE, width=2)
    d.text((24, 12), "Sixteen04", font=font(30, serif=True), fill=ORANGE)
    d.text((182, 24), "OUT  -  WHERE EVERY PART GOES", font=font(11), fill=(200, 196, 188))
    for (x0, x1), col, title in zip((OUT_A, OUT_B, OUT_C), OUT_COLS, ("STAGES  >  BUSES", "BUSES  >  OUTPUT", "PAGES")):
        d.rounded_rectangle([x0, 86, x1, 590], 6, outline=col, width=1)
        text_c(d, ((x0 + x1) / 2, 94), title, font(13), col)
    for b in range(8):                                    # bus numbers over the matrix columns
        text_c(d, (OUT_CELL_X + b * OUT_CELL_P + OUT_CELL_W / 2, 114), str(b + 1), font(13), GREY)
    text_c(d, (OUT_A[1] - 34, 114), "MUTE", font(11), GREY)
    for st in range(8):
        y = out_row_y(st)
        d.text((36, y + 4), f"S{st + 1}", font=font(20), fill=WHITE)
        d.text((36, y + 28), f"PAGE {st // 2 + 1}", font=font(9, bold=False), fill=GREY)
        if st: d.line([30, y - 7, OUT_C[1] - 6, y - 7], fill=(44, 42, 40) if st % 2 else (70, 66, 62), width=1)
    for b in range(8):
        y = out_row_y(b)
        d.text((OUT_B[0] + 10, y + 8), f"BUS {b + 1}", font=font(16), fill=WHITE)
        d.text((OUT_B[1] - 48, y + 4), "MIDI", font=font(9, bold=False), fill=GREY)
        d.text((OUT_B[1] - 48, y + 16), f"CH {b + 1}", font=font(14), fill=(200, 196, 188))
    hx = OUT_B[0] + 80
    d.text((hx, 110), "VOICE", font=font(11), fill=GREY); d.text((hx + 84, 110), "LEVEL", font=font(11), fill=GREY)
    for pg in range(PAGES):
        y = out_row_y(2 * pg)
        d.text((OUT_C[0] + 12, y + 2), f"PAGE {pg + 1}", font=font(16), fill=WHITE)
        d.text((OUT_C[0] + 12, y + OUT_ROWH + 12), "PLAYS", font=font(11), fill=GREY)
    d.text((OUT_C[0] + 100, 110), "BASE NOTE", font=font(11), fill=GREY); d.text((OUT_C[0] + 214, 110), "FOLLOW", font=font(11), fill=GREY)
    # globals, above the sections
    for x, t in ((560, "OUTPUTS"), (780, "MIDI OUT"), (960, "VOICES")):
        d.text((x, 56), t, font=font(11), fill=ORANGE)
    notes = [("Tap a square: the bus of the stage's line 3 (lines 1 / 2 play buses 1 / 2).  Filled = that bus;  outlined = its notes play there;  red = shared with another part.", GREY),
             ("SET > OUTPUTS SEPARATE: bus n plays on output pair n.   VOICE off: MIDI only.", GREY)]
    for j, (t, col) in enumerate(notes):
        d.text((24, 595 + 11 * j), t, font=font(10, bold=False), fill=col)
    im.save(o("bg_out.png"))
    AMBER, RED = (255, 176, 32), (230, 40, 30)
    for b in range(8):      # matrix squares, 6 frames: sel (the stage's line-3 bus) + 2 * use (0 silent, 1 played, 2 shared)
        st_ = Image.new("RGBA", (OUT_CELL_W, 42 * 6), (0, 0, 0, 0)); d = ImageDraw.Draw(st_)
        for f in range(6):
            sel, use = f % 2, f // 2
            y = 42 * f
            fill = (RED if use == 2 else ORANGE) if sel else (30, 29, 30)
            line = (255, 255, 255) if sel else (AMBER if use == 1 else RED if use == 2 else (80, 78, 76))
            d.rounded_rectangle([0, y, OUT_CELL_W - 1, y + 41], 5, fill=fill + (255,), outline=line + (255,), width=3 if (sel or use) else 1)
            tc = (255, 255, 255) if sel else (AMBER if use == 1 else RED if use == 2 else (110, 106, 100))
            text_c(d, (OUT_CELL_W / 2, y + 11), str(b + 1), font(16), tc + (255,))
        st_.save(o(f"ocell{b}.png"))
    Image.new("RGBA", (OUT_CELL_W, 42), (0, 0, 0, 0)).save(o("ocellhit_on.png")); Image.new("RGBA", (OUT_CELL_W, 42), (0, 0, 0, 0)).save(o("ocellhit_off.png"))
    make_button(o("omute_on.png"), 58, 42, "MUTE", True, colour=(225, 40, 30), fs=13); make_button(o("omute_off.png"), 58, 42, "MUTE", False, fs=13)
    make_button(o("ovoice_on.png"), 74, 40, "VOICE", True, colour=(86, 200, 90), fs=14); make_button(o("ovoice_off.png"), 74, 40, "MIDI ONLY", False, fs=11)
    make_button(o("olock_on.png"), 104, 36, "LOCKED", True, fs=13); make_button(o("olock_off.png"), 104, 36, "LOCK", False, fs=13)
    make_button(o("ouse_on.png"), 54, 36, "IN USE", True, fs=11); make_button(o("ouse_off.png"), 54, 36, "UNUSED", False, fs=11)
    make_button(o("opmute_on.png"), 50, 36, "MUTED", True, colour=(225, 40, 30), fs=11); make_button(o("opmute_off.png"), 50, 36, "MUTE", False, fs=11)
    for k, t in enumerate(("CHAIN", "LANE")):
        make_button(o(f"oplane{k}_on.png"), 52, 36, t, True, colour=ORANGE if k == 0 else BLUE, fs=12)
        make_button(o(f"oplane{k}_off.png"), 52, 36, t, False, fs=12)
    make_button(o("oport_on.png"), 90, 34, "ON", True, fs=14); make_button(o("oport_off.png"), 90, 34, "OFF", False, fs=14)
    make_button(o("ovoices_on.png"), 90, 34, "ON", True, fs=14); make_button(o("ovoices_off.png"), 90, 34, "OFF", False, fs=14)
    def strip(path, labels, w, h, fs):
        st = Image.new("RGBA", (w, h * len(labels)), (0, 0, 0, 0)); d = ImageDraw.Draw(st)
        for k, t in enumerate(labels):
            y = h * k
            d.rounded_rectangle([0, y, w - 1, y + h - 1], 4, fill=(0, 0, 0, 255), outline=ORANGE + (255,), width=1)
            text_c(d, ((w - 14) / 2, y + (h - fs) / 2 - 1), t, font(fs), (255, 255, 255, 255))
            ax, my = w - 11, y + h / 2
            d.polygon([(ax - 4, my - 3), (ax + 4, my - 3), (ax, my - 8)], fill=ORANGE + (255,))
            d.polygon([(ax - 4, my + 3), (ax + 4, my + 3), (ax, my + 8)], fill=ORANGE + (255,))
        st.save(path)
    strip(o("outmode_strip.png"), ["MIX", "SEPARATE"], 130, 34, 15)

def out_tab():
    kids = [entry("background", "Image", image("bg_out.png"), (0, 0, 1280, 628))]
    for st in range(8):
        y = out_row_y(st)
        for b in range(8):                                # the square's look: engine-drawn; the button on top is only the tap
            r = (OUT_CELL_X + b * OUT_CELL_P, y, OUT_CELL_W, 42)
            kids.append(entry(f"stage {st} bus {b} view", "Image", image(f"ocell{b}.png", 6, f"Parameter {P_CELLVIEW0 + 8 * st + b}"), r))
            kids.append(button(f"stage {st} bus {b}", P_STAGEBUS + st, b, 8, "ocellhit", r))
        kids.append(button(f"stage {st} mute", P_SMUTE + st, 1, 1, "omute", (OUT_A[1] - 64, y, 58, 42)))
    for b in range(8):
        y = out_row_y(b)
        kids.append(button(f"bus {b} voice", pv(b, K_ON), 1, 1, "ovoice", (OUT_B[0] + 80, y + 1, 74, 40)))
        kids.append(entry(f"bus {b} level", "hsliderSlot", {"version": 1, "handleName": "Data"}, (OUT_B[0] + 164, y + 3, 108, 36), focus="Yes",
                          remap=[{"key": "Data", "value": f"Parameter {pv(b, K_LEVEL)}"}]))
        kids.append(entry(f"bus {b} level readout", "Label", {"version": 1, "textStyle": text_style(17, "ffffffff", "SemiBold", "right verticallyCentred"),
                                                               "type": "Value", "handleName": f"WithPrefix[]/Parameter {pv(b, K_LEVEL)}"},
                          (OUT_B[0] + 164, y + 39, 108, 11)))
    for pg in range(PAGES):
        y = out_row_y(2 * pg)
        vbox(kids, f"page {pg} base", "vbPBase", P_PBASE + pg, (OUT_C[0] + 100, y + 2, 108, 36))
        kids.append(button(f"page {pg} lock", P_PLOCK + pg, 1, 1, "olock", (OUT_C[0] + 214, y + 2, 104, 36)))
        kids.append(entry(f"page {pg} range", "Label", {"version": 1, "textStyle": text_style(20, "ffc8c4bc", "SemiBold", "left verticallyCentred"),
                                                        "type": "Value", "handleName": f"WithPrefix[]/Parameter {P_PRANGE + pg}"},
                          (OUT_C[0] + 12, y + 22, 86, 20)))
        for k in range(2):                                # CHAIN / LANE
            kids.append(button(f"page {pg} lane {k}", P_PAGELANE + pg, k, 2, f"oplane{k}", (OUT_C[0] + 60 + k * 54, y + OUT_ROWH + 2, 52, 36)))
        kids.append(button(f"page {pg} use", P_PUSE + pg, 1, 1, "ouse", (OUT_C[0] + 170, y + OUT_ROWH + 2, 54, 36)))
        kids.append(button(f"page {pg} mute", P_PMUTE + pg, 1, 1, "opmute", (OUT_C[0] + 228, y + OUT_ROWH + 2, 50, 36)))
    vbox(kids, "outputs", "vbOutModeS", P_OUTMODE, (630, 46, 130, 34))
    kids.append(button("midi out", P_PORT, 1, 1, "oport", (850, 46, 90, 34)))
    kids.append(button("voices", P_VOICE, 1, 1, "ovoices", (1020, 46, 90, 34)))
    # Q-Links: the top two rows = LEVEL 1-8, the bottom two = the stages' buses
    bx, bw = OUT_B[0] + 77, 198                                        # around VOICE .. LEVEL (and its read-out)
    ax, aw = OUT_CELL_X - 6, OUT_A[1] - OUT_CELL_X + 6               # around the squares and MUTE
    qlb = [f"{bx} {OUT_ROW0 - 3} {bw} {4 * OUT_ROWH}", f"{bx} {OUT_ROW0 + 4 * OUT_ROWH - 3} {bw} {4 * OUT_ROWH}",
           f"{ax} {OUT_ROW0 - 6} {aw} {4 * OUT_ROWH - 4}", f"{ax} {OUT_ROW0 + 4 * OUT_ROWH - 6} {aw} {4 * OUT_ROWH - 4}"]
    return {"version": 1, "tabName": "OUT", "fnKeyIndex": 4, "fnKeySubIndex": 0,
            "componentDefinition": component(kids, colour="ff121112"), "qlinkBoundsData": qlb}

# ---- fader pages (VOICE per bus, FX): 2600-style LED-cap faders in boxed groups -----------
# Four sections of four = the four Q-Link banks. FILTER has a second page (same places, < > button).
VOICE_GROUPS = [("ENVELOPE", (255, 176, 32), [(K_ATT, "ATTACK"), (K_DEC, "DECAY"), (K_SUS, "SUSTAIN"), (K_REL, "RELEASE")]),
                ("FILTER", (255, 42, 26), [(K_CUT, "CUTOFF"), (K_RES, "RESO"), (K_ENV, "ENV AMT"), (K_KEY, "KEY TRK")]),
                ("OUTPUT", (86, 240, 106), [(K_GLIDE, "GLIDE"), (K_LEVEL, "LEVEL"), (K_EQLO, "EQ LOW"), (K_EQHI, "EQ HIGH")]),
                ("SENDS", (90, 160, 255), [(K_SEND1, "SEND 1"), (K_SEND2, "SEND 2"), (K_SEND3, "SEND 3"), (K_SEND4, "SEND 4")])]
FILTER_PAGE2 = [(K_VELF, "VEL>FLT"), (K_MODE, "MODE"), (K_DRIVE, "DRIVE"), (K_ACCENT, "ACCENT")]
# Taller sections (Eugene 2026-12-05: "extend the fader area down ... the page control bigger and easier to tap"):
# the boxes run to BOX_B; ENVELOPE and FILTER carry two big page tabs in place of their title.
VF_Y, VF_H, VF_W = 158, 372, 52
BOX_T, BOX_B, NAME_Y, VALUE_Y, TAB_Y, TAB_H = 92, 574, 134, 548, 98, 32
TABS = {"ENVELOPE": ("AMP ENV", "FILTER ENV"), "FILTER": ("FILTER 1", "FILTER 2")}
def tab_rects(xa, xb):
    w = (xb - xa + 62 - 14) // 2
    return [(xa - 31 + 4 + k * (w + 6), TAB_Y, w, TAB_H) for k in range(2)]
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
FX_GROUPS = [("DRIVE", (255, 176, 32), [(P_DRV_AMT, "DRIVE"), (P_DRV_TONE, "TONE"), (P_DRV_LOW, "LOW CUT"), (P_DRV_RET, "RETURN")]),
             ("CHORUS", (255, 42, 26), [(P_CH_RATE, "RATE"), (P_CH_DEPTH, "DEPTH"), (P_CH_DELAY, "DELAY"), (P_CH_RET, "RETURN")]),
             ("DELAY", (86, 240, 106), [(P_DL_TIME, "TIME"), (P_DL_FB, "FEEDBACK"), (P_DL_TONE, "TONE"), (P_DL_RET, "RETURN")]),
             ("REVERB", (90, 160, 255), [(P_RV_SIZE, "SIZE"), (P_RV_DAMP, "DAMP"), (P_RV_PRE, "PRE-DLY"), (P_RV_RET, "RETURN")])]
FX_LAYOUT = page_layout(FX_GROUPS, 52, 58, 18)

def fx_tab():
    """SEND 1-4 of every bus -> DRIVE / CHORUS / DELAY / REVERB here (INTERNAL), or out on pairs 9-12 (OUTPUTS)."""
    kids = [entry("background", "Image", image("bg_fx.png"), (0, 0, 1280, 628))]
    for p, nm, gi, x in FX_LAYOUT[0]:
        rect = (x - VF_W / 2, VF_Y - 8, VF_W, VF_H + 16)
        # DELAY TIME: SYNC = note lengths, FREE = FREE TIME in ms (same place, shown by the SYNC/FREE switch)
        for q, cond in ([(P_DL_TIME, when(P_DLSYNC, 0, 2)), (P_DLFREE, when(P_DLSYNC, 1, 2))] if p == P_DL_TIME else [(p, None)]):
            kids.append(entry(f"fader {nm} {q}", f"ledFader{gi}", {"version": 1, "handleName": "Data"}, rect, focus="Yes",
                              remap=[{"key": "Data", "value": f"Parameter {q}"}], hide=cond))
            kids.append(entry(f"value {q}", "Label", {"version": 1, "textStyle": text_style(13, "ffcfcac0", "Regular"), "type": "Value",
                                                      "handleName": f"WithPrefix[]/Parameter {q}"}, (x - 29, VALUE_Y, 58, 20), hide=cond))
    for k, lab in enumerate(("INTERNAL", "OUTPUTS")):
        kids.append(entry(f"fx mode {lab}", "Button",
                          {"version": 2, "onImage": f"fxmode{k}_on.png", "offImage": f"fxmode{k}_off.png", "buttonId": k,
                           "numButtonsInGroup": 2, "handleName": f"Parameter {P_FXMODE}", "gestureBehaviour": "Instant"},
                          (700 + k * 104, 52, 98, 30), focus="Yes"))
    for k, lab in enumerate(("SYNC", "FREE")):
        kids.append(entry(f"delay {lab}", "Button",
                          {"version": 2, "onImage": f"dlsync{k}_on.png", "offImage": f"dlsync{k}_off.png", "buttonId": k,
                           "numButtonsInGroup": 2, "handleName": f"Parameter {P_DLSYNC}", "gestureBehaviour": "Instant"},
                          (930 + k * 84, 52, 78, 30), focus="Yes"))
    for k in range(2):
        kids.append(entry(f"fx hint {k}", "Image", image(f"fxhint{k}.png"), (24, 578, 990, 44), hide=when(P_FXMODE, k, 2)))
    return {"version": 1, "tabName": "FX", "fnKeyIndex": 2, "fnKeySubIndex": 0,
            "componentDefinition": component(kids, colour="ff121112"), "qlinkBoundsData": page_qlb(FX_LAYOUT)}

def make_fader_background(path, title, layout, hint, tabbed=()):
    im = Image.new("RGB", (1280, 628), PANEL); d = ImageDraw.Draw(im)
    d.rectangle([10, 8, 1270, 620], outline=ORANGE, width=2)
    d.text((24, 12), "Sixteen04", font=font(30, serif=True), fill=ORANGE)
    d.text((182, 24), title, font=font(11), fill=(200, 196, 188))
    faders, boxes = layout
    for gname, col, xa, xb in boxes:
        d.rounded_rectangle([xa - 31, BOX_T, xb + 31, BOX_B], 6, outline=col, width=1)
        if gname not in tabbed: text_c(d, ((xa + xb) / 2, 107), gname, font(12), col)
    top, bot = VF_Y + CAP_H // 2, VF_Y + VF_H - CAP_H // 2
    for key, nm, gi, x in faders:
        if not (title.startswith("VOICE") and gi == 1):    # VOICE FILTER names: a strip bound to the filter page
            text_c(d, (x, NAME_Y), nm, font(10), WHITE)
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

def page_qlb(layout, names=()):
    """One Q-Link rectangle per section: faders and values; sections in `names` also hold the filter-name strip."""
    bot = VALUE_Y + 26
    out = []
    for g, (_g, _c, xa, xb) in enumerate(layout[1]):
        top = NAME_Y - 4 if g in names else VF_Y - 14
        out.append(f"{xa - 32} {top} {xb - xa + 64} {bot - top}")
    return out

def voice_tab(local_defs, bus):
    if bus == 0:
        w = 3 * 58 + 58
        local_defs.append({"key": "filterNames", "value": component([entry("names", "Image", image("filter_names.png", 2, "Data"), (0, 0, w, 16))])})
    kids = [entry("background", "Image", image(f"bg_voice{bus+1}.png"), (0, 0, 1280, 628))]
    page = lambda n, P=P_FILTERPAGE: [f"IndexedEnabling/{n}/2/Parameter {P}"]
    filter_x = [x for _k, _n, gi, x in VOICE_LAYOUT[0] if gi == 1]
    env_x = [x for _k, _n, gi, x in VOICE_LAYOUT[0] if gi == 0]
    def fader(key, nm, gi, x, hide=None, p=None):
        p = pv(bus, key) if p is None else p
        rect = (x - VF_W / 2, VF_Y - 8, VF_W, VF_H + 16)
        kids.append(entry(f"fader {nm}", f"ledFader{gi}", {"version": 1, "handleName": "Data"}, rect, focus="Yes", hide=hide,
                          remap=[{"key": "Data", "value": f"Parameter {p}"}]))
        kids.append(entry(f"value {nm}", "Label", {"version": 1, "textStyle": text_style(13, "ffcfcac0", "Regular"), "type": "Value",
                                                   "handleName": f"WithPrefix[]/Parameter {p}"}, (x - 29, VALUE_Y, 58, 20), hide=hide))
    for key, nm, gi, x in VOICE_LAYOUT[0]:
        fader(key, nm, gi, x, page(0) if gi == 1 else (page(0, P_ENVPAGE) if gi == 0 else None))
    for (key, nm), x in zip(FILTER_PAGE2, filter_x):
        fader(key, nm, 1, x, page(1))
    for k, x in enumerate(env_x):                         # FILTER envelope: same places, red caps (it drives the filter)
        fader(None, f"F-{VOICE_GROUPS[0][2][k][1]}", 1, x, page(1, P_ENVPAGE), p=pfe(bus, k))
    # FILTER names: page 1's are in the background (Live III 2026-12-05: the per-page name images did not draw);
    # page 2's sit on an opaque patch over them, shown only on page 2
    # FILTER names: one 2-frame strip bound to the filter page (bound strips draw reliably on the Live III; shown /
    # hidden images did not, 2026-12-05)
    kids.append(entry("filter names", "filterNames", {"version": 1, "handleName": "Data"},
                      (filter_x[0] - 29, NAME_Y - 1, filter_x[-1] - filter_x[0] + 58, 16), remap=[{"key": "Data", "value": f"Parameter {P_FILTERPAGE}"}]))
    for (gname, _col, xa, xb), P in zip(VOICE_LAYOUT[1][:2], (P_ENVPAGE, P_FILTERPAGE)):   # big page tabs
        for k, r in enumerate(tab_rects(xa, xb)):
            kids.append(entry(f"{gname.lower()} tab {k}", "Button",
                              {"version": 2, "onImage": f"tab_{gname.lower()}{k}_on.png", "offImage": f"tab_{gname.lower()}{k}_off.png",
                               "buttonId": k, "numButtonsInGroup": 2, "handleName": f"Parameter {P}", "gestureBehaviour": "Instant"},
                              r, focus="Yes"))
    for k, lab in enumerate(PANEL_LABELS["wave"]):        # this bus's wave
        kids.append(entry(f"wave {lab}", "Button",
                          {"version": 2, "onImage": f"layer_w{k}_on.png", "offImage": f"layer_w{k}_off.png", "buttonId": k,
                           "numButtonsInGroup": 6, "handleName": f"Parameter {pv(bus, K_WAVE)}", "gestureBehaviour": "Instant"},
                          (588 + k * 57, 52, 52, 30), focus="Yes"))
    # STACK (right column): up to 8 voices per bus. Value boxes / slider slots: tap = select, main encoder edits,
    # tap again on a box = the knob pop-up. Not on the Q-Links (the Q-Link pop-up covers this side).
    vbox(kids, "stack voices", "vbVoices", ps(bus, ST_VOICES), (PX, STACK_ROWS["voices"] + 16, 108, 36))
    vbox(kids, "stack interval", "vbInterval", ps(bus, ST_INTERVAL), (PX + 116, STACK_ROWS["voices"] + 16, 108, 36))
    for k, (key, p, dx) in enumerate((("detune", ps(bus, ST_DETUNE), 0), ("detune", P_SPREAD + bus, 116), ("blend", ps(bus, ST_BLEND), 116))):
        x, y = PX + dx, STACK_ROWS[key] + 16
        kids.append(entry(f"slider {p}", "hsliderSlot", {"version": 1, "handleName": "Data"}, (x, y, 108, 36), focus="Yes",
                          remap=[{"key": "Data", "value": f"Parameter {p}"}]))
        kids.append(entry(f"readout {p}", "Label", {"version": 1, "textStyle": text_style(13, "ffffffff", "SemiBold", "right verticallyCentred"),
                                                    "type": "Value", "handleName": f"WithPrefix[]/Parameter {p}"}, (x + 52, STACK_ROWS[key] - 2, 56, 16)))
    vbox(kids, "stack blend wave", "vbBlendWave", ps(bus, ST_BLENDWAVE), (PX, STACK_ROWS["blend"] + 16, 108, 36))
    kids.append(entry("shape", "hsliderSlot", {"version": 1, "handleName": "Data"}, (PX + 52, 50, 108, 36), focus="Yes",
                      remap=[{"key": "Data", "value": f"Parameter {P_SHAPE0 + bus}"}]))
    kids.append(entry("shape readout", "Label", {"version": 1, "textStyle": text_style(13, "ffffffff", "SemiBold", "left verticallyCentred"),
                                                 "type": "Value", "handleName": f"WithPrefix[]/Parameter {P_SHAPE0 + bus}"}, (PX + 166, 50, 70, 36)))
    vbox(kids, "lfo shape", "vbLfoShape", plfo(bus, 0), (PX, LFO_ROWS[0] + 16, 108, 36))
    if DESKTOP:                                           # the Surge filter models (desktop): tap = the list, wheel = step
        vbox(kids, "filter model", "vbFModel", P_FMODEL0 + bus, (PX, FMODEL_Y, 108, 36))
    if True:                                              # ANALOG (both builds since 2026-12-06)
        kids.append(entry(f"slider {P_ANALOG0 + bus}", "hsliderSlot", {"version": 1, "handleName": "Data"}, (PX + 116, FMODEL_Y, 108, 36), focus="Yes",
                          remap=[{"key": "Data", "value": f"Parameter {P_ANALOG0 + bus}"}]))
        kids.append(entry(f"readout {P_ANALOG0 + bus}", "Label", {"version": 1, "textStyle": text_style(13, "ffffffff", "SemiBold", "right verticallyCentred"),
                                                              "type": "Value", "handleName": f"WithPrefix[]/Parameter {P_ANALOG0 + bus}"}, (PX + 168, FMODEL_Y - 18, 56, 16)))
    vbox(kids, "lfo sync", "vbLfoSync", plfo(bus, 1), (PX + 116, LFO_ROWS[0] + 16, 108, 36))
    kids.append(entry("lfo rate", "hsliderSlot", {"version": 1, "handleName": "Data"}, (PX, LFO_ROWS[1] + 16, 108, 36), focus="Yes",
                      remap=[{"key": "Data", "value": f"Parameter {plfo(bus, 2)}"}]))
    kids.append(entry("lfo rate readout", "Label", {"version": 1, "textStyle": text_style(13, "ffffffff", "SemiBold", "right verticallyCentred"),
                                                    "type": "Value", "handleName": f"WithPrefix[]/Parameter {plfo(bus, 2)}"}, (PX + 40, LFO_ROWS[1] + 54, 68, 16)))
    kids.append(entry("lfo retrig", "Button", {"version": 2, "onImage": "tg_retrig_on.png", "offImage": "tg_retrig_off.png", "buttonId": 1,
                                               "numButtonsInGroup": 1, "handleName": f"Parameter {plfo(bus, 3)}", "gestureBehaviour": "Instant"},
                      (PX + 116, LFO_ROWS[1] + 16, 108, 36), focus="Yes"))
    kids.append(entry("voice on", "Button", {"version": 2, "onImage": "tg_busvoice_on.png", "offImage": "tg_busvoice_off.png", "buttonId": 1,
                                             "numButtonsInGroup": 1, "handleName": f"Parameter {pv(bus, K_ON)}", "gestureBehaviour": "Instant"},
                      (940, 52, 70, 30), focus="Yes"))
    # the 1-8 bus row is drawn into this page's background (an indicator: skins can't switch tabs; Live III 2026-12-05:
    # tap-to-jump components did nothing, and the lit one vanished on pages 4, 6 and 8)
    return {"version": 1, "tabName": f"VOICE {bus+1}", "fnKeyIndex": 1, "fnKeySubIndex": bus,
            "componentDefinition": component(kids, colour="ff121112"), "qlinkBoundsData": page_qlb(VOICE_LAYOUT, names=(1,))}

def patch_tab():
    """PATCH (FX pressed again): tap an OUT then an IN (or the other way) to make a cable; a second jack of the same kind
    cancels. SHOW SWITCHES flips to the back of the bay: one big N / H / T per column (tap = select, again = next).
    The engine draws everything through display parameters: jack frames, switch view, labels. Geometry: PATCH_LAYOUTS."""
    top = PL["panel"] == "top"
    kids = [entry("background", "Image", image("bg_patch.png"), (0, 0, 1280, 628))]
    bar = (190, 12, 1066, 32) if top else (24, 48, 986, 32)
    kids.append(entry("help bar", "Image", image("patchbar_top.png" if top else "patchbar.png", 2, f"Parameter {P_PATCHARMED}"), bar))
    kids.append(entry("help text", "Label", {"version": 1, "textStyle": text_style(20 if top else 16, "ffffffff", "SemiBold"), "type": "Value",
                                              "handleName": f"WithPrefix[]/Parameter {P_PATCHMSG}"}, (bar[0] + 10, bar[1], bar[2] - 20, bar[3])))
    taps, names = [], []
    nw, tw = PJ_PITCH, PJ_PITCH - 2                       # name box / tap area width
    for r in range(4):
        y = prow_y(r)
        for c in range(COLS):
            k, x = COLS * r + c, pj_x(c)
            kids.append(entry(f"out {k}", "Image", image("jack.png", 34, f"Parameter {P_OUTJACK0 + k}"), (x - JACK / 2, y + PR_OUT + 2, JACK, JACK)))
            kids.append(entry(f"in {k}", "Image", image("jack.png", 34, f"Parameter {P_INJACK0 + k}"), (x - JACK / 2, y + PR_IN + 2, JACK, JACK)))
            for out, ny, P_ in ((True, y + 1, P_OUTROLE0 + k), (False, y + PR_INNAME, P_INROLE0 + k)):   # the jack's role: tap / double tap
                names.append(entry(f"name {'out' if out else 'in'} {k}", "Label",
                                   {"version": 1, "textStyle": text_style(NAME_FS, "ffffc878" if out else "ff96c8ff", "SemiBold"), "type": "Value",
                                    "handleName": f"WithPrefix[]/Parameter {P_}"}, (x - nw / 2, ny, nw, PN_H)))
                taps.append(entry(f"rolepick {'out' if out else 'in'} {k}", "roleTap", {"version": 1, "handleName": "Data"}, (x - tw / 2, ny, tw, PN_H),
                                  remap=[{"key": "Data", "value": f"Parameter {P_}"}]))
            if PL["src_inline"]:
                sr, sj = (x + JACK / 2 + 1, y + PR_IN, nw / 2 - JACK / 2 - 1, PB_H), "left verticallyCentred"
            else:
                sr, sj = (x - nw / 2, y + PR_SRC, nw, PL["src_fs"] + 2), "horizontallyCentred verticallyCentred"
            names.append(entry(f"src {k}", "Label", {"version": 1, "textStyle": text_style(PL["src_fs"], "ffe8e4dc", "SemiBold", sj), "type": "Value",
                                                     "handleName": f"WithPrefix[]/Parameter {P_INJACK0 + k}"}, sr))
            sy = y + (PR_OUT + PR_IN + PB_H) / 2 - 21
            names.append(entry(f"switch {k}", "Image", image("colview.png", 13, f"Parameter {P_COLVIEW0 + k}"), (x - 32, sy, 64, 42)))
            for out, yy, j in ((True, y + PR_OUT, k), (False, y + PR_IN, JACKS + k)):   # tap areas: the whole band cell
                taps.append(entry(f"tap {'out' if out else 'in'} {k}", "Button",
                                  {"version": 2, "onImage": "tap_clear.png", "offImage": "tap_clear.png", "buttonId": j + 1,
                                   "numButtonsInGroup": 2 * JACKS + 1, "handleName": f"Parameter {P_JACKTAP}", "gestureBehaviour": "Instant"},
                                  (x - tw / 2, yy, tw, PB_H), focus="Yes"))
    # back of the bay: an opaque panel over the jacks (a bound film strip: frame 1 while SHOW SWITCHES is on)
    kids.append(entry("back panel", "Image", image("backpanel.png", 2, f"Parameter {P_SHOWSW}"), (BAY_L, PROW_Y0 - 2, BAY_R - BAY_L, 4 * PROW_H)))
    kids += names + taps
    kids += patch_controls_top() if top else patch_controls_side()
    # no Q-Links on PATCH (Eugene 2026-12-06): no knob rectangles, no Q-Link map for this tab
    return {"version": 1, "tabName": "PATCH", "fnKeyIndex": 2, "fnKeySubIndex": 1,
            "componentDefinition": component(kids, colour="ff121112"), "qlinkBoundsData": []}

def button(name, p, bid, n, img, rect, hide=None):
    return entry(name, "Button", {"version": 2, "onImage": f"{img}_on.png", "offImage": f"{img}_off.png", "buttonId": bid,
                                  "numButtonsInGroup": n, "handleName": f"Parameter {p}", "gestureBehaviour": "Instant"}, rect, focus="Yes", hide=hide)

def patch_controls_side():
    """Desktop: the selected jack's controls in a column right of the bay."""
    kids, X = [], PANEL_X
    kids.append(button("show switches", P_SHOWSW, 1, 1, "showsw", (X, 48, 218, 32)))
    kids.append(entry("sel", "Label", {"version": 1, "textStyle": text_style(18, "ffffffff", "SemiBold", "left verticallyCentred"), "type": "Value",
                                        "handleName": f"WithPrefix[]/Parameter {P_PATCHSEL}"}, (X, SP["sel"], 226, 24)))
    kids.append(entry("info", "Label", {"version": 1, "textStyle": text_style(13, "fff05a1e", "SemiBold", "left verticallyCentred"), "type": "Value",
                                         "handleName": f"WithPrefix[]/Parameter {P_PATCHINFO}"}, (X, SP["sel"] + 24, 226, 20)))
    for k, P_ in enumerate((P_SELTYPE, P_SELITEM)):       # the selected jack's role: tap a box, turn the encoder
        kids += role_box(k, P_, X + 116 * k, SP["role"] + 14)
    kids.append(entry("depth", "hsliderSlot", {"version": 1, "handleName": "Data"}, (X, SP["depth"] + 14, 108, 36), focus="Yes",
                      remap=[{"key": "Data", "value": f"Parameter {P_SELDEPTH}"}]))
    kids.append(entry("depth readout", "Label", {"version": 1, "textStyle": text_style(16, "ffffffff", "SemiBold", "left verticallyCentred"),
                                                  "type": "Value", "handleName": f"WithPrefix[]/Parameter {P_SELDEPTH}"}, (X + 118, SP["depth"] + 14, 100, 36)))
    for m, lab in enumerate("NHT"):
        kids.append(button(f"mode {lab}", P_SELMODE, m, 3, f"pmode{m}", (X + m * 76, SP["switch"] + 14, 70, 32)))
    for c in range(16):
        r, q = divmod(c, 4)
        kids.append(button(f"colour {c}", P_SELCOLOUR, c, 16, f"swatch{c}", (X + q * 56, SP["colour"] + 14 + r * 34, 50, 30)))
    kids.append(button("unpatch", P_UNPATCH, 1, 1, "unpatch", (X, SP["unpatch"], 218, 32)))
    return kids

def role_box(k, P_, x, y, fs=13):
    return [entry(f"role box {k}", "tapBox", {"version": 1, "handleName": "Data"}, (x, y, 108, 36), focus="Yes",
                  remap=[{"key": "Data", "value": f"Parameter {P_}"}]),
            entry(f"role text {k}", "Label", {"version": 1, "textStyle": text_style(fs, "ffffffff", "SemiBold"), "type": "Value",
                                              "handleName": f"WithPrefix[]/Parameter {P_}"}, (x + 4, y, 86, 36))]

TS = {"sel": 24, "type": 264, "item": 380, "depth": 496, "switch": 668, "colour": 808, "showsw": 890, "unpatch": 1080}   # top strip x
TS_Y = 58
def patch_controls_top():
    """MPC: the selected jack's controls in one strip above a full-width bay (captions drawn on bg_patch.png)."""
    kids, Y = [], TS_Y
    kids.append(entry("sel", "Label", {"version": 1, "textStyle": text_style(19, "ffffffff", "SemiBold", "left verticallyCentred"), "type": "Value",
                                        "handleName": f"WithPrefix[]/Parameter {P_PATCHSEL}"}, (TS["sel"], Y - 4, 232, 22)))
    kids.append(entry("info", "Label", {"version": 1, "textStyle": text_style(15, "fff05a1e", "SemiBold", "left verticallyCentred"), "type": "Value",
                                         "handleName": f"WithPrefix[]/Parameter {P_PATCHINFO}"}, (TS["sel"], Y + 18, 232, 20)))
    kids += role_box(0, P_SELTYPE, TS["type"], Y, 17) + role_box(1, P_SELITEM, TS["item"], Y, 17)
    kids.append(entry("depth", "hsliderSlot", {"version": 1, "handleName": "Data"}, (TS["depth"], Y, 108, 36), focus="Yes",
                      remap=[{"key": "Data", "value": f"Parameter {P_SELDEPTH}"}]))
    kids.append(entry("depth readout", "Label", {"version": 1, "textStyle": text_style(18, "ffffffff", "SemiBold", "left verticallyCentred"),
                                                  "type": "Value", "handleName": f"WithPrefix[]/Parameter {P_SELDEPTH}"}, (TS["depth"] + 114, Y, 50, 36)))
    for m, lab in enumerate("NHT"):
        kids.append(button(f"mode {lab}", P_SELMODE, m, 3, f"pmode{m}s", (TS["switch"] + m * 44, Y, 40, 36)))
    # cable colour: one swatch (the selected cable's) - tap it, turn the encoder (16 swatches don't fit the strip)
    kids.append(entry("colour", "Image", image("swatches.png", 16, f"Parameter {P_SELCOLOUR}"), (TS["colour"], Y, 72, 36)))
    kids.append(entry("colour tap", "tapArea", {"version": 1, "handleName": "Data"}, (TS["colour"], Y, 72, 36), focus="Yes",
                      remap=[{"key": "Data", "value": f"Parameter {P_SELCOLOUR}"}]))
    kids.append(button("show switches", P_SHOWSW, 1, 1, "showsw_s", (TS["showsw"], Y, 180, 36)))
    kids.append(button("unpatch", P_UNPATCH, 1, 1, "unpatch_s", (TS["unpatch"], Y, 176, 36)))
    return kids

PANEL_X = 1036
SP = {"sel": 106, "role": 152, "depth": 210, "switch": 268, "colour": 322, "unpatch": 478, "help": 518}   # side panel rows

def patch_defs(local_defs):
    """roleTap: an invisible area over a jack's name that opens its role (PATCH_LAYOUTS: role_tap / role_popup).
    tapBox: a framed box (the text is a Label on top); tap = the knob pop-up, the encoder steps through the choices.
    tapArea: the same without the frame (over a picture)."""
    local_defs.append({"key": "roleTap", "value": component([entry("area", "Image", image("tap_clear.png"), (0, 0, 72, 17))],
                                                            [action(PL["role_tap"], "Show Overlay", "Data", ROLE_POPUP),
                                                             action("Enter Pressed", "Show Overlay", "Data", ROLE_POPUP)])})
    for key, img in (("tapBox", "role_box.png"), ("tapArea", "tap_clear.png")):
        foc = entry("focus", "Focus", {"version": 1, "backgroundColour": "19ffffff", "outlineColour": "ffffffff",
                                       "backgroundInset": 0.0, "outlineThickness": 2.0}, (0, 0, 108, 36))
        foc["bounds"]["whenVisible"] = "WhenFocussed"
        local_defs.append({"key": key, "value": component([entry("box", "Image", image(img), (0, 0, 108, 36)), foc],
                                                           [action("Mouse Down", "Show Overlay", "Data", "knob overlay"),
                                                            action("Enter Pressed", "Show Overlay", "Data", "knob overlay")])})
    menu = Obj([("version", 1), ("version", 1), ("actions", [action("Focus Lost", "Focus Lost", "Focus Lost")]),
                ("withNumbers", False), ("handleName", "Data")])
    ov = component([entry("overlay", "MenuOverlay", menu, (0, 0, 1280, 800), focus="Yes")])
    ov["ignoreMousePresses"] = True
    local_defs.append({"key": "menu overlay", "value": ov})

def make_patch_images(o):
    W = 1280
    AMBER, SKY = (255, 176, 32), (90, 180, 255)
    top = PL["panel"] == "top"
    LG = PL["legend"]                                    # the row legend's width (OUT / IN, the row's name)
    def separators(d, y, r, colour, dx=0):
        for g in ([8] if r == 3 else [3, 6, 9]):         # blocks of three = one bus / one page; row 4: 8 stages | 4 live
            xs = (pj_x(g - 1) + pj_x(g)) / 2 - dx
            d.line([xs, y + 2, xs, y + PROW_H - 5], fill=colour, width=2)
    im = Image.new("RGB", (W, 628), PANEL); d = ImageDraw.Draw(im)
    d.rectangle([10, 8, 1270, 620], outline=ORANGE, width=2)
    if top:
        d.text((24, 10), "Sixteen04", font=font(28, serif=True), fill=ORANGE)
    else:
        d.text((24, 12), "Sixteen04", font=font(30, serif=True), fill=ORANGE)
        d.text((182, 24), "PATCH  -  cables between any OUT and any IN", font=font(11), fill=(200, 196, 188))
    lfs = 14 if top else 11                              # legend text
    for r in range(4):
        y = prow_y(r)
        d.rounded_rectangle([BAY_L, y - 2, BAY_R, y + PROW_H - 4], 6, outline=(110, 110, 110))
        d.rounded_rectangle([BAY_L + 6, y + PR_OUT, BAY_R - 6, y + PR_OUT + PB_H], 5, fill=(34, 30, 24))
        d.rounded_rectangle([BAY_L + 6, y + PR_IN, BAY_R - 6, y + PR_IN + PB_H], 5, fill=(22, 30, 36))
        d.text((BAY_L + 10, y + 2), PATCH_ROWS[r], font=font(11), fill=WHITE)
        d.text((BAY_L + 10, y + PR_OUT + 4), "OUT", font=font(lfs), fill=AMBER)
        d.text((BAY_L + 10, y + PR_IN + 4), "IN", font=font(lfs), fill=SKY)
        if LG >= 100:
            d.text((BAY_L + 12, y + PR_OUT + 22), "sends", font=font(9, bold=False), fill=(200, 160, 90))
            d.text((BAY_L + 12, y + PR_IN + 22), "receives", font=font(9, bold=False), fill=(120, 170, 220))
        separators(d, y, r, (90, 86, 80))
    if top:
        cap = lambda x, t: d.text((x, TS_Y - 13), t, font=font(10), fill=ORANGE)
        cap(TS["sel"], "SELECTED"); cap(TS["type"], "TYPE"); cap(TS["item"], "ITEM"); cap(TS["depth"], "DEPTH")
        cap(TS["switch"], "SWITCH"); cap(TS["colour"], "COLOUR")
        d.text((TS["showsw"], TS_Y - 13), "TAP A NAME: CHANGE THE JACK", font=font(10), fill=(170, 165, 158))
    else:
        X = PANEL_X
        d.line([X - 14, 50, X - 14, 610], fill=(70, 40, 30), width=1)
        d.text((X, SP["sel"] - 14), "SELECTED", font=font(10), fill=ORANGE)
        d.text((X, SP["role"]), "TYPE", font=font(10), fill=ORANGE); d.text((X + 116, SP["role"]), "ITEM", font=font(10), fill=ORANGE)
        d.text((X, SP["depth"]), "DEPTH", font=font(10), fill=ORANGE)
        d.text((X, SP["switch"]), "SWITCH", font=font(10), fill=ORANGE)
        d.text((X, SP["colour"]), "CABLE COLOUR", font=font(10), fill=ORANGE)
        help_ = [("OUT = where a signal comes from.", AMBER), ("IN = what it controls.", SKY), ("Tap OUT then IN, or IN then OUT;", GREY),
                 ("same kind twice = cancel.", GREY), ("Tap a name: change the jack.", GREY), ("N off once either jack is used,", GREY),
                 ("H only when its IN is, T never.", GREY)]
        for j, (t, col) in enumerate(help_):
            d.text((X, SP["help"] + 13 * j), t, font=font(10, bold=False), fill=col)
    im.save(o("bg_patch.png"))
    # the back of the bay (SHOW SWITCHES): frame 0 clear, frame 1 an opaque panel without the jacks
    BW, H = BAY_R - BAY_L, 4 * PROW_H
    bp = Image.new("RGBA", (BW, 2 * H), (0, 0, 0, 0)); d = ImageDraw.Draw(bp)
    for r in range(4):
        y = H + r * PROW_H                                # frame 1; rows relative to PROW_Y0 - 2
        d.rounded_rectangle([0, y, BW - 1, y + PROW_H - 3], 6, fill=(26, 25, 27, 255), outline=(110, 110, 110, 255))
        d.text((12, y + 4), PATCH_ROWS[r], font=font(11), fill=WHITE + (255,))
        d.text((12, y + PROW_H // 2 - 6), "SWITCH", font=font(11), fill=ORANGE + (255,))
        for c in range(COLS):
            x = pj_x(c) - BAY_L
            d.line([x, y + PR_OUT + 4, x, y + PR_IN + PB_H], fill=(60, 58, 56, 255), width=1)   # the column's cable path
        for g in ([8] if r == 3 else [3, 6, 9]):
            xs = (pj_x(g - 1) + pj_x(g)) / 2 - BAY_L
            d.line([xs, y + 4, xs, y + PROW_H - 6], fill=(90, 86, 80, 255), width=2)
    bp.save(o("backpanel.png"))
    for nm, (w, h) in (("patchbar.png", (986, 32)), ("patchbar_top.png", (1066, 32))):
        bar = Image.new("RGBA", (w, 2 * h), (0, 0, 0, 0)); d = ImageDraw.Draw(bar)
        d.rounded_rectangle([0, 0, w - 1, h - 1], 6, fill=(40, 38, 36, 255), outline=(80, 78, 76, 255))
        d.rounded_rectangle([0, h, w - 1, 2 * h - 1], 6, fill=ORANGE + (255,), outline=(255, 210, 170, 255), width=2)
        bar.save(o(nm))
    strip = Image.new("RGBA", (JACK, JACK * 34), (0, 0, 0, 0))   # jacks: empty, 16 plug colours; +17 = picked (ring)
    for f in range(34):
        fr = Image.new("RGBA", (JACK, JACK), (0, 0, 0, 0)); d = ImageDraw.Draw(fr)
        c, ring = f % 17, f >= 17
        m, R, h = JACK / 2, JACK * 14 / 36, JACK * 6 / 36
        if c == 0:
            d.ellipse([m - R, m - R, m + R, m + R], fill=(225, 225, 220, 255), outline=(150, 150, 150, 255), width=2)
            d.ellipse([m - h, m - h, m + h, m + h], fill=(10, 10, 10, 255))
        else:
            col = CABLE_COLOURS[c - 1]
            d.ellipse([m - R, m - R, m + R, m + R], fill=col + (255,), outline=(255, 255, 255, 255), width=2)
            d.ellipse([m - h, m - h, m + h, m + h], fill=tuple(int(v * 0.55) for v in col) + (255,))
        if ring: d.ellipse([0, 0, JACK - 1, JACK - 1], outline=(255, 255, 255, 255), width=3)
        strip.paste(fr, (0, JACK * f))
    strip.save(o("jack.png"))
    # back-view switch per column: 0 hidden; 1 + mode * 2 + live; +6 = the selected column
    SW, SH = 64, 42
    strip = Image.new("RGBA", (SW, SH * 13), (0, 0, 0, 0))
    for f in range(1, 13):
        fr = Image.new("RGBA", (SW, SH), (0, 0, 0, 0)); d = ImageDraw.Draw(fr)
        sel = f > 6; mode, live = divmod((f - 1) % 6, 2)
        on = mode < 2
        fill = (ORANGE if sel else ((70, 52, 30) if on else (40, 39, 41))) + (255,)
        d.rounded_rectangle([2, 2, SW - 3, SH - 3], 6, fill=fill, outline=(255, 255, 255, 255) if sel else ((240, 150, 80, 255) if on else (110, 110, 110, 255)), width=3 if sel else 1)
        text_c(d, (SW / 2, 7), "NHT"[mode], font(22), (255, 255, 255, 255) if (sel or on) else (170, 170, 170, 255))
        if live: d.ellipse([SW - 13, 6, SW - 7, 12], fill=(120, 255, 140, 255))   # the normal is passing signal
        strip.paste(fr, (0, SH * f))
    strip.save(o("colview.png"))
    Image.new("RGBA", (72, 42), (0, 0, 0, 0)).save(o("tap_clear.png"))
    make_button(o("showsw_on.png"), 218, 32, "SHOW SWITCHES: ON", True, fs=13); make_button(o("showsw_off.png"), 218, 32, "SHOW SWITCHES", False, fs=13)
    make_button(o("showsw_s_on.png"), 180, 36, "SWITCHES: ON", True, fs=14); make_button(o("showsw_s_off.png"), 180, 36, "SHOW SWITCHES", False, fs=14)
    for m, lab in enumerate(("N", "H", "T")):
        make_button(o(f"pmode{m}_on.png"), 70, 32, lab, True, fs=15); make_button(o(f"pmode{m}_off.png"), 70, 32, lab, False, fs=15)
        make_button(o(f"pmode{m}s_on.png"), 40, 36, lab, True, fs=16); make_button(o(f"pmode{m}s_off.png"), 40, 36, lab, False, fs=16)
    for c, col in enumerate(CABLE_COLOURS):
        for on in (True, False):
            sw = Image.new("RGBA", (50, 30), (0, 0, 0, 0)); d = ImageDraw.Draw(sw)
            d.rounded_rectangle([0, 0, 49, 29], 5, fill=col + (255,), outline=(255, 255, 255, 255) if on else (60, 60, 60, 255), width=3 if on else 1)
            sw.save(o(f"swatch{c}_{'on' if on else 'off'}.png"))
    strip = Image.new("RGBA", (72, 36 * 16), (0, 0, 0, 0)); d = ImageDraw.Draw(strip)   # the top strip's one swatch
    for c, col in enumerate(CABLE_COLOURS):
        y = 36 * c
        d.rounded_rectangle([0, y, 71, y + 35], 4, fill=(0, 0, 0, 255), outline=ORANGE + (255,), width=1)
        d.rounded_rectangle([6, y + 6, 54, y + 29], 4, fill=col + (255,), outline=(255, 255, 255, 255), width=1)
        d.polygon([(59, y + 15), (67, y + 15), (63, y + 10)], fill=ORANGE + (255,)); d.polygon([(59, y + 21), (67, y + 21), (63, y + 26)], fill=ORANGE + (255,))
    strip.save(o("swatches.png"))
    make_button(o("unpatch_on.png"), 218, 32, "UNPATCH", True, colour=(225, 40, 30), fs=14)
    make_button(o("unpatch_off.png"), 218, 32, "UNPATCH", False, colour=(225, 40, 30), fs=14)
    make_button(o("unpatch_s_on.png"), 176, 36, "UNPATCH", True, colour=(225, 40, 30), fs=15)
    make_button(o("unpatch_s_off.png"), 176, 36, "UNPATCH", False, colour=(225, 40, 30), fs=15)
    im = Image.new("RGBA", (108, 36), (0, 0, 0, 0)); d = ImageDraw.Draw(im)   # TYPE / ITEM box frame (text: a Label)
    d.rounded_rectangle([0, 0, 107, 35], 4, fill=(0, 0, 0, 255), outline=ORANGE + (255,), width=1)
    d.polygon([(93, 15), (101, 15), (97, 10)], fill=ORANGE + (255,)); d.polygon([(93, 21), (101, 21), (97, 26)], fill=ORANGE + (255,))
    im.save(o("role_box.png"))

def fader_defs(local_defs):
    for gi in range(len(GROUP_COLOURS)):
        local_defs.append({"key": f"ledFader{gi}", "value": led_fader_component(gi)})

def qlinks():
    seqs = []
    for pg in range(PAGES):
        seq = {}
        for i in range(STEPS):        # row r of steps (4 per row) sits by knob row r: Q-Link 13 + c - 4r
            r, c = divmod(i, 4)
            seq[f"Q-Link {13 + c - 4*r}"] = P_PITCH + 16 * pg + i
        seqs.append(seq)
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
                *[{"Tab": 1, "SubTab": pg + 1, "Bank Direction": "RowTopDown", "Q-Links": order(seqs[pg])} for pg in range(PAGES)],
                *[{"Tab": 2, "SubTab": b + 1, "Bank Direction": "RowTopDown", "Q-Links": order(voice[b])} for b in range(8)],
                {"Tab": 3, "SubTab": 1, "Bank Direction": "RowTopDown", "Q-Links": order(knobs([p for p, _n, _g, _x in FX_LAYOUT[0]]))},
                {"Tab": 3, "SubTab": 2, "Bank Direction": "RowTopDown", "Q-Links": order(knobs([]))},   # PATCH: no Q-Links
                {"Tab": 4, "SubTab": 1, "Bank Direction": "RowTopDown", "Q-Links": order(st)},
                {"Tab": 5, "SubTab": 1, "Bank Direction": "RowTopDown",
                 "Q-Links": order(knobs([pv(b, K_LEVEL) for b in range(8)] + [P_STAGEBUS + st for st in range(8)]))}]},
            "Program Mode Q-Links": {f"Q-Link {n}": P_PITCH + n - 1 for n in range(1, 17)}}

def replacement_strings():
    onoff = ["Off", "On"]
    buses = ["Bus %d" % n for n in range(1, 9)]
    rs = [(P_LAYER, ["BUSES", "PLAY", "CONTROL"]), (P_ORDER, ["FW", "BW", "RND", "OSC"]), (P_VOICE, onoff), (P_PORT, onoff),
          (P_BASE, [note_name(n) for n in range(24, 85)]), *[(P_PBASE + k, [note_name(n) for n in range(12, 85)]) for k in range(4)], (P_QUANT, ["Free", "1 Oct", "2 Oct"]), (P_DIV, DIVS),
          (P_FOLLOW, ["Off", "Hold", "Gate"]), (P_PADBUS, buses + ["Edit"]), (P_LOOP, ["Free", "Restart"]), (P_OUTMODE, ["Mix", "Separate"]),
          (P_PAGES, ["1", "2", "3", "4"]), (P_FILTERPAGE, ["1", "2"]), (P_ENVPAGE, ["Amp", "Filter"]),
          *[(plfo(b, 0), ["Sine", "Triangle", "Saw Up", "Saw Down", "Square", "S&H"]) for b in range(8)],
          *[(plfo(b, 1), ["Free", "4 Bars", "2 Bars", "1 Bar", "1/2", "1/4", "1/8", "1/16", "1/4T", "1/8T", "1/16T"]) for b in range(8)],
          *[(plfo(b, 3), ["Off", "On"]) for b in range(8)], (P_SELMODE, ["N", "H", "T"]), (P_UNPATCH, ["Off", "On"]),
          *[(P_COLMODE0 + k, ["N", "H", "T"]) for k in range(JACKS)], (P_SHOWSW, ["Off", "On"]),
          *[(P_OUTROLE0 + k, role_list(True)) for k in range(JACKS)], *[(P_INROLE0 + k, role_list(False)) for k in range(JACKS)],
          *[(P_PMUTE + k, ["Off", "On"]) for k in range(4)], *[(P_PLOCK + k, ["Off", "On"]) for k in range(4)], *[(P_PUSE + k, ["Off", "On"]) for k in range(4)], *[(P_SMUTE + k, ["Off", "On"]) for k in range(8)],
          *[(ps(b, ST_BLENDWAVE), ["Sine", "Triangle", "Saw", "Square", "Pulse", "Noise"]) for b in range(8)], (P_FXMODE, ["Internal", "Outputs"]), (P_DLSYNC, ["Sync", "Free"]), (P_DL_TIME, ["1/16", "1/8", "1/8D", "1/4", "1/4D", "1/2"])]
    for pg in range(PAGES):
        rs += [(P_PAGELANE + pg, ["Chain", "Lane"]), (P_PAGEORDER + pg, ["FW", "BW", "RND", "OSC"]), (P_PAGEDIV + pg, DIVS)]
    for st in range(8):
        rs += [(P_STAGERND + st, onoff), (P_ALONE + st, onoff), (P_STAGEDIV + st, DIVS), (P_STAGEBUS + st, buses)]
    rs += [(pv(b, K_WAVE), ["Sine", "Triangle", "Saw", "Square", "Pulse", "Noise"]) for b in range(8)] + [(pv(b, K_ON), onoff) for b in range(8)]
    for g in range(TOTAL):
        rs += [(P_BUS + g, ["Stage Bus", "Bus 2", "Bus 1"]), (P_PLAY + g, ["Tie", "Accent", "Play"]),
               (P_CTL + g, ["Reset", "Skip", "Rest"]), (P_CTLON + g, onoff)]
    if DESKTOP: rs += [(P_FMODEL0 + b, FMODELS) for b in range(8)]
    out = [{"key": f"Parameter {p}", "value": v} for p, v in rs]
    for g in range(TOTAL):   # distinct fader stops: 25 for 2 OCT (the plain handle), 13 for 1 OCT (its own handle)
        out.append({"key": fader_handle(g, 2), "value": ["+%d" % k for k in range(25)]})
        out.append({"key": fader_handle(g, 1), "value": ["+%d" % k for k in range(13)]})
    return out

def main():
    global OUT
    if DESKTOP:                                           # build everything in a scratch folder, keep what differs
        import tempfile; OUT = tempfile.mkdtemp(prefix="skin04_desktop_")
    os.makedirs(OUT, exist_ok=True)
    o = lambda n: os.path.join(OUT, n)
    for pg in range(PAGES):
        make_background(o(f"bg_seq{pg+1}.png"), pg)
    make_cap(o("cap_white.png"), False); make_cap(o("cap_blue.png"), True)
    # the touched fader's own thumb: invisible (Eugene 2026-12-07: its faint outline peeked out above / below the cap,
    # which sits on the nearest note, and looked like a glitch). Same size, so the touch area is unchanged.
    Image.new("RGBA", (CAP_W + 16, CAP_H + 16), (0, 0, 0, 0)).save(o("cap_ghost.png"))
    for b in range(8):
        make_fader_background(o(f"bg_voice{b+1}.png"), f"VOICE  -  BUS {b+1}", VOICE_LAYOUT,
                              "Each bus has its own voice; press VOICE again for the next bus.   AMP ENV shapes the level, FILTER ENV drives ENV AMT.   SENDS: the FX page.",
                              tabbed=tuple(TABS))
        ImageDraw.Draw(img_ := Image.open(o(f"bg_voice{b+1}.png")).convert("RGBA")).text((24, 58), "BUS", font=font(13), fill=ORANGE)
        d_ = ImageDraw.Draw(img_); d_.text((548, 61), "WAVE", font=font(10), fill=ORANGE)
        d_.line([PX - 10, 96, PX - 10, 560], fill=(70, 40, 30), width=1)
        d_.text((PX, 100), "STACK", font=font(11), fill=WHITE)
        d_.text((PX, 61), "SHAPE", font=font(11), fill=ORANGE)
        for (x, y, t) in ((PX, STACK_ROWS["voices"], "VOICES"), (PX + 116, STACK_ROWS["voices"], "INTERVAL"),
                          (PX, STACK_ROWS["detune"], "DETUNE"), (PX + 116, STACK_ROWS["detune"], "SPREAD"), (PX, STACK_ROWS["blend"], "BLEND WAVE"), (PX + 116, STACK_ROWS["blend"], "BLEND")):
            d_.text((x, y), t, font=font(10), fill=ORANGE)
        d_.line([PX, 326, PX + 224, 326], fill=(70, 40, 30), width=1)
        d_.text((PX, 334), "LFO", font=font(11), fill=WHITE)
        for (x, y, t) in ((PX, LFO_ROWS[0], "SHAPE"), (PX + 116, LFO_ROWS[0], "SYNC"), (PX, LFO_ROWS[1], "RATE (FREE)"), (PX + 116, LFO_ROWS[1], "ON EACH NOTE")):
            d_.text((x, y), t, font=font(10), fill=ORANGE)
        if DESKTOP: d_.text((PX, FMODEL_Y - 16), "FILTER MODEL", font=font(10), fill=ORANGE)
        d_.text((PX + 116, FMODEL_Y - 16), "ANALOG", font=font(10), fill=ORANGE)
        for j, t in enumerate((f"LFO {b+1} feeds SHAPE {b+1} (depth 0 = off).", "Patch it anywhere on the PATCH", "page: press FX again.")):
            d_.text((PX, 568 + 13 * j), t, font=font(10, bold=False), fill=GREY)
        img_.save(o(f"bg_voice{b+1}.png"))
    make_fader_background(o("bg_fx.png"), "FX  -  SEND EFFECTS (all buses)", FX_LAYOUT, "")
    ImageDraw.Draw(img_ := Image.open(o("bg_fx.png"))).text((612, 61), "SENDS GO TO", font=font(10), fill=ORANGE); img_.save(o("bg_fx.png"))
    for k, lab in enumerate(("INTERNAL", "OUTPUTS")):
        make_button(o(f"fxmode{k}_on.png"), 98, 30, lab, True, colour=BLUE if k else None); make_button(o(f"fxmode{k}_off.png"), 98, 30, lab, False)
    for k, lab in enumerate(("DLY SYNC", "DLY FREE")):
        make_button(o(f"dlsync{k}_on.png"), 78, 30, lab, True, colour=(86, 240, 106) if k else None); make_button(o(f"dlsync{k}_off.png"), 78, 30, lab, False)
    for k, lines in enumerate((
            ["INTERNAL: each bus's SEND 1-4 (its VOICE page) feed DRIVE / CHORUS / DELAY / REVERB here; RETURN sets how much",
             "of each comes back into the main output. The MPC's insert effects on this track process the whole mix after that."],
            ["OUTPUTS: SEND 1-4 leave on the plugin's outputs 17/18, 19/20, 21/22 and 23/24 instead - route them on the MPC",
             "to returns or submixes with their own effects (if the MPC offers a plugin's extra outputs). These effects are bypassed."])):
        im = Image.new("RGBA", (990, 44), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
        for j, t in enumerate(lines): d.text((0, 4 + 18 * j), t, font=font(12, bold=False), fill=GREY + (255,))
        im.save(o(f"fxhint{k}.png"))
    for gi, col in enumerate(GROUP_COLOURS):
        make_led_cap(o(f"cap_led{gi}.png"), col)
    for k in range(8):                                   # bus jump buttons: _1 = the bus this page shows
        for lit in (0, 1):
            fr = Image.new("RGBA", (52, 34), (0, 0, 0, 0)); d = ImageDraw.Draw(fr)
            d.rounded_rectangle([0, 0, 51, 33], 4, fill=ORANGE + (255,) if lit else (30, 29, 30, 255), outline=ORANGE + (255,) if lit else (90, 90, 90, 255))
            text_c(d, (26, 8), str(k + 1), font(15), (255, 255, 255, 255) if lit else (190, 190, 190, 255))
            fr.save(o(f"busbtn{k+1}_{lit}.png"))
    for b in range(8):                                   # bake the bus row (this bus lit) into each VOICE background
        bg = Image.open(o(f"bg_voice{b+1}.png")).convert("RGBA")
        for k in range(8):
            bg.alpha_composite(Image.open(o(f"busbtn{k+1}_{int(k == b)}.png")).convert("RGBA"), (70 + k * 58, 50))
        bg.convert("RGB").save(o(f"bg_voice{b+1}.png"))
    make_button(o("tg_busvoice_on.png"), 70, 30, "VOICE ON", True); make_button(o("tg_busvoice_off.png"), 70, 30, "VOICE OFF", False)
    xs = [x for _k, _n, gi, x in VOICE_LAYOUT[0] if gi == 1]
    strip = Image.new("RGBA", (xs[-1] - xs[0] + 58, 32), (0, 0, 0, 0))         # frame 0 = page 1, frame 1 = page 2
    for n, names in enumerate(([nm for _k, nm in VOICE_GROUPS[1][2]], [nm for _k, nm in FILTER_PAGE2])):
        d = ImageDraw.Draw(strip)
        for nm, x in zip(names, xs): text_c(d, (x - xs[0] + 29, 16 * n + 1), nm, font(10), WHITE)
    strip.save(o("filter_names.png"))
    for gname, _col, xa, xb in VOICE_LAYOUT[1][:2]:       # page tabs, lit in the section's colour
        col = dict((g, c) for g, c, _i in VOICE_GROUPS)[gname]
        for k, lab in enumerate(TABS[gname]):
            w, h = tab_rects(xa, xb)[k][2:]
            make_button(o(f"tab_{gname.lower()}{k}_on.png"), w, h, lab, True, colour=col, fs=13)
            make_button(o(f"tab_{gname.lower()}{k}_off.png"), w, h, lab, False, colour=col, fs=13)
    for k, lab in enumerate(PANEL_LABELS["wave"]):
        make_button(o(f"layer_w{k}_on.png"), 52, 30, lab, True); make_button(o(f"layer_w{k}_off.png"), 52, 30, lab, False)
    make_switch_strip(o("sw_bus.png"), (255, 176, 32), True)
    make_switch_strip(o("sw_play.png"), (86, 240, 106), True)
    make_switch_strip(o("sw_ctl_on.png"), (255, 42, 26), True)
    make_switch_strip(o("sw_clear.png"), (0, 0, 0), False, clear=True)
    Image.new("RGBA", (SW_W, 2), (0, 0, 0, 0)).save(o("sw_thumb_clear.png"))   # the tap-switch's invisible thumb
    for nm in ("step", "reset"):
        for on in (True, False):
            W, H = STEPBTN_W, STEPBTN_H
            im = Image.new("RGBA", (W, H), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
            d.rounded_rectangle([0, 0, W - 1, H - 1], 5, fill=(170, 170, 165, 255) if on else (236, 236, 230, 255), outline=(120, 120, 120, 255))
            text_c(d, (W / 2, H / 2 - 7), nm.upper(), font(11), (30, 30, 30, 255))
            im.save(o(f"big_{nm}_{'on' if on else 'off'}.png"))
    for on in (True, False):                             # LOCK checkbox: [x] LOCK
        im = Image.new("RGBA", (42, 16), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
        if on:
            d.rounded_rectangle([0, 2, 11, 13], 2, fill=ORANGE + (255,))
            d.line([(2, 8), (5, 11), (10, 4)], fill=(255, 255, 255, 255), width=2)
        else: d.rounded_rectangle([0, 2, 11, 13], 2, outline=(150, 150, 150, 255), width=1)
        d.text((14, 2), "LOCK", font=font(9), fill=(255, 255, 255, 255) if on else (150, 150, 150, 255))
        im.save(o(f"lock_{'on' if on else 'off'}.png"))
    RED = (225, 40, 30)
    for on in (True, False):                             # MUTE: red when the page is muted
        W, H = STEPBTN_W, STEPBTN_H
        im = Image.new("RGBA", (W, H), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
        d.rounded_rectangle([0, 0, W - 1, H - 1], 5, fill=RED + (255,) if on else (236, 236, 230, 255), outline=(120, 120, 120, 255))
        text_c(d, (W / 2, H / 2 - 7), "MUTE", font(11), (255, 255, 255, 255) if on else (30, 30, 30, 255))
        im.save(o(f"big_mute_{'on' if on else 'off'}.png"))
    make_button(o("mute_on.png"), 56, 24, "MUTE", True, colour=RED); make_button(o("mute_off.png"), 56, 24, "MUTE", False)
    for key, labels in PANEL_LABELS.items():
        n = len(labels); w = round((PW - 8 * (n - 1)) / n)
        for k, lab in enumerate(labels):
            make_button(o(f"pn{n}_{key}{k}_on.png"), w, 36, lab, True); make_button(o(f"pn{n}_{key}{k}_off.png"), w, 36, lab, False)
    wl = round((PW - 8) / 2)
    make_button(o("pn2_mode1_on.png"), wl, 36, "LANE", True, colour=BLUE)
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
    im = Image.new("RGBA", (260, 48), (0, 0, 0, 0)); d = ImageDraw.Draw(im)       # the SET page's wide slider
    d.rounded_rectangle([0, 0, 259, 47], 4, fill=(0, 0, 0, 255), outline=ORANGE + (255,), width=1)
    d.line([12, 24, 247, 24], fill=(90, 90, 90, 255), width=3)
    im.save(o("hslider_track_w.png"))
    im = Image.new("RGBA", (20, 40), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
    d.rounded_rectangle([0, 0, 19, 39], 3, fill=ORANGE + (255,), outline=(255, 220, 200, 255))
    d.line([10, 8, 10, 31], fill=(255, 255, 255, 255), width=2)
    im.save(o("hslider_thumb_w.png"))
    hints = ["BUSES: drag a switch - BUS 1 / BUS 2 / stage bus.  Tap the box after a stage to pick its bus (encoder).",
             "PLAY: drag a switch - PLAY / ACCENT / TIE.",
             "CONTROL: TAP a step number to switch its control on (red), then drag the switch - REST / SKIP / RESET."]
    for L, t in enumerate(hints):
        im = Image.new("RGBA", (990, 22), (0, 0, 0, 0)); ImageDraw.Draw(im).text((0, 4), t, font=font(12, bold=False), fill=GREY + (255,))
        im.save(o(f"hint_{L}.png"))
    im = Image.new("RGBA", (12, 12), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
    d.polygon([(1, 1), (11, 6), (1, 11)], fill=(255, 90, 70, 255))
    im.save(o("hint_pill.png"))
    for st in range(8):
        make_button(o(f"stage{st+1}_rnd_on.png"), 56, 24, "RND", True); make_button(o(f"stage{st+1}_rnd_off.png"), 56, 24, "RND", False)
    make_button(o("copy_on.png"), 60, 24, "COPY", False); make_button(o("copy_off.png"), 60, 24, "COPY", False)
    make_button(o("copied_on.png"), 60, 24, "COPIED", True); make_button(o("copied_off.png"), 60, 24, "COPIED", True)
    make_button(o("paste_on.png"), 60, 24, "PASTE", True, colour=BLUE); make_button(o("paste_off.png"), 60, 24, "PASTE", True, colour=BLUE)
    make_button(o("notein_on.png"), PW, 36, "PLAYING NOTES IN...", True, fs=13); make_button(o("notein_off.png"), PW, 36, "NOTE ENTRY: PLAY 16 NOTES", False, fs=12)
    make_button(o("alone_on.png"), 62, 24, "ALONE", True, colour=BLUE); make_button(o("alone_off.png"), 62, 24, "ALONE", False)
    def value_strip(path, labels, w, h, fs):          # a drag / encoder value box: one frame per value
        strip = Image.new("RGBA", (w, h * len(labels)), (0, 0, 0, 0))
        for k, t in enumerate(labels):
            fr = Image.new("RGBA", (w, h), (0, 0, 0, 0)); d = ImageDraw.Draw(fr)
            d.rounded_rectangle([0, 0, w - 1, h - 1], 4, fill=(0, 0, 0, 255), outline=ORANGE + (255,), width=1)
            text_c(d, ((w - 14) / 2, (h - fs) / 2 - 1), t, font(fs), (255, 255, 255, 255))
            ax, my = w - 11, h / 2
            d.polygon([(ax - 4, my - 3), (ax + 4, my - 3), (ax, my - 8)], fill=ORANGE + (255,))   # drag up / down
            d.polygon([(ax - 4, my + 3), (ax + 4, my + 3), (ax, my + 8)], fill=ORANGE + (255,))
            strip.paste(fr, (0, h * k))
        strip.save(path)
    value_strip(o("base_strip.png"), [note_name(n) for n in range(24, 85)], 108, 36, 17)
    for nm, labels in (("onoff", ["OFF", "ON"]), ("follow", ["OFF", "HOLD", "GATE"]), ("padbus", ["BUS %d" % n for n in range(1, 9)] + ["EDIT"]),
                       ("loop", ["FREE", "RESTART"]), ("outmode", ["MIX", "SEPARATE"]), ("div", DIVS), ("quant", ["FREE", "1 OCT", "2 OCT"]),
                       ("key", [note_name(n) for n in range(24, 85)])):
        value_strip(o(f"set_{nm}.png"), labels, 260, 48, 21)                # the SET page's value boxes
    make_set_background(o("bg_set.png"))
    value_strip(o("pbase_strip.png"), [note_name(n) for n in range(12, 85)], 108, 36, 17)
    value_strip(o("div_strip.png"), DIVS, 108, 36, 17)
    value_strip(o("slen_strip.png"), DIVS, 76, 24, 13)
    value_strip(o("voices_strip.png"), [str(k) for k in range(1, 9)], 108, 36, 17)
    if DESKTOP: value_strip(o("voices16_strip.png"), [str(k) for k in range(1, 17)], 108, 36, 17)
    value_strip(o("interval_strip.png"), ["+%d st" % k for k in range(13)], 108, 36, 17)
    value_strip(o("blendwave_strip.png"), ["SINE", "TRI", "SAW", "SQUARE", "PULSE", "NOISE"], 108, 36, 15)
    value_strip(o("lfoshape_strip.png"), LFO_SHAPES, 108, 36, 15)
    value_strip(o("lfosync_strip.png"), LFO_SYNCS, 108, 36, 15)
    if DESKTOP: value_strip(o("fmodel_strip.png"), FMODEL_SHORT, 108, 36, 16)
    make_button(o("tg_retrig_on.png"), 108, 36, "RETRIG", True, fs=13); make_button(o("tg_retrig_off.png"), 108, 36, "FREE RUN", False, fs=13)
    for pg in range(PAGES):
        im = Image.new("RGBA", (220, 14), (0, 0, 0, 0)); ImageDraw.Draw(im).text((0, 0), f"PAGE {pg+1}", font=font(10), fill=ORANGE + (255,))
        im.save(o(f"modelabel{pg+1}.png"))
        for lit in (0, 1):
            fr = Image.new("RGBA", (40, 26), (0, 0, 0, 0)); d = ImageDraw.Draw(fr)
            d.rounded_rectangle([0, 0, 39, 25], 4, fill=ORANGE + (255,) if lit else (30, 29, 30, 255), outline=ORANGE + (255,) if lit else (90, 90, 90, 255))
            text_c(d, (20, 5), str(pg + 1), font(14), (255, 255, 255, 255) if lit else (190, 190, 190, 255))
            fr.save(o(f"pagebtn{pg+1}_{lit}.png"))
    pw = round((PW - 8 * 3) / 4)
    for k in range(PAGES):
        RED = (225, 40, 30)
        tags = [l + r for l in "nam" for r in "nam"] + ["L" + l + r for l in "am" for r in "am"] + ["pm"]
        for tag in tags:
            halves = ("mm" if tag == "pm" else tag[-2:])
            for on in (True, False):
                im = Image.new("RGBA", (pw, 36), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
                base = ORANGE if on else (30, 29, 30)
                d.rounded_rectangle([0, 0, pw - 1, 35], 3, fill=base + (255,))
                for st, x0, x1 in ((halves[0], 0, pw // 2), (halves[1], pw // 2, pw - 1)):
                    if st in "am":
                        d.rectangle([x0, 0, x1, 35], fill=(RED if st == "m" else BLUE) + (255,))
                        if on: d.rectangle([x0, 30, x1, 35], fill=ORANGE + (255,))   # the chosen count keeps an orange foot
                mask = Image.new("L", (pw, 36), 0); ImageDraw.Draw(mask).rounded_rectangle([0, 0, pw - 1, 35], 3, fill=255)
                im.putalpha(mask); d = ImageDraw.Draw(im)
                d.rounded_rectangle([0, 0, pw - 1, 35], 3, outline=(ORANGE if on else (90, 90, 90)) + (255,), width=2 if on else 1)
                text_c(d, (pw / 2, 11), str(k + 1), font(11), (255, 255, 255, 255) if on or tag != "nn" else (170, 170, 170, 255))
                im.save(o(f"pages{k+1}_{tag}_{'on' if on else 'off'}.png"))
    for pg in range(PAGES):                              # bake the PAGE row (this page lit) into each SEQ background
        bg = Image.open(o(f"bg_seq{pg+1}.png")).convert("RGBA")
        for k in range(PAGES):
            bg.alpha_composite(Image.open(o(f"pagebtn{k+1}_{int(k == pg)}.png")).convert("RGBA"), (226 + k * 44, 14))
        bg.convert("RGB").save(o(f"bg_seq{pg+1}.png"))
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
    for i in range(TOTAL):   # step-number on/off pills for the CONTROL view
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
    make_patch_images(o)
    make_out_images(o)
    patch_defs(local_defs)
    tabs = [seq_tab(local_defs, pg) for pg in range(PAGES)] + [voice_tab(local_defs, b) for b in range(8)] + [fx_tab(), patch_tab(), set_tab(local_defs), out_tab()]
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
    if DESKTOP:
        import shutil
        os.makedirs(DESKTOP_OUT, exist_ok=True)
        for n in DESKTOP_FILES: shutil.copy(o(n), os.path.join(DESKTOP_OUT, n))
        shutil.rmtree(OUT)
        print("wrote", DESKTOP_OUT); return
    print("wrote", OUT)

if __name__ == "__main__":
    main()

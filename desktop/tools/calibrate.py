#!/usr/bin/env python3
"""calibrate.py - set each FILTER MODEL's gain trim in hq_dsp.h so whole presets play at CLEAN's loudness.
Renders presets through build/clap_host with every bus on one model, compares RMS with CLEAN, adjusts, rebuilds."""
import math, re, subprocess, sys, os, tempfile
D = os.path.dirname(os.path.abspath(__file__)) + "/.."
PRESETS = ["Dream Wings", "Mountain King", "Prelude"]
MODELS = ["OB 12", "OB 24", "LADDER", "DIODE", "K35", "WARM", "SURGE"]
def rms(preset, model):
    out = tempfile.mktemp(suffix=".wav")
    args = [f"B{b} Filter Model={model}" for b in range(1, 9)]
    r = subprocess.run([D + "/build/clap_host", D + "/build/Sixteen04.clap", preset, out, "12", "130"] + args, capture_output=True, text=True)
    os.remove(out)
    m = re.search(r"rms (-?[0-9.]+) dBFS", r.stdout); return float(m.group(1))
def trims():
    s = open(D + "/hq_dsp.h").read()
    return {n: float(re.search(r'\{ "%s",.*?([0-9.]+)f \}' % re.escape(n), s).group(1)) for n in MODELS}
def settrim(n, g):
    s = open(D + "/hq_dsp.h").read()
    s = re.sub(r'(\{ "%s",.*?)[0-9.]+f( \})' % re.escape(n), lambda m: m.group(1) + "%.3ff" % g + m.group(2), s, count=1)
    open(D + "/hq_dsp.h", "w").write(s)
ref = {p: rms(p, "CLEAN") for p in PRESETS}
print("CLEAN", ref)
for it in range(int(sys.argv[1]) if len(sys.argv) > 1 else 2):
    t = trims()
    for n in MODELS:
        d = [rms(p, n) - ref[p] for p in PRESETS]
        mean = sum(d) / len(d)
        g = t[n] * 10 ** (-mean / 20)
        print(f"pass {it+1} {n:7s} off by {' '.join('%+5.1f' % x for x in d)} dB -> trim {t[n]:.3f} -> {g:.3f}")
        settrim(n, g)
    subprocess.run(["sh", D + "/build.sh"], capture_output=True)

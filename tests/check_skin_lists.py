"""Every replacementStrings list in a skin must have exactly as many names as its stepped param has values (else the
MPC shows an empty menu with a number, as the PATCH IN role menu did after MODE 1-8 were added). argv: ranges file,
then skin folders (the desktop one must be checked against a desktop build's ranges)."""
import json, sys
steps = dict(tuple(map(int, l.split())) for l in open(sys.argv[1]) if l.strip())
bad = 0
for skin in sys.argv[2:]:
    for e in json.load(open(skin + "/TUI.json"))["pageData"]["replacementStrings"]:
        k = e["key"]
        if not k.startswith("Parameter "): continue
        i = int(k.split()[1])
        if i not in steps: continue                     # a continuous param with fader stops (the step pitches)
        if steps[i] != len(e["value"]): print(f"FAIL {skin}: {k} has {len(e['value'])} names, the param {steps[i]} values"); bad += 1
print("skin lists:", "FAIL" if bad else "PASS")
sys.exit(1 if bad else 0)

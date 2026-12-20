import os, sys
# python3 tools/make_icon.py android/app/src/main/res <preview dir>
# The logo from SynthApp (its 1024px app icon): four coloured squares in a
# sage frame, on dark. Drawn as vectors, its 1024px laid over the 72dp an
# adaptive icon shows (inside the 108dp canvas), so the frame sits in the
# safe zone.
res, out = sys.argv[1], sys.argv[2]
S, O = 72 / 1024, 18.0
f = lambda v: f"{O + v * S:.2f}"
BG, FRAME = "#141820", "#6C8D7B"
SQUARES = [((240, 240, 488, 482), "#265B61"), ((534, 240, 784, 482), "#BA4333"),
           ((240, 526, 488, 780), "#DFB169"), ((534, 526, 784, 780), "#4A3C5C")]

def rrect(x0, y0, x1, y1, r):         # a rounded rectangle as path data (1024px units)
    k = r * S
    return (f"M{f(x0 + r)},{f(y0)}L{f(x1 - r)},{f(y0)}a{k:.2f},{k:.2f} 0 0,1 {k:.2f},{k:.2f}"
            f"L{f(x1)},{f(y1 - r)}a{k:.2f},{k:.2f} 0 0,1 {-k:.2f},{k:.2f}"
            f"L{f(x0 + r)},{f(y1)}a{k:.2f},{k:.2f} 0 0,1 {-k:.2f},{-k:.2f}"
            f"L{f(x0)},{f(y0 + r)}a{k:.2f},{k:.2f} 0 0,1 {k:.2f},{-k:.2f}Z")

frame = rrect(194, 194, 830, 830, 58)
fg = [(frame, f'android:fillColor="{FRAME}"')] + [(rrect(*b, 8), f'android:fillColor="{c}"') for b, c in SQUARES]
mono = [(frame, 'android:fillColor="#FFFFFF" android:fillAlpha="0.4"')] + \
       [(rrect(*b, 8), 'android:fillColor="#FFFFFF"') for b, _ in SQUARES]

def vector(paths):
    body = "".join(f'\n    <path {a} android:pathData="{d}" />' for d, a in paths)
    return ('<?xml version="1.0" encoding="utf-8"?>\n<!-- EUCLID Pocket: the SynthApp logo, four squares in a frame. -->\n'
            '<vector xmlns:android="http://schemas.android.com/apk/res/android"\n'
            '    android:width="108dp" android:height="108dp"\n'
            f'    android:viewportWidth="108" android:viewportHeight="108">{body}\n</vector>\n')

os.makedirs(f"{res}/drawable", exist_ok=True); os.makedirs(f"{res}/mipmap-anydpi-v26", exist_ok=True)
open(f"{res}/drawable/ic_launcher_foreground.xml", "w").write(vector(fg))
open(f"{res}/drawable/ic_launcher_monochrome.xml", "w").write(vector(mono))
open(f"{res}/values/ic_launcher_background.xml", "w").write(f'<?xml version="1.0" encoding="utf-8"?>\n<resources>\n    <color name="ic_launcher_background">{BG}</color>\n</resources>\n')
adaptive = ('<?xml version="1.0" encoding="utf-8"?>\n<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">\n'
            '    <background android:drawable="@color/ic_launcher_background" />\n'
            '    <foreground android:drawable="@drawable/ic_launcher_foreground" />\n'
            '    <monochrome android:drawable="@drawable/ic_launcher_monochrome" />\n</adaptive-icon>\n')
for n in ("ic_launcher", "ic_launcher_round"):
    open(f"{res}/mipmap-anydpi-v26/{n}.xml", "w").write(adaptive)
# A preview, as a launcher would mask it (a rounded square), and as a circle.
def svg(clip):
    body = "".join(f'<path d="{d}" {x.replace("android:fillColor", "fill").replace("android:fillAlpha", "fill-opacity")}/>' for d, x in fg)
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="432" height="432" viewBox="9 9 90 90">'
            f'<defs><clipPath id="m">{clip}</clipPath></defs><g clip-path="url(#m)"><rect x="0" y="0" width="108" height="108" fill="{BG}"/>{body}</g></svg>')
os.makedirs(out, exist_ok=True)
open(f"{out}/square.svg", "w").write(svg('<rect x="9" y="9" width="90" height="90" rx="22"/>'))
open(f"{out}/circle.svg", "w").write(svg('<circle cx="54" cy="54" r="45"/>'))

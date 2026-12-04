import math, sys, os
# python3 tools/make_icon.py android/app/src/main/res <preview dir>
res, out = sys.argv[1], sys.argv[2]
C, R = 54.0, 24.0                      # 108dp canvas; the safe zone is a 33dp radius
pattern = [1,0,1,1,0,1,1,0]            # E(5,8), rotated: x.xx.xx.
pts = [(C + R*math.sin(2*math.pi*i/8), C - R*math.cos(2*math.pi*i/8)) for i in range(8)]
f = lambda v: f"{v:.2f}"
def circle(x, y, r):                  # a circle as path data
    return f"M{f(x-r)},{f(y)}a{f(r)},{f(r)} 0 1,0 {f(2*r)},0a{f(r)},{f(r)} 0 1,0 {f(-2*r)},0Z"
poly = "M" + "L".join(f"{f(x)},{f(y)}" for (x,y),p in zip(pts,pattern) if p) + "Z"
ring = circle(C, C, R)
pulses = "".join(circle(x, y, 5.8) for (x,y),p in zip(pts,pattern) if p)
rests = "".join(circle(x, y, 2.9) for (x,y),p in zip(pts,pattern) if not p)
BG, RING, TEAL, AMBER, DIM = "#0A0C10", "#232A33", "#2EC4B6", "#F0C35E", "#4A5360"

def vector(paths):
    body = "".join(f'\n    <path {a} android:pathData="{d}" />' for d, a in paths)
    return ('<?xml version="1.0" encoding="utf-8"?>\n<!-- EUCLID Pocket: E(5,8) round a ring, its pulses joined. -->\n'
            '<vector xmlns:android="http://schemas.android.com/apk/res/android"\n'
            '    android:width="108dp" android:height="108dp"\n'
            f'    android:viewportWidth="108" android:viewportHeight="108">{body}\n</vector>\n')
stroke = lambda col, w, extra="": f'android:strokeColor="{col}" android:strokeWidth="{w}" android:strokeLineJoin="round"{extra}'
fill = lambda col, extra="": f'android:fillColor="{col}"{extra}'
fg = [(ring, stroke(RING, 2.2)),
      (poly, fill(TEAL, ' android:fillAlpha="0.18"')),
      (poly, stroke(TEAL, 3)),
      (rests, fill(DIM)),
      (pulses, fill(AMBER))]
mono = [(ring, stroke("#FFFFFF", 2.2, ' android:strokeAlpha="0.35"')),
        (poly, stroke("#FFFFFF", 3)),
        (rests, fill("#FFFFFF", ' android:fillAlpha="0.45"')),
        (pulses, fill("#FFFFFF"))]
os.makedirs(f"{res}/drawable", exist_ok=True); os.makedirs(f"{res}/mipmap-anydpi-v26", exist_ok=True)
open(f"{res}/drawable/ic_launcher_foreground.xml","w").write(vector(fg))
open(f"{res}/drawable/ic_launcher_monochrome.xml","w").write(vector(mono))
open(f"{res}/values/ic_launcher_background.xml","w").write(f'<?xml version="1.0" encoding="utf-8"?>\n<resources>\n    <color name="ic_launcher_background">{BG}</color>\n</resources>\n')
adaptive = ('<?xml version="1.0" encoding="utf-8"?>\n<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">\n'
            '    <background android:drawable="@color/ic_launcher_background" />\n'
            '    <foreground android:drawable="@drawable/ic_launcher_foreground" />\n'
            '    <monochrome android:drawable="@drawable/ic_launcher_monochrome" />\n</adaptive-icon>\n')
for n in ("ic_launcher", "ic_launcher_round"):
    open(f"{res}/mipmap-anydpi-v26/{n}.xml","w").write(adaptive)
# A preview, as a launcher would mask it (a rounded square), and as a circle.
def svg(clip):
    a = lambda s: s.replace("android:","").replace("pathData","d").replace("fillColor","fill").replace("strokeColor","stroke").replace("strokeWidth","stroke-width").replace("strokeLineJoin","stroke-linejoin").replace("fillAlpha","fill-opacity").replace("strokeAlpha","stroke-opacity")
    nofill = 'fill="none"'
    body = "".join(f'<path d="{d}" {a(x)} {"" if "fillColor" in x else nofill}/>' for d, x in fg)
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="432" height="432" viewBox="9 9 90 90">'
            f'<defs><clipPath id="m">{clip}</clipPath></defs><g clip-path="url(#m)"><rect x="0" y="0" width="108" height="108" fill="{BG}"/>{body}</g></svg>')
open(f"{out}/square.svg","w").write(svg('<rect x="9" y="9" width="90" height="90" rx="22"/>'))
open(f"{out}/circle.svg","w").write(svg('<circle cx="54" cy="54" r="45"/>'))

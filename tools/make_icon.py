"""Builds every SaveRelay icon from one pixel grid: the "S" made of two arrows.

Blue arrow goes out, green arrow comes back, and together they spell S for SaveRelay.
Run it after changing GRID; it needs rsvg-convert (librsvg) and ImageMagick's convert.

    python3 tools/make_icon.py
"""
import os, subprocess

# a = blue (out), b = green (back). Top half is the bottom half turned 180 degrees.
GRID = [
    "........a....",
    "........aa...",
    ".aaaaaaaaaa..",
    "aaaaaaaaaaa..",
    "aa......aa...",
    "aa......a....",
    "aa...........",
    ".aaaaabbbb...",
    "..aaaabbbbb..",
    "..........bb.",
    "..b.......bb.",
    ".bb.......bb.",
    "bbbbbbbbbbb..",
    "bbbbbbbbbb...",
    ".bb..........",
    "..b..........",
]
W, H = len(GRID[0]), len(GRID)
CELLS = [(x, y, c) for y, row in enumerate(GRID) for x, c in enumerate(row) if c != "."]
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def icon_svg(rounded=True, cell=46):
    gap = 5
    ox, oy = (1024 - W * cell) / 2, (1024 - H * cell) / 2

    def rects(fill, inset=gap / 2, rx=9):
        return "".join(
            f'<rect x="{ox + x * cell + inset:.1f}" y="{oy + y * cell + inset:.1f}" '
            f'width="{cell - 2 * inset:.1f}" height="{cell - 2 * inset:.1f}" rx="{rx}" fill="{fill(c)}"/>'
            for x, y, c in CELLS)

    shape = '<rect width="1024" height="1024" rx="230"/>' if rounded else '<rect width="1024" height="1024"/>'
    border = ('<rect x="1.5" y="1.5" width="1021" height="1021" rx="228" fill="none" stroke="#fff" '
              'stroke-opacity=".08" stroke-width="3"/>') if rounded else ""
    return f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1024 1024">
<defs>
 <linearGradient id="bg" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#161A36"/><stop offset="1" stop-color="#07080F"/></linearGradient>
 <radialGradient id="halo" cx=".5" cy=".48" r=".5"><stop offset="0" stop-color="#4F7BFF" stop-opacity=".22"/><stop offset=".7" stop-color="#4F7BFF" stop-opacity=".04"/><stop offset="1" stop-color="#4F7BFF" stop-opacity="0"/></radialGradient>
 <linearGradient id="ca" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#9DB9FF"/><stop offset="1" stop-color="#5A84FF"/></linearGradient>
 <linearGradient id="cb" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#7EF0C8"/><stop offset="1" stop-color="#27C795"/></linearGradient>
 <linearGradient id="hl" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff" stop-opacity=".45"/><stop offset=".5" stop-color="#fff" stop-opacity="0"/></linearGradient>
 <filter id="gl" x="-25%" y="-25%" width="150%" height="150%"><feGaussianBlur stdDeviation="22"/></filter>
 <filter id="sh" x="-25%" y="-25%" width="150%" height="150%"><feDropShadow dx="0" dy="14" stdDeviation="14" flood-color="#000" flood-opacity=".55"/></filter>
 <clipPath id="cl">{shape}</clipPath>
</defs>
<g clip-path="url(#cl)"><rect width="1024" height="1024" fill="url(#bg)"/><rect width="1024" height="1024" fill="url(#halo)"/></g>
{border}
<g filter="url(#gl)" opacity=".55">{rects(lambda c: "#5B8CFF" if c == "a" else "#34D399")}</g>
<g filter="url(#sh)">{rects(lambda c: "url(#ca)" if c == "a" else "url(#cb)")}</g>
<g>{rects(lambda c: "url(#hl)", inset=gap / 2 + 2, rx=8)}</g>
</svg>'''


def splash_svg(w, h):
    s = h / 720 * 0.30          # icon scale
    isz = 1024 * s
    x, y = (w - isz) / 2, h * 0.40 - isz / 2
    fs = h * 0.075
    inner = icon_svg(True).split("\n", 1)[1].rsplit("</svg>", 1)[0]
    return f'''<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" viewBox="0 0 {w} {h}">
<defs><radialGradient id="sb" cx=".5" cy=".42" r=".7"><stop offset="0" stop-color="#141936"/><stop offset="1" stop-color="#05060B"/></radialGradient></defs>
<rect width="{w}" height="{h}" fill="url(#sb)"/>
<g transform="translate({x:.1f} {y:.1f}) scale({s:.4f})">{inner}</g>
<text x="{w / 2}" y="{y + isz + fs * 1.6:.1f}" text-anchor="middle" font-family="Inter" font-weight="700" font-size="{fs:.1f}" fill="#F2F4F8">SaveRelay</text>
<text x="{w / 2}" y="{y + isz + fs * 2.6:.1f}" text-anchor="middle" font-family="Inter" font-weight="500" font-size="{fs * .42:.1f}" fill="#8A919E">your saves, on every console</text>
</svg>'''


def android_foreground():
    # Adaptive icon: 108dp canvas, keep the S inside the 66dp safe circle.
    cell = 52 / max(W, H)
    ox, oy = (108 - W * cell) / 2, (108 - H * cell) / 2
    g, r = cell * 0.10, cell * 0.18
    paths = {"a": [], "b": []}
    for x, y, c in CELLS:
        x0, y0 = ox + x * cell + g, oy + y * cell + g
        s = cell - 2 * g
        paths[c].append(f"M{x0 + r:.2f},{y0:.2f}h{s - 2 * r:.2f}q{r:.2f},0 {r:.2f},{r:.2f}v{s - 2 * r:.2f}"
                        f"q0,{r:.2f} {-r:.2f},{r:.2f}h{-(s - 2 * r):.2f}q{-r:.2f},0 {-r:.2f},{-r:.2f}"
                        f"v{-(s - 2 * r):.2f}q0,{-r:.2f} {r:.2f},{-r:.2f}z")
    return f'''<?xml version="1.0" encoding="utf-8"?>
<!-- Made by tools/make_icon.py: the pixel "S" of two arrows (blue out, green back). -->
<vector xmlns:android="http://schemas.android.com/apk/res/android"
    android:width="108dp" android:height="108dp"
    android:viewportWidth="108" android:viewportHeight="108">
    <path android:fillColor="#7FA3FF" android:pathData="{"".join(paths["a"])}" />
    <path android:fillColor="#4FDCAB" android:pathData="{"".join(paths["b"])}" />
</vector>
'''


def render(svg, out, w, h=None):
    tmp = out + ".svg"
    open(tmp, "w").write(svg)
    subprocess.run(["rsvg-convert", "-w", str(w), "-h", str(h or w), tmp, "-o", out], check=True)
    os.remove(tmp)


if __name__ == "__main__":
    p = lambda *a: os.path.join(ROOT, *a)
    open(p("docs", "icon.svg"), "w").write(icon_svg(True))
    render(icon_svg(True), p("docs", "logo.png"), 512)                  # README, PC app + tray
    render(icon_svg(False), p("wiiu", "meta", "icon.png"), 128)         # Wii U Menu icon
    render(splash_svg(1280, 720), p("wiiu", "meta", "tv-splash.png"), 1280, 720)
    render(splash_svg(854, 480), p("wiiu", "meta", "drc-splash.png"), 854, 480)
    render(icon_svg(False), p("xbox360", "SaveRelay", "icon.png"), 64)  # Aurora
    open(p("android", "app", "src", "main", "res", "drawable", "ic_launcher_foreground.xml"), "w").write(android_foreground())
    print("icons written")

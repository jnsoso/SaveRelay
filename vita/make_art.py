# Draws SaveRelay's Vita bubble and LiveArea art from docs/logo.png (8-bit images, as the Vita wants).
from PIL import Image, ImageDraw, ImageFilter, ImageFont
import os
HERE = os.path.dirname(os.path.abspath(__file__))
logo = Image.open(os.path.join(HERE, "..", "docs", "logo.png")).convert("RGBA")
FONT = "/usr/share/fonts/truetype/lato/Lato-Bold.ttf"
def font(size):
    try: return ImageFont.truetype(FONT, size)
    except OSError: return ImageFont.load_default(size=size)

def glow_bg(w, h):
    im = Image.new("RGB", (w, h), (7, 8, 10))
    g = Image.new("RGB", (w, h), (0, 0, 0))
    d = ImageDraw.Draw(g)
    d.ellipse((-w * .35, -h * .7, w * .55, h * .55), fill=(38, 62, 140))
    d.ellipse((w * .55, -h * .6, w * 1.3, h * .45), fill=(18, 80, 64))
    g = g.filter(ImageFilter.GaussianBlur(min(w, h) // 5))
    return Image.blend(im, g, 0.55)

def indexed(im, path):
    im.convert("RGB").quantize(colors=255, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE).save(path, optimize=False)

out = os.path.join(HERE, "sce_sys")
os.makedirs(os.path.join(out, "livearea", "contents"), exist_ok=True)
# the bubble: the logo on SaveRelay's dark background
icon = glow_bg(128, 128)
icon.paste(logo.resize((112, 112), Image.LANCZOS), (8, 8), logo.resize((112, 112), Image.LANCZOS))
indexed(icon, os.path.join(out, "icon0.png"))
# LiveArea background
bg = glow_bg(840, 500)
d = ImageDraw.Draw(bg)
lg = logo.resize((150, 150), Image.LANCZOS)
bg.paste(lg, (80, 150), lg)
d.text((260, 170), "SaveRelay", font=font(76), fill=(242, 244, 248))
d.text((264, 262), "Your saves, on every device.", font=font(30), fill=(150, 158, 172))
d.text((264, 304), "PSP  -  PS Vita  -  PPSSPP  -  Vita3K", font=font(24), fill=(91, 140, 255))
indexed(bg, os.path.join(out, "livearea", "contents", "bg.png"))
# start button
st = Image.new("RGB", (280, 158), (16, 18, 22))
d = ImageDraw.Draw(st)
d.rounded_rectangle((0, 0, 279, 157), 22, fill=(24, 27, 33), outline=(91, 140, 255), width=3)
sl = logo.resize((70, 70), Image.LANCZOS)
st.paste(sl, (24, 44), sl)
d.text((106, 52), "SaveRelay", font=font(32), fill=(242, 244, 248))
d.text((108, 92), "Start", font=font(22), fill=(91, 140, 255))
indexed(st, os.path.join(out, "livearea", "contents", "startup.png"))

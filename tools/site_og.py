#!/usr/bin/env python3
"""The project page's preview picture (site/og.png, 1200x630): what a link to
it shows on Reddit, Hackaday, a chat or a search result.

    python3 tools/site_og.py            # writes site/og.png

Three watchfaces of docs/img in watch frames beside the name, and how many
watchfaces and apps there are. tools/gen_site.py draws it again for every
build with the release's own counts (draw()), so it does not fall behind;
site/og.png is the copy a local build without Pillow falls back on.
"""
import os
import sys
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
IMG = os.path.join(ROOT, "docs", "img")
FONT = os.path.join(ROOT, "apps", "sudoku", "tools", "fonts", "Rubik-Medium.ttf")
OUT = os.path.join(ROOT, "site", "og.png")

W, H = 1200, 630
SHOTS = ["face-cielo.png", "face-acuario.png", "face-paisaje.png"]


def watch(path, h):
    """A capture behind a dark bezel with the panel's rounded corners, h
    pixels tall."""
    shot = Image.open(os.path.join(IMG, path)).convert("RGB")
    sh = round(h * 0.9)
    sw = round(sh * shot.width / shot.height)
    shot = shot.resize((sw, sh), Image.LANCZOS)
    b = (h - sh) // 2
    w = sw + 2 * b
    frame = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(frame)
    d.rounded_rectangle((0, 0, w - 1, h - 1), round(w * 0.2), fill=(22, 22, 27, 255),
                        outline=(70, 70, 82, 255), width=2)
    mask = Image.new("L", (sw, sh), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, sw - 1, sh - 1), round(sw * 0.16), fill=255)
    frame.paste(shot, (b, b), mask)
    return frame


def draw(out=OUT, faces=None, apps=None):
    """The picture, to out. faces and apps are the counts its last line says."""
    bg = Image.new("RGB", (W, H), (0, 0, 0))
    # a soft blue glow behind the watches, on the panel's black
    glow = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    ImageDraw.Draw(glow).ellipse((620, 80, 1180, 620), fill=(10, 132, 255, 70))
    glow = glow.filter(ImageFilter.GaussianBlur(90))
    bg.paste(glow, (0, 0), glow)

    # three watches, the middle one in front
    ws = [watch(SHOTS[0], 340), watch(SHOTS[1], 420), watch(SHOTS[2], 340)]
    xs = [625, 712, 890]
    ys = [165, 105, 165]
    for i in (0, 2, 1):
        # the shadow is the frame's own shape, blurred
        a = ws[i].split()[3].point(lambda v: v * 170 // 255)
        pad = 30
        m = Image.new("L", (a.width + 2 * pad, a.height + 2 * pad), 0)
        m.paste(a, (pad, pad))
        bg.paste((0, 0, 0), (xs[i] - pad + 6, ys[i] - pad + 14), m.filter(ImageFilter.GaussianBlur(14)))
        bg.paste(ws[i], (xs[i], ys[i]), ws[i])

    d = ImageDraw.Draw(bg)
    big = ImageFont.truetype(FONT, 104)
    mid = ImageFont.truetype(FONT, 40)
    small = ImageFont.truetype(FONT, 26)
    d.text((66, 130), "AmoledOS", font=big, fill=(255, 255, 255))
    d.text((70, 280), "A smartwatch firmware", font=mid, fill=(236, 236, 244))
    d.text((70, 330), "for the ESP32-S3", font=mid, fill=(236, 236, 244))
    d.text((70, 420), "Waveshare ESP32-S3-Touch-AMOLED-1.8", font=small, fill=(160, 166, 186))
    line = (f"{faces} watchfaces · {apps} apps and games · MIT" if faces and apps
            else "Watchfaces · apps and games · MIT")
    d.text((70, 460), line, font=small, fill=(160, 166, 186))
    bg.save(out, optimize=True)
    return out


if __name__ == "__main__":
    # by hand: python3 tools/site_og.py [watchfaces apps]
    n = [int(x) for x in sys.argv[1:3]] if len(sys.argv) >= 3 else [None, None]
    print(draw(OUT, *n))

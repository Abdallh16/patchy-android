#!/usr/bin/env python3
"""Draw the launcher icon (a stitched patch on a gradient) and write mipmap PNGs. Usage: make_icon.py OUT_RES_DIR"""
import sys, os
from PIL import Image, ImageDraw
S = 1024
def draw():
    img = Image.new("RGBA", (S, S))
    px = img.load()
    for y in range(S):
        for x in range(S):
            t = (x + y) / (2 * S)
            px[x, y] = (int(40 + 20 * t), int(60 + 90 * t), int(190 + 50 * t), 255)
    d = ImageDraw.Draw(img)
    # patch: rounded square tilted look via two layers
    m = 250
    d.rounded_rectangle((m + 14, m + 22, S - m + 14, S - m + 22), 70, fill=(0, 0, 0, 70))
    d.rounded_rectangle((m, m, S - m, S - m), 70, fill=(255, 214, 102, 255))
    # stitches
    k = 36
    for i in range(k):
        a = m + 40 + i * (S - 2 * m - 80) / (k - 1)
        if i % 2 == 0:
            d.line((a, m + 38, a + 14, m + 38), fill=(160, 100, 20, 255), width=9)
            d.line((a, S - m - 38, a + 14, S - m - 38), fill=(160, 100, 20, 255), width=9)
            d.line((m + 38, a, m + 38, a + 14), fill=(160, 100, 20, 255), width=9)
            d.line((S - m - 38, a, S - m - 38, a + 14), fill=(160, 100, 20, 255), width=9)
    # brush stroke across the patch
    d.line((330, 650, 520, 420, 700, 560), fill=(58, 110, 230, 255), width=70, joint="curve")
    for (cx, cy) in ((330, 650), (700, 560)):
        d.ellipse((cx - 35, cy - 35, cx + 35, cy + 35), fill=(58, 110, 230, 255))
    return img
img = draw()
out = sys.argv[1]
for name, size in (("mdpi", 48), ("hdpi", 72), ("xhdpi", 96), ("xxhdpi", 144), ("xxxhdpi", 192)):
    p = os.path.join(out, "mipmap-" + name)
    os.makedirs(p, exist_ok=True)
    img.resize((size, size), Image.LANCZOS).save(os.path.join(p, "ic_launcher.png"))
img.resize((512, 512), Image.LANCZOS).save(os.path.join(out, "icon-512.png"))

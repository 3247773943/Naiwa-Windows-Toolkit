# -*- coding: utf-8 -*-
"""把 assets/brand 里的两张图标母版切成带透明圆角的应用图标，并导出 .ico。

用法：python tools/make-icons.py
不会改动原始母版文件。
"""
from pathlib import Path
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
BRAND = ROOT / "assets" / "brand"

JOBS = [
    ("icon-yellow-1024.png", "naiwa-icon-yellow"),
    ("icon-dark-1024.png", "naiwa-icon-dark"),
]


def rounded_alpha(size, radius_ratio=0.22):
    mask = Image.new("L", size, 0)
    d = ImageDraw.Draw(mask)
    w, h = size
    r = int(h * radius_ratio)
    d.rounded_rectangle([0, 0, w - 1, h - 1], radius=r, fill=255)
    return mask


def process(src_name, out_stem):
    src = BRAND / src_name
    im = Image.open(src).convert("RGBA")
    w, h = im.size

    # 判断四角是否为浅色底板（母版可能带白/浅灰外边距）
    corners = [im.getpixel(p)[:3] for p in [(2, 2), (w - 3, 2), (2, h - 3), (w - 3, h - 3)]]
    print(f"{src_name}: size={im.size} corners={corners}")

    # 找非近白区域，作为实际图标方块边界
    near_white = Image.new("L", im.size, 0)
    px = im.load()
    mpx = near_white.load()
    step = 1
    for y in range(0, h, step):
        for x in range(0, w, step):
            r, g, b, _ = px[x, y]
            if not (r > 240 and g > 240 and b > 240):
                mpx[x, y] = 255
    box = near_white.getbbox()
    print(f"  非白区域 bbox={box}")

    if box is None:
        raise SystemExit("没有找到图标主体，请检查母版")

    tile = im.crop(box)
    tw, th = tile.size
    alpha = rounded_alpha((tw, th))
    tile.putalpha(alpha)

    # 1024 输出
    out1024 = tile.resize((1024, 1024), Image.LANCZOS)
    p1024 = BRAND / f"{out_stem}-1024.png"
    out1024.save(p1024)

    # .ico 多尺寸
    sizes = [(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)]
    pico = BRAND / f"{out_stem}.ico"
    tile.resize((256, 256), Image.LANCZOS).save(pico, format="ICO", sizes=sizes)

    # 小尺寸预览图，便于肉眼检查 16/32/48 的可读性
    preview = Image.new("RGBA", (16 + 32 + 48 + 20, 48), (10, 11, 14, 255))
    x = 0
    for s in (16, 32, 48):
        small = tile.resize((s, s), Image.LANCZOS)
        preview.alpha_composite(small, (x, 48 - s))
        x += s + 10
    preview.save(BRAND / f"{out_stem}-smallpreview.png")

    print(f"  已输出 {p1024.name} / {pico.name} / {out_stem}-smallpreview.png")


for src_name, out_stem in JOBS:
    process(src_name, out_stem)
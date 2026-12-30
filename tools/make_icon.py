# -*- coding: utf-8 -*-
"""生成应用图标（麻薯团子 logo）—— assets/app.ico + assets/icon.png。

图标就是界面左上角那只麻薯：圆耳朵 + 奶油色渐变脸 + 豆豆眼 + 腮红，
放在粉粉的圆角方块里（配色与界面糖果色板一致），再导出多尺寸 ICO 给 Windows 用。

用法：
    python tools/make_icon.py

依赖：Pillow、numpy（仅构建/改图标时需要，运行时不需要）。
"""
import os
import sys

import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
ASSETS = os.path.join(ROOT, "assets")

S = 1024          # 主图逻辑尺寸（导出 1024 的 PNG）
SS = 3            # 超采样倍数：先画 3072 再缩回 1024，边缘更顺滑
N = S * SS
ICO_SIZES = [256, 128, 64, 48, 40, 32, 24, 20, 16]

# ---- 与 main.cpp 的 Cc 调色板保持一致 ----
MOCHI_TOP = (0xFF, 0xF5, 0xEC)
MOCHI_BOT = (0xFF, 0xD3, 0xD9)
MOCHI_EAR = (0xFF, 0xD6, 0xC9)
MOCHI_INNER = (0xFF, 0xA7, 0xBC)
COCOA = (0x58, 0x31, 0x45)
CHEEK = (0xFF, 0x76, 0x96)
SHADOW = (0xBC, 0x44, 0x6A)
BG_TOP = (0xFF, 0xE8, 0xF0)
BG_BOT = (0xFF, 0xC8, 0xDA)
GOLD = (0xFF, 0xDD, 0x7A)


def h(v):
    """逻辑尺寸 -> 超采样画布像素。"""
    return v * SS


def box(b):
    return [h(b[0]), h(b[1]), h(b[2]), h(b[3])]


def rounded_mask(b, radius):
    m = Image.new("L", (N, N), 0)
    ImageDraw.Draw(m).rounded_rectangle(box(b), radius=h(radius), fill=255)
    return m


def ellipse_mask(cx, cy, rx, ry):
    m = Image.new("L", (N, N), 0)
    ImageDraw.Draw(m).ellipse(box([cx - rx, cy - ry, cx + rx, cy + ry]), fill=255)
    return m


def solid_layer(mask, rgb, alpha=1.0):
    """用一张 L 掩膜生成指定颜色的 RGBA 图层（预乘前的直通 alpha）。"""
    a = mask if alpha >= 1.0 else mask.point(lambda v: int(round(v * alpha)))
    layer = Image.new("RGBA", (N, N), rgb + (0,))
    layer.putalpha(a)
    return layer


def vgradient(top_rgb, bot_rgb, y0, y1):
    """在 [y0, y1] 区间内做竖直渐变，其余区域取端点色。"""
    ys = np.arange(N, dtype=np.float32)
    t = np.clip((ys - h(y0)) / max(1.0, h(y1 - y0)), 0.0, 1.0)[:, None]
    arr = np.empty((N, N, 3), dtype=np.uint8)
    for c in range(3):
        arr[:, :, c] = np.round(top_rgb[c] + (bot_rgb[c] - top_rgb[c]) * t).astype(np.uint8)
    return Image.fromarray(arr, "RGB")


def ellipse_layer(cx, cy, rx, ry, rgb, alpha=1.0):
    return solid_layer(ellipse_mask(cx, cy, rx, ry), rgb, alpha)


def paste(base, layer):
    return Image.alpha_composite(base, layer)


def main():
    canvas = Image.new("RGBA", (N, N), (0, 0, 0, 0))

    # ---------------- 圆角方块背景 ----------------
    margin = 30.0
    bg_box = [margin, margin, S - margin, S - margin]
    bg_radius = 228.0
    bg_mask = rounded_mask(bg_box, bg_radius)

    bg = vgradient(BG_TOP, BG_BOT, margin, S - margin).convert("RGBA")
    bg.putalpha(bg_mask)
    canvas = paste(canvas, bg)

    # 斜向浅色光带（界面头部背景的斜切双色效果）：右侧偏亮
    band = Image.new("L", (N, N), 0)
    ImageDraw.Draw(band).polygon(
        [h(S * 0.60), 0, N, 0, N, N, h(S * 0.47), N], fill=255)
    band = ImageChops.multiply(band, bg_mask).point(lambda v: int(v * 0.20))
    canvas = paste(canvas, solid_layer(band, (255, 255, 255), 1.0))

    # 顶部高光：越往下越透明
    gloss = Image.new("L", (N, N), 0)
    ys = np.arange(N, dtype=np.float32)
    t = np.clip(1.0 - ys / h(S * 0.46), 0.0, 1.0) ** 1.4
    gl = Image.fromarray(np.repeat((t * 60).astype(np.uint8)[:, None], N, axis=1), "L")
    gloss = ImageChops.multiply(gl, bg_mask)
    canvas = paste(canvas, solid_layer(gloss, (255, 255, 255), 1.0))

    # 内描边：一圈半透明白色，让方块像软糖一样鼓起来
    border = Image.new("L", (N, N), 0)
    d = ImageDraw.Draw(border)
    inset = 11.0
    d.rounded_rectangle(box([margin + inset, margin + inset, S - margin - inset, S - margin - inset]),
                        radius=h(bg_radius - inset), outline=255, width=int(round(h(9.0))))
    border = ImageChops.multiply(border, bg_mask)
    canvas = paste(canvas, solid_layer(border, (255, 255, 255), 0.55))

    # ---------------- 背景小装饰：黄色小圆点 + 透明白色泡泡 ----------------
    canvas = paste(canvas, ellipse_layer(178.0, 826.0, 52.0, 52.0, GOLD, 1.0))
    canvas = paste(canvas, ellipse_layer(163.0, 810.0, 15.0, 15.0, (255, 255, 255), 0.55))
    canvas = paste(canvas, ellipse_layer(848.0, 196.0, 17.0, 17.0, (255, 255, 255), 0.62))
    canvas = paste(canvas, ellipse_layer(892.0, 246.0, 8.0, 8.0, (255, 255, 255), 0.45))

    # ---------------- 麻薯团子（比例取自 main.cpp 的 draw_logo） ----------------
    s = 25.6
    cx, cy = 512.0, 532.0

    # 1) 柔和落影（模糊的圆角矩形）
    head_w, head_h, head_r = 21.0 * s, 18.5 * s, 8.6 * s
    head_cx, head_cy = cx, cy + 1.4 * s
    sh_mask = rounded_mask(
        [head_cx - head_w / 2, head_cy - head_h / 2 + 4.0 * s,
         head_cx + head_w / 2, head_cy + head_h / 2 + 4.0 * s], head_r)
    sh_mask = sh_mask.filter(ImageFilter.GaussianBlur(radius=h(1.25 * s)))
    canvas = paste(canvas, solid_layer(sh_mask, SHADOW, 46.0 / 255.0))

    # 2) 耳朵：外耳 + 粉色内耳
    for side in (-1.0, 1.0):
        ex, ey = cx + side * 6.8 * s, cy - 6.8 * s
        canvas = paste(canvas, ellipse_layer(ex, ey, 5.4 * s, 5.4 * s, MOCHI_EAR))
        canvas = paste(canvas, ellipse_layer(ex, ey + 0.2 * s, 2.7 * s, 2.7 * s, MOCHI_INNER))

    # 3) 脑袋：奶油渐变圆角矩形
    head_mask = rounded_mask(
        [head_cx - head_w / 2, head_cy - head_h / 2, head_cx + head_w / 2, head_cy + head_h / 2], head_r)
    head = vgradient(MOCHI_TOP, MOCHI_BOT, head_cy - head_h / 2, head_cy + head_h / 2).convert("RGBA")
    head.putalpha(head_mask)
    canvas = paste(canvas, head)

    # 4) 五官：豆豆眼 + 高光、椭圆腮红
    for side in (-1.0, 1.0):
        eye_x, eye_y = cx + side * 4.2 * s, cy + 0.6 * s
        canvas = paste(canvas, ellipse_layer(eye_x, eye_y, 1.45 * s, 1.45 * s, COCOA))
        canvas = paste(canvas, ellipse_layer(eye_x - 0.45 * s, eye_y - 0.45 * s, 0.48 * s, 0.48 * s,
                                             (255, 255, 255), 235.0 / 255.0))
        canvas = paste(canvas, ellipse_layer(cx + side * 7.8 * s, cy + 4.8 * s, 2.2 * s, 1.4 * s,
                                             CHEEK, 95.0 / 255.0))

    # ---------------- 导出 ----------------
    master = canvas.resize((S, S), Image.LANCZOS)
    os.makedirs(ASSETS, exist_ok=True)
    png_path = os.path.join(ASSETS, "icon.png")
    master.save(png_path)
    print("[icon] 已写出", png_path, master.size)

    ico_path = os.path.join(ASSETS, "app.ico")
    master.resize((256, 256), Image.LANCZOS).save(ico_path, format="ICO",
                                                  sizes=[(z, z) for z in ICO_SIZES])
    print("[icon] 已写出", ico_path, "尺寸:", ICO_SIZES)


if __name__ == "__main__":
    main()

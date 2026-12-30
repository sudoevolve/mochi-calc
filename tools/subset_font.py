# -*- coding: utf-8 -*-
"""把主字体子集化成 assets/font_subset.ttf（供内嵌进 exe）。

只保留 main.cpp 里真正会显示出来的字符：把源码里所有字符（含 "\\xE8..." 这种十六进制
转义还原后的汉字/符号）扫一遍，再加上全部可打印 ASCII 与界面符号，交给 fontTools 子集化。
好处：字体从 8.3 MB 缩到几百 KB 以内，exe 更小、启动释放缓存更快；字形轮廓原样保留。

用法（一般不用手动跑，build.py 会自动调用）：
    python tools/subset_font.py
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SRC_FONT = os.path.join(ROOT, "assets", "ZCOOLQingKeHuangYou-Regular.ttf")
OUT_FONT = os.path.join(ROOT, "assets", "font_subset.ttf")
MAIN_CPP = os.path.join(ROOT, "main.cpp")

# UI 里可能出现、但源码里不一定出现的符号（数学运算符、中文标点、装饰符号）
EXTRA_CHARS = "·−×÷±％～°、，。！？：；（）“”‘’…—★♥"


def collect_chars():
    """扫描 main.cpp，返回界面会用到的全部字符集合。"""
    raw = open(MAIN_CPP, "rb").read()
    # 把 C/C++ 的 \xNN 十六进制转义还原成真实字节（源码里标题、标签、问候语多为此形式）
    expanded = re.sub(rb"\\x([0-9A-Fa-f]{2})", lambda m: bytes([int(m.group(1), 16)]), raw)
    text = expanded.decode("utf-8", errors="ignore")
    chars = set(text)
    chars.update(chr(c) for c in range(0x20, 0x7F))   # 可打印 ASCII 全量
    chars.update(EXTRA_CHARS)
    chars.discard("\n")
    chars.discard("\r")
    chars.discard("\t")
    return chars


def needs_rebuild():
    if not os.path.isfile(OUT_FONT):
        return True
    out_t = os.path.getmtime(OUT_FONT)
    return out_t < max(os.path.getmtime(MAIN_CPP), os.path.getmtime(SRC_FONT))


def build_subset():
    from fontTools import subset
    from fontTools.ttLib import TTFont

    chars = collect_chars()
    # 先检查主字体是否覆盖，缺字要尽早报出来，别等到界面变成豆腐块
    with TTFont(SRC_FONT) as probe:
        cmap = probe.getBestCmap()
    missing = sorted(c for c in chars if ord(c) not in cmap)
    if missing:
        print("[font] 警告：主字体缺少这些字符 ->", " ".join(missing))

    options = subset.Options()
    options.name_IDs = ["*"]            # 保留完整 name 表（aino 要按家族名找字体）
    options.name_languages = ["*"]
    options.layout_features = ["*"]     # 保留字距等 OpenType 特性
    options.notdef_outline = True
    options.glyph_names = False
    options.recalc_bounds = True

    font = subset.load_font(SRC_FONT, options)
    subsetter = subset.Subsetter(options)
    subsetter.populate(text="".join(sorted(chars)))
    subsetter.subset(font)
    subset.save_font(font, OUT_FONT, options)

    src_kb = os.path.getsize(SRC_FONT) / 1024.0
    out_kb = os.path.getsize(OUT_FONT) / 1024.0
    print("[font] 子集化完成：{} 个字符，{:.0f} KB -> {:.0f} KB".format(len(chars), src_kb, out_kb))


def ensure_subset(force=False):
    """build.py 调用入口：需要时重新生成子集字体。返回子集字体路径。"""
    if force or needs_rebuild():
        try:
            build_subset()
        except ImportError:
            if not os.path.isfile(OUT_FONT):
                raise SystemExit("需要 fontTools 才能生成内嵌字体子集：请先执行 pip install fonttools")
            print("[font] 未安装 fontTools，沿用已有的 assets/font_subset.ttf")
    return OUT_FONT


if __name__ == "__main__":
    ensure_subset(force="--force" in sys.argv)
    print("[font] ->", OUT_FONT)

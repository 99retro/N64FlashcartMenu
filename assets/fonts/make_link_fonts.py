#!/usr/bin/env python3
"""Fonts for the texts of the SC64 Link view (src/menu/views/link_lang.c).

    uv run --with fonttools assets/fonts/make_link_fonts.py

- Adds to assets/fonts/charset.txt any character those texts use that the default font
  (Firple) has but the charset leaves out: Japanese is drawn with the default font.
- Builds assets/fonts/NotoSansSC-Link.ttf, a subset of Noto Sans SC Bold (OFL-1.1, see
  NotoSansSC-LICENSE.txt) with ASCII, Latin-1 and the characters of the Chinese texts, its
  line height set to the default font's, and assets/fonts/charset-link-zh.txt listing them.
  Firple has no Simplified Chinese.

Run it again after changing the texts. The font is fetched into build/ when not there.
"""
import os
import re
import urllib.request

from fontTools import subset
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
FONTS = os.path.join(ROOT, "assets", "fonts")
SOURCE = "https://github.com/google/fonts/raw/main/ofl/notosanssc/NotoSansSC%5Bwght%5D.ttf"
LICENSE = "https://github.com/google/fonts/raw/main/ofl/notosanssc/OFL.txt"
CACHE = os.path.join(ROOT, "build", "NotoSansSC-wght.ttf")

text = open(os.path.join(ROOT, "src", "menu", "views", "link_lang.c"), encoding="utf-8").read()
blocks = re.split(r"\n    \{   // ", text)[1:]
languages = {block.split("\n", 1)[0].strip(): block for block in blocks}
chinese = next(block for name, block in languages.items() if "中文" in name)
others = "".join(block for name, block in languages.items() if "中文" not in name)

def literal_chars(source):
    return {c for literal in re.findall(r'"((?:[^"\\]|\\.)*)"', source) for c in literal if ord(c) > 0x7F}

# 1. the default font's charset
charset_path = os.path.join(FONTS, "charset.txt")
charset = open(charset_path, encoding="utf-8").read()
firple = set(TTFont(os.path.join(FONTS, "Firple-Bold.ttf")).getBestCmap())
wanted = sorted(literal_chars(others) - set(charset))
missing = [c for c in wanted if ord(c) not in firple]
added = [c for c in wanted if ord(c) in firple]
if added:
    open(charset_path, "w", encoding="utf-8").write(charset.rstrip("\n") + "\n" + "".join(added) + "\n")
print("default font: added", "".join(added) or "nothing", "| not in Firple:", "".join(missing) or "none")

# 2. the Chinese subset
if not os.path.exists(CACHE):
    os.makedirs(os.path.dirname(CACHE), exist_ok=True)
    print("fetching Noto Sans SC")
    open(CACHE, "wb").write(urllib.request.urlopen(SOURCE, timeout=300).read())
    open(os.path.join(FONTS, "NotoSansSC-LICENSE.txt"), "wb").write(urllib.request.urlopen(LICENSE, timeout=60).read())
font = instancer.instantiateVariableFont(TTFont(CACHE), {"wght": 700})
chars = [chr(c) for c in list(range(0x20, 0x7F)) + list(range(0xA1, 0x100))] + sorted(literal_chars(chinese) | set("…，。：（）"))
cmap = font.getBestCmap()
absent = [c for c in chars if ord(c) not in cmap]
chars = [c for c in chars if ord(c) in cmap]
options = subset.Options(layout_features=[], name_IDs=[0, 1, 2, 3, 4, 5, 6, 13, 14], notdef_outline=True, glyph_names=False)
subsetter = subset.Subsetter(options)
subsetter.populate(unicodes=[ord(c) for c in chars])
subsetter.subset(font)
# Same line height as the default font, or two lines no longer fit the menu's two-line bars.
reference = TTFont(os.path.join(FONTS, "Firple-Bold.ttf"))
scale = font["head"].unitsPerEm / reference["head"].unitsPerEm
for table, fields in (("hhea", ("ascent", "descent", "lineGap")),
                      ("OS/2", ("sTypoAscender", "sTypoDescender", "sTypoLineGap", "usWinAscent", "usWinDescent"))):
    for field in fields:
        setattr(font[table], field, round(getattr(reference[table], field) * scale))
font.save(os.path.join(FONTS, "NotoSansSC-Link.ttf"))
lines = ["".join(chars[i:i + 32]) for i in range(0, len(chars), 32)]
open(os.path.join(FONTS, "charset-link-zh.txt"), "w", encoding="utf-8").write("\n".join(lines) + "\n")
print("Chinese font:", len(chars), "characters,", os.path.getsize(os.path.join(FONTS, "NotoSansSC-Link.ttf")), "bytes | not in Noto:", "".join(absent) or "none")

#!/usr/bin/env python3
"""Area segura circular vs texto (auditoria 2026-12-30).

Ecra redondo 466x466: a largura util a altura y e a corda do circulo.
Estima a largura de cada string visivel (EN e PT, ja transliterada)
nos calls make_label/text_center/text_c com y e fonte conhecidos e
falha se passar 92% da corda. Tambem falha se common.h deixar de
limitar labels a corda segura (ui_span) ou de desenhar texto canvas
escalado em labels LVGL (fonte minima do buffer cortava nas bordas).
Corre: python3 apps/test_layout.py
"""
import math
import pathlib
import re
import sys

APPS = pathlib.Path(__file__).resolve().parent
S = 466
R = S / 2
FONTS = {"FONT_DEFAULT": 14, "FONT_14": 14, "FONT_16": 16,
         "FONT_20": 20, "FONT_28": 28, "FONT_48": 48}


def chord(y):
    dy = abs(y - R)
    return 2 * math.sqrt(max(0.0, R * R - dy * dy))


def est_width(text, font):
    w = 0.0
    for ch in text:
        if ch == " ":
            w += 0.30
        elif ch.isupper() or ch.isdigit():
            w += 0.66
        elif ch in "ilj.,:;!|":
            w += 0.30
        elif ch in "mw":
            w += 0.85
        else:
            w += 0.52
    return w * font


table = (APPS / "i18n_table.h").read_text(encoding="utf-8")
trmap = dict(re.findall(r'\{0x[0-9a-f]+, "((?:\\.|[^"\\])*)", "((?:\\.|[^"\\])*)"\}', table))
errors = []
checked = 0
worst = []
for d in sorted(APPS.iterdir()):
    src_path = d / "app.c"
    if not src_path.exists():
        continue
    src = src_path.read_text(encoding="utf-8")
    for m in re.finditer(r"(make_label|text_center|text_c)\(([^;]*?)\)\s*;", src, re.S):
        args = m.group(2)
        fm = re.search(r"FONT_\w+", args)
        tm = re.search(r'T\("((?:\\.|[^"\\])*)"\)', args)
        if not fm or not tm:
            continue
        font = FONTS[fm.group(0)]
        if m.group(1) == "make_label":
            nums = re.findall(r",\s*(-?\d+)\s*$", args.strip())
            if not nums:
                continue
            y = R + int(nums[0])
        else:
            mm = re.search(r"S \* (\d+) / 100", args)
            if not mm:
                continue
            y = S * int(mm.group(1)) / 100
        for text in {tm.group(1), trmap.get(tm.group(1), tm.group(1))}:
            checked += 1
            w, c = est_width(text, font), chord(y + font / 2)
            worst.append((w / c, d.name, y, font, text))
            if w > c * 0.92:
                errors.append(
                    f"{d.name}: {text!r} font {font} y={y:.0f} "
                    f"est {w:.0f}px > 92% da corda {c:.0f}px")

common = (APPS / "common.h").read_text(encoding="utf-8")
for needle in ("ui_span(y, s / 32)", "safe_chord_width(s, s / 2 + dy)",
               "overlay_labels", "ui_fit_text(l, w, font)"):
    if needle not in common:
        errors.append(f"common.h: falta {needle!r}")

worst.sort(reverse=True)
print(f"{checked} strings verificadas; piores racios largura/corda:")
for ratio, app, y, font, text in worst[:8]:
    print(f"  {ratio:.2f} {app} y={y:.0f} font={font} {text!r}")
if errors:
    print("\n".join(errors))
    sys.exit(1)
print("layout OK: nenhum texto estimado sai da area segura circular")

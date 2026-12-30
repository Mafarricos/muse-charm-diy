#!/usr/bin/env python3
"""Legibilidade do texto canvas: altura fisica do glifo por chamada.

Ecra redondo 466x466 virtual; o buffer fisico do canvas e 320px
(patch 0017, degraus 256/192/160 se PSRAM nao der) e o texto e
renderizado no tamanho virtual e reduzido com box-average (0019).
Sem piso, FONT_14 a 320px = 9,6px fisicos (53 das 155 chamadas
canvas) e a 160px FONT_28 = 9,6px (150/155 abaixo de 10px: o
texto ilegivel provado na placa em 5e5510d). O piso em
gadget_cv_text sobe o degrau da fonte ate o glifo fisico chegar
a 11px, teto FONT_28. Este teste simula esse piso sobre todas as
chamadas cv_text/text_center das 21 apps canvas e falha se alguma
ficar abaixo de 10,5px fisicos a 320px, ou abaixo do teto possivel
nos degraus de fallback. Corre sem hardware:
python3 apps/test_legibilidade.py
"""
import pathlib, re, sys

APPS = pathlib.Path(__file__).resolve().parent
PX = {14: 14, 16: 16, 20: 20, 28: 28, 48: 48}
ORDER = [14, 16, 20, 28, 48]
VIRTUAL = 466
FLOOR = 10.5

def bumped(font, physical):
    """Espelho do piso em gadget_cv_text (patch 0019)."""
    while font < 28 and PX[font] * physical < FLOOR * VIRTUAL:
        font = ORDER[ORDER.index(font) + 1]
    return font

def calls():
    for app in sorted(APPS.glob("*/app.c")):
        src = app.read_text(encoding="utf-8")
        if "make_canvas" not in src and "W_CANVAS" not in src:
            continue  # app LVGL: labels nativos, fora da escala canvas
        # tetris pede canvas 192x240 (< 320): sem escala, texto nativo
        for m in re.finditer(r"\b(?:cv_text|text_center|text_c)\s*\(([^;]*?)\)\s*;", src, re.S):
            fonts = re.findall(r"FONT_(14|16|20|28|48)\b", m.group(1))
            if fonts:
                yield app.parent.name, int(fonts[0])

def main():
    all_calls = list(calls())
    if len(all_calls) < 100:
        print(f"FAIL so {len(all_calls)} chamadas encontradas"); return 1
    fail = 0
    for physical in (160, 192, 256, 320):
        raw = sum(1 for _, f in all_calls if PX[f] * physical / VIRTUAL < 10)
        below = [(a, f) for a, f in all_calls
                 if PX[bumped(f, physical)] * physical / VIRTUAL < FLOOR
                 and bumped(f, physical) < 28]
        print(f"buffer {physical}px: {raw}/{len(all_calls)} chamadas <10px sem piso; "
              f"{len(below)} abaixo do piso de {FLOOR}px com piso")
        if below:
            fail = 1
            for a, f in below[:10]:
                print(f"  FAIL {a} FONT_{f} -> {PX[bumped(f, physical)] * physical / VIRTUAL:.1f}px")
    # a 320px o piso tem de chegar aos ~10,5px em todas (FONT_14->16=11,0)
    worst = min(PX[bumped(f, 320)] * 320 / VIRTUAL for _, f in all_calls)
    print(f"pior glifo a 320px com piso: {worst:.1f}px fisicos")
    if worst < FLOOR:
        fail = 1
    print("legibilidade OK" if not fail else "legibilidade FAIL")
    return fail

if __name__ == "__main__":
    sys.exit(main())

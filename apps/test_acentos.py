#!/usr/bin/env python3
"""Acentos PT-PT vs fonte do host (auditoria 2026-12-30).

A fonte Montserrat do host (labels LVGL e cv_text) nao tem glifos alem de
ASCII + simbolos LVGL: o SDK diz "Keep text to ASCII: the fonts may lack
anything else (accented letters, curly quotes, emoji)". Na placa, ç/í
saem como quadrado. A correcao do lado das apps e ascii_fold() em
common.h, aplicado por T() a todas as strings visiveis, mantendo o
PT-PT correto em i18n_table.h.

Este teste, sem hardware:
1. inventaria por app os caracteres nao-ASCII das strings visiveis
   (chaves T("...") resolvidas em i18n_table.h, EN e PT);
2. simula ascii_fold e falha se algum resultado nao for ASCII puro;
3. falha se algum literal direto em app.c (fora de T) tiver nao-ASCII,
   porque esse caminho nao passa pelo fold;
4. falha se common.h deixar de aplicar ascii_fold em T().
Catalogo/manifestos sao mostrados pelo host (launcher), nao pelas apps:
ficam em PT-PT correto e sao reportados a parte, sem falhar o teste.
Corre: python3 apps/test_acentos.py
"""
import collections
import pathlib
import re
import sys
import unicodedata

APPS = pathlib.Path(__file__).resolve().parent

SPECIAL = {
    "«": '"', "»": '"', "·": ".", "€": "EUR", "–": "-", "—": "-",
    "−": "-", "‘": "'", "’": "'", "“": '"', "”": '"', "…": "...",
    "ª": "a", "º": "o", "×": "x", "÷": "/",
}


def fold(s):
    out = []
    for ch in s:
        if ord(ch) < 128:
            out.append(ch)
        elif ch in SPECIAL:
            out.append(SPECIAL[ch])
        else:
            base = unicodedata.normalize("NFKD", ch)
            ascii_part = "".join(c for c in base if ord(c) < 128)
            out.append(ascii_part if ascii_part else "?")
    return "".join(out)


table = (APPS / "i18n_table.h").read_text(encoding="utf-8")
pairs = re.findall(r'\{0x[0-9a-f]+, "((?:\\.|[^"\\])*)", "((?:\\.|[^"\\])*)"\}', table)
trmap = dict(pairs)
errors = []
all_pt = collections.Counter()
affected = []
for d in sorted(APPS.iterdir()):
    src_path = d / "app.c"
    if not src_path.exists():
        continue
    src = src_path.read_text(encoding="utf-8")
    no_comments = re.sub(r"//[^\n]*", "", re.sub(r"/\*.*?\*/", "", src, flags=re.S))
    keys = re.findall(r'T\("((?:\\.|[^"\\])*)"\)', no_comments)
    # Arrays de chaves passados a T(variavel): literais EN conhecidos da tabela
    literals = re.findall(r'"((?:\\.|[^"\\])*)"', no_comments)
    keys += [lit for lit in literals if lit in trmap]
    chars = collections.Counter()
    for key in set(keys):
        for text in (key, trmap.get(key, key)):
            chars.update(c for c in text if ord(c) > 127)
            folded = fold(text)
            if any(ord(c) > 127 for c in folded):
                errors.append(f"{d.name}: fold nao-ASCII em {text!r} -> {folded!r}")
    all_pt.update(chars)
    canvas = "cv_" in no_comments or "make_canvas" in no_comments
    if chars:
        affected.append(d.name)
    print(f"{d.name:18s} {'canvas' if canvas else 'LVGL  '} "
          f"{''.join(sorted(chars)) or '-'}")
    # Literais diretos nao-ASCII fora de T("...") nao passam pelo fold.
    direct = re.sub(r'T\("(?:\\.|[^"\\])*"\)', "", no_comments)
    for lit in re.findall(r'"((?:\\.|[^"\\])*)"', direct):
        if lit in trmap:
            continue  # chave i18n, passa por T(variavel)
        bad = sorted({c for c in lit if ord(c) > 127})
        if bad:
            errors.append(f"{d.name}: literal direto nao-ASCII {''.join(bad)} em {lit!r}")

common = (APPS / "common.h").read_text(encoding="utf-8")
if "return ascii_fold(APP_I18N[i].tr);" not in common or \
   "return ascii_fold(en);" not in common:
    errors.append("common.h: T() deixou de aplicar ascii_fold")

print(f"\n{len(affected)} apps com caracteres nao-ASCII visiveis; "
      f"glifos: {''.join(sorted(all_pt))}")
for name in ("catalog.json", "catalog-manifest.json"):
    text = (APPS / name).read_text(encoding="utf-8")
    chars = "".join(sorted({c for c in text if ord(c) > 127}))
    print(f"{name}: nao-ASCII (host/launcher, fora das apps): {chars}")
if errors:
    print("\n".join(errors))
    sys.exit(1)
print("acentos OK: tudo o que as apps desenham sai ASCII apos o fold")

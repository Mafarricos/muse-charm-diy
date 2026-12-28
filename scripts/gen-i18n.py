#!/usr/bin/env python3
"""Gera a tabela C da língua a partir de i18n/<lang>.txt.
Uso: gen-i18n.py <ficheiro.txt> <saida.h>"""
import sys, pathlib
src, dst = sys.argv[1], sys.argv[2]
sections = {'status': [], 'messages': [], 'menu': []}
cur = None
for line in pathlib.Path(src).read_text(encoding='utf-8').splitlines():
    line = line.rstrip('\n')
    if not line or line.startswith('#'):
        continue
    if line.startswith('['):
        cur = line.strip('[]')
        continue
    en, _, pt = line.partition('\t')
    sections[cur].append((en, pt))
out = ['/* Gerado por scripts/gen-i18n.py de i18n/ — não editar à mão. */']
for name, entries in sections.items():
    out.append(f'static const muse_lang_entry_t {name.upper()}[] = {{')
    for en, pt in entries:
        out.append(f'    {{ {en}, {pt} }},')
    out.append('};')
pathlib.Path(dst).write_text('\n'.join(out) + '\n', encoding='utf-8')
print(f'i18n: {sum(len(v) for v in sections.values())} entradas -> {dst}')

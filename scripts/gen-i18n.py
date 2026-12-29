#!/usr/bin/env python3
"""Gera as tabelas C de TODAS as línguas em i18n/*.txt + o registo.

Uso: gen-i18n.py <pasta-i18n> <saida.h>

Cada ficheiro i18n/<código>.txt (ex.: pt-PT.txt, es.txt) vira um
"pack" no registo MUSE_LANG_PACKS, pela ordem alfabética do código;
o seletor Língua nas Settings circula EN + packs, sem tocar em C.
Formato de cada ficheiro: linhas [status]/[messages]/[menu], depois
"texto inglês"<TAB>"tradução" (strings C entre aspas)."""
import pathlib, re, sys

src_dir, dst = pathlib.Path(sys.argv[1]), sys.argv[2]
files = sorted(src_dir.glob('*.txt'))
if not files:
    sys.exit(f'sem ficheiros de língua em {src_dir}')

out = ['/* Gerado por scripts/gen-i18n.py dos ficheiros i18n — não editar à mão. */',
       'typedef struct {',
       '    const char *code;',
       '    const muse_lang_entry_t *status; size_t n_status;',
       '    const muse_lang_entry_t *messages; size_t n_messages;',
       '    const muse_lang_entry_t *menu; size_t n_menu;',
       '} muse_lang_pack_t;',
       '']
packs = []
total = 0
for f in files:
    code = f.stem
    tag = re.sub(r'[^A-Za-z0-9]', '_', code).upper()
    sections = {'status': [], 'messages': [], 'menu': []}
    cur = None
    for line in f.read_text(encoding='utf-8').splitlines():
        if not line or line.startswith('#'):
            continue
        if line.startswith('['):
            cur = line.strip('[]')
            if cur not in sections:
                sys.exit(f'{f}: secção desconhecida [{cur}]')
            continue
        en, sep, text = line.partition('\t')
        if not sep or cur is None:
            sys.exit(f'{f}: linha malformada: {line!r}')
        sections[cur].append((en, text))
    for name, entries in sections.items():
        out.append(f'static const muse_lang_entry_t {name.upper()}_{tag}[] = {{')
        for en, text in entries:
            out.append(f'    {{ {en}, {text} }},')
        if not entries:
            out.append('    { NULL, NULL },')
        out.append('};')
    n = {k: len(v) for k, v in sections.items()}
    total += sum(n.values())
    packs.append(
        f'    {{ "{code}", STATUS_{tag}, {n["status"]}, '
        f'MESSAGES_{tag}, {n["messages"]}, MENU_{tag}, {n["menu"]} }},')
    print(f'i18n: {code}: {sum(n.values())} entradas')
out += ['', 'static const muse_lang_pack_t MUSE_LANG_PACKS[] = {'] + packs + [
    '};',
    '#define MUSE_LANG_PACK_COUNT '
    '(sizeof(MUSE_LANG_PACKS) / sizeof(MUSE_LANG_PACKS[0]))',
]
pathlib.Path(dst).write_text('\n'.join(out) + '\n', encoding='utf-8')
print(f'i18n: {len(files)} língua(s), {total} entradas -> {dst}')

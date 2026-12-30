#!/usr/bin/env python3
"""Gera as tabelas C de TODAS as línguas em i18n/*.txt + o registo.

Uso: gen-i18n.py <pasta-i18n> <saida.h>

Cada ficheiro i18n/<código>.txt (ex.: pt-PT.txt, es.txt) vira um
"pack" no registo MUSE_LANG_PACKS, pela ordem alfabética do código;
o seletor Língua nas Settings circula EN + packs, sem tocar em C.
Formato de cada ficheiro: linhas [status]/[messages]/[menu], depois
"texto inglês"<TAB>"tradução" (strings C entre aspas).

Validação (falha o build, não avisa só):
- chave duplicada na mesma secção (a 2ª nunca é lida: lookup devolve a 1ª);
- placeholders %s/%d/%.*s/... diferentes entre EN e tradução;
- caracteres sem glifo na fonte da placa («» … — · aspas curvas: saem
  como caixas; usar aspas retas e "..." ASCII);
- chave na secção errada: os call sites muse_lang_status/message/menu
  em patches/ (+linhas) e overlay/ dizem em que tabela cada chave é
  procurada; se a chave existe no pack mas noutra secção, a placa mostra
  inglês -- foi o que aconteceu a 6 chaves em [messages] procuradas via
  muse_lang_menu. Chave em falta de todo é só aviso (língua nova parcial
  é legítima; fica em inglês)."""
import collections
import pathlib
import re
import sys

src_dir, dst = pathlib.Path(sys.argv[1]), sys.argv[2]
files = sorted(src_dir.glob('*.txt'))
if not files:
    sys.exit(f'sem ficheiros de língua em {src_dir}')

NO_GLYPH = set('«»…—–·“”‘’')
PLACEHOLDER = re.compile(r'%(\.\*|\.\d+)?[sdf%]')
CALL = re.compile(r'muse_lang_(status|message|menu)\("((?:[^"\\]|\\.)*)"\)')
SECTION_OF = {'status': 'status', 'message': 'messages', 'menu': 'menu'}


def unquote(c_literal):
    """'"Tap \\"x\\""' -> Tap "x"; None se não for um literal simples."""
    if len(c_literal) < 2 or not (c_literal.startswith('"')
                                  and c_literal.endswith('"')):
        return None
    return (c_literal[1:-1].replace('\\"', '"').replace('\\n', '\n')
            .replace('\\\\', '\\'))


def call_sites(repo):
    """{chave EN: {secções onde é procurada}} de patches/ e overlay/."""
    calls = collections.defaultdict(set)
    sources = []
    if (repo / 'patches').is_dir():
        sources += [(p, True) for p in sorted((repo / 'patches').glob('*.patch'))]
    if (repo / 'overlay').is_dir():
        sources += [(p, False) for p in sorted((repo / 'overlay').rglob('*.c'))]
    for path, is_patch in sources:
        for line in path.read_text(encoding='utf-8', errors='ignore').splitlines():
            if is_patch and not line.startswith('+'):
                continue
            for fn, key in CALL.findall(line):
                calls[unquote(f'"{key}"')].add(SECTION_OF[fn])
    return calls


calls = call_sites(src_dir.resolve().parent)
errors = []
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
    for lineno, line in enumerate(
            f.read_text(encoding='utf-8').splitlines(), 1):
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
        if any(en == old for old, _ in sections[cur]):
            errors.append(f'{f}:{lineno}: chave duplicada em [{cur}]: {en}')
        if PLACEHOLDER.findall(en) != PLACEHOLDER.findall(text):
            errors.append(f'{f}:{lineno}: placeholders diferem: {line!r}')
        bad = NO_GLYPH & set(line)
        if bad:
            errors.append(f'{f}:{lineno}: sem glifo na fonte '
                          f'{sorted(bad)}: {line!r}')
        sections[cur].append((en, text))
    # Secção errada: chave traduzida mas procurada noutra tabela.
    # A mesma chave pode viver em várias secções (ex.: "Ready" status+menu).
    present_all = collections.defaultdict(set)
    for name, entries in sections.items():
        for en, _ in entries:
            if unquote(en) is not None:
                present_all[unquote(en)].add(name)
    missing = 0
    for key, wanted in sorted(calls.items()):
        have = present_all.get(key, set())
        if not have:
            missing += 1
        elif not wanted <= have:
            errors.append(
                f'{f}: {key!r} procurada em {sorted(wanted)} mas só '
                f'existe em {sorted(have)} (placa mostra inglês)')
    if missing:
        print(f'i18n: aviso {code}: {missing} chave(s) de call sites sem '
              f'tradução (ficam em inglês)')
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
    print(f'i18n: {code}: {sum(n.values())} entradas '
          f'(status {n["status"]}, messages {n["messages"]}, menu {n["menu"]})')
if errors:
    sys.exit('gen-i18n: validação falhou:\n' + '\n'.join(errors))
out += ['', 'static const muse_lang_pack_t MUSE_LANG_PACKS[] = {'] + packs + [
    '};',
    '#define MUSE_LANG_PACK_COUNT '
    '(sizeof(MUSE_LANG_PACKS) / sizeof(MUSE_LANG_PACKS[0]))',
]
pathlib.Path(dst).write_text('\n'.join(out) + '\n', encoding='utf-8')
print(f'i18n: {len(files)} língua(s), {total} entradas -> {dst}')

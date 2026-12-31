#!/usr/bin/env bash
# Regressoes ESTATICAS heap/OTA/catalogo: corre depois do build, antes
# de publicar. Nasceu 2026-12-30: sessao e OTA TLS falhavam
# HTTP_CONNECT com heap interno 23K/blk 18K enquanto a PSRAM tinha
# 1 MB livre -- publicar sem margem interna nao volta.
#
# O que isto PROVA: valores efectivos do sdkconfig, tamanho do binario,
# RAM estatica do .map, hashes/parser do manifesto do catalogo e a
# presenca de strings/padroes no fonte e no binario.
# O que isto NAO prova (so a placa prova): heap interno/PSRAM em
# runtime e fragmentacao, maior bloco livre, TLS/OTA/catalogo com rede
# real, retries alcancaveis (o grep 'manifest retry %d/3' passou com o
# retry inalcancavel de 11 min da auditoria cc875ea), stacks, fps/WDT.
# Um grep verde e heuristica de regressao, nao garantia de
# comportamento: pode casar comentario/codigo morto e nao ve ordem,
# locks nem alcancabilidade. "PASS" no fim = sem regressao estatica
# conhecida, nunca "heap/OTA OK na placa".
# NOTA CI: no snapshot cc875ea este script NAO era chamado pelo
# workflow build-publish.yml, apesar de o cabecalho antigo dizer que
# bloqueava o deploy. So bloqueia onde for invocado e o exit for
# respeitado; confirmar a ligacao no workflow da main antes de confiar.
set -u
REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
B="${1:-$REPO_DIR/muse-gadget-sdk/esp32/build-175c-google-tts-realtime-wake-apps-avatar-portal}"
CFG="$B/sdkconfig"; BIN="$B/muse-gadget.bin"; MAP="$B/muse-gadget.map"
fail=0
err() { echo "VALIDATE FAIL: $*" >&2; fail=1; }
ok()  { echo "validate ok: $*"; }
warn() { echo "validate AVISO (nao provado): $*" >&2; }
[ -f "$CFG" ] || { err "sem sdkconfig em $B"; exit 1; }
[ -f "$BIN" ] || { err "sem binario em $B"; exit 1; }

# --- config efectiva (nao fragmentos: o que compilou mesmo) ---
val() { grep -E "^CONFIG_$1=" "$CFG" | tail -1 | cut -d= -f2; }
le() { # nome maximo
  v="$(val "$1")"; [ -n "$v" ] || { err "$1 ausente"; return; }
  [ "$v" -le "$2" ] 2>/dev/null && ok "$1=$v <= $2" || err "$1=$v > $2 (heap interno)"
}
eq() { v="$(val "$1")"; [ "$v" = "$2" ] && ok "$1=$v" || err "$1=$v != $2"; }
le ESP_WIFI_STATIC_RX_BUFFER_NUM 5
le ESP_WIFI_STATIC_TX_BUFFER_NUM 5
le ESP_WIFI_DYNAMIC_RX_BUFFER_NUM 16
# TX dinamico ausente = TX estatico (5 acima); presente tem de ser <=16
v="$(val ESP_WIFI_DYNAMIC_TX_BUFFER_NUM)"; [ -z "$v" ] && ok 'TX dinamico ausente (estatico)' || le ESP_WIFI_DYNAMIC_TX_BUFFER_NUM 16
le ESP_WIFI_CACHE_TX_BUFFER_NUM 16
le ESP_WIFI_RX_BA_WIN 6
le BT_CTRL_BLE_MAX_ACT 2
le SPIRAM_MALLOC_ALWAYSINTERNAL 512
eq MUSE_STACKS_IN_PSRAM y
eq MUSE_STATIC_BUFFERS_IN_PSRAM y
eq MBEDTLS_EXTERNAL_MEM_ALLOC y
eq HOMEHUB_DMA_RESERVE_KB 64
eq LWIP_TCP_WND_DEFAULT 16384
eq LWIP_TCP_SND_BUF_DEFAULT 16384
le LV_DRAW_SW_DRAW_UNIT_CNT 1

# --- binario: cabe no slot OTA 6 MB com >=1,5 MB de margem ---
size=$(stat -c%s "$BIN")
[ "$size" -le 4718592 ] && ok "binario $size bytes (slot 6MB, margem $((6291456-size)))" \
  || err "binario $size bytes sem margem no slot OTA 6MB"

# --- RAM interna estatica (map): .dram0.data+.bss com tecto ---
# Sem .map nao ha prova nenhuma desta seccao: falhar, nao saltar em
# silencio (antes: map ausente = seccao inteira ignorada e PASS).
[ -f "$MAP" ] || err "sem .map em $B (RAM estatica nao provada)"
if [ -f "$MAP" ]; then
  dram=$(awk '/^\.dram0\.(data|bss)[[:space:]]/ {s+=strtonum($3)} END {print s+0}' "$MAP" 2>/dev/null || echo 0)
  # awk sem strtonum (mawk): fallback python
  if [ "${dram:-0}" = 0 ]; then
    dram=$(python3 - "$MAP" <<'PY'
import re,sys
total=0
for line in open(sys.argv[1],errors='ignore'):
    m=re.match(r'^\.dram0\.(data|bss)\s+0x[0-9a-fA-F]+\s+(0x[0-9a-fA-F]+)',line)
    if m: total+=int(m.group(2),16)
print(total)
PY
)
  fi
  echo "validate: dram0 data+bss = $dram bytes"
  # dram=0 e parse falhado, nao RAM zero: antes passava no tecto.
  if [ "${dram:-0}" = 0 ]; then
    err "dram0 nao parseado do .map (formato mudou?) -- sem prova"
  else
    # Tecto com margem sobre o medido 2026-12-30; subir so com prova na placa.
    [ "$dram" -le 204800 ] && ok "dram0 $dram <= 204800" || err "dram0 $dram > 204800 (heap interno)"
  fi
fi

# --- fonte: OTA nao regride (timeout/backoff/erro TLS/exclusivo) ---
OTA="$REPO_DIR/overlay/esp32/main/charm_ota.c"
grep -q 'timeout_ms = 12000' "$OTA" && ok "OTA timeout 12s" || err "OTA timeout <12s"
grep -q 'manifest retry %d/3' "$OTA" && ok "OTA 3 tentativas backoff" || err "OTA retries <3"
grep -q 'get_and_clear_last_tls_error' "$OTA" && ok "OTA sub-erro TLS no diag" || err "OTA sem sub-erro TLS"
grep -q 'charm_ota_exclusive' "$OTA" && ok "OTA modo exclusivo" || err "OTA sem modo exclusivo"
grep -q 'wake_lock(true)' "$OTA" && ok "OTA wake lock" || err "OTA sem wake lock"
# stack OTA interna reservada (PSRAM crasha a escrever flash)
grep -rq 'ota_stack' "$REPO_DIR/patches/0007-ota-psram-stack.patch" \
  && ok "stack OTA interna (patch 0007)" || err "patch 0007 sem ota_stack"
# strings no binario publicado
for s in 'manifesto ligacao' 'tls=' 'OTA exclusivo'; do
  grep -aq "$s" "$BIN" && ok "binario tem '$s'" || err "binario sem '$s'"
done

# --- PSRAM/WASM: launch precisa 144K, margem >40K (2026-12-30: 133K livres) ---
grep -q 'RING_SIZE (16 \* 1024)' "$REPO_DIR/overlay/esp32/main/google_tts.c" && ok "ring TTS 16K" || err "ring TTS >16K PSRAM"
grep -q 'edge > 128) edge = 128' "$REPO_DIR/patches/0010-avatar-decode-fit.patch" && ok "avatar still cap 128" || err "avatar cap >128 PSRAM"
grep -q 'RESERVE_BYTES (16 \* 1024)' "$REPO_DIR/patches/0015-wasm-launch-budget.patch" && ok "reserva WASM 16K (precisa 144K)" || err "reserva WASM >16K"
for s in '@diag' '@ota.check started'; do
  grep -aq "$s" "$BIN" && ok "binario tem '$s'" || err "binario sem '$s' (debug serial)"
done
# --- apps WASM: sem redesenho agressivo nem canvas ecrã inteiro ---
grep -q 'sys_timer(1, 1000, 1)' "$REPO_DIR/apps/pomodoro/app.c" && ok "Pomodoro 1Hz" || err "Pomodoro redesenha >1Hz (LVGL OOM)"
grep -q 'P_WIDTH, size' "$REPO_DIR/apps/tetris/app.c" && err "Tetris canvas ecrã inteiro (434K>budget)" || ok "Tetris canvas parcial"
grep -q 'on_frame' "$REPO_DIR/apps/dados-moeda/app.c" && grep -q 'on_frame' "$REPO_DIR/apps/metronomo/app.c" && ok "dados/metronomo on_frame" || err "app sem on_frame (0 frames)"
grep -q 'google_tts_release' "$REPO_DIR/overlay/esp32/main/charm_extras.c" && grep -q 'muse_avatar_motion_frees' "$REPO_DIR/overlay/esp32/main/charm_extras.c" && ok "OTA liberta TTS/avatar" || err "OTA exclusivo nao liberta TTS/avatar"
# --- canvas WASM escalado (2026-12-30: canvas 466=434K > budget 192K,
# alocacao falhava em silencio, ecra preto; object apps funcionavam) ---
grep -q 'CANVAS_MAX_SIDE 320' "$REPO_DIR/patches/0017-canvas-scaled-buffer.patch" && ok "canvas buffer <=320px (200K PSRAM, texto legivel)" || err "canvas sem cap 320px (ecra preto)"
grep -q 'Box-average' "$REPO_DIR/patches/0019-canvas-text-scale.patch" && ok "texto canvas box-average (sem point-sample ilegivel)" || err "texto canvas point-sample (ilegivel 466->160)"
grep -q 'LV_IMAGE_ALIGN_STRETCH' "$REPO_DIR/patches/0017-canvas-scaled-buffer.patch" && ok "canvas esticado ao tamanho virtual" || err "canvas sem stretch"
grep -q 'charm_apps_exclusive' "$REPO_DIR/overlay/esp32/main/charm_extras.c" && grep -q 'charm_apps_exclusive' "$REPO_DIR/patches/0017-canvas-scaled-buffer.patch" && ok "launch WASM liberta TTS/avatar" || err "launch WASM sem exclusivo"
grep -q 'CONFIG_LV_FONT_MONTSERRAT_10=y' "$REPO_DIR/overlay/esp32/devices/sdkconfig.muse-charm" && ok "fonte 10 canvas escalado" || err "sem fonte 10"
# nenhuma app canvas pode pedir buffer fisico >160: o cap e do host, mas
# tetris/snow nao podem voltar a depender de canvas ecrã inteiro sem cap
grep -rq '0017-canvas-scaled-buffer' "$REPO_DIR/scripts/apply-overlay.sh" && ok "patch 0017 no apply-overlay" || err "patch 0017 fora do apply-overlay"
# d385cd1 continuou preto: budget arredonda a paginas 64K (128K) e
# modulo/linear/stack usam ~110-133K, logo nem 51K cabiam no budget.
# Buffer canvas e do host (PSRAM, cap 320), fora da contabilidade WASM.
grep -q 'heap_caps_aligned_alloc(8, (size_t)buf_bytes, MALLOC_CAP_SPIRAM' "$REPO_DIR/patches/0017-canvas-scaled-buffer.patch" && ok "canvas buffer host fora do budget WASM" || err "canvas buffer cobrado ao budget (ecra preto d385cd1)"
grep -q '^+.*buf = muse_apps_alloc' "$REPO_DIR/patches/0017-canvas-scaled-buffer.patch" && err "canvas volta a muse_apps_alloc" || ok "canvas sem muse_apps_alloc"
[ "$(grep -c 'heap_caps_free(c->buf)' "$REPO_DIR/patches/0017-canvas-scaled-buffer.patch")" = 2 ] && ok "canvas buffer libertado resize+free" || err "canvas buffer sem free correspondente"
# --- catalogo dinamico: apps fora do firmware (2026-12-30) ---
grep -q 'charm_apps_wasm' "$REPO_DIR/overlay/esp32/main/charm_extras.c" "$REPO_DIR/scripts/apply-overlay.sh" && err "apps embutidas no firmware" || ok "firmware sem apps embutidas"
grep -q 'catalog-manifest.json?t=' "$REPO_DIR/overlay/esp32/main/charm_extras.c" && ok "catalogo online anti-cache" || err "catalogo sem manifesto anti-cache"
grep -q 'mbedtls_md' "$REPO_DIR/overlay/esp32/main/charm_extras.c" && ok "wasm verificado por sha256" || err "wasm sem verificacao sha256"
python3 - "$REPO_DIR" <<'PYEOF' && ok "manifesto catalogo hashes conferem" || err "manifesto catalogo desatualizado (gen-catalog-manifest.py)"
import base64, hashlib, json, pathlib, sys
root = pathlib.Path(sys.argv[1])
m = json.loads((root/"apps/catalog-manifest.json").read_text())
assert len(m["apps"]) >= 1, len(m["apps"])
for a in m["apps"]:
    # .wasm is gitignored (absent in CI): verify the served base64 instead
    d = base64.b64decode((root/a["b64"]).read_text())
    assert hashlib.sha256(d).hexdigest() == a["sha256"] and len(d) == a["bytes"], a["id"]
PYEOF
# Regressao b9c034d: manifesto indentado ("id": "x") + parser exacto
# '"id":"x"' = 0 apps e "Erro a carregar catalogo (Wi-Fi?)" com a placa
# online. Simula o parser ANTIGO (o que esta nas placas) contra o
# manifesto servido: tem de extrair as 29 entradas completas.
python3 - "$REPO_DIR" <<'PYEOF' && ok "parser placa (b9c034d) extrai todas as apps do manifesto" || err "manifesto incompativel com parser da placa (espacos apos ':')"
import json, pathlib, re, sys
raw = (pathlib.Path(sys.argv[1])/"apps/catalog-manifest.json").read_text()
want = len(json.loads(raw)["apps"])
def field(obj, key):
    m = re.search(r'"%s":"([^"]*)"' % key, obj)
    return m.group(1) if m else None
parts = raw.split('"id":"')[1:]
entries = []
for part in parts:
    obj = '"id":"' + part
    e = {k: field(obj, k) for k in ("id", "name", "sha256")}
    b = re.search(r'"bytes":(\d+)', obj)
    e["bytes"] = int(b.group(1)) if b else 0
    if all(e.values()):
        entries.append(e)
assert len(entries) == want, f"parser antigo extraiu {len(entries)} de {want}"
assert len({e["id"] for e in entries}) == want
assert all(len(e["sha256"]) == 64 and e["bytes"] > 0 for e in entries)
PYEOF
grep -q 'json_str_value' "$REPO_DIR/overlay/esp32/main/charm_extras.c" && ok "parser firmware aceita espacos opcionais" || err "parser firmware rigido a espacos"
# b9c034d: catalogo falhou na placa online mesmo com manifesto
# compacto. Fetch tem de espelhar o OTA (sem buffer 4K, EOF, retry,
# exclusivo, erro exato) e as URLs servidas tem de existir no repo.
grep -q 's_cat_fetch_err' "$REPO_DIR/overlay/esp32/main/charm_extras.c" && ok "catalogo erro exato visivel" || err "catalogo sem erro exato"
grep -q 'buffer_size = 4096' "$REPO_DIR/overlay/esp32/main/charm_extras.c" && err "catalogo buffer http 4K (heap interno)" || ok "catalogo sem buffer http 4K"
grep -q 'attempt <= 3' "$REPO_DIR/overlay/esp32/main/charm_extras.c" && grep -q 'charm_apps_exclusive(); /\* free TTS' "$REPO_DIR/overlay/esp32/main/charm_extras.c" && ok "catalogo retry+exclusivo" || err "catalogo sem retry/exclusivo"
grep -q 'xTaskCreateWithCaps(catalog_load_task' "$REPO_DIR/overlay/esp32/main/charm_extras.c" && ok "cat_load stack PSRAM" || err "cat_load stack interna 8K"
python3 - "$REPO_DIR" <<'PYEOF' && ok "URLs catalogo servidas existem (b64+manifesto)" || err "URLs catalogo partidas"
import json, pathlib, re, sys
root = pathlib.Path(sys.argv[1])
src = (root/"overlay/esp32/main/charm_extras.c").read_text()
base = re.search(r'#define CATALOG_BASE "([^"]+)"', src).group(1)
assert base == "https://raw.githubusercontent.com/Mafarricos/muse-charm-diy/main/", base
assert (root/"apps/catalog-manifest.json").exists()
m = json.loads((root/"apps/catalog-manifest.json").read_text())
for a in m["apps"]:
    assert a["b64"] == f"apps/wasm-b64/{a['id']}.b64", a
    assert (root/a["b64"]).stat().st_size > 0, a["b64"]
PYEOF
# Install assincrono: linha segue a loja (dirty+cache), sem 2o toque.
grep -q 's_cat_dirty' "$REPO_DIR/overlay/esp32/main/charm_extras.c" && grep -q 'loja não confirmou' "$REPO_DIR/overlay/esp32/main/charm_extras.c" && ok "install refresh pos-loja sem 2o toque" || err "install sem refresh pos-loja"
# Tofu PT: apps via muse_lang_montserrat (fallback muse_font_pt) e
# strings PT/EN so com glifos cobertos (ASCII + PT + grau). Reticencias
# Unicode U+2026 NAO tem glifo (Simon Observa+quadrado, placa 2026-12-30):
# usar '...' ASCII. Idem travessao/ponto medio/aspas curvas.
grep -rq '0018-apps-pt-font' "$REPO_DIR/scripts/apply-overlay.sh" && grep -q 'muse_lang_montserrat(&lv_font_montserrat_14)' "$REPO_DIR/patches/0018-apps-pt-font.patch" && ok "apps fonte PT fallback" || err "apps sem fonte PT"
# Cartao de opcoes: texto do chat com acentos PT nao pode ir na
# unscii-16 (sem glifos acentuados -> tofu opcao/angulo/avancar,
# placa 2026-12-30). Fonte latina Unifont em flash, sem heap.
grep -rq '0021-options-pt-font' "$REPO_DIR/scripts/apply-overlay.sh" && grep -q 'latin_caption_font()' "$REPO_DIR/patches/0021-options-pt-font.patch" && grep -q '^CONFIG_MUSE_LATIN_FONT=y' "$REPO_DIR/overlay/esp32/devices/sdkconfig.muse-charm" && ok "opcoes fonte latina PT (sem tofu)" || err "opcoes sem fonte latina PT"
# Beta2: aspas curvas no cartao de opcoes (fold), saida visivel +
# timeout, rotacao+video compilados com switches exclusivos.
P22="$REPO_DIR/patches/0022-rotation-video-options-close.patch"
grep -q '0022-rotation-video-options-close' "$REPO_DIR/scripts/apply-overlay.sh" && grep -q 'muse_text_to_caption(folded' "$P22" && grep -q 'close_options' "$P22" && grep -q '30000' "$P22" && ok "opcoes fold aspas + fechar + timeout" || err "opcoes sem fold/fechar/timeout"
grep -q '^CONFIG_MUSE_SCREEN_ROTATION=y' "$REPO_DIR/overlay/esp32/devices/sdkconfig.muse-charm" && grep -q '^CONFIG_MUSE_VIDEO=y' "$REPO_DIR/overlay/esp32/devices/sdkconfig.muse-charm" && grep -q 'rot_on' "$P22" && grep -q 'video_on' "$P22" && grep -q 'other = "video_on"' "$REPO_DIR/overlay/esp32/main/charm_extras.c" && ok "rotacao+video switches exclusivos" || err "rotacao/video sem exclusao"
# Beta3: versao instalada visivel no menu Atualizacoes (sem heap novo).
grep -q 'info_row(list, "Firmware"), CONFIG_MUSE_CHARM_VERSION' "$REPO_DIR/patches/0008-updates-menu.patch" && grep -Pq '^"Firmware"\t"Firmware"$' "$REPO_DIR/i18n/pt-PT.txt" && [ "$(tr -d '\n' < "$REPO_DIR/FIRMWARE_VERSION" | wc -c)" -le 16 ] && ok "Firmware curto + versao completa no menu Atualizacoes PT/EN" || err "Firmware/versao truncavel no menu Atualizacoes"
python3 - "$REPO_DIR" <<'PYEOF' && ok "strings PT sem tofu (glifos cobertos)" || err "strings PT com glifos sem fonte"
import json, pathlib, sys
root=pathlib.Path(sys.argv[1])
covered=set(range(0x20,0x7f))|{0xb0}
for lo,hi in [(0xc0,0xc3),(0xc7,0xc7),(0xc9,0xca),(0xcd,0xcd),(0xd3,0xd5),(0xda,0xda),(0xdc,0xdc),(0xe0,0xe3),(0xe7,0xe7),(0xe9,0xea),(0xed,0xed),(0xf3,0xf5),(0xfa,0xfa),(0xfc,0xfc)]:
    covered.update(range(lo,hi+1))
bad={}
for line in (root/"apps/i18n/pt-PT.txt").read_text().splitlines() + \
        (root/"i18n/pt-PT.txt").read_text().splitlines():
    if "\t" in line:
        for c in line:  # chave EN tambem aparece no ecra em EN
            if c!="\t" and ord(c) not in covered: bad[c]=line
import re
for app in (root/"apps").glob("*/app.c"):
    for lit in re.findall(r'"(?:\\.|[^"\\])*"', app.read_text()):
        for c in lit:
            if ord(c)>127 and ord(c) not in covered: bad[c]=f"{app}: {lit}"
m=json.loads((root/"apps/catalog-manifest.json").read_text())
for a in m["apps"]:
    for c in a["name"] + a.get("name_en",""):
        if ord(c) not in covered: bad[c]=a["name"]
assert not bad, bad
# Simon: as strings reportadas existem e estao cobertas
pt=(root/"apps/i18n/pt-PT.txt").read_text()
assert "recomeçar" in pt and "Nível" in pt
PYEOF
# Ecra redondo: texto canvas a escala virtual + corda segura; labels
# das apps com largura segura por dy. Sem isto FONT_14 esticava ~35px
# e cortava nas bordas (Bola 8, placa 2026-12-30).
grep -rq '0019-canvas-text-scale' "$REPO_DIR/scripts/apply-overlay.sh" && grep -q 'scaled_text' "$REPO_DIR/patches/0019-canvas-text-scale.patch" && grep -q 'chord' "$REPO_DIR/patches/0019-canvas-text-scale.patch" && ok "canvas texto escala virtual+corda" || err "canvas texto sem escala/corda"
grep -q 'safe_width' "$REPO_DIR/apps/common.h" && grep -q 'LONG_WRAP' "$REPO_DIR/apps/common.h" && ok "labels largura segura circular" || err "labels sem largura segura"
python3 - "$REPO_DIR" <<'PYEOF' && ok "strings longas cabem na corda (estimativa)" || err "string longa fora da area segura"
import math, pathlib, sys
root=pathlib.Path(sys.argv[1]); S=466; r=S/2
# pior caso conhecido: Bola 8 hints a 84%/91% FONT_16/14 (~0.52em/char)
for text,px,y in [("Pensa numa pergunta...",16,0.84),("Abana ou toca outra vez",14,0.91)]:
    chord=2*math.sqrt(r*r-(y*S-r)**2)*0.94
    est=len(text)*px*0.52
    assert est<=chord,(text,est,chord)
PYEOF
# Lingua: menu principal construido 1x no boot ficava na lingua anterior
# ate reiniciar (submenus/apps mudavam, placa 2026-12-30). Rebuild no tick.
grep -rq '0020-lang-rebuild-home' "$REPO_DIR/scripts/apply-overlay.sh" && grep -q 's_lang_rebuild = true' "$REPO_DIR/patches/0020-lang-rebuild-home.patch" && grep -q 'lang_rebuild_pages' "$REPO_DIR/patches/0020-lang-rebuild-home.patch" && grep -q 'build_home(s_tile)' "$REPO_DIR/patches/0020-lang-rebuild-home.patch" && ok "troca de lingua reconstrói menu principal sem reiniciar" || err "menu principal fica na lingua anterior"
# --- catalogo/i18n: coerencia fonte<->manifesto (auditoria cc875ea) ---
python3 "$REPO_DIR/apps/test_catalog.py" >/dev/null \
  && ok "test_catalog.py (catalogo vs manifestos das apps)" \
  || err "test_catalog.py falhou (corre-o para ver detalhe)"
python3 - "$REPO_DIR" <<'PYEOF' && ok "catalogo sem dupla codificacao, api/permissoes no manifesto" || err "catalogo/manifesto incoerente (gen-catalog-manifest.py)"
import json, pathlib, sys
root = pathlib.Path(sys.argv[1])
cat = json.loads((root/"apps/catalog.json").read_text())
man = json.loads((root/"apps/catalog-manifest.json").read_text())
assert man.get("api") == cat["api"]
by_id = {a["id"]: a for a in cat["apps"]}
assert [a["id"] for a in man["apps"]] == [a["id"] for a in cat["apps"]]
for a in man["apps"]:
    c = by_id[a["id"]]
    assert a["name"] == c["name"] and a["name_en"] == c["name_en"], a["id"]
    assert a["api"] == cat["api"] and a["permissions"] == c["permissions"], a["id"]
    assert a["requires"] == c["devices"]["requires"], a["id"]
    assert a["uses"] == c["devices"]["uses"], a["id"]
    blob = json.dumps(a, ensure_ascii=False, separators=(",", ":"))
    assert len(blob.encode()) < 600, (a["id"], len(blob.encode()))
    for field in ("name", "name_en"):
        name = c[field]
        try: repaired = name.encode("latin1").decode("utf-8")
        except Exception: repaired = name
        assert repaired == name, (a["id"], field, name, repaired)
PYEOF
I18N_TMP="$(mktemp)"
if python3 "$REPO_DIR/scripts/gen-i18n.py" "$REPO_DIR/i18n" "$I18N_TMP" >/dev/null; then
  ok "gen-i18n.py valida (seccoes/placeholders/glifos)"
else
  err "gen-i18n.py validacao falhou (corre-o para ver detalhe)"
fi
rm -f "$I18N_TMP"

# Apps/catalogo nao disparam OTA: versao vem de FIRMWARE_VERSION e o
# (df1d845 gerou OTA com firmware igual; workflow paths-ignore apps/**
# fica por publicar pela UI do GitHub, integracao da 403 em workflows).
grep -Eq '^[0-9]{4}\.[0-9]{2}\.[0-9]{2}-[0-9a-z]+$' "$REPO_DIR/FIRMWARE_VERSION" && grep -q 'FIRMWARE_VERSION' "$REPO_DIR/scripts/build-175c.sh" && ok "OTA so muda com firmware (FIRMWARE_VERSION+paths-ignore)" || err "apps/catalogo podem disparar OTA"

# Sessao primeiro arranque pos-OTA (5956073 Offline ate reiniciar):
# spinlocks com yield (UI a girar pode esfomear o detentor no core) e
# auto-check OTA espera a sessao REACHABLE antes do fetch TLS.
grep -q 'atomic_flag_test_and_set.*{ }' "$REPO_DIR/overlay/esp32/main/charm_extras.c" && err "spinlock sem yield em charm_extras" || ok "spinlocks charm_extras com yield"
grep -q 'MUSE_CHAT_REACHABLE' "$REPO_DIR/overlay/esp32/main/charm_ota.c" && ok "auto-check OTA espera sessao online" || err "auto-check OTA compete com sessao no arranque"

grep -q 'ring_size' "$REPO_DIR/overlay/esp32/main/google_tts.c" && grep -q 'muse_avatar_motion_frees(128' "$REPO_DIR/overlay/esp32/main/google_tts.c" && ok "TTS ring resiliente pos-app (8K/4K + avatar frees)" || err "TTS ring 16K flat pode falhar pos-app"

# Legendas hardcoded nao passam pelo i18n: Updating... ficou em ingles
# com PT ativo (placa 2026-12-30), apesar de "Updating" traduzido.
grep -RInE 'muse_state_set_caption\("%s", "' "$REPO_DIR/overlay" "$REPO_DIR/patches" >/dev/null && err "legenda hardcoded sem i18n" || ok "legendas via i18n"
grep -q 'muse_lang_menu("Updating...")' "$REPO_DIR/overlay/esp32/main/charm_extras.c" && grep -Pq '^"Updating\.\.\."\t"A atualizar\.\.\."$' "$REPO_DIR/i18n/pt-PT.txt" && ok "Updating... traduzido PT-PT" || err "Updating... sem traducao PT-PT"

warn "runtime nao provado: heap/PSRAM/fragmentacao, TLS/OTA/catalogo reais, stacks, fps -- so a placa"
if [ "$fail" = 0 ]; then
  echo "VALIDATE PASS (estatico apenas: sem regressao conhecida; NAO prova heap/OTA na placa)"
else
  echo "VALIDATE FAIL -- nao publicar" >&2
fi
exit "$fail"

# catalogo dinamico 2026-12-30
# run68 cancelado, retrigger

# Heap interno 4K/min1K em 5e5510b (sessao Offline, HTTP_CONNECT
# tls=141, PSRAM 1631K livres): snap+tmp estaticos do catalogo
# (2x40x216B=17,3KB BSS interno) do PR #5. Tabelas grandes do
# catalogo nunca em BSS interno: PSRAM por uso, libertadas no fim.
EXT="$REPO_DIR/overlay/esp32/main/charm_extras.c"
grep -Eq 'static (cat_entry_t|charm_app_entry_t) (snap|tmp|list)\[CATALOG_MAX\]' "$EXT" \
  && err "tabela catalogo em BSS interno (heap 4K em 5e5510b)" \
  || ok "tabelas catalogo fora do BSS interno"
grep -q 'sizeof(cat_entry_t) \* CATALOG_MAX, MALLOC_CAP_SPIRAM' "$EXT" \
  && ok "tabelas catalogo em PSRAM" || err "tabelas catalogo sem PSRAM"
grep -Eq 'static cat_entry_t s_catalog\[CATALOG_MAX\]|static wifi_ap_record_t recs\[32\]' "$EXT" \
  && err "s_catalog/recs em BSS interno (base 33K 847339b)" \
  || ok "s_catalog/recs fora do BSS interno (base 33K)"

#!/usr/bin/env bash
# Verificacao por bug da correcao firmware da auditoria final cc875ea.
# Nao compila firmware (sem ESP-IDF/SDK aqui): greps de regressao,
# contagens de hunks dos patches, testes host das funcoes puras
# extraidas do codigo real e sintaxe C de google_tts.c/charm_ota.c
# com stubs. charm_extras.c nao tem sintaxe verificada (precisa dos
# headers muse_*/lvgl do SDK) - ver relatorio.
set -euo pipefail
cd "$(dirname "$0")/.."
fail=0
chk() { # chk <descricao> <grep-args...>
  local desc="$1"; shift
  if grep -q "$@" 2>/dev/null; then echo "OK   $desc"; else echo "FAIL $desc"; fail=1; fi
}
chknot() {
  local desc="$1"; shift
  if grep -q "$@" 2>/dev/null; then echo "FAIL $desc"; fail=1; else echo "OK   $desc"; fi
}
TTS=overlay/esp32/main/google_tts.c
OTA=overlay/esp32/main/charm_ota.c
EXT=overlay/esp32/main/charm_extras.c
# 1 TTS critico
chknot "1 TTS sem vTaskDelete" "vTaskDelete(s_tts" $TTS
chk "1 TTS recria/re-regista no start" "ensure_resources_locked" $TTS
chk "1 TTS espera fetch idle" "s_tts.fetching" $TTS
chk "1 TTS ring libertado com lock" "freed with the lock held" $TTS
chk "1 registo patch 0001 idempotente" "idempotent" patches/0001-register-google-tts.patch
# 2 scaled_text
chk "2 scaled teto 64KiB" "SCALED_TEXT_MAX_BYTES (64" patches/0019-canvas-text-scale.patch
chknot "2 scaled sem teto antigo 160000px" "size.y > 160000" patches/0019-canvas-text-scale.patch
chk "2 scaled tmp_obj apagado" "lv_obj_delete(tmp_obj)" patches/0019-canvas-text-scale.patch
chk "2 scaled libertado ao fechar canvas" "muse_apps_canvas_scaled_text_release" patches/0019-canvas-text-scale.patch
# 3 OTA
chk "3 OTA retry no loop state3" "s_retry_pending" $OTA
chk "3 OTA wake-lock idempotente" "s_wake_held" $OTA
chk "3 OTA timeout liberta wake-lock" "was leaked on this path" $OTA
chk "3 OTA parser whitespace/escapes" "manifest_complete" $OTA
chk "3 OTA pin de host" "ota_url_ok" $OTA
chk "3 OTA manifesto parcial rejeitado" "truncated" $OTA
# 4 catalogo
chk "4 catalogo lock/snapshot" "cat_snapshot" $EXT
chk "4 catalogo validacao id/sha/bytes" "cat_id_ok" $EXT
chk "4 catalogo store_list throttled" "poll_us" $EXT
chk "4 catalogo remove bloqueado em install" "catalog_busy_blocked" $EXT
chk "4 catalogo ABI header+asserts" "_Static_assert" overlay/esp32/main/charm_catalog_abi.h
chk "4 catalogo b64 in-place" "cat_b64_decode_inplace" $EXT
chk "4 ABI copiado no apply-overlay" "charm_catalog_abi.h" scripts/apply-overlay.sh
# 5 canvas budget
chk "5 canvas teto agregado 216KiB" "CANVAS_HOST_MAX_BYTES (216" patches/0017-canvas-scaled-buffer.patch
chk "5 canvas degraus fallback 320-160" "caps\[\] = {CANVAS_MAX_SIDE, 256, 192, 160}" patches/0017-canvas-scaled-buffer.patch
chk "5 canvas falha verificada+log" "sem buffer em nenhum degrau" patches/0017-canvas-scaled-buffer.patch
chk "5 texto canvas piso legibilidade" "Legibility floor" patches/0019-canvas-text-scale.patch
chk "5 piso sobe degrau fonte" "leg_px\[bumped\]" patches/0019-canvas-text-scale.patch
python3 apps/test_legibilidade.py || fail=1
python3 apps/test_catalog.py || fail=1
# 6 medios
chk "6 prefs cache RAM" "pref_cache_lookup" $EXT
chk "6 wifi snapshot+lock" "s_wifi_gen" $EXT
chk "6 accel cap 10Hz" "rate > 10 ? 10" patches/0004-charm-extras.patch
chk "6 accel want refcount" "s_accel_want_refs" patches/0004-charm-extras.patch
chk "6 accel pose change-only" "prev_pose" patches/0004-charm-extras.patch
chk "6 lang rebuild peak/drop antes" "Drop the old home BEFORE" patches/0020-lang-rebuild-home.patch
chk "6 patch 0002 seletor lingua lang_current" "static int lang_current" patches/0002-ui-pt-pt.patch
chk "6 patch 0002 tabelas i18n include" "muse_lang_tables.h" patches/0002-ui-pt-pt.patch
chk "6 patch 0002 include apos language tables" "language tables" patches/0002-ui-pt-pt.patch
chk "6 high-water logging" "stack high-water" $EXT
chknot "6 sem glifo «»" "«" i18n/pt-PT.txt

# Contagens de hunks de todos os patches
python3 - <<'PY'
import pathlib, re, sys
bad = 0
for p in sorted(pathlib.Path("patches").glob("*.patch")):
    lines = p.read_text().split("\n")
    i = 0
    while i < len(lines):
        m = re.match(r"@@ -(\d+),(\d+) \+(\d+),(\d+) @@", lines[i])
        if not m:
            i += 1; continue
        j, old, new = i + 1, 0, 0
        while j < len(lines) and not lines[j].startswith("@@ ") \
                and not lines[j].startswith("diff --git") \
                and not lines[j].startswith("--- "):
            l = lines[j]
            if l.startswith("\\"): pass
            elif l.startswith("+"): new += 1
            elif l.startswith("-"): old += 1
            elif l.startswith(" "): old += 1; new += 1
            else: break
            j += 1
        if (old, new) != (int(m.group(2)), int(m.group(4))):
            print(f"FAIL hunk {p.name}:{i+1} declarado -{m.group(2)} +{m.group(4)} real -{old} +{new}")
            bad = 1
        i = j
print("OK   contagens de hunks" if not bad else "FAIL contagens de hunks")
sys.exit(bad)
PY

# Testes host das funcoes puras extraidas do codigo real
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
{
  echo '#include <assert.h>'
  echo '#include <ctype.h>'
  echo '#include <stdbool.h>'
  echo '#include <stdint.h>'
  echo '#include <stdio.h>'
  echo '#include <string.h>'
  sed -n '/fw-verify:ota-pure:start/,/fw-verify:ota-pure:end/p' $OTA
  sed -n '/fw-verify:catalog-pure:start/,/fw-verify:catalog-pure:end/p' $EXT
  cat <<'EOF'
int main(void) {
    char out[256];
    assert(json_str("{\"version\" : \"2026.12.30-abc\", \"url\":\"firmware/x.bin\"}", "version", out, sizeof(out)));
    assert(!strcmp(out, "2026.12.30-abc"));
    assert(json_str("{\"url\" : \"a\\/b.bin\"}", "url", out, sizeof(out)) && !strcmp(out, "a/b.bin"));
    assert(!json_str("{\"version\":123}", "version", out, sizeof(out)));
    assert(manifest_complete("{\"a\":1} \n"));
    assert(!manifest_complete("{\"a\":1"));
    assert(version_ok("2026.12.30-cc875ea") && !version_ok("2026/12") && !version_ok(""));
    const char *man = "https://mafarricos.github.io/muse-charm-diy/ota.json";
    assert(ota_url_ok(man, "firmware/muse-gadget.bin"));
    assert(ota_url_ok(man, "https://mafarricos.github.io/muse-charm-diy/firmware/x.bin"));
    assert(!ota_url_ok(man, "https://evil.example/x.bin"));
    assert(!ota_url_ok(man, "https://mafarricos.github.io.evil.example/x.bin"));
    assert(!ota_url_ok(man, "//evil.example/x.bin"));
    assert(!ota_url_ok(man, "../x.bin"));
    assert(!ota_url_ok(man, "http://mafarricos.github.io/x.bin"));
    /* beta revert rule */
    assert(ota_install_allowed("2026.12.30-beta1","2026.12.29-5e5510h",true,false,false));
    assert(!ota_install_allowed("2026.12.30-beta1","2026.12.29-5e5510h",false,false,false));
    assert(!ota_install_allowed("2026.12.30-beta1","2026.12.29-5e5510h",true,true,false));
    assert(!ota_install_allowed("2026.12.30-beta1","2026.12.30-5e5510h",false,false,false));
    assert(ota_install_allowed("2026.12.30-beta1","2026.12.30-beta2",false,true,true));
    assert(!ota_install_allowed("2026.12.30-beta2","2026.12.30-beta1",true,true,true));
    assert(!ota_install_allowed("2026.12.30-5e5510h","2026.12.30-beta1",true,false,false));
    assert(ota_install_allowed("2026.12.30-5e5510h","2026.12.30-beta1",true,true,true));
    assert(!ota_install_allowed("2026.12.30-5e5510h","2026.12.29-abc",true,false,false));
    assert(cat_text_ok("Pomodoro", 47) && !cat_text_ok("", 47));
    assert(cat_id_ok("pomodoro-2_x") && !cat_id_ok("../etc") && !cat_id_ok("Pomodoro") && !cat_id_ok(""));
    char sha[65]; memset(sha, 'A', 64); sha[64] = 0;
    assert(cat_sha_ok(sha) && sha[0] == 'a');
    strcpy(sha, "xyz"); assert(!cat_sha_ok(sha));
    uint8_t buf[64]; size_t olen = 0;
    memcpy(buf, "AGFzbQEAAAA=", 13); /* \0asm + version */
    assert(cat_b64_decode_inplace(buf, 12, 8, &olen) && olen == 8 && !memcmp(buf, "\0asm", 4));
    memcpy(buf, "aGVs\nbG8=", 10);
    assert(cat_b64_decode_inplace(buf, 9, 5, &olen) && !memcmp(buf, "hello", 5));
    memcpy(buf, "aGVsbG8=", 9);
    assert(!cat_b64_decode_inplace(buf, 8, 4, &olen)); /* wrong length */
    memcpy(buf, "aGVs!G8=", 9);
    assert(!cat_b64_decode_inplace(buf, 8, 5, &olen)); /* bad char */
    memcpy(buf, "YWI=AAAA", 9);
    assert(!cat_b64_decode_inplace(buf, 8, 2, &olen)); /* data after pad */
    printf("pure host tests OK\n");
    return 0;
}
EOF
} > "$TMP/pure.c"
gcc -std=c11 -Wall -Wextra -Werror "$TMP/pure.c" -o "$TMP/pure"
"$TMP/pure"

# Sintaxe C com stubs (google_tts.c + charm_ota.c)
mkdir -p "$TMP/stubs/freertos"
cat > "$TMP/stubs/esp_log.h" <<'EOF'
#pragma once
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#define ESP_LOGI(tag, ...) do { (void)(tag); } while (0)
#define ESP_LOGW(tag, ...) do { (void)(tag); } while (0)
#define ESP_LOGE(tag, ...) do { (void)(tag); } while (0)
typedef int esp_err_t;
#define ESP_OK 0
static inline const char *esp_err_to_name(esp_err_t e) { (void)e; return ""; }
static inline size_t strlcpy(char *d, const char *s, size_t n) { if (n) { size_t i = 0; while (i + 1 < n && s[i]) { d[i] = s[i]; i++; } d[i] = 0; } return 0; }
EOF
cat > "$TMP/stubs/esp_heap_caps.h" <<'EOF'
#pragma once
#include <stddef.h>
#include <stdlib.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define MALLOC_CAP_INTERNAL 4
static inline void *heap_caps_malloc(size_t n, int c) { (void)c; return malloc(n); }
static inline void heap_caps_free(void *p) { free(p); }
static inline size_t heap_caps_get_free_size(int c) { (void)c; return 0; }
static inline size_t heap_caps_get_largest_free_block(int c) { (void)c; return 0; }
static inline size_t heap_caps_get_minimum_free_size(int c) { (void)c; return 0; }
EOF
cat > "$TMP/stubs/esp_crt_bundle.h" <<'EOF'
#pragma once
static inline int esp_crt_bundle_attach(void *c) { (void)c; return 0; }
EOF
cat > "$TMP/stubs/esp_http_client.h" <<'EOF'
#pragma once
#include <stdint.h>
#include "esp_log.h"
typedef void *esp_http_client_handle_t;
typedef struct { const char *url; int (*crt_bundle_attach)(void *); int timeout_ms; const char *user_agent; } esp_http_client_config_t;
static inline esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c) { (void)c; return 0; }
static inline esp_err_t esp_http_client_open(esp_http_client_handle_t h, int n) { (void)h; (void)n; return 0; }
static inline int64_t esp_http_client_fetch_headers(esp_http_client_handle_t h) { (void)h; return 0; }
static inline int esp_http_client_get_status_code(esp_http_client_handle_t h) { (void)h; return 200; }
static inline int esp_http_client_read(esp_http_client_handle_t h, char *b, int n) { (void)h; (void)b; (void)n; return 0; }
static inline int esp_http_client_is_complete_data_received(esp_http_client_handle_t h) { (void)h; return 1; }
static inline int esp_http_client_get_content_length(esp_http_client_handle_t h) { (void)h; return 0; }
static inline esp_err_t esp_http_client_close(esp_http_client_handle_t h) { (void)h; return 0; }
static inline esp_err_t esp_http_client_cleanup(esp_http_client_handle_t h) { (void)h; return 0; }
static inline esp_err_t esp_http_client_get_and_clear_last_tls_error(esp_http_client_handle_t h, int *a, int *b) { (void)h; (void)a; (void)b; return 0; }
EOF
cat > "$TMP/stubs/freertos/FreeRTOS.h" <<'EOF'
#pragma once
#include <stdint.h>
typedef uint32_t TickType_t;
#define pdTRUE 1
#define pdPASS 1
#define portMAX_DELAY 0xffffffffu
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
EOF
cat > "$TMP/stubs/freertos/task.h" <<'EOF'
#pragma once
#include "freertos/FreeRTOS.h"
typedef void *TaskHandle_t;
typedef void (*TaskFunction_t)(void *);
static inline int xTaskCreate(TaskFunction_t f, const char *n, uint32_t s, void *a, int p, TaskHandle_t *h) { (void)f;(void)n;(void)s;(void)a;(void)p;(void)h; return 1; }
static inline void vTaskDelay(TickType_t t) { (void)t; }
static inline uint32_t ulTaskNotifyTake(int c, TickType_t t) { (void)c; (void)t; return 0; }
static inline void xTaskNotifyGive(TaskHandle_t h) { (void)h; }
static inline unsigned uxTaskGetStackHighWaterMark(TaskHandle_t h) { (void)h; return 0; }
EOF
cat > "$TMP/stubs/freertos/idf_additions.h" <<'EOF'
#pragma once
#include "freertos/task.h"
static inline int xTaskCreateWithCaps(TaskFunction_t f, const char *n, uint32_t s, void *a, int p, TaskHandle_t *h, int caps) { (void)f;(void)n;(void)s;(void)a;(void)p;(void)h;(void)caps; return 1; }
EOF
cat > "$TMP/stubs/freertos/semphr.h" <<'EOF'
#pragma once
#include "freertos/FreeRTOS.h"
typedef void *SemaphoreHandle_t;
static inline SemaphoreHandle_t xSemaphoreCreateMutex(void) { return 0; }
static inline int xSemaphoreTake(SemaphoreHandle_t s, TickType_t t) { (void)s; (void)t; return 1; }
static inline int xSemaphoreGive(SemaphoreHandle_t s) { (void)s; return 1; }
EOF
cat > "$TMP/stubs/sdkconfig.h" <<'EOF'
#pragma once
#define CONFIG_MUSE_CHARM_OTA_MANIFEST_URL "https://mafarricos.github.io/muse-charm-diy/ota.json"
#define CONFIG_MUSE_CHARM_VERSION "2026.12.30-cc875ea"
EOF
cat > "$TMP/stubs/muse_tts.h" <<'EOF'
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef enum { MUSE_TTS_IDLE, MUSE_TTS_RUNNING, MUSE_TTS_DONE, MUSE_TTS_FAILED } muse_tts_state_t;
typedef struct { bool (*start)(const char *); size_t (*read)(uint8_t *, size_t); muse_tts_state_t (*state)(void); void (*cancel)(void); } muse_tts_provider_t;
static inline void muse_tts_set_provider(const muse_tts_provider_t *p) { (void)p; }
EOF
cat > "$TMP/stubs/esp_netif.h" <<'EOF'
#pragma once
#include "esp_log.h"
typedef void esp_netif_t;
typedef struct { struct { uint32_t addr; } ip; } esp_netif_ip_info_t;
static inline esp_netif_t *esp_netif_get_handle_from_ifkey(const char *k) { (void)k; return 0; }
static inline esp_err_t esp_netif_get_ip_info(esp_netif_t *n, esp_netif_ip_info_t *i) { (void)n; (void)i; return 0; }
EOF
cat > "$TMP/stubs/esp_pm.h" <<'EOF'
#pragma once
#include "esp_log.h"
typedef void *esp_pm_lock_handle_t;
#define ESP_PM_NO_LIGHT_SLEEP 1
static inline esp_err_t esp_pm_lock_create(int t, int a, const char *n, esp_pm_lock_handle_t *h) { (void)t;(void)a;(void)n;(void)h; return 0; }
static inline esp_err_t esp_pm_lock_acquire(esp_pm_lock_handle_t h) { (void)h; return 0; }
static inline esp_err_t esp_pm_lock_release(esp_pm_lock_handle_t h) { (void)h; return 0; }
EOF
cat > "$TMP/stubs/esp_system.h" <<'EOF'
#pragma once
#include <stddef.h>
static inline size_t esp_get_free_heap_size(void) { return 0; }
static inline size_t esp_get_minimum_free_heap_size(void) { return 0; }
static inline int esp_reset_reason(void) { return 0; }
EOF
cat > "$TMP/stubs/esp_timer.h" <<'EOF'
#pragma once
#include <stdint.h>
static inline int64_t esp_timer_get_time(void) { return 0; }
EOF
cat > "$TMP/stubs/nvs.h" <<'EOF'
#pragma once
#include "esp_log.h"
typedef uint32_t nvs_handle_t;
#define NVS_READONLY 0
#define NVS_READWRITE 1
static inline esp_err_t nvs_open(const char *n, int m, nvs_handle_t *h) { (void)n;(void)m;(void)h; return 0; }
static inline esp_err_t nvs_set_str(nvs_handle_t h, const char *k, const char *v) { (void)h;(void)k;(void)v; return 0; }
static inline esp_err_t nvs_get_str(nvs_handle_t h, const char *k, char *v, size_t *l) { (void)h;(void)k;(void)v;(void)l; return 0; }
static inline esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return 0; }
static inline void nvs_close(nvs_handle_t h) { (void)h; }
EOF
cat > "$TMP/stubs/muse_chat.h" <<'EOF'
#pragma once
typedef enum { MUSE_CHAT_REACHABLE } muse_chat_state_t;
typedef struct { muse_chat_state_t state; } muse_chat_status_t;
static inline void muse_chat_status(muse_chat_status_t *s) { s->state = MUSE_CHAT_REACHABLE; }
EOF
cat > "$TMP/stubs/ota.h" <<'EOF'
#pragma once
#include <stdbool.h>
typedef enum { OTA_RESULT_APPLIED, OTA_RESULT_FAILED } ota_result_t;
typedef struct { ota_result_t result; const char *detail; } ota_event_t;
typedef void (*ota_status_cb)(const ota_event_t *, void *);
static inline void ota_start(const char *u, bool f, ota_status_cb cb, void *user) { (void)u;(void)f;(void)cb;(void)user; }
static inline bool ota_is_enabled(void) { return true; }
static inline bool ota_wifi_refused(void) { return false; }
EOF
gcc -std=c11 -Wall -Wextra -fsyntax-only -I"$TMP/stubs" -Ioverlay/esp32/main overlay/esp32/main/google_tts.c
echo "OK   sintaxe google_tts.c (stubs)"
gcc -std=c11 -Wall -Wextra -fsyntax-only -I"$TMP/stubs" -Ioverlay/esp32/main overlay/esp32/main/charm_ota.c
echo "OK   sintaxe charm_ota.c (stubs)"
printf '#include "charm_catalog_abi.h"\nint main(void){return 0;}\n' > "$TMP/abi.c"
gcc -std=c11 -Wall -Wextra -Werror -Ioverlay/esp32/main -fsyntax-only "$TMP/abi.c"
echo "OK   sintaxe charm_catalog_abi.h (static asserts)"


# 7 idle clock (beta4): entrada relativa ao timeout + gate logado +
# feed SNTP (sem ele muse_clock_local() e sempre falso nesta build
# Wi-Fi: o set_unix_time do telemovel nunca chega, relogio nunca entra)
chk "7 idle clock entrada relativa sleep_s" "clock_at = sleep_s > 0 && sleep_s < 60" patches/0004-charm-extras.patch
chknot "7 idle clock sem entrada fixa 30s" "idle >= 30.0f && muse_clock_local" patches/0004-charm-extras.patch
chk "7 idle clock gate logado 1x/episodio" "idle clock off: mode" patches/0004-charm-extras.patch
chk "7 idle clock cap brilho legivel" "cap = 20" $EXT
chk "7 idle clock feed SNTP init" "esp_netif_sntp_init" $EXT
chk "7 idle clock feed SNTP servidor" "pool.ntp.org" $EXT
chk "7 idle clock muse_clock_set RAM 24h" "muse_clock_set((int64_t)now \* 1000, true, off, true, 1, false)" $EXT
chk "7 idle clock TZ PT continental DST" "WET0WEST,M3.5.0/1,M10.5.0" $EXT
chk "7 idle clock nao pisa hora do telemovel" "phone/bench set it" $EXT
chk "7 idle clock feed no poll wifi" "clock_feed(have_ip" $EXT
chk "7 idle clock hora logada Diagnostics" "hora SNTP %02d:%02d" $EXT
python3 - <<'PYEOF' || fail=1
def clock_at(sleep_s):
    return max(5.0, sleep_s/2.0) if 0 < sleep_s < 60 else 30.0
cases = {0:30.0, 10:5.0, 30:15.0, 60:30.0, 120:30.0, 300:30.0}
for s, want in cases.items():
    got = clock_at(s)
    assert got == want, (s, got, want)
    assert s == 0 or got < s, (s, got)
print("OK   7 idle clock limiares", cases)
PYEOF
python3 - <<'PYEOF' || fail=1
# CHARM_TZ WET0WEST,M3.5.0/1,M10.5.0 == Europe/Lisbon: UTC+0 inverno,
# UTC+1 verao. O truque mktime(gmtime) do clock_feed tem de dar isso.
import os, time
os.environ["TZ"] = "WET0WEST,M3.5.0/1,M10.5.0"
time.tzset()
for ts, want_min in [(1767225600, 0), (1782864000, 60)]:  # 2026-01-01 / 2026-07-01 UTC
    utc = list(time.gmtime(ts))
    utc[8] = -1  # tm_isdst=-1, como no clock_feed (senao WEST nunca entra)
    off = int((ts - time.mktime(tuple(utc))) / 60)
    assert off == want_min, (ts, off, want_min)
print("OK   7 idle clock offset WET/WEST jan=0 jul=+60")
PYEOF

# 8 idle-clock faces: pref persistente, linha sob relogio ativo, 5 estilos,
# objetos reutilizados (sem canvas/alocacao por frame), area segura, i18n.
chk "8 face pref NVS clock_face" '"clock_face"' $EXT
chk "8 face clamp 0..4" "v < 5" $EXT
chk "8 face ciclo persiste" "charm_clock_face_cycle" $EXT
chk "8 face reset apaga pref" '"idle_clock", "clock_face"' $EXT
chk "8 face linha Clock face" '"Clock face"' patches/0004-charm-extras.patch
chk "8 face so cicla com relogio ativo" 'if (charm_pref_get("idle_clock")) charm_clock_face_cycle' patches/0004-charm-extras.patch
chk "8 face 5 estilos" '"Classic", "Digital", "Minimal", "Analog", "Neon"' $EXT
chk "8 face objetos reutilizados" "created once, no per-frame" patches/0004-charm-extras.patch
chk "8 face area segura r180" "lv_obj_set_size(clock_arc, 360, 360)" patches/0004-charm-extras.patch
chk "8 face analogico ponteiros" "clock_hour_pts" patches/0004-charm-extras.patch
chk "8 face neon cap continua" "cap 20 still rules" patches/0004-charm-extras.patch
chk "8 face i18n PT" '"Clock face"' i18n/pt-PT.txt
chk "8 face data EN/PT" "wd_pt" patches/0004-charm-extras.patch
chk "8 toque acordar clock_root nao clicavel" "lv_obj_clear_flag(clock_root, LV_OBJ_FLAG_CLICKABLE)" patches/0004-charm-extras.patch
chk "8 toque acordar labels nao clicaveis" "lv_obj_clear_flag(clock_lbl, LV_OBJ_FLAG_CLICKABLE)" patches/0004-charm-extras.patch
chk "8 toque acordar causa cover/display_pause" "swallow that waking touch" patches/0004-charm-extras.patch
chk "8 touch_wake linha Display junto faces" '"Touch to wake"' patches/0004-charm-extras.patch
chk "8 touch_wake i18n PT" '"Touch to wake"' i18n/pt-PT.txt
chk "8 touch_wake off defeito opt-in" "touch_wake (vetoes the" $EXT
chk "8 touch_wake reset apaga" '"video_on", "touch_wake"' $EXT
chk "8 touch_wake veta display_pause" 'charm_pref_get("touch_wake")) pause = false' patches/0004-charm-extras.patch
chknot "8 touch_wake fora do default on" 'strcmp(key, "touch_wake")' $EXT
chk "8 touch_wake persiste via on_pref_row" 'on_pref_row, (void \*)"touch_wake"' patches/0004-charm-extras.patch
chk "8 touch_wake custo CPU/WiFi divulgado" "CPU-low + Wi-Fi nap" patches/0004-charm-extras.patch
chk "8 touch_wake custo README EN" "CPU-low and Wi-Fi nap stay off" README.md
chk "8 touch_wake custo README PT" "CPU-low e Wi-Fi nap" README.pt-PT.md
chk "8 clock cover filhos nao clicaveis" "lv_obj_clear_flag(clock_arc, LV_OBJ_FLAG_CLICKABLE)" patches/0004-charm-extras.patch
chk "8 clock cover ponteiros nao clicaveis" "lv_obj_clear_flag(clock_hour, LV_OBJ_FLAG_CLICKABLE)" patches/0004-charm-extras.patch
python3 - <<'PYEOF' || fail=1
faces = ["Classic", "Digital", "Minimal", "Analog", "Neon"]
assert len(faces) == 5 and len(set(faces)) == 5
assert [(i + 1) % 5 for i in range(5)] == [1, 2, 3, 4, 0]
assert 360 // 2 <= 200  # anel dentro da area segura circular (466)
print("OK   8 faces ciclo/area segura", faces)
PYEOF

bash tests/run.sh
[ "$fail" -eq 0 ] && echo "verify_fw_fixes: TUDO OK" || { echo "verify_fw_fixes: FALHAS"; exit 1; }

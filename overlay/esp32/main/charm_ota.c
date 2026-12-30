#include "charm_ota.h"

#include <ctype.h>
#include <string.h>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_netif.h"
#include "esp_pm.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "nvs.h"
#include "muse_chat.h"
#include "ota.h"
#include "sdkconfig.h"

static const char *TAG = "charm_ota";
static TaskHandle_t s_task;
static volatile int s_state; /* see charm_ota_state() */
static volatile int64_t s_install_start_us;
static volatile bool s_manual; /* next check was asked for by hand */
static volatile int64_t s_check_start_us;
static char s_target[64]; /* version being installed, "" when none */
static const char *s_error = ""; /* short reason, see charm_ota_error() */
static esp_pm_lock_handle_t s_wake_lock;
static char s_full_url[384];
static int s_download_retries;
static volatile bool s_retry_pending;
static volatile bool s_install_timed_out; /* watchdog fired: late ota_done must not resurrect/retry */
static bool s_wake_held; /* wake_lock() is idempotent: acquire/release always balance */
static char s_diag[256] = "OTA: sem tentativa";
const char *charm_ota_diag(void) { return s_diag; }
static void diag_set(const char *stage, const char *detail) {
    snprintf(s_diag, sizeof(s_diag),
             "OTA %s\n%s\nheap %uK min %uK blk %uK",
             stage, detail ? detail : "",
             (unsigned)(esp_get_free_heap_size()/1024),
             (unsigned)(esp_get_minimum_free_heap_size()/1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)/1024));
    nvs_handle_t h;
    if (nvs_open("charm", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, "ota_diag", s_diag); nvs_commit(h); nvs_close(h);
    }
    ESP_LOGI(TAG, "diag: %s", s_diag);
    { extern void charm_log(const char *, ...);
      charm_log("OTA %s %s", stage, detail ? detail : ""); }
}
/* No light sleep while checking/installing: on battery the board
 * light-sleeps between polls and Wi-Fi/TLS downloads stall or die
 * mid-transfer, which showed up as repeated generic "Failed". */
static void wake_lock(bool on) {
    if (!s_wake_lock)
        esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "charm_ota", &s_wake_lock);
    if (!s_wake_lock) return;
    if (on && !s_wake_held) { esp_pm_lock_acquire(s_wake_lock); s_wake_held = true; }
    else if (!on && s_wake_held) { esp_pm_lock_release(s_wake_lock); s_wake_held = false; }
}

int charm_ota_install_secs(void)
{
    if (s_state != 3 || !s_install_start_us) return 0;
    return (int)((esp_timer_get_time() - s_install_start_us) / 1000000);
}
const char *charm_ota_target(void) { return s_target; }
int charm_ota_progress_pct(void)
{
    extern int ota_progress_pct(void); /* SDK, patch 0013 */
    return s_state == 3 ? ota_progress_pct() : 0;
}
const char *charm_ota_error(void) { return s_error; }

/* fw-verify:ota-pure:start */
/* Extract "key" : "value" from a flat JSON object, tolerating
 * whitespace around ':' and simple escapes in the value (the old
 * parser required exactly "\"key\":\"" and rejected a reformatted
 * manifest). Rejects control chars and \u escapes (version/URL never
 * need them). Returns false if absent/malformed/too long. */
static bool json_str(const char *json, const char *key, char *out, size_t cap) {
    char pat[32];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = json;
    while ((p = strstr(p, pat)) != NULL) {
        const char *q = p + strlen(pat);
        while (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r') q++;
        if (*q != ':') { p += strlen(pat); continue; }
        q++;
        while (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r') q++;
        if (*q != '"') { p += strlen(pat); continue; }
        q++;
        size_t o = 0;
        while (*q && *q != '"') {
            char c = *q++;
            if (c == '\\') {
                c = *q++;
                if (c == 'n') c = '\n';
                else if (c == 't') c = '\t';
                else if (c == 'r') c = '\r';
                else if (c != '"' && c != '\\' && c != '/') return false;
            }
            if ((unsigned char)c < 0x20 || o + 1 >= cap) return false;
            out[o++] = c;
        }
        if (*q != '"' || o == 0) return false;
        out[o] = '\0';
        return true;
    }
    return false;
}
/* A complete manifest ends with '}' (trailing whitespace aside); a
 * truncated/partial body must not be acted on even if version/url
 * happened to arrive before the cut. */
static bool manifest_complete(const char *json) {
    size_t n = strlen(json);
    while (n && isspace((unsigned char)json[n - 1])) n--;
    return n > 1 && json[n - 1] == '}';
}
static bool version_ok(const char *v) {
    if (!v[0]) return false;
    for (const char *p = v; *p; p++)
        if (!isalnum((unsigned char)*p) && *p != '.' && *p != '-' && *p != '_')
            return false;
    return true;
}
/* Pin the firmware URL to the manifest's own https host (GitHub Pages
 * for this project): a compromised/typosquatted manifest cannot point
 * the installer at another host, and relative URLs cannot escape with
 * "//host", a scheme, backslashes or ".." segments. Same-host absolute
 * and plain relative URLs (what Pages publishing emits) still work. */
static bool ota_url_ok(const char *manifest_url, const char *url) {
    if (!url[0]) return false;
    for (const char *p = url; *p; p++)
        if ((unsigned char)*p <= 0x20 || *p == '"' || *p == '\\' || *p == '@')
            return false;
    if (strstr(url, "..")) return false;
    if (strncmp(url, "https://", 8) == 0) {
        const char *mh = strstr(manifest_url, "://");
        if (!mh) return false;
        mh += 3;
        const char *me = strchr(mh, '/');
        size_t hlen = me ? (size_t)(me - mh) : strlen(mh);
        return strncmp(url + 8, mh, hlen) == 0 && url[8 + hlen] == '/';
    }
    if (strstr(url, "://") || url[0] == '/' || url[0] == ':') return false;
    return true;
}

/* Channel/revert rule (pure, host-tested): automatic checks never
 * downgrade and beta never reverts by itself. The only downgrade is
 * explicit: running a -betaN build, beta toggle OFF, manual check,
 * stable manifest. Beta builds are YYYY.MM.DD-betaN (N monotonic). */
static int ota_beta_num(const char *v) {
    const char *b = strstr(v, "-beta");
    if (!b) return -1;
    b += 5; if (!isdigit((unsigned char)*b)) return -1;
    int n = 0; while (isdigit((unsigned char)*b)) n = n * 10 + (*b++ - '0');
    return n;
}
static bool ota_install_allowed(const char *running, const char *published,
                                bool manual, bool beta_on, bool from_beta) {
    if (!strcmp(running, published)) return false;
    int rb = ota_beta_num(running), pb = ota_beta_num(published);
    int date = strncmp(published, running, 10);
    if (pb >= 0 && !(beta_on && from_beta)) return false; /* stable never installs beta */
    if (rb >= 0 && pb < 0) /* beta -> stable: explicit revert only */
        return manual && !beta_on && !from_beta;
    if (date < 0) return false; /* no other downgrade, ever */
    if (date == 0 && rb >= 0 && pb >= 0) return pb > rb;
    return true;
}
/* fw-verify:ota-pure:end */

static void ota_done(const ota_event_t *ev, void *user) {
    (void)user;
    if (s_install_timed_out) { /* watchdog already failed this install */
        s_install_timed_out = false;
        s_retry_pending = false;
        wake_lock(false);
        if (s_state == 3) s_state = 4;
        return;
    }
    ESP_LOGI(TAG, "OTA result %d: %s", ev->result,
             ev->detail ? ev->detail : "");
    { char d[160]; snprintf(d, sizeof(d), "alvo %s resultado %d\n%s",
        s_target, ev->result, ev->detail ? ev->detail : "");
      diag_set(ev->result == OTA_RESULT_APPLIED ? "aplicado" : "download falhou", d); }
    /* Terminal outcome: leave "installing" so the row can be used again
     * (on APPLIED the board reboots into the new image anyway). A failed
     * target is remembered in NVS so the boot/daily auto-check does not
     * silently reinstall the same failing image after every reboot;
     * a manual tap retries it. */
    if (ev->result != OTA_RESULT_APPLIED && s_target[0]) {
        nvs_handle_t h;
        if (nvs_open("charm", NVS_READWRITE, &h) == ESP_OK) {
            nvs_set_str(h, "ota_fail", s_target);
            nvs_commit(h);
            nvs_close(h);
        }
    }
    if (ev->result != OTA_RESULT_APPLIED && s_download_retries < 2 &&
        s_full_url[0]) {
        s_download_retries++;
        ESP_LOGW(TAG, "OTA download retry %d/2", s_download_retries);
        /* The SDK releases its one-update claim only after this
         * callback returns, so retrying here would be refused as
         * busy; hand it to our task instead. */
        s_retry_pending = true;
        if (s_task) xTaskNotifyGive(s_task);
        return;
    }
    if (ev->result != OTA_RESULT_APPLIED) s_error = "download";
    wake_lock(false);
    s_state = ev->result == OTA_RESULT_APPLIED ? 3 : 4;
}

bool charm_pref_get(const char *key);
static bool fetch_url(const char *url, char *buf, size_t cap) {
    esp_http_client_config_t config = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 12000, /* DNS+TCP+TLS at boot, beside the session
         * connecting, took >4 s and failed HTTP_CONNECT (2026-12-30) */
    };
    esp_http_client_handle_t http = esp_http_client_init(&config);
    if (!http) return false;
    bool ok = false;
    esp_err_t open_err = esp_http_client_open(http, 0);
    if (open_err != ESP_OK) {
        int tls_code = 0, tls_flags = 0;
        esp_http_client_get_and_clear_last_tls_error(http, &tls_code, &tls_flags);
        char d[160]; snprintf(d, sizeof(d), "%s tls=%d/%d heap %uK\n%s",
            esp_err_to_name(open_err), tls_code, tls_flags,
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)/1024), url);
        diag_set("manifesto ligacao", d);
    }
    if (open_err == ESP_OK) {
        esp_http_client_fetch_headers(http);
        int status = esp_http_client_get_status_code(http);
        if (status == 200) {
            int64_t clen = esp_http_client_get_content_length(http);
            int total = 0, n;
            while (total < (int)cap - 1 &&
                   (n = esp_http_client_read(http, buf + total,
                                             cap - 1 - total)) > 0)
                total += n;
            /* Partial manifest (cut connection or longer than the
             * buffer) is a failed fetch, never parsed half-way. */
            bool truncated = (clen > 0 && total < clen) ||
                             (total == (int)cap - 1 &&
                              !esp_http_client_is_complete_data_received(http));
            if (total > 0 && !truncated) { buf[total] = '\0'; ok = true; }
            else ESP_LOGW(TAG, "manifest truncated %d/%lld", total,
                          (long long)clen);
        } else {
            ESP_LOGW(TAG, "manifest %s -> HTTP %d", url, status);
            char d[160]; snprintf(d, sizeof(d), "HTTP %d\n%s", status, url);
            diag_set("manifesto HTTP", d);
        }
    }
    esp_http_client_close(http);
    esp_http_client_cleanup(http);
    return ok;
}

static bool fetch_manifest(char *buf, size_t cap, bool *from_beta) {
    *from_beta = false;
    /* Beta is opt-in and isolated: with the toggle off this is exactly
     * the stable manifest, as before beta existed. With it on, try
     * ota-beta.json beside the stable one; if no beta is published
     * (404) or the fetch fails, fall back to stable in the same check
     * so opting into beta can never break OTA outright. */
    if (charm_pref_get("beta")) {
        char url[192];
        strlcpy(url, CONFIG_MUSE_CHARM_OTA_MANIFEST_URL, sizeof(url));
        char *p = strstr(url, "ota.json");
        if (p && (size_t)(p - url) + strlen("ota-beta.json") < sizeof(url)) {
            strcpy(p, "ota-beta.json");
            ESP_LOGI(TAG, "channel beta: %s", url);
            if (fetch_url(url, buf, cap)) { *from_beta = true; return true; }
            /* Running beta + beta on: never fall back to stable, that
             * would revert by itself. Revert is manual, beta off. */
            if (ota_beta_num(CONFIG_MUSE_CHARM_VERSION) >= 0) return false;
            ESP_LOGW(TAG, "no beta manifest, falling back to stable");
        }
    }
    ESP_LOGI(TAG, "channel stable: %s", CONFIG_MUSE_CHARM_OTA_MANIFEST_URL);
    for (int i = 0; i < 3; i++) {
        if (fetch_url(CONFIG_MUSE_CHARM_OTA_MANIFEST_URL, buf, cap))
            return true;
        ESP_LOGW(TAG, "manifest retry %d/3", i + 1);
        vTaskDelay(pdMS_TO_TICKS(i == 0 ? 2000 : 5000)); /* backoff */
    }
    return false;
}

static void check_once(void) {
    wake_lock(true);
    ESP_LOGI(TAG, "heap free %u min %u largest %u",
             (unsigned)esp_get_free_heap_size(),
             (unsigned)esp_get_minimum_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    s_state = 1;
    s_check_start_us = esp_timer_get_time();
    char manifest[512];
    bool manual = s_manual, beta_on = charm_pref_get("beta"), from_beta = false;
    if (!fetch_manifest(manifest, sizeof(manifest), &from_beta)) {
        ESP_LOGW(TAG, "manifest fetch failed");
        s_error = "network"; s_manual = false; wake_lock(false); s_state = 4;
        return;
    }
    char version[64], url[256];
    if (!manifest_complete(manifest) ||
        !json_str(manifest, "version", version, sizeof(version)) ||
        !json_str(manifest, "url", url, sizeof(url)) ||
        !version_ok(version) ||
        !ota_url_ok(CONFIG_MUSE_CHARM_OTA_MANIFEST_URL, url)) {
        ESP_LOGW(TAG, "manifest parse failed");
        s_error = "network"; s_manual = false; wake_lock(false); s_state = 4;
        return;
    }
    ESP_LOGI(TAG, "running %s, published %s", CONFIG_MUSE_CHARM_VERSION,
             version);
    if (!ota_install_allowed(CONFIG_MUSE_CHARM_VERSION, version,
                             manual, beta_on, from_beta)) {
        ESP_LOGW(TAG, "published %s not allowed from %s (manual=%d beta=%d from_beta=%d)",
                 version, CONFIG_MUSE_CHARM_VERSION, manual, beta_on, from_beta);
        s_manual = false; wake_lock(false);
        s_state = 2;
        return;
    }
    if (!s_manual && !charm_pref_get("ota_auto")) {
        /* Automatic updates are opt-in (toggle in Settings, off by
         * default until OTA is proven on the board): the boot/daily
         * check still runs and reports availability, but only a
         * manual tap on "Check for updates" installs. */
        ESP_LOGI(TAG, "auto-check: %s available, automatic updates off", version);
        strlcpy(s_target, version, sizeof(s_target));
        { char d[128]; snprintf(d, sizeof(d), "alvo %s (auto desligado)", version);
          diag_set("disponivel", d); }
        wake_lock(false); s_state = 5; /* update available */
        return;
    }
    if (!s_manual) {
        char failed[64] = "";
        nvs_handle_t h;
        if (nvs_open("charm", NVS_READONLY, &h) == ESP_OK) {
            size_t len = sizeof(failed);
            nvs_get_str(h, "ota_fail", failed, &len);
            nvs_close(h);
        }
        if (failed[0] && strcmp(failed, version) == 0) {
            ESP_LOGW(TAG, "auto-check: %s failed before, waiting for manual retry", version);
            strlcpy(s_target, version, sizeof(s_target));
            s_error = "download"; wake_lock(false); s_state = 4;
            return;
        }
    }
    s_manual = false;
    /* url may be relative to the manifest (firmware/muse-gadget.bin). */
    char full[384];
    if (strncmp(url, "https://", 8) == 0) {
        snprintf(full, sizeof(full), "%s", url);
    } else {
        const char *slash = strrchr(CONFIG_MUSE_CHARM_OTA_MANIFEST_URL, '/');
        if (!slash) { wake_lock(false); s_state = 4; return; }
        snprintf(full, sizeof(full), "%.*s/%s",
                 (int)(slash - CONFIG_MUSE_CHARM_OTA_MANIFEST_URL),
                 CONFIG_MUSE_CHARM_OTA_MANIFEST_URL, url);
    }
    ESP_LOGI(TAG, "updating from %s", full);
    { char d[256]; snprintf(d, sizeof(d), "canal %s alvo %s\n%.160s",
        charm_pref_get("beta") ? "beta" : "stable", version, full);
      diag_set("a descarregar", d); }
    strlcpy(s_target, version, sizeof(s_target));
    strlcpy(s_full_url, full, sizeof(s_full_url));
    s_download_retries = 0;
    s_install_timed_out = false;
    s_install_start_us = esp_timer_get_time();
    s_state = 3;
    { extern void charm_ota_exclusive(void); charm_ota_exclusive(); }
    ota_start(full, true, ota_done, NULL);
}

static bool have_ip(void) {
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!netif) return false;
    esp_netif_ip_info_t info;
    return esp_netif_get_ip_info(netif, &info) == ESP_OK && info.ip.addr != 0;
}

static void charm_ota_task(void *arg) {
    (void)arg;
    for (;;) {
        if (s_state == 3) {
            /* Install watchdog: the SDK caps a stalled download at
             * 30 s without bytes / 10 min total and reports via
             * ota_done; if nothing arrives in 11 min, surface failure
             * instead of "Installing..." forever. Wait on the task
             * notification (5 s slices), not a blind delay: ota_done
             * queues a download retry by notifying us, and the old
             * delay+continue loop only looked at s_retry_pending after
             * the 11 min timeout + daily wait, so retries were
             * effectively unreachable. */
            if (s_retry_pending) {
                s_retry_pending = false;
                vTaskDelay(pdMS_TO_TICKS(3000));
                s_install_timed_out = false;
                s_install_start_us = esp_timer_get_time();
                s_state = 3;
                wake_lock(true);
                { extern void charm_ota_exclusive(void); charm_ota_exclusive(); }
                ota_start(s_full_url, true, ota_done, NULL);
                continue;
            }
            if (charm_ota_install_secs() > 11 * 60) {
                ESP_LOGW(TAG, "install timeout after %d s", charm_ota_install_secs());
                diag_set("timeout", s_target);
                s_install_timed_out = true;
                s_retry_pending = false;
                s_error = "download"; s_state = 4;
                wake_lock(false); /* was leaked on this path */
            } else {
                ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5000));
                continue;
            }
        }
        /* Wait for Wi-Fi, settle, then check; repeat daily. A manual
         * check (task notification) skips the settle/daily waits. */
        while (!have_ip()) {
            if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10000))) {
                s_error = "Wi-Fi"; s_state = 4; /* asked, but no Wi-Fi yet */
            }
        }
        /* A manual check must not sit in "Checking..." for the boot
         * settle minute: the notification that woke us was already
         * consumed by the daily wait above. */
        if (s_manual) {
            ulTaskNotifyTake(pdTRUE, 0);
        } else if (!ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(60000)) && !have_ip()) {
            continue;
        }
        /* First boot after an OTA: the session is still connecting
         * (TLS + account API) on a tight heap. An auto-check manifest
         * fetch here competes for the same TLS/heap and can keep the
         * session Offline (seen on 5956073 first boot, Online after
         * restart). Give the session up to 2 min to come up first;
         * a manual check notification breaks the wait, and after the
         * cap the check still runs so a broken session can update. */
        if (!s_manual && s_state != 3) {
            for (int i = 0; i < 24; i++) {
                muse_chat_status_t st;
                muse_chat_status(&st);
                if (st.state == MUSE_CHAT_REACHABLE || !have_ip()) break;
                if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5000))) break;
            }
        }
        if (s_state == 3) {
            /* An install is already running (ota_start owns it and
             * reboots on success): never fetch or start another. */
        } else if (have_ip() && ota_is_enabled() && !ota_wifi_refused())
            check_once();
        else if (s_state == 1) { s_error = "Wi-Fi"; s_state = 4; }
        /* Daily wait, but a retry notification (ota_done) or a manual
         * check wakes us at once; the retry itself is handled at the
         * top of the loop in state 3. */
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(24 * 60 * 60 * 1000));
        ESP_LOGI(TAG, "ota stack high-water %u",
                 (unsigned)uxTaskGetStackHighWaterMark(NULL));
    }
}

void charm_ota_start(void) {
    nvs_handle_t h;
    if (nvs_open("charm", NVS_READONLY, &h) == ESP_OK) {
        size_t len = sizeof(s_diag);
        nvs_get_str(h, "ota_diag", s_diag, &len); nvs_close(h);
    }
    s_state = 0; /* clean state every boot, no ghost install */
    s_target[0] = '\0'; s_error = "";
    s_install_start_us = 0;
    /* Internal stack, NOT PSRAM: this task writes NVS (diag/ota_fail),
     * and flash writes disable the cache, so a PSRAM stack is
     * inaccessible mid-write and the board panics/reboots. Same reason
     * the SDK OTA task stack is reserved internal (patch 0007). */
    xTaskCreate(charm_ota_task, "charm_ota", 6144, NULL, 3, &s_task);
    { extern void charm_log(const char *, ...);
      charm_log("arranque rst=%d heap %uK blk %uK psram %uK",
                (int)esp_reset_reason(),
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)/1024),
                (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)/1024),
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)/1024)); }
}

void charm_ota_check_now(void) {
    /* Already checking or installing: a repeated tap must not queue
     * another manifest fetch or a concurrent install. The row keeps
     * showing the current state ("Checking..." / "Installing..."). */
    if (s_state == 3) return;
    if (s_state == 1 &&
        esp_timer_get_time() - s_check_start_us < 60 * 1000000LL) return;
    /* A checking state older than 30 s is stuck (fetch timeout is 8 s):
     * a fresh tap restarts it instead of being ignored forever. */
    s_manual = true; s_error = "";
    s_state = 1;
    s_check_start_us = esp_timer_get_time();
    if (s_task) xTaskNotifyGive(s_task);
}

int charm_ota_state(void) {
    /* Checking watchdog: fetch is 3 tries x 12 s + backoff, so >60 s in
     * state 1 is stuck (task starved/blocked), not "still searching".
     * Surface Failed instead of "A procurar..." forever; the task
     * overwrites with the real outcome if it ever returns. */
    if (s_state == 1 && s_check_start_us &&
        esp_timer_get_time() - s_check_start_us > 60 * 1000000LL) {
        s_error = "network"; s_state = 4;
    }
    return s_state;
}

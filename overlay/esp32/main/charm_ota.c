#include "charm_ota.h"

#include <string.h>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "nvs.h"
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

int charm_ota_install_secs(void)
{
    if (s_state != 3 || !s_install_start_us) return 0;
    return (int)((esp_timer_get_time() - s_install_start_us) / 1000000);
}
const char *charm_ota_target(void) { return s_target; }
const char *charm_ota_error(void) { return s_error; }

/* Extract "key":"value" from a flat JSON object. Returns false if absent. */
static bool json_str(const char *json, const char *key, char *out, size_t cap) {
    char pat[32];
    snprintf(pat, sizeof(pat), "\"%s\":\"", key);
    const char *p = strstr(json, pat);
    if (!p) return false;
    p += strlen(pat);
    const char *end = strchr(p, '"');
    if (!end || (size_t)(end - p) >= cap) return false;
    memcpy(out, p, end - p);
    out[end - p] = '\0';
    return true;
}

static void ota_done(const ota_event_t *ev, void *user) {
    (void)user;
    ESP_LOGI(TAG, "OTA result %d: %s", ev->result,
             ev->detail ? ev->detail : "");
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
    if (ev->result != OTA_RESULT_APPLIED) s_error = "download";
    s_state = ev->result == OTA_RESULT_APPLIED ? 3 : 4;
}

bool charm_pref_get(const char *key);
static bool fetch_url(const char *url, char *buf, size_t cap) {
    esp_http_client_config_t config = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 5000, /* manifest is tiny; fail fast, row shows reason */
    };
    esp_http_client_handle_t http = esp_http_client_init(&config);
    if (!http) return false;
    bool ok = false;
    if (esp_http_client_open(http, 0) == ESP_OK) {
        esp_http_client_fetch_headers(http);
        int status = esp_http_client_get_status_code(http);
        if (status == 200) {
            int n = esp_http_client_read(http, buf, cap - 1);
            if (n > 0) {
                buf[n] = '\0';
                ok = true;
            }
        } else {
            ESP_LOGW(TAG, "manifest %s -> HTTP %d", url, status);
        }
    }
    esp_http_client_close(http);
    esp_http_client_cleanup(http);
    return ok;
}

static bool fetch_manifest(char *buf, size_t cap) {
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
            if (fetch_url(url, buf, cap)) return true;
            ESP_LOGW(TAG, "no beta manifest, falling back to stable");
        }
    }
    ESP_LOGI(TAG, "channel stable: %s", CONFIG_MUSE_CHARM_OTA_MANIFEST_URL);
    return fetch_url(CONFIG_MUSE_CHARM_OTA_MANIFEST_URL, buf, cap);
}

static void check_once(void) {
    s_state = 1;
    s_check_start_us = esp_timer_get_time();
    char manifest[512];
    if (!fetch_manifest(manifest, sizeof(manifest))) {
        ESP_LOGW(TAG, "manifest fetch failed");
        s_error = "network"; s_manual = false; s_state = 4;
        return;
    }
    char version[64], url[256];
    if (!json_str(manifest, "version", version, sizeof(version)) ||
        !json_str(manifest, "url", url, sizeof(url))) {
        ESP_LOGW(TAG, "manifest parse failed");
        s_error = "network"; s_manual = false; s_state = 4;
        return;
    }
    ESP_LOGI(TAG, "running %s, published %s", CONFIG_MUSE_CHARM_VERSION,
             version);
    if (strcmp(version, CONFIG_MUSE_CHARM_VERSION) == 0) {
        s_manual = false;
        s_state = 2;
        return;
    }
    /* Versions are YYYY.MM.DD-<hash>: never auto-downgrade to an older
     * date. Without this, switching channels (or a stale beta manifest)
     * ping-pongs installs because any different string counted. */
    if (strncmp(version, CONFIG_MUSE_CHARM_VERSION, 10) < 0) {
        ESP_LOGW(TAG, "published %s is older than running, ignoring", version);
        s_manual = false;
        s_state = 2;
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
            s_error = "download"; s_state = 4;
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
        if (!slash) { s_state = 4; return; }
        snprintf(full, sizeof(full), "%.*s/%s",
                 (int)(slash - CONFIG_MUSE_CHARM_OTA_MANIFEST_URL),
                 CONFIG_MUSE_CHARM_OTA_MANIFEST_URL, url);
    }
    ESP_LOGI(TAG, "updating from %s", full);
    strlcpy(s_target, version, sizeof(s_target));
    s_install_start_us = esp_timer_get_time();
    s_state = 3;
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
             * instead of "Installing..." forever. */
            if (charm_ota_install_secs() > 11 * 60) {
                ESP_LOGW(TAG, "install timeout after %d s", charm_ota_install_secs());
                s_error = "download"; s_state = 4;
            } else {
                vTaskDelay(pdMS_TO_TICKS(5000));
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
        if (s_state == 3) {
            /* An install is already running (ota_start owns it and
             * reboots on success): never fetch or start another. */
        } else if (have_ip() && ota_is_enabled() && !ota_wifi_refused())
            check_once();
        else if (s_state == 1) { s_error = "Wi-Fi"; s_state = 4; }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(24 * 60 * 60 * 1000));
    }
}

void charm_ota_start(void) {
    s_state = 0; /* clean state every boot, no ghost install */
    s_target[0] = '\0'; s_error = "";
    s_install_start_us = 0;
    xTaskCreate(charm_ota_task, "charm_ota", 6144, NULL, 3, &s_task);
}

void charm_ota_check_now(void) {
    /* Already checking or installing: a repeated tap must not queue
     * another manifest fetch or a concurrent install. The row keeps
     * showing the current state ("Checking..." / "Installing..."). */
    if (s_state == 3) return;
    if (s_state == 1 &&
        esp_timer_get_time() - s_check_start_us < 30 * 1000000LL) return;
    /* A checking state older than 30 s is stuck (fetch timeout is 8 s):
     * a fresh tap restarts it instead of being ignored forever. */
    s_manual = true; s_error = "";
    s_state = 1;
    s_check_start_us = esp_timer_get_time();
    if (s_task) xTaskNotifyGive(s_task);
}

int charm_ota_state(void) { return s_state; }

#include "charm_ota.h"

#include <string.h>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ota.h"
#include "sdkconfig.h"

static const char *TAG = "charm_ota";
static TaskHandle_t s_task;
static volatile int s_state; /* see charm_ota_state() */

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
}

bool charm_pref_get(const char *key);
static bool fetch_manifest(char *buf, size_t cap) {
    /* Beta channel: ota-beta.json beside the stable manifest. */
    static char url[192];
    strlcpy(url, CONFIG_MUSE_CHARM_OTA_MANIFEST_URL, sizeof(url));
    if (charm_pref_get("beta")) {
        char *p = strstr(url, "ota.json");
        if (p && (size_t)(p - url) + strlen("ota-beta.json") < sizeof(url)) strcpy(p, "ota-beta.json");
    }
    esp_http_client_config_t config = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 15000,
    };
    esp_http_client_handle_t http = esp_http_client_init(&config);
    if (!http) return false;
    bool ok = false;
    if (esp_http_client_open(http, 0) == ESP_OK) {
        esp_http_client_fetch_headers(http);
        if (esp_http_client_get_status_code(http) == 200) {
            int n = esp_http_client_read(http, buf, cap - 1);
            if (n > 0) {
                buf[n] = '\0';
                ok = true;
            }
        }
    }
    esp_http_client_close(http);
    esp_http_client_cleanup(http);
    return ok;
}

static void check_once(void) {
    s_state = 1;
    char manifest[512];
    if (!fetch_manifest(manifest, sizeof(manifest))) {
        ESP_LOGW(TAG, "manifest fetch failed");
        s_state = 4;
        return;
    }
    char version[64], url[256];
    if (!json_str(manifest, "version", version, sizeof(version)) ||
        !json_str(manifest, "url", url, sizeof(url))) {
        ESP_LOGW(TAG, "manifest parse failed");
        s_state = 4;
        return;
    }
    ESP_LOGI(TAG, "running %s, published %s", CONFIG_MUSE_CHARM_VERSION,
             version);
    if (strcmp(version, CONFIG_MUSE_CHARM_VERSION) == 0) { s_state = 2; return; }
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
        /* Wait for Wi-Fi, settle, then check; repeat daily. A manual
         * check (task notification) skips the settle/daily waits. */
        while (!have_ip()) {
            if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10000))) {
                s_state = 4; /* asked, but no Wi-Fi yet */
            }
        }
        if (!ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(60000)) && !have_ip())
            continue;
        if (have_ip() && ota_is_enabled() && !ota_wifi_refused())
            check_once();
        else if (s_state == 1)
            s_state = 4;
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(24 * 60 * 60 * 1000));
    }
}

void charm_ota_start(void) {
    xTaskCreate(charm_ota_task, "charm_ota", 6144, NULL, 3, &s_task);
}

void charm_ota_check_now(void) {
    s_state = 1;
    if (s_task) xTaskNotifyGive(s_task);
}

int charm_ota_state(void) { return s_state; }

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

static bool fetch_manifest(char *buf, size_t cap) {
    esp_http_client_config_t config = {
        .url = CONFIG_MUSE_CHARM_OTA_MANIFEST_URL,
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
    char manifest[512];
    if (!fetch_manifest(manifest, sizeof(manifest))) {
        ESP_LOGW(TAG, "manifest fetch failed");
        return;
    }
    char version[64], url[256];
    if (!json_str(manifest, "version", version, sizeof(version)) ||
        !json_str(manifest, "url", url, sizeof(url))) {
        ESP_LOGW(TAG, "manifest parse failed");
        return;
    }
    ESP_LOGI(TAG, "running %s, published %s", CONFIG_MUSE_CHARM_VERSION,
             version);
    if (strcmp(version, CONFIG_MUSE_CHARM_VERSION) == 0) return;
    /* url may be relative to the manifest (firmware/muse-gadget.bin). */
    char full[384];
    if (strncmp(url, "https://", 8) == 0) {
        snprintf(full, sizeof(full), "%s", url);
    } else {
        const char *slash = strrchr(CONFIG_MUSE_CHARM_OTA_MANIFEST_URL, '/');
        if (!slash) return;
        snprintf(full, sizeof(full), "%.*s/%s",
                 (int)(slash - CONFIG_MUSE_CHARM_OTA_MANIFEST_URL),
                 CONFIG_MUSE_CHARM_OTA_MANIFEST_URL, url);
    }
    ESP_LOGI(TAG, "updating from %s", full);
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
        /* Wait for Wi-Fi, settle, then check; repeat daily. */
        while (!have_ip()) vTaskDelay(pdMS_TO_TICKS(10000));
        vTaskDelay(pdMS_TO_TICKS(60000));
        if (have_ip() && ota_is_enabled() && !ota_wifi_refused())
            check_once();
        vTaskDelay(pdMS_TO_TICKS(24 * 60 * 60 * 1000));
    }
}

void charm_ota_start(void) {
    xTaskCreate(charm_ota_task, "charm_ota", 6144, NULL, 3, NULL);
}

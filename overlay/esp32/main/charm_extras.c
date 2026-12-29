/* muse-charm-diy extras: user prefs, scheduled night mode, background
 * timer, settings-only reset. Inspired by community projects
 * wupsbr/waveshare-muse-gadget-sdk (Apache-2.0) and
 * fabioc-aloha/muse-gadget-mods; written for this overlay, no code copied.
 * Prefs live in NVS namespace "charm" beside the language choice; the
 * settings reset erases only an allowlist in namespace "muse" (never
 * host/vm/token/ssid/pass/passcode) plus these prefs, keeping language. */
#include "charm_extras.h"

#include <stdatomic.h>
#include <string.h>
#include <time.h>

#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "esp_heap_caps.h"
#include "esp_netif.h"
#include "lwip/sockets.h"

#include "muse_board.h"
#include "muse_clock.h"
#include "muse_state.h"
#include "muse_ui.h"
#include "muse_voice.h"

static const char *TAG = "charm_extras";
static atomic_int s_find_until_s;
int charm_press_y;

bool charm_pref_get(const char *key)
{
    /* Defaults when never set: idle clock, night mode and reactions on
     * (they are the visible extras); all-messages and beta stay opt-in
     * (battery / test channel). A stored choice always wins. */
    bool dflt = !strcmp(key, "idle_clock") || !strcmp(key, "night") ||
                !strcmp(key, "react");
    nvs_handle_t h;
    if (nvs_open("charm", NVS_READONLY, &h) != ESP_OK) return dflt;
    uint8_t v = 0;
    esp_err_t err = nvs_get_u8(h, key, &v);
    nvs_close(h);
    return err == ESP_OK ? v != 0 : dflt;
}

void charm_pref_set(const char *key, bool on)
{
    nvs_handle_t h;
    if (nvs_open("charm", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, key, on ? 1 : 0);
    nvs_commit(h);
    nvs_close(h);
    ESP_LOGI(TAG, "pref %s=%d", key, on);
}

/* ---------- brightness cap: night schedule + idle clock ---------- */
static atomic_bool s_clock_active;

void charm_idle_clock_set_active(bool active) { atomic_store(&s_clock_active, active); }

int charm_brightness_cap(void)
{
    int cap = 100;
    if (atomic_load(&s_clock_active)) cap = 10; /* pocket clock: dim */
    if (charm_pref_get("night")) {
        struct tm tmv;
        if (muse_clock_local(&tmv)) {
            int h = tmv.tm_hour;
            if (h >= 22 || h < 7) cap = cap < 50 ? cap : 50; /* half at night */
        }
    }
    return cap;
}

/* ---------- background timer (survives apps closed / screen off) ---------- */
static atomic_int s_timer_min;         /* chosen minutes, 0 = off */
static atomic_llong s_timer_end_us;    /* esp_timer deadline, 0 = none */

void charm_timer_cycle(void)
{
    static const int steps[] = {0, 1, 5, 10, 25};
    int cur = atomic_load(&s_timer_min), next = 0;
    for (int i = 0; i < 5; i++) {
        if (steps[i] == cur) next = steps[(i + 1) % 5];
    }
    atomic_store(&s_timer_min, next);
    atomic_store(&s_timer_end_us, next ? esp_timer_get_time() + (int64_t)next * 60 * 1000000LL : 0);
    ESP_LOGI(TAG, "timer %d min", next);
}

const char *charm_timer_label(void)
{
    int64_t end = atomic_load(&s_timer_end_us);
    if (!end) return "Off";
    static char buf[24];
    int64_t left = (end - esp_timer_get_time()) / 1000000LL;
    if (left < 0) left = 0;
    snprintf(buf, sizeof(buf), "%d:%02d left", (int)(left / 60), (int)(left % 60));
    return buf;
}

static void timer_fire(void)
{
    atomic_store(&s_timer_end_us, 0);
    atomic_store(&s_timer_min, 0);
    muse_state_set_asleep(false);
    muse_state_poke();
    muse_state_set_caption("%s", "Time is up");
    { extern void charm_pattern(int); charm_pattern(2); }
}

/* ---------- settings-only reset ---------- */
void charm_reset_settings(void)
{
    /* Allowlist only: pairing (homehub), sdk token, Wi-Fi (homehub +
     * ssid/pass copies), passcode and language ("charm"/lang) survive. */
    static const char *const keys[] = {
        "volume", "speaker", "mic_gain", "bright", "sleep_s", "sleep_chg",
        "talk", "rotation", "haptics", "text_sz5", "wifi_on", "ble_on",
        "apps_on", "voice_notes", "lift_wake", "face_quiet", "orientation",
        "upright", "ui_theme_v1", "avatar_src_v1", "ww_on", "photo_notes",
        "developer", "chat_sid", "side_sid",
    };
    nvs_handle_t h;
    if (nvs_open("muse", NVS_READWRITE, &h) == ESP_OK) {
        for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) nvs_erase_key(h, keys[i]);
        nvs_commit(h);
        nvs_close(h);
    }
    static const char *const prefs[] = {"all_msgs", "idle_clock", "night", "beta", "react"};
    if (nvs_open("charm", NVS_READWRITE, &h) == ESP_OK) {
        for (size_t i = 0; i < sizeof(prefs) / sizeof(prefs[0]); i++) nvs_erase_key(h, prefs[i]);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGW(TAG, "settings reset (pairing/token/Wi-Fi kept); restarting");
    vTaskDelay(pdMS_TO_TICKS(300));
    esp_restart();
}

/* ---------- service task: timer + memory report ---------- */
static void extras_task(void *arg)
{
    (void)arg;
    int64_t last_report = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        { /* CSI needs frames: light UDP traffic to the gateway while
           * the radar tool is open (10/s, stops on exit). */
          extern bool charm_csi_active(void);
          if (charm_csi_active()) {
              esp_netif_t *netif = esp_netif_get_default_netif();
              esp_netif_ip_info_t ip;
              if (netif && esp_netif_get_ip_info(netif, &ip) == ESP_OK && ip.gw.addr) {
                  int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
                  if (sock >= 0) {
                      struct sockaddr_in dst = { .sin_family = AF_INET,
                          .sin_port = htons(9), .sin_addr.s_addr = ip.gw.addr };
                      char pkt[32] = "charm-csi";
                      for (int i = 0; i < 10; i++) {
                          sendto(sock, pkt, sizeof(pkt), 0,
                                 (struct sockaddr *)&dst, sizeof(dst));
                          vTaskDelay(pdMS_TO_TICKS(100));
                      }
                      close(sock);
                  }
              }
          }
        }
        int64_t end = atomic_load(&s_timer_end_us);
        if (end && esp_timer_get_time() >= end) timer_fire();
        if (atomic_load(&s_find_until_s) > esp_timer_get_time() / 1000000) {
            muse_state_set_asleep(false);
            muse_voice_request_tone(1560, 250, 90);
            if (muse_board && muse_board->set_brightness) muse_board->set_brightness(100);
        }
        /* Memory baseline for the morning report: once a minute in log. */
        int64_t now = esp_timer_get_time();
        if (now - last_report > 60 * 1000000LL) {
            last_report = now;
            ESP_LOGI(TAG, "heap internal free=%u min=%u largest=%u psram free=%u",
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        }
    }
}

void charm_extras_start(void)
{
    xTaskCreate(extras_task, "charm_extras", 3072, NULL, 3, NULL);
}

/* ---------- tools overlay state (flashlight/noise/steps) ---------- */
static atomic_int s_tool;
int charm_tool_mode(void) { return atomic_load(&s_tool); }
void charm_tool_open(int mode)
{
    atomic_store(&s_tool, mode);
    if (mode == 2) muse_voice_set_monitor(true);
    if (mode == 3) { extern void muse_motion_set_accel_want(bool); muse_motion_set_accel_want(true); }
    { extern void charm_csi_set(bool); charm_csi_set(mode == 8); }
    muse_state_poke();
}
void charm_tool_close_cb(void *e)
{
    (void)e;
    if (atomic_load(&s_tool) == 2) muse_voice_set_monitor(false);
    { extern void charm_csi_set(bool); charm_csi_set(false); }
    atomic_store(&s_tool, 0);
    muse_state_poke();
}

/* ---------- sound/light patterns by origin (no vibration motor) ---------- */
void charm_pattern(int kind) /* 1 message, 2 alarm/timer, 3 call/find */
{
    muse_state_set_asleep(false);
    muse_state_poke();
    if (kind == 1) { muse_voice_request_tone(1320, 120, 60); }
    else if (kind == 2) { muse_voice_request_tone(880, 400, 80); }
    else { atomic_store(&s_find_until_s, (int)(esp_timer_get_time() / 1000000) + 60); }
}
void charm_find_start(void)
{
    muse_state_set_caption("%s", "Find my Charm");
    charm_pattern(3);
}
const char *charm_diag_label(void)
{
    static char buf[192];
    muse_power_t p = muse_state_power();
    snprintf(buf, sizeof(buf),
             "Diagnostics\nHeap %u KB (min %u, block %u)\nPSRAM %u KB\nBattery %d%% %d mV\nCharm %s",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
             p.battery_pct, p.battery_mv,
#ifdef CONFIG_MUSE_CHARM_VERSION
             CONFIG_MUSE_CHARM_VERSION
#else
             "?"
#endif
    );
    return buf;
}

/* ---------- Wi-Fi CSI motion radar (tool mode 8, exclusive) ---------- */
#include "esp_wifi.h"
static atomic_int s_csi_score;
static atomic_uint s_csi_frames;
int charm_csi_frames(void) { return (int)atomic_load(&s_csi_frames); }
static atomic_bool s_csi_on;
static void csi_cb(void *ctx, wifi_csi_info_t *info)
{
    (void)ctx;
    if (!info || !info->buf || info->len < 8) return;
    /* Coarse motion: mean amplitude change across subcarriers.
     * No identification, no map: a single activity score. */
    static int prev[64];
    int n = info->len / 2; if (n > 64) n = 64;
    long diff = 0;
    for (int i = 0; i < n; i++) {
        int amp = abs(info->buf[2*i]) + abs(info->buf[2*i+1]);
        diff += abs(amp - prev[i]); prev[i] = amp;
    }
    atomic_fetch_add(&s_csi_frames, 1);
    int score = (int)(diff / (n ? n : 1));
    int cur = atomic_load(&s_csi_score);
    atomic_store(&s_csi_score, (cur * 3 + score) / 4);
}
int charm_csi_score(void) { return atomic_load(&s_csi_score); }
bool charm_csi_active(void) { return atomic_load(&s_csi_on); }
void charm_csi_set(bool on)
{
    if (on == atomic_load(&s_csi_on)) return;
    atomic_store(&s_csi_on, on);
    if (on) {
        wifi_csi_config_t cfg = { .lltf_en = true, .htltf_en = true, .stbc_htltf2_en = true,
            .ltf_merge_en = true, .channel_filter_en = false, .manu_scale = false, .shift = 0 };
        esp_err_t e1 = esp_wifi_set_csi_config(&cfg);
        esp_err_t e2 = esp_wifi_set_csi_rx_cb(csi_cb, NULL);
        esp_err_t e3 = esp_wifi_set_csi(true);
        ESP_LOGI(TAG, "csi start cfg=%s cb=%s on=%s", esp_err_to_name(e1),
                 esp_err_to_name(e2), esp_err_to_name(e3));
    } else {
        esp_wifi_set_csi(false);
        esp_wifi_set_csi_rx_cb(NULL, NULL);
        atomic_store(&s_csi_score, 0);
        atomic_store(&s_csi_frames, 0);
    }
    ESP_LOGI(TAG, "csi %s", on ? "on" : "off");
}

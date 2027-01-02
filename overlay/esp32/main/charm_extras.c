/* muse-charm-diy extras: user prefs, scheduled night mode, background
 * timer, settings-only reset. Inspired by community projects
 * wupsbr/waveshare-muse-gadget-sdk (Apache-2.0) and
 * fabioc-aloha/muse-gadget-mods; written for this overlay, no code copied.
 * Prefs live in NVS namespace "charm" beside the language choice; the
 * settings reset erases only an allowlist in namespace "muse" (never
 * host/vm/token/ssid/pass/passcode) plus these prefs, keeping language. */
#include "charm_extras.h"

#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "nvs.h"
#include "esp_heap_caps.h"
#include "charm_ota.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "lwip/sockets.h"

#include "muse_app_view.h"
#include "muse_avatar.h"
#include "muse_board.h"
#include "muse_lang.h"
#include "muse_link.h"
#include "muse_clock.h"
#include "muse_state.h"
#include "muse_ui.h"
#include "muse_voice.h"

static const char *TAG = "charm_extras";
static atomic_int s_find_until_s;
int charm_press_y;

/* ---------- recent-event log (Diagnostics page) ----------
 * Ring of the last events that matter when something "just fails":
 * session link, avatar sync, Wi-Fi/IP and OTA stages. RAM only (the
 * last OTA stage is already persisted in NVS); timestamps are uptime
 * mm:ss so a photo of the round screen is enough to diagnose. */
#define CHARM_LOG_LINES 10
#define CHARM_LOG_LEN 56
static char s_log[CHARM_LOG_LINES][CHARM_LOG_LEN];
static atomic_int s_log_head; /* next slot to write */
static atomic_int s_log_count;

void charm_log(const char *fmt, ...)
{
    char msg[CHARM_LOG_LEN];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    int slot = atomic_fetch_add(&s_log_head, 1) % CHARM_LOG_LINES;
    int64_t s = esp_timer_get_time() / 1000000;
    snprintf(s_log[slot], CHARM_LOG_LEN, "%02d:%02d %.47s",
             (int)(s / 60) % 100, (int)(s % 60), msg);
    if (atomic_load(&s_log_count) < CHARM_LOG_LINES)
        atomic_fetch_add(&s_log_count, 1);
    ESP_LOGI(TAG, "event: %s", s_log[slot]);
}

/* ---------- wall clock feed (SNTP) ----------
 * muse_clock_local() stays false until muse_clock_set() runs since
 * power-on, and upstream only calls it from a phone's set_unix_time
 * device action, which this Wi-Fi build never receives (only the
 * BLE gadget protocol and the bench console dispatch it). That left
 * the idle clock -- and night mode -- gated off forever on the
 * board, however long the face sat idle: the 2 min test on beta4
 * (option on, face up, screen off at the sleep timeout, no dim, no
 * clock) is exactly that gate. Like the pocket-watch original
 * (fabioc-aloha/muse-gadget-mods feature 001, whose SNTP feed the
 * adaptation had dropped), feed the clock ourselves: SNTP over the
 * gadget's Wi-Fi, UTC offset through libc under a POSIX TZ
 * (mainland PT, DST included), RAM only (store=false). A clock the
 * phone/bench already set is left alone; only our own offset is
 * re-applied when DST flips it. Runs in extras_task (PSRAM stack):
 * no flash/NVS writes here. */
#define CHARM_TZ "WET0WEST,M3.5.0/1,M10.5.0"   /* mainland PT */
static bool s_sntp_started;
static bool s_sntp_err_logged;
static int16_t s_sntp_offset = INT16_MIN;   /* ours; INT16_MIN = none yet */

static void clock_feed(bool have_ip)
{
    if (!have_ip) return;
    int64_t synced_ms;
    int16_t off0;
    uint8_t flags0;
    muse_clock_get(&synced_ms, &off0, &flags0);
    if (synced_ms != INT64_MIN && s_sntp_offset == INT16_MIN)
        return;   /* phone/bench set it: their offset/flags win */
    if (!s_sntp_started) {
        esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        esp_err_t err = esp_netif_sntp_init(&cfg);
        if (err == ESP_OK || err == ESP_ERR_INVALID_STATE) {
            s_sntp_started = true;
        } else if (!s_sntp_err_logged) {
            s_sntp_err_logged = true;
            charm_log("hora SNTP init erro %d", (int)err);
        }
        return;
    }
    time_t now = time(NULL);
    if (now < 1704067200) return;   /* SNTP has not landed yet */
    static bool tz_set;
    if (!tz_set) {
        setenv("TZ", CHARM_TZ, 1);
        tzset();
        tz_set = true;
    }
    /* No tm_gmtoff in this libc: mktime() reads its argument as local
     * time, so feeding it the UTC wall clock yields a time_t shifted
     * by exactly the local offset. tm_isdst=-1 is load-bearing:
     * gmtime_r leaves it 0, and mktime would then apply the standard
     * offset even in summer (WEST never seen, clock 1 h behind). */
    struct tm utc;
    gmtime_r(&now, &utc);
    utc.tm_isdst = -1;
    int16_t off = (int16_t)(difftime(now, mktime(&utc)) / 60);
    if (off == s_sntp_offset) return;
    muse_clock_set((int64_t)now * 1000, true, off, true, 1, false);
    s_sntp_offset = off;   /* flags=1: 24-hour face (PT-PT) */
    struct tm local;
    if (muse_clock_local(&local))
        charm_log("hora SNTP %02d:%02d UTC%+d", local.tm_hour,
                  local.tm_min, off / 60);
}

/* Poll link/avatar/Wi-Fi once a second; log only changes. */
static void log_poll(void)
{
    static int last_link = -1, last_ip = -1;
    static char last_avatar[40] = "";
    int link = (int)muse_link_state();
    if (link != last_link) {
        last_link = link;
        charm_log("sessao %s", muse_link_state_name(muse_link_state()));
    }
    const char *av = muse_avatar_status();
    if (av && strcmp(av, last_avatar)) {
        strlcpy(last_avatar, av, sizeof(last_avatar));
        charm_log("avatar %s heap %uK", av,
                  (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    }
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip;
    int have_ip = netif && esp_netif_get_ip_info(netif, &ip) == ESP_OK &&
                  ip.ip.addr != 0;
    if (have_ip != last_ip) {
        last_ip = have_ip;
        charm_log("wifi %s", have_ip ? "com IP" : "sem IP");
    }
    clock_feed(have_ip != 0);
}

/* RAM cache in front of NVS: charm_pref_get() is called per UI frame /
 * motion sample (react, idle_clock, all_msgs...), and every call used
 * to nvs_open+get+close. The cache is populated on first read, kept
 * coherent by charm_pref_set() (the only writer of these keys), and
 * invalidated by the settings reset. */
#define PREF_CACHE_MAX 16
static struct { char key[16]; bool value; bool valid; } s_pref_cache[PREF_CACHE_MAX];
static atomic_flag s_pref_lock = ATOMIC_FLAG_INIT;
static void pref_lock(void)
{
    while (atomic_flag_test_and_set_explicit(&s_pref_lock, memory_order_acquire)) vTaskDelay(pdMS_TO_TICKS(1)); /* yield: a spinning higher-prio UI task can starve the holder on its core (first-boot session stall) */
}
static void pref_unlock(void)
{
    atomic_flag_clear_explicit(&s_pref_lock, memory_order_release);
}
static bool pref_cache_lookup(const char *key, bool *out)
{
    bool hit = false;
    pref_lock();
    for (int i = 0; i < PREF_CACHE_MAX; i++)
        if (s_pref_cache[i].valid && !strcmp(s_pref_cache[i].key, key)) {
            *out = s_pref_cache[i].value; hit = true; break;
        }
    pref_unlock();
    return hit;
}
static void pref_cache_store(const char *key, bool value)
{
    if (strlen(key) >= sizeof(s_pref_cache[0].key)) return;
    pref_lock();
    int slot = -1;
    for (int i = 0; i < PREF_CACHE_MAX; i++) {
        if (s_pref_cache[i].valid && !strcmp(s_pref_cache[i].key, key)) { slot = i; break; }
        if (!s_pref_cache[i].valid && slot < 0) slot = i;
    }
    if (slot >= 0) {
        strlcpy(s_pref_cache[slot].key, key, sizeof(s_pref_cache[slot].key));
        s_pref_cache[slot].value = value;
        s_pref_cache[slot].valid = true;
    }
    pref_unlock();
}
static void pref_cache_invalidate(void)
{
    pref_lock();
    memset(s_pref_cache, 0, sizeof(s_pref_cache));
    pref_unlock();
}

bool charm_pref_get(const char *key)
{
    bool cached;
    if (pref_cache_lookup(key, &cached)) return cached;
    /* Defaults when never set: idle clock, night mode and reactions on
     * (they are the visible extras); all-messages, beta, automatic OTA,
     * AEC (barge-in, uncalibrated) and touch_wake (vetoes the
     * display_pause saving) stay opt-in, off by default.
     * A stored choice always wins. */
    /* Rotation on by default (beta2); video opt-in. They exclude each
     * other in charm_pref_set, so defaults must not both be on. */
    bool dflt = !strcmp(key, "idle_clock") || !strcmp(key, "night") ||
                !strcmp(key, "react") || !strcmp(key, "rot_on");
    bool value = dflt;
    nvs_handle_t h;
    if (nvs_open("charm", NVS_READONLY, &h) == ESP_OK) {
        uint8_t v = 0;
        if (nvs_get_u8(h, key, &v) == ESP_OK) value = v != 0;
        nvs_close(h);
    }
    pref_cache_store(key, value);
    return value;
}

void charm_pref_set(const char *key, bool on)
{
    pref_cache_store(key, on); /* RAM first: readers never see stale */
    /* Rotation and phone-camera video exclude each other at runtime:
     * video draws straight to the panel ignoring display turn, so both
     * active would show video unrotated under a rotated UI. Turning one
     * on turns the other off; turning rotation on also closes any open
     * video view, freeing its buffers. */
    const char *other = NULL;
    if (on && !strcmp(key, "rot_on")) other = "video_on";
    if (on && !strcmp(key, "video_on")) other = "rot_on";
    if (other) pref_cache_store(other, false);
#if CONFIG_MUSE_VIDEO
    if (on && !strcmp(key, "rot_on")) {
        extern void muse_video_close(void);
        muse_video_close();
    }
#endif
    nvs_handle_t h;
    if (nvs_open("charm", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, key, on ? 1 : 0);
    if (other) nvs_set_u8(h, other, 0);
    /* Switching OTA channel must not inherit the other channel's
     * failed-target guard. */
    if (!strcmp(key, "beta")) nvs_erase_key(h, "ota_fail");
    nvs_commit(h);
    nvs_close(h);
    ESP_LOGI(TAG, "pref %s=%d", key, on);
}

/* ---------- idle-clock face (0..4, persisted, RAM-cached) ---------- */
static atomic_int s_clock_face = -1; /* -1 = not loaded yet */
static const char *const s_clock_face_names[5] = {
    "Classic", "Digital", "Minimal", "Analog", "Neon",
};
int charm_clock_face_get(void)
{
    int face = atomic_load(&s_clock_face);
    if (face >= 0) return face;
    face = 0; /* Classic default */
    nvs_handle_t h;
    if (nvs_open("charm", NVS_READONLY, &h) == ESP_OK) {
        uint8_t v = 0;
        if (nvs_get_u8(h, "clock_face", &v) == ESP_OK && v < 5) face = v;
        nvs_close(h);
    }
    atomic_store(&s_clock_face, face);
    return face;
}
int charm_clock_face_cycle(void)
{
    int face = (charm_clock_face_get() + 1) % 5;
    atomic_store(&s_clock_face, face); /* RAM first, like charm_pref_set */
    nvs_handle_t h;
    if (nvs_open("charm", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "clock_face", (uint8_t)face);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "clock_face=%d", face);
    return face;
}
const char *charm_clock_face_label(void)
{
    return s_clock_face_names[charm_clock_face_get()];
}

/* ---------- brightness cap: night schedule + idle clock ---------- */
static atomic_bool s_clock_active;

void charm_idle_clock_set_active(bool active) { atomic_store(&s_clock_active, active); }

int charm_brightness_cap(void)
{
    int cap = 100;
    if (atomic_load(&s_clock_active)) cap = 20; /* pocket clock: dim but readable (10 read as off) */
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
    muse_state_set_caption("%s", muse_lang_menu("Time is up"));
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
    static const char *const prefs[] = {"all_msgs", "idle_clock", "clock_face", "night", "beta", "react", "aec", "ota_auto", "rot_on", "video_on", "touch_wake"};
    if (nvs_open("charm", NVS_READWRITE, &h) == ESP_OK) {
        for (size_t i = 0; i < sizeof(prefs) / sizeof(prefs[0]); i++) nvs_erase_key(h, prefs[i]);
        nvs_commit(h);
        nvs_close(h);
    }
    pref_cache_invalidate();
    atomic_store(&s_clock_face, -1);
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
        log_poll();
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
            ESP_LOGI(TAG, "extras stack high-water %u",
                     (unsigned)uxTaskGetStackHighWaterMark(NULL));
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
    /* Stack in PSRAM: this task never writes flash/NVS (log poll,
     * CSI UDP, timer, tones), so cache-disabled access cannot hit
     * its stack. Tasks that write flash must stay internal. */
    if (xTaskCreateWithCaps(extras_task, "charm_extras", 4096, NULL, 3,
                            NULL,
                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS)
        xTaskCreate(extras_task, "charm_extras", 4096, NULL, 3, NULL);
}

/* ---------- tools overlay state (flashlight/noise/steps) ---------- */
static atomic_int s_tool;
static bool s_tool_accel_held; /* paired acquire/release of accel want */
int charm_tool_mode(void) { return atomic_load(&s_tool); }
void charm_tool_open(int mode)
{
    atomic_store(&s_tool, mode);
    if (mode == 2) muse_voice_set_monitor(true);
    /* muse_motion_set_accel_want is refcounted (patch 0004): acquire
     * once for the steps tool, release on any other mode/close. The
     * old code acquired on open and never released, pinning the
     * sensor on forever after one visit. */
    { extern void muse_motion_set_accel_want(bool);
      if (mode == 3 && !s_tool_accel_held) {
          muse_motion_set_accel_want(true); s_tool_accel_held = true;
      } else if (mode != 3 && s_tool_accel_held) {
          muse_motion_set_accel_want(false); s_tool_accel_held = false;
      } }
    { extern void charm_csi_set(bool); charm_csi_set(mode == 8); }
    if (mode == 13) { extern void charm_wifi_scan_start(void); charm_wifi_scan_start(); }
    muse_state_poke();
}
void charm_tool_close_cb(void *e)
{
    (void)e;
    if (atomic_load(&s_tool) == 2) muse_voice_set_monitor(false);
    if (s_tool_accel_held) {
        extern void muse_motion_set_accel_want(bool);
        muse_motion_set_accel_want(false); s_tool_accel_held = false;
    }
    { extern void charm_csi_set(bool); charm_csi_set(false); }
    atomic_store(&s_tool, 0);
    muse_state_poke();
}

/* OTA exclusive mode: an update kills everything that is not Muse
 * itself before downloading. Internal heap on this board runs at
 * ~17 KB free / 6 KB largest block with everything on, and the OTA
 * task alone wants a 16 KB stack (now in PSRAM, patch 0007) plus TLS
 * buffers. Close tools/apps/video/CSI/monitor, log heap before/after
 * so the Diagnostics page proves what was freed. */
void charm_ota_exclusive(void)
{
    charm_log("OTA exclusivo heap %uK blk %uK",
              (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
              (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
    charm_tool_close_cb(NULL); /* tools + CSI + noise monitor */
    muse_app_view_preempt(MUSE_APP_STOP_USER); /* WASM app, if open */
    { extern void google_tts_release(void); google_tts_release(); }
    { extern bool muse_avatar_motion_frees(size_t);
      muse_avatar_motion_frees(512 * 1024); /* avatar buffers */ }
    { extern void muse_voice_stop_tone(void); muse_voice_stop_tone(); }
    { extern void muse_voice_stop_sound(void); muse_voice_stop_sound(); }
#if CONFIG_MUSE_VIDEO
    { extern void muse_video_close(void); muse_video_close(); }
#endif
    muse_state_set_caption("%s", muse_lang_menu("Updating..."));
    muse_state_poke();
    vTaskDelay(pdMS_TO_TICKS(500)); /* let closes actually free */
    charm_log("OTA pronto heap %uK blk %uK",
              (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
              (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
}

/* WASM app launch is exclusive too: free the TTS ring and avatar
 * buffers before the budget is computed, so canvas apps get a budget
 * that fits module+linear memory+scaled canvas (patch 0017). Without
 * this, PSRAM free at launch varied 133-217K and the canvas buffer
 * allocation failed silently -> black screen (2026-12-30). */
void charm_apps_exclusive(void)
{
    { extern void google_tts_release(void); google_tts_release(); }
    { extern bool muse_avatar_motion_frees(size_t);
      muse_avatar_motion_frees(512 * 1024); }
    charm_log("apps exclusivo psram %uK",
              (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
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
    muse_state_set_caption("%s", muse_lang_menu("Find my Charm"));
    charm_pattern(3);
}
const char *charm_diag_label(void)
{
    static char buf[640];
    muse_power_t p = muse_state_power();
    int n = snprintf(buf, sizeof(buf),
             "Diag %s bat %d%%\nheap %uK min %uK blk %uK\npsram %uK livres\nOTA auto %s up %dm OTA %d%%\nsessao %s\navatar %s\n%s\n-- log --",
#ifdef CONFIG_MUSE_CHARM_VERSION
             CONFIG_MUSE_CHARM_VERSION,
#else
             "?",
#endif
             p.battery_pct,
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
             charm_pref_get("ota_auto") ? "on" : "off",
             (int)(esp_timer_get_time() / 60000000LL),
             charm_ota_progress_pct(),
             muse_link_state_name(muse_link_state()),
             muse_avatar_status() ? muse_avatar_status() : "?",
             charm_ota_diag());
    int count = atomic_load(&s_log_count);
    int head = atomic_load(&s_log_head);
    int show = count < 6 ? count : 6; /* last 6 fit the round screen */
    for (int i = show; i >= 1 && n > 0 && n < (int)sizeof(buf); i--) {
        int slot = ((head - i) % CHARM_LOG_LINES + CHARM_LOG_LINES) %
                   CHARM_LOG_LINES;
        n += snprintf(buf + n, sizeof(buf) - n, "\n%s", s_log[slot]);
    }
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


/* ---------- Wi-Fi scan viewer (tool mode 13, native) ----------
 * SSID / channel / RSSI graph without joining anything: the WASM
 * sandbox has no scan API, so this is native like radar/camera.
 * Scan runs on its own task while the tool is open (blocking scan,
 * repeat every 10 s, stops on exit). Scanning while connected can
 * briefly pause traffic; the session recovers on its own. */
#define WIFI_SCAN_MAX 10
typedef struct { char ssid[33]; int8_t rssi; uint8_t ch; uint8_t auth; } wifi_ap_t;
/* Published snapshot: the scan task builds into task-local arrays and
 * copies here under the lock; the label formats from its own copy.
 * The old code let the UI read s_wifi_aps/s_wifi_ch_count while the
 * scan task rewrote/sorted them in place (torn SSIDs, wrong counts). */
static wifi_ap_t s_wifi_aps[WIFI_SCAN_MAX];
static int s_wifi_n = -1; /* -1 scanning/none yet; under s_wifi_lock */
static uint8_t s_wifi_ch_count[14];
static atomic_flag s_wifi_lock = ATOMIC_FLAG_INIT;
static atomic_bool s_wifi_task_on;
static atomic_uint s_wifi_gen; /* bumped on every (re)open of the tool */
static void wifi_lock(void)
{
    while (atomic_flag_test_and_set_explicit(&s_wifi_lock, memory_order_acquire)) vTaskDelay(pdMS_TO_TICKS(1)); /* yield: a spinning higher-prio UI task can starve the holder on its core (first-boot session stall) */
}
static void wifi_unlock(void)
{
    atomic_flag_clear_explicit(&s_wifi_lock, memory_order_release);
}

static void wifi_scan_task(void *arg)
{
    (void)arg;
    unsigned gen = atomic_load(&s_wifi_gen);
    for (;;) {
        while (charm_tool_mode() == 13) {
            wifi_scan_config_t cfg = { .show_hidden = false,
                .scan_type = WIFI_SCAN_TYPE_ACTIVE };
            if (esp_wifi_scan_start(&cfg, true) == ESP_OK) {
                uint16_t num = 0;
                esp_wifi_scan_get_ap_num(&num);
                wifi_ap_record_t *recs = heap_caps_malloc(
                    sizeof(wifi_ap_record_t) * 32, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                static wifi_ap_t aps[WIFI_SCAN_MAX];
                static uint8_t ch_count[14];
                memset(ch_count, 0, sizeof(ch_count));
                memset(aps, 0, sizeof(aps));
                uint16_t want = num > 32 ? 32 : num;
                int n = 0;
                if (recs && want && esp_wifi_scan_get_ap_records(&want, recs) == ESP_OK) {
                    for (int i = 0; i < want; i++) {
                        if (recs[i].primary >= 1 && recs[i].primary <= 13)
                            ch_count[recs[i].primary]++;
                        if (!recs[i].ssid[0]) continue;
                        int j;
                        for (j = 0; j < n; j++)
                            if (!strcmp(aps[j].ssid, (char *)recs[i].ssid)) break;
                        if (j < n) { /* same SSID: keep strongest */
                            if (recs[i].rssi > aps[j].rssi) {
                                aps[j].rssi = recs[i].rssi;
                                aps[j].ch = recs[i].primary;
                                aps[j].auth = recs[i].authmode;
                            }
                            continue;
                        }
                        if (n < WIFI_SCAN_MAX) {
                            strlcpy(aps[n].ssid, (char *)recs[i].ssid, 33);
                            aps[n].rssi = recs[i].rssi;
                            aps[n].ch = recs[i].primary;
                            aps[n].auth = recs[i].authmode;
                            n++;
                        } else { /* replace weakest if stronger */
                            int w = 0;
                            for (int k = 1; k < n; k++)
                                if (aps[k].rssi < aps[w].rssi) w = k;
                            if (recs[i].rssi > aps[w].rssi) {
                                strlcpy(aps[w].ssid, (char *)recs[i].ssid, 33);
                                aps[w].rssi = recs[i].rssi;
                                aps[w].ch = recs[i].primary;
                                aps[w].auth = recs[i].authmode;
                            }
                        }
                    }
                    for (int i = 0; i < n; i++) /* sort RSSI desc */
                        for (int j = i + 1; j < n; j++)
                            if (aps[j].rssi > aps[i].rssi) {
                                wifi_ap_t t = aps[i];
                                aps[i] = aps[j]; aps[j] = t;
                            }
                    wifi_lock();
                    memcpy(s_wifi_aps, aps, sizeof(s_wifi_aps));
                    memcpy(s_wifi_ch_count, ch_count, sizeof(s_wifi_ch_count));
                    s_wifi_n = n;
                    wifi_unlock();
                }
                heap_caps_free(recs);
            }
            ESP_LOGI(TAG, "wifi_scan stack high-water %u",
                     (unsigned)uxTaskGetStackHighWaterMark(NULL));
            for (int i = 0; i < 20 && charm_tool_mode() == 13; i++)
                vTaskDelay(pdMS_TO_TICKS(500));
        }
        /* Tool closed. If it was reopened while we were deciding to
         * exit (generation moved), keep scanning instead of clearing
         * task_on under the new open and leaving it with no task. */
        if (atomic_load(&s_wifi_gen) != gen && charm_tool_mode() == 13) {
            gen = atomic_load(&s_wifi_gen);
            continue;
        }
        atomic_store(&s_wifi_task_on, false);
        /* Re-check after clearing: a reopen that raced us either saw
         * task_on still true (and bumped gen) or starts a fresh task. */
        if (charm_tool_mode() == 13 &&
            !atomic_exchange(&s_wifi_task_on, true)) {
            gen = atomic_load(&s_wifi_gen);
            continue;
        }
        break;
    }
    vTaskDelete(NULL);
}
void charm_wifi_scan_start(void)
{
    atomic_fetch_add(&s_wifi_gen, 1);
    wifi_lock();
    s_wifi_n = -1;
    wifi_unlock();
    if (atomic_exchange(&s_wifi_task_on, true)) return; /* running task sees mode 13 */
    /* PSRAM stack: scan writes no flash. */
    if (xTaskCreateWithCaps(wifi_scan_task, "wifi_scan", 6144, NULL, 3,
                            NULL, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS &&
        xTaskCreate(wifi_scan_task, "wifi_scan", 6144, NULL, 3, NULL) != pdPASS)
        atomic_store(&s_wifi_task_on, false);
}
const char *charm_wifi_label(void)
{
    static char buf[640];
    wifi_ap_t aps[WIFI_SCAN_MAX];
    uint8_t ch_count[14];
    wifi_lock();
    int n = s_wifi_n;
    memcpy(aps, s_wifi_aps, sizeof(aps));
    memcpy(ch_count, s_wifi_ch_count, sizeof(ch_count));
    wifi_unlock();
    if (n < 0) {
        snprintf(buf, sizeof(buf), "Wi-Fi\nA procurar redes...");
        return buf;
    }
    int o = snprintf(buf, sizeof(buf), "Wi-Fi (%d redes)\n", n);
    for (int i = 0; i < n && o < (int)sizeof(buf) - 48; i++) {
        int bars = (aps[i].rssi + 90) / 5;
        if (bars < 0) bars = 0;
        if (bars > 10) bars = 10;
        char bar[11]; memset(bar, '#', bars); bar[bars] = 0;
        o += snprintf(buf + o, sizeof(buf) - o, "%-13.13s c%-2u %4d %s%s\n",
                      aps[i].ssid, aps[i].ch,
                      aps[i].rssi, bar,
                      aps[i].auth == WIFI_AUTH_OPEN ? " aberta" : "");
    }
    o += snprintf(buf + o, sizeof(buf) - o, "Canais:");
    for (int c = 1; c <= 13 && o < (int)sizeof(buf) - 16; c++)
        if (ch_count[c])
            o += snprintf(buf + o, sizeof(buf) - o, " %d:%u", c,
                          ch_count[c]);
    return buf;
}

/* ---------- tools drawer icons (drawn, not font symbols) ---------- */
/* 48x48 box centred at the top of each tile; label sits below it. */
static lv_obj_t *icon_box(lv_obj_t *btn)
{
    lv_obj_t *b = lv_obj_create(btn);
    lv_obj_set_size(b, 48, 48);
    lv_obj_align(b, LV_ALIGN_TOP_MID, 0, 2);
    lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    return b;
}
static void icon_line(lv_obj_t *b, int x1, int y1, int x2, int y2,
                      uint32_t color, int w)
{
    lv_point_precise_t *pts = lv_malloc(2 * sizeof(lv_point_precise_t));
    if (!pts) return;
    pts[0] = (lv_point_precise_t){x1, y1};
    pts[1] = (lv_point_precise_t){x2, y2};
    lv_obj_t *l = lv_line_create(b);
    lv_line_set_points(l, pts, 2);
    lv_obj_set_style_line_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_rounded(l, true, 0);
    lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
}
static void icon_disc(lv_obj_t *b, int cx, int cy, int r, uint32_t color,
                      bool filled)
{
    lv_obj_t *o = lv_obj_create(b);
    lv_obj_set_size(o, 2 * r, 2 * r);
    lv_obj_set_pos(o, cx - r, cy - r);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, filled ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_border_width(o, filled ? 0 : 3, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
}
static void icon_arc(lv_obj_t *b, int cx, int cy, int r, int start, int end,
                     uint32_t color)
{
    lv_obj_t *a = lv_arc_create(b);
    lv_obj_set_size(a, 2 * r, 2 * r);
    lv_obj_set_pos(a, cx - r, cy - r);
    lv_arc_set_rotation(a, 0);
    lv_arc_set_bg_angles(a, start, end);
    lv_arc_set_angles(a, start, end);
    lv_obj_set_style_arc_color(a, lv_color_hex(color), LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, lv_color_hex(color), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(a, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, 3, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(a, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_clear_flag(a, LV_OBJ_FLAG_CLICKABLE);
}
void charm_drawer_icon(lv_obj_t *btn, int mode, uint32_t color)
{
    lv_obj_t *b = icon_box(btn);
    switch (mode) {
    case 1: /* flashlight: body + head + rays */
        icon_line(b, 20, 44, 20, 28, color, 7);
        icon_line(b, 14, 28, 34, 28, color, 5);
        icon_line(b, 17, 28, 13, 16, color, 4);
        icon_line(b, 31, 28, 35, 16, color, 4);
        icon_line(b, 13, 16, 35, 16, color, 4);
        icon_line(b, 24, 12, 24, 4, color, 3);
        icon_line(b, 12, 13, 7, 6, color, 3);
        icon_line(b, 36, 13, 41, 6, color, 3);
        break;
    case 2: /* noise: speaker + sound arcs */
        icon_line(b, 8, 20, 18, 20, color, 5);
        icon_line(b, 8, 28, 18, 28, color, 5);
        icon_line(b, 18, 20, 30, 10, color, 5);
        icon_line(b, 18, 28, 30, 38, color, 5);
        icon_line(b, 30, 10, 30, 38, color, 5);
        icon_arc(b, 30, 24, 10, 300, 60, color);
        icon_arc(b, 30, 24, 16, 310, 50, color);
        break;
    case 3: /* steps: two footprints */
        icon_disc(b, 17, 16, 7, color, true);
        icon_disc(b, 17, 27, 4, color, true);
        icon_disc(b, 32, 27, 7, color, true);
        icon_disc(b, 32, 38, 4, color, true);
        break;
    case 5: /* breathing: expanding circles */
        icon_disc(b, 24, 24, 5, color, true);
        icon_disc(b, 24, 24, 12, color, false);
        icon_disc(b, 24, 24, 20, color, false);
        break;
    case 6: /* metronome: pyramid + pendulum */
        icon_line(b, 24, 6, 10, 42, color, 4);
        icon_line(b, 24, 6, 38, 42, color, 4);
        icon_line(b, 10, 42, 38, 42, color, 4);
        icon_line(b, 24, 40, 34, 14, color, 3);
        icon_disc(b, 34, 14, 4, color, true);
        break;
    case 8: /* radar: rings + sweep + blip */
        icon_disc(b, 24, 24, 20, color, false);
        icon_disc(b, 24, 24, 12, color, false);
        icon_line(b, 24, 24, 38, 10, color, 3);
        icon_disc(b, 33, 31, 3, color, true);
        icon_disc(b, 24, 24, 2, color, true);
        break;
    case 4: /* diagnostics: gear */
        icon_disc(b, 24, 24, 11, color, false);
        icon_disc(b, 24, 24, 4, color, true);
        for (int i = 0; i < 8; i++) {
            static const int dx[8] = {0, 10, 14, 10, 0, -10, -14, -10};
            static const int dy[8] = {-14, -10, 0, 10, 14, 10, 0, -10};
            icon_line(b, 24 + dx[i] * 3 / 4, 24 + dy[i] * 3 / 4,
                      24 + dx[i], 24 + dy[i], color, 5);
        }
        break;
    case 9: /* timer: clock face + hands */
        icon_disc(b, 24, 26, 17, color, false);
        icon_line(b, 24, 26, 24, 15, color, 4);
        icon_line(b, 24, 26, 32, 30, color, 4);
        icon_line(b, 18, 6, 30, 6, color, 4);
        icon_line(b, 24, 6, 24, 10, color, 4);
        break;
    case 12: /* camera: body + lens */
        icon_line(b, 6, 16, 42, 16, color, 4);
        icon_line(b, 6, 38, 42, 38, color, 4);
        icon_line(b, 6, 16, 6, 38, color, 4);
        icon_line(b, 42, 16, 42, 38, color, 4);
        icon_line(b, 16, 16, 20, 9, color, 4);
        icon_line(b, 20, 9, 30, 9, color, 4);
        icon_line(b, 30, 9, 34, 16, color, 4);
        icon_disc(b, 24, 27, 8, color, false);
        icon_disc(b, 24, 27, 3, color, true);
        break;
    case 13: /* wifi scan: arcs + dot */
        icon_arc(b, 24, 34, 20, 200, 340, color);
        icon_arc(b, 24, 34, 13, 200, 340, color);
        icon_arc(b, 24, 34, 6, 200, 340, color);
        icon_disc(b, 24, 38, 3, color, true);
        break;
    default: /* apps: four rounded squares */
        for (int i = 0; i < 4; i++) {
            lv_obj_t *s = lv_obj_create(b);
            lv_obj_set_size(s, 17, 17);
            lv_obj_set_pos(s, 5 + (i % 2) * 21, 5 + (i / 2) * 21);
            lv_obj_set_style_radius(s, 5, 0);
            lv_obj_set_style_bg_opa(s, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_color(s, lv_color_hex(color), 0);
            lv_obj_set_style_border_width(s, 3, 0);
            lv_obj_set_style_pad_all(s, 0, 0);
            lv_obj_clear_flag(s, LV_OBJ_FLAG_SCROLLABLE);
        }
        break;
    }
}

/* ---------- WASM app catalog on-device (dynamic, online) ---------- */
/* Apps are NOT embedded in the firmware (2026-12-30: app fixes must not
 * need a firmware OTA). The board fetches apps/catalog-manifest.json and
 * apps/<id>.wasm from the repo (raw.githubusercontent, cache-busted) and
 * installs into the SDK apps partition via its store queue. Installed
 * apps survive firmware OTA; a manifest sha256 different from the
 * installed one shows "update available". */
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_heap_caps.h"
#include "mbedtls/md.h"
#include "charm_catalog_abi.h"
#define CATALOG_MAX 40
#define CATALOG_BASE "https://raw.githubusercontent.com/Mafarricos/muse-charm-diy/main/"
#define CATALOG_APP_MAX_BYTES (256 * 1024) /* SDK APP_MAX_BYTES (patch 0015) */
typedef struct { char id[32]; char name[48]; char name_en[48];
                 char version[16]; char sha256[65]; uint32_t bytes; } cat_entry_t;
/* Shared catalog state: written by the load task (publish), install
 * task (status/progress) and UI task (rows/flags); every access goes
 * through s_cat_lock and readers work on snapshots, never on the live
 * arrays. The lock is only held for copies/snprintf, never across
 * network, store or LVGL calls. */
/* PSRAM (alocado no 1o uso), nao BSS: 8,6KB internos permanentes.
 * Base heap 33K de 847339b (RX5+mboxes32+stacks PSRAM) mantem-se na
 * config e ate reduziu mais; o que comeu o heap foi BSS novo do
 * catalogo. Objetivo: >=33K em uso (ordem Carlos 2026-12-30). */
static cat_entry_t *s_catalog;
static bool catalog_table_ensure(void)
{
    if (!s_catalog)
        s_catalog = heap_caps_calloc(CATALOG_MAX, sizeof(cat_entry_t),
                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return s_catalog != NULL;
}
static int s_catalog_n;
static unsigned s_catalog_gen; /* bumped on each publish */
static bool s_cat_installed[CATALOG_MAX];
static bool s_cat_update[CATALOG_MAX];
static char s_cat_status[160] = "";
static atomic_flag s_cat_lock = ATOMIC_FLAG_INIT;
static void cat_lock(void)
{
    while (atomic_flag_test_and_set_explicit(&s_cat_lock, memory_order_acquire)) vTaskDelay(pdMS_TO_TICKS(1)); /* yield: a spinning higher-prio UI task can starve the holder on its core (first-boot session stall) */
}
static void cat_unlock(void)
{
    atomic_flag_clear_explicit(&s_cat_lock, memory_order_release);
}
static void cat_status_set(const char *fmt, ...)
{
    char buf[sizeof(s_cat_status)];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    cat_lock();
    strlcpy(s_cat_status, buf, sizeof(s_cat_status));
    cat_unlock();
}
static void cat_status_copy(char *out, size_t cap)
{
    cat_lock();
    strlcpy(out, s_cat_status, cap);
    cat_unlock();
}
static bool cat_pt(void) { return strcmp(muse_lang_code(), "EN") != 0; }
static const char *cat_tr(const char *en, const char *pt)
{ return cat_pt() ? pt : en; }
static const char *cat_entry_name(const cat_entry_t *e)
{ return cat_pt() ? e->name : e->name_en; }
static int cat_count(void)
{
    cat_lock();
    int n = s_catalog_n;
    cat_unlock();
    return n;
}
static bool cat_snapshot(int i, cat_entry_t *out, bool *inst, bool *upd)
{
    cat_lock();
    bool ok = s_catalog && i >= 0 && i < s_catalog_n;
    if (ok) {
        *out = s_catalog[i];
        if (inst) *inst = s_cat_installed[i];
        if (upd) *upd = s_cat_update[i];
    }
    cat_unlock();
    return ok;
}
static lv_obj_t *s_cat_rows[CATALOG_MAX];
static lv_obj_t *s_cat_btns[CATALOG_MAX];
static lv_obj_t *s_cat_status_lbl;
static char s_cat_shown_status[160] = "\x01";
static atomic_int s_cat_busy_idx = -1;
static atomic_bool s_cat_busy;
static atomic_bool s_cat_loading;
static atomic_int s_cat_remove_idx = -1;
static int64_t s_cat_remove_deadline_us;
static atomic_bool s_cat_dirty; /* install/remove/load finished: redraw */
static int64_t s_cat_last_store_us;

/* fw-verify:catalog-pure:start */
/* Manifest entry validation: a malformed/hostile manifest must not
 * reach the store or the URL builder. id is a path segment and store
 * key, sha256 is compared as hex, bytes bounds every allocation. */
static bool cat_id_ok(const char *id)
{
    size_t n = strlen(id);
    if (n == 0 || n >= 32) return false;
    for (size_t i = 0; i < n; i++) {
        char c = id[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '-' || c == '_'))
            return false;
    }
    return true;
}
static bool cat_sha_ok(char *sha) /* normalises to lowercase in place */
{
    if (strlen(sha) != 64) return false;
    for (int i = 0; i < 64; i++) {
        char c = sha[i];
        if (c >= 'A' && c <= 'F') sha[i] = c = (char)(c - 'A' + 'a');
        if (!((c >= 'a' && c <= 'f') || (c >= '0' && c <= '9')))
            return false;
    }
    return true;
}
static bool cat_text_ok(const char *t, size_t max)
{
    size_t n = strlen(t);
    if (n == 0 || n > max) return false;
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)t[i] < 0x20) return false;
    return true;
}
/* In-place base64 decode: output is always behind input (3 bytes per
 * 4 chars), so the wasm ends up in the b64 buffer and the install
 * peak is ~1.33x the app instead of b64+wasm (~2.33x). Whitespace is
 * skipped, padding only at the end, exact output length required. */
static int cat_b64_val(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}
static bool cat_b64_decode_inplace(uint8_t *buf, size_t blen,
                                   size_t want, size_t *out_len)
{
    size_t o = 0;
    int vals[4], nv = 0;
    bool padded = false;
    for (size_t i = 0; i < blen; i++) {
        char c = (char)buf[i];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') continue;
        if (c == '=') { padded = true; vals[nv++] = -2; }
        else {
            if (padded) return false;
            int v = cat_b64_val(c);
            if (v < 0) return false;
            vals[nv++] = v;
        }
        if (nv == 4) {
            int pad = (vals[3] == -2) + (vals[2] == -2);
            if (vals[0] < 0 || vals[1] < 0 || pad > 2) return false;
            if (o + 3 - (size_t)pad > want) return false;
            buf[o++] = (uint8_t)((vals[0] << 2) | (vals[1] >> 4));
            if (pad < 2)
                buf[o++] = (uint8_t)(((vals[1] & 15) << 4) |
                                     ((vals[2] < 0 ? 0 : vals[2]) >> 2));
            if (pad < 1)
                buf[o++] = (uint8_t)(((vals[2] & 3) << 6) | vals[3]);
            nv = 0;
            if (pad) {
                /* only whitespace may follow padding */
                for (size_t j = i + 1; j < blen; j++) {
                    char d = (char)buf[j];
                    if (d != ' ' && d != '\t' && d != '\n' && d != '\r')
                        return false;
                }
                break;
            }
        }
    }
    if (nv != 0 || o != want) return false;
    *out_len = o;
    return true;
}
/* fw-verify:catalog-pure:end */

/* Re-read the store; true when installed/update flags changed.
 * install_bytes/remove are ASYNC (queued in the SDK store task), so
 * the row must follow the store, not the tap. Called throttled from
 * the tick (never per frame: store_list walks the apps partition). */
static bool catalog_cache_load(void)
{
    /* PSRAM, nao BSS: snap+tmp estaticos do PR #5 somavam ~17 KB de
     * RAM interna permanente e o heap interno caiu para 4K (sessao
     * Offline, HTTP_CONNECT tls=141, 2026-12-30). Tabelas do catalogo
     * vivem em PSRAM e libertam-se no fim. */
    charm_app_entry_t *list = heap_caps_malloc(
        sizeof(charm_app_entry_t) * CATALOG_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    cat_entry_t *snap = heap_caps_malloc(
        sizeof(cat_entry_t) * CATALOG_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!list || !snap) { heap_caps_free(list); heap_caps_free(snap); return false; }
    cat_lock();
    int cn = s_catalog_n;
    unsigned gen = s_catalog_gen;
    if (s_catalog) memcpy(snap, s_catalog, sizeof(cat_entry_t) * (size_t)cn); else cn = 0;
    cat_unlock();
    int n = muse_apps_store_list(list, CATALOG_MAX);
    if (n < 0) n = 0;
    if (n > CATALOG_MAX) n = CATALOG_MAX;
    bool changed = false;
    cat_lock();
    if (gen == s_catalog_gen && cn == s_catalog_n) {
        for (int i = 0; i < cn; i++) {
            bool inst = false, upd = false;
            for (int j = 0; j < n; j++)
                if (!strcmp(list[j].id, snap[i].id)) {
                    inst = true;
                    upd = strcmp(list[j].sha256, snap[i].sha256) != 0;
                }
            if (inst != s_cat_installed[i] || upd != s_cat_update[i]) {
                s_cat_installed[i] = inst; s_cat_update[i] = upd;
                changed = true;
            }
        }
    }
    cat_unlock();
    heap_caps_free(list); heap_caps_free(snap);
    s_cat_last_store_us = esp_timer_get_time();
    return changed;
}
static void catalog_row_text(int i)
{
    if (!s_cat_rows[i]) return;
    cat_entry_t e; bool inst = false, upd = false;
    if (!cat_snapshot(i, &e, &inst, &upd)) return;
    bool busy = (atomic_load(&s_cat_busy) &&
                 atomic_load(&s_cat_busy_idx) == i) ||
                atomic_load(&s_cat_remove_idx) == i;
    const char *st = busy ? cat_tr("Working...", "A trabalhar...")
        : upd ? cat_tr("Update - tap updates",
                       "Atualização - tocar atualiza")
        : inst ? cat_tr("Installed - tap opens",
                        "Instalada - tocar abre")
        : cat_tr("Not installed - tap installs", "Por instalar - tocar instala");
    lv_label_set_text_fmt(s_cat_rows[i], "%s %s\n%s", cat_entry_name(&e),
                          e.version, st);
}
static void catalog_refresh_rows(bool load_store)
{
    if (load_store) catalog_cache_load();
    int cn = cat_count();
    for (int i = 0; i < CATALOG_MAX; i++) {
        if (!s_cat_btns[i]) continue;
        if (i < cn) {
            lv_obj_clear_flag(s_cat_btns[i], LV_OBJ_FLAG_HIDDEN);
            catalog_row_text(i);
        } else lv_obj_add_flag(s_cat_btns[i], LV_OBJ_FLAG_HIDDEN);
    }
}
void charm_catalog_refresh(void) { catalog_refresh_rows(true); }
/* HTTPS GET into PSRAM, cache-busted. progress_cb(pct) optional.
 * (See git history: default http buffers, read to EOF, TTS/avatar
 * freed first, 3 attempts, exact stage/error kept for the status.) */
static char s_cat_fetch_err[128] = "";
static uint8_t *cat_fetch_once(const char *url, size_t cap, size_t *out_len,
                               void (*progress)(int))
{
    esp_http_client_config_t cfg = { .url = url, .timeout_ms = 12000,
        .crt_bundle_attach = esp_crt_bundle_attach };
    esp_http_client_handle_t http = esp_http_client_init(&cfg);
    if (!http) {
        snprintf(s_cat_fetch_err, sizeof(s_cat_fetch_err),
                 "init sem memoria heap %uK blk %uK",
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                 (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
        return NULL;
    }
    uint8_t *buf = NULL; size_t total = 0;
    esp_err_t open_err = esp_http_client_open(http, 0);
    if (open_err != ESP_OK) {
        int tls_code = 0, tls_flags = 0;
        esp_http_client_get_and_clear_last_tls_error(http, &tls_code, &tls_flags);
        snprintf(s_cat_fetch_err, sizeof(s_cat_fetch_err),
                 "open %s tls=%d/%d heap %uK blk %uK psram %uK",
                 esp_err_to_name(open_err), tls_code, tls_flags,
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                 (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    } else {
        int64_t clen = esp_http_client_fetch_headers(http);
        int status = esp_http_client_get_status_code(http);
        if (status != 200) {
            snprintf(s_cat_fetch_err, sizeof(s_cat_fetch_err),
                     "HTTP %d clen %lld", status, (long long)clen);
        } else if (clen > (int64_t)cap) {
            snprintf(s_cat_fetch_err, sizeof(s_cat_fetch_err),
                     "clen %lld > cap %u", (long long)clen, (unsigned)cap);
        } else {
            size_t room = clen > 0 ? (size_t)clen + 1 : 8192;
            if (room > cap + 1) room = cap + 1;
            buf = heap_caps_malloc(room, MALLOC_CAP_SPIRAM);
            if (!buf)
                snprintf(s_cat_fetch_err, sizeof(s_cat_fetch_err),
                         "psram sem %uB livres %uK", (unsigned)room,
                         (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
            int n;
            while (buf && total < cap &&
                   (n = esp_http_client_read(http, (char *)buf + total,
                                             (int)(room - 1 - total))) > 0) {
                total += (size_t)n;
                if (progress && clen > 0)
                    progress((int)(total * 100 / (size_t)clen));
                if (total + 1 >= room && total < cap) {
                    size_t want = room * 2;
                    if (want > cap + 1) want = cap + 1;
                    uint8_t *nb = heap_caps_realloc(buf, want, MALLOC_CAP_SPIRAM);
                    if (!nb) {
                        snprintf(s_cat_fetch_err, sizeof(s_cat_fetch_err),
                                 "psram realloc %uB em %uB", (unsigned)want,
                                 (unsigned)total);
                        heap_caps_free(buf); buf = NULL; total = 0;
                        break;
                    }
                    buf = nb; room = want;
                }
            }
            if (buf && clen > 0 && total < (size_t)clen) {
                snprintf(s_cat_fetch_err, sizeof(s_cat_fetch_err),
                         "leitura curta %u/%lld", (unsigned)total,
                         (long long)clen);
                heap_caps_free(buf); buf = NULL; total = 0;
            } else if (buf && total == 0) {
                snprintf(s_cat_fetch_err, sizeof(s_cat_fetch_err),
                         "resposta vazia clen %lld", (long long)clen);
                heap_caps_free(buf); buf = NULL;
            } else if (buf) {
                buf[total] = 0;
                s_cat_fetch_err[0] = '\0';
            }
        }
    }
    esp_http_client_close(http);
    esp_http_client_cleanup(http);
    if (buf && out_len) *out_len = total;
    return buf;
}
static uint8_t *cat_fetch(const char *url, size_t cap, size_t *out_len,
                          void (*progress)(int))
{
    charm_apps_exclusive(); /* free TTS ring + avatar buffers for TLS */
    for (int attempt = 1; attempt <= 3; attempt++) {
        uint8_t *buf = cat_fetch_once(url, cap, out_len, progress);
        if (buf) return buf;
        ESP_LOGW(TAG, "catalog fetch %d/3 falhou: %s (%s)",
                 attempt, s_cat_fetch_err, url);
        charm_log("catalogo fetch %d/3 %s", attempt, s_cat_fetch_err);
        if (attempt < 3) vTaskDelay(pdMS_TO_TICKS(attempt * 1000));
    }
    return NULL;
}
/* Value of "key" : "value" with optional whitespace around ':'. */
static const char *json_str_value(const char *obj, const char *key)
{
    char pat[24]; snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = obj;
    while ((p = strstr(p, pat)) != NULL) {
        const char *q = p + strlen(pat);
        while (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r') q++;
        if (*q == ':') {
            q++;
            while (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r') q++;
            if (*q == '"') return q + 1;
        }
        p += strlen(pat);
    }
    return NULL;
}
static bool json_field(const char *obj, const char *key, char *out, size_t cap)
{
    const char *p = json_str_value(obj, key);
    if (!p) return false;
    const char *e = strchr(p, '"');
    if (!e || (size_t)(e - p) >= cap) return false;
    memcpy(out, p, e - p); out[e - p] = 0;
    return true;
}
static void catalog_load_task(void *arg)
{
    (void)arg;
    char url[192];
    snprintf(url, sizeof(url), "%sapps/catalog-manifest.json?t=%lld",
             CATALOG_BASE, (long long)(esp_timer_get_time() / 1000000));
    size_t len = 0;
    uint8_t *buf = cat_fetch(url, 65536, &len, NULL);
    /* Parse into a private table; publish atomically under the lock
     * so the UI never sees a half-written catalog. */
    cat_entry_t *tmp = heap_caps_malloc(sizeof(cat_entry_t) * CATALOG_MAX,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    int n = 0;
    if (buf && tmp) {
        const char *p = (const char *)buf;
        while (n < CATALOG_MAX && (p = strstr(p, "\"id\"")) != NULL) {
            cat_entry_t e;
            memset(&e, 0, sizeof(e));
            const char *next = strstr(p + 4, "\"id\"");
            char obj[640];
            size_t olen = next ? (size_t)(next - p) : strlen(p);
            if (olen >= sizeof(obj)) olen = sizeof(obj) - 1;
            memcpy(obj, p, olen); obj[olen] = 0;
            if (json_field(obj, "id", e.id, sizeof(e.id)) &&
                json_field(obj, "name", e.name, sizeof(e.name)) &&
                json_field(obj, "sha256", e.sha256, sizeof(e.sha256))) {
                if (!json_field(obj, "name_en", e.name_en, sizeof(e.name_en)))
                    strlcpy(e.name_en, e.name, sizeof(e.name_en));
                if (!json_field(obj, "version", e.version, sizeof(e.version))) {
                    memcpy(e.version, e.sha256, 8); e.version[8] = 0;
                }
                const char *b = strstr(obj, "\"bytes\"");
                const char *colon = b ? strchr(b, ':') : NULL;
                long bytes = colon ? strtol(colon + 1, NULL, 10) : 0;
                e.bytes = bytes > 0 ? (uint32_t)bytes : 0;
                bool dup = false;
                for (int j = 0; j < n; j++)
                    if (!strcmp(tmp[j].id, e.id)) dup = true;
                if (!dup && cat_id_ok(e.id) && cat_sha_ok(e.sha256) &&
                    cat_text_ok(e.name, sizeof(e.name) - 1) &&
                    cat_text_ok(e.name_en, sizeof(e.name_en) - 1) &&
                    cat_text_ok(e.version, sizeof(e.version) - 1) &&
                    e.bytes >= 8 && e.bytes <= CATALOG_APP_MAX_BYTES)
                    tmp[n++] = e;
                else
                    ESP_LOGW(TAG, "catalogo: entrada invalida ignorada (%s)",
                             e.id[0] ? e.id : "?");
            }
            p += 4;
        }
        heap_caps_free(buf);
    }
    if (n > 0 && catalog_table_ensure()) {
        cat_lock();
        memcpy(s_catalog, tmp, sizeof(cat_entry_t) * (size_t)n);
        s_catalog_n = n;
        s_catalog_gen++;
        cat_unlock();
        cat_status_set(cat_tr("Catalog: %d apps", "Catálogo: %d apps"), n);
    } else {
        cat_status_set("%s: %s", cat_tr("Catalog error", "Erro catálogo"),
                       s_cat_fetch_err[0] ? s_cat_fetch_err : "parse 0 apps");
    }
    heap_caps_free(tmp);
    ESP_LOGI(TAG, "cat_load stack high-water %u",
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
    atomic_store(&s_cat_loading, false);
    atomic_store(&s_cat_dirty, true);
    vTaskDelete(NULL);
}
static void catalog_kick_load(void)
{
    if (atomic_exchange(&s_cat_loading, true)) return;
    cat_status_set("%s", cat_tr("Loading catalog...", "A carregar catálogo..."));
    /* PSRAM stack: loading writes no flash; an 8 KB internal stack
     * beside the session starved the TLS fetch on b9c034d. */
    if (xTaskCreateWithCaps(catalog_load_task, "cat_load", 8192, NULL, 3,
                            NULL, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS &&
        xTaskCreate(catalog_load_task, "cat_load", 8192, NULL, 3, NULL) != pdPASS) {
        atomic_store(&s_cat_loading, false);
        cat_status_set("%s", cat_tr("Error: out of memory", "Erro: sem memoria"));
    }
}
static char s_cat_progress_name[48];
static void catalog_progress(int pct)
{
    char name[sizeof(s_cat_progress_name)];
    cat_lock();
    strlcpy(name, s_cat_progress_name, sizeof(name));
    cat_unlock();
    cat_status_set("%s %d%%", name, pct);
}
static void catalog_install_task(void *arg)
{
    int i = (int)(intptr_t)arg;
    cat_entry_t e; /* snapshot: a catalog reload cannot move our target */
    if (!cat_snapshot(i, &e, NULL, NULL)) {
        atomic_store(&s_cat_busy_idx, -1);
        atomic_store(&s_cat_busy, false);
        atomic_store(&s_cat_dirty, true);
        vTaskDelete(NULL);
        return;
    }
    cat_lock();
    strlcpy(s_cat_progress_name, cat_entry_name(&e),
            sizeof(s_cat_progress_name));
    cat_unlock();
    char url[224];
    snprintf(url, sizeof(url), "%sapps/wasm-b64/%s.b64?t=%.8s",
             CATALOG_BASE, e.id, e.sha256);
    /* Fetch cap is the exact b64 size of the declared app (+ slack for
     * newlines), not a flat 400 KB. */
    size_t b64_cap = ((e.bytes + 2) / 3) * 4 + 1024;
    size_t blen = 0;
    uint8_t *buf = cat_fetch(url, b64_cap, &blen, catalog_progress);
    size_t len = 0;
    bool ok = false;
    if (buf && cat_b64_decode_inplace(buf, blen, e.bytes, &len) &&
        len >= 4 && !memcmp(buf, "\0asm", 4)) {
        uint8_t digest[32]; char hex[65];
        mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), buf, len, digest);
        for (int k = 0; k < 32; k++) snprintf(hex + k * 2, 3, "%02x", digest[k]);
        if (!strcmp(hex, e.sha256)) {
            charm_origin_t o = { .from = 2 };
            ok = muse_apps_store_install_bytes(&o, e.id, e.name, "", "",
                                               buf, len);
            if (ok) {
                buf = NULL; /* store owns it now */
                /* Queued is not installed: wait until the store lists
                 * this id with the manifest sha (install or update). */
                ok = false;
                charm_app_entry_t *list = heap_caps_malloc(
                    sizeof(charm_app_entry_t) * CATALOG_MAX,
                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                for (int wait = 0; list && wait < 75 && !ok; wait++) {
                    int n = muse_apps_store_list(list, CATALOG_MAX);
                    for (int j = 0; j < n && j < CATALOG_MAX; j++)
                        if (!strcmp(list[j].id, e.id) &&
                            !strcmp(list[j].sha256, e.sha256))
                            ok = true;
                    if (!ok) vTaskDelay(pdMS_TO_TICKS(200));
                }
                heap_caps_free(list);
                if (!ok)
                    cat_status_set("%s", cat_tr("Error: store did not confirm",
                                                "Erro: loja não confirmou"));
            }
        } else {
            cat_status_set("%s", cat_tr("Error: hash mismatch",
                                        "Erro: hash nao confere"));
        }
    }
    if (ok)
        cat_status_set(cat_tr("%s installed", "%s instalada"),
                       cat_entry_name(&e));
    else {
        char st[sizeof(s_cat_status)];
        cat_status_copy(st, sizeof(st));
        if (!st[0] || strstr(st, "%") ||
            strstr(st, cat_tr("Downloading", "A descarregar")))
            cat_status_set(cat_tr("Error installing %s", "Erro a instalar %s"),
                           cat_entry_name(&e));
    }
    if (buf) heap_caps_free(buf);
    ESP_LOGI(TAG, "cat_install stack high-water %u",
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
    atomic_store(&s_cat_busy_idx, -1);
    atomic_store(&s_cat_busy, false);
    atomic_store(&s_cat_dirty, true); /* tick redraws the row at once */
    vTaskDelete(NULL);
}
static bool catalog_busy_blocked(void)
{
    if (atomic_load(&s_cat_busy) || atomic_load(&s_cat_loading) ||
        atomic_load(&s_cat_remove_idx) >= 0) {
        cat_status_set("%s", cat_tr("Wait for the current operation...",
                                    "Espera pela operação atual..."));
        atomic_store(&s_cat_dirty, true);
        return true;
    }
    return false;
}
static void catalog_remove_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    cat_entry_t entry; bool inst = false;
    if (!cat_snapshot(i, &entry, &inst, NULL) || !inst) return;
    /* Never remove under an install/load (or another remove): the
     * store queue would race the install confirm loop. */
    if (catalog_busy_blocked()) return;
    charm_origin_t o = { .from = 2 };
    bool ok = muse_apps_store_remove(&o, entry.id);
    cat_status_set(ok ? cat_tr("%s removed", "%s removida")
                      : cat_tr("Error removing %s", "Erro a remover %s"),
                   cat_entry_name(&entry));
    if (ok) {
        /* Async in the store: tick polls (throttled) until the row
         * flips or the deadline passes. */
        atomic_store(&s_cat_remove_idx, i);
        s_cat_remove_deadline_us = esp_timer_get_time() + 15 * 1000000LL;
    }
    atomic_store(&s_cat_dirty, true);
    catalog_row_text(i);
}
static void catalog_row_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    cat_entry_t entry; bool inst = false, upd = false;
    if (!cat_snapshot(i, &entry, &inst, &upd)) return;
    if (inst && !upd) {
        if (atomic_load(&s_cat_busy) ||
            atomic_load(&s_cat_remove_idx) >= 0) {
            catalog_busy_blocked();
            return;
        }
        charm_origin_t o = { .from = 2 };
        cat_status_set(cat_tr("Opening %s...", "A abrir %s..."),
                       cat_entry_name(&entry));
        charm_tool_close_cb(NULL);
        if (!muse_apps_store_open(&o, entry.id)) {
            cat_status_set(cat_tr("Error opening %s", "Erro a abrir %s"),
                           cat_entry_name(&entry));
            charm_tool_open(11);
        } else {
            char st[sizeof(s_cat_status)];
            cat_status_copy(st, sizeof(st));
            muse_state_set_caption("%s", st);
            cat_status_set("%s", "");
        }
        return;
    }
    if (catalog_busy_blocked()) return;
    if (atomic_exchange(&s_cat_busy, true)) return;
    atomic_store(&s_cat_busy_idx, i);
    cat_status_set(cat_tr("Downloading %s...", "A descarregar %s..."),
                   cat_entry_name(&entry));
    catalog_row_text(i);
    /* Internal stack, NOT PSRAM: install writes LittleFS/flash. */
    if (xTaskCreate(catalog_install_task, "cat_install", 8192,
                    (void *)(intptr_t)i, 3, NULL) != pdPASS) {
        atomic_store(&s_cat_busy_idx, -1);
        atomic_store(&s_cat_busy, false);
        cat_status_set("%s", cat_tr("Error: out of memory", "Erro: sem memoria"));
        catalog_row_text(i);
    }
}
void charm_catalog_tick(void)
{
    if (!s_cat_status_lbl) return;
    bool dirty = atomic_exchange(&s_cat_dirty, false);
    char status[sizeof(s_cat_status)];
    cat_status_copy(status, sizeof(status));
    /* store_list at most every 2 s (500 ms while a remove confirms),
     * not per frame; dirty/status changes redraw immediately. */
    int64_t now = esp_timer_get_time();
    int64_t poll_us = atomic_load(&s_cat_remove_idx) >= 0 ? 500000 : 2000000;
    bool store_changed = false;
    if (cat_count() > 0 && (dirty || now - s_cat_last_store_us >= poll_us))
        store_changed = catalog_cache_load();
    if (atomic_load(&s_cat_remove_idx) >= 0) {
        cat_entry_t e; bool inst = true;
        int ri = atomic_load(&s_cat_remove_idx);
        if (!cat_snapshot(ri, &e, &inst, NULL) || !inst ||
            now > s_cat_remove_deadline_us) {
            atomic_store(&s_cat_remove_idx, -1);
            dirty = true;
        }
    }
    if (!dirty && !store_changed &&
        !strcmp(s_cat_shown_status, status)) return;
    strlcpy(s_cat_shown_status, status, sizeof(s_cat_shown_status));
    lv_label_set_text(s_cat_status_lbl, status);
    if (!atomic_load(&s_cat_busy) && !atomic_load(&s_cat_loading))
        catalog_refresh_rows(false); /* store already polled above */
    else {
        int cn = cat_count();
        for (int i = 0; i < cn; i++) catalog_row_text(i);
    }
}
lv_obj_t *charm_catalog_build(lv_obj_t *root)
{
    cat_status_set("%s", "");
    s_cat_shown_status[0] = '\x01'; s_cat_shown_status[1] = '\0';
    lv_obj_t *grid = lv_obj_create(root);
    lv_obj_set_size(grid, 466, 466);
    lv_obj_set_pos(grid, 0, 0);
    lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(grid, 0, 0);
    lv_obj_set_style_pad_all(grid, 0, 0);
    lv_obj_clear_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *title = lv_label_create(grid);
    lv_label_set_text(title, "Apps");
    lv_obj_set_style_text_font(title, muse_lang_montserrat(&lv_font_montserrat_20), 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0x9fd8e8), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 24);
    {
      extern void charm_tool_close_cb(void *);
      lv_obj_t *back = lv_btn_create(grid);
      lv_obj_set_size(back, 200, 56); lv_obj_set_pos(back, 133, 398);
      lv_obj_set_style_radius(back, 28, 0);
      lv_obj_set_style_bg_color(back, lv_color_hex(0x22d3ee), 0);
      lv_obj_set_style_border_color(back, lv_color_hex(0x6ea8f2), 0);
      lv_obj_set_style_border_width(back, 3, 0);
      lv_obj_set_style_pad_all(back, 0, 0);
      lv_obj_clear_flag(back, LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_add_event_cb(back, (lv_event_cb_t)charm_tool_close_cb,
                          LV_EVENT_CLICKED, NULL);
      lv_obj_t *bl = lv_label_create(back);
      lv_label_set_text(bl, cat_tr("<  Back", "<  Voltar"));
      lv_obj_set_style_text_font(bl, muse_lang_montserrat(&lv_font_montserrat_20), 0);
      lv_obj_set_style_text_color(bl, lv_color_hex(0x06202b), 0);
      lv_obj_center(bl);
    }
    lv_obj_t *scroll = lv_obj_create(grid);
    lv_obj_set_size(scroll, 340, 296); lv_obj_set_pos(scroll, 63, 56);
    lv_obj_set_style_bg_opa(scroll, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(scroll, 0, 0);
    lv_obj_set_style_pad_all(scroll, 0, 0);
    lv_obj_set_flex_flow(scroll, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(scroll, 5, 0);
    for (int i = 0; i < CATALOG_MAX; i++) {
        lv_obj_t *btn = lv_btn_create(scroll);
        lv_obj_set_size(btn, 330, 38);
        lv_obj_set_style_radius(btn, 14, 0);
        lv_obj_set_style_bg_color(btn, lv_color_hex(0x10161d), 0);
        lv_obj_set_style_border_color(btn, lv_color_hex(0x6ea8f2), 0);
        lv_obj_set_style_border_width(btn, 2, 0);
        lv_obj_set_style_pad_all(btn, 0, 0);
        lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(btn, catalog_row_cb, LV_EVENT_CLICKED,
                            (void *)(intptr_t)i);
        lv_obj_add_event_cb(btn, catalog_remove_cb, LV_EVENT_LONG_PRESSED,
                            (void *)(intptr_t)i);
        s_cat_btns[i] = btn;
        s_cat_rows[i] = lv_label_create(btn);
        lv_obj_set_style_text_font(s_cat_rows[i],
            muse_lang_montserrat(&lv_font_montserrat_16), 0);
        lv_obj_set_style_text_align(s_cat_rows[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(s_cat_rows[i], lv_color_hex(0xcfe8f2), 0);
        lv_obj_center(s_cat_rows[i]);
        lv_obj_add_flag(btn, LV_OBJ_FLAG_HIDDEN);
    }
    s_cat_status_lbl = lv_label_create(grid);
    lv_obj_set_style_text_font(s_cat_status_lbl,
        muse_lang_montserrat(&lv_font_montserrat_16), 0);
    lv_obj_set_style_text_color(s_cat_status_lbl, lv_color_hex(0xf2e14e), 0);
    lv_obj_set_style_text_align(s_cat_status_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_cat_status_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(s_cat_status_lbl, 320);
    lv_obj_align(s_cat_status_lbl, LV_ALIGN_TOP_MID, 0, 360);
    {
        char st[sizeof(s_cat_status)];
        cat_status_copy(st, sizeof(st));
        lv_label_set_text(s_cat_status_lbl, st);
        strlcpy(s_cat_shown_status, st, sizeof(s_cat_shown_status));
    }
    charm_catalog_refresh();   /* installed state even before fetch lands */
    catalog_kick_load();       /* dynamic manifest, anti-cache */
    return grid;
}
const char *charm_catalog_status(void)
{
    static char snapshot[sizeof(s_cat_status)];
    cat_status_copy(snapshot, sizeof(snapshot));
    return snapshot;
}

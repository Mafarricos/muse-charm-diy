/*
 * google_tts.c - muse_tts_provider_t backed by Google Translate TTS.
 *
 * How it fits the SDK contract (components/muse/muse_tts.h):
 *   - start(text): copies the reply, splits it into <=180-character
 *     chunks (the endpoint's per-request ceiling) and wakes the fetch
 *     task. Never blocks the session task.
 *   - The fetch task GETs each chunk from translate_tts in order and
 *     pushes the MP3 bytes into a ring buffer (PSRAM when available).
 *     Concatenated MP3 frames from consecutive chunks decode as one
 *     stream, which is how every client of this endpoint plays long
 *     text.
 *   - read()/state(): drain the ring; DONE once every chunk arrived,
 *     FAILED if a fetch died. If the first chunk fails before any
 *     audio, the session shows the reply in silence instead.
 *   - cancel(): bumps a generation counter; the fetch task drops
 *     whatever it was doing and its bytes are never handed out.
 *
 * One request is active at a time, as the contract requires.
 */
#include "google_tts.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "google_tts_text.h"
#include "muse_tts.h"

#ifndef CONFIG_MUSE_GOOGLE_TTS_LANG
#define CONFIG_MUSE_GOOGLE_TTS_LANG "pt-PT"
#endif

static const char *TAG = "google_tts";

/* ~4 s of the endpoint's ~64 kbit/s MP3. The producer blocks when the
 * ring is full, so long replies stream instead of needing to fit.
 * 32K, not 128K: PSRAM free in use is ~44K and WASM apps need room. */
#define RING_SIZE (16 * 1024) /* ~2 s MP3, streams; frees 16K PSRAM for WASM launch */
#define HTTP_READ_CHUNK 4096
#define FETCH_TASK_STACK 8192
#define FETCH_TASK_PRIO 5

typedef struct {
    SemaphoreHandle_t lock;
    TaskHandle_t task;
    uint8_t *ring;
    size_t ring_size; /* 16K, or 8K/4K when PSRAM is fragmented after an app */
    size_t head; /* next byte to read */
    size_t tail; /* next byte to write */
    size_t used;
    char *text;          /* owned copy of the reply being spoken */
    uint32_t generation; /* bumped by start()/cancel() */
    muse_tts_state_t state;
    bool any_audio;      /* at least one byte reached the ring */
    bool fetching;       /* fetch task owns a reply (release waits) */
    bool registered;     /* provider handed to muse_tts_set_provider */
} google_tts_t;

static google_tts_t s_tts;
/* Serialises register/start-recreate/release so a ring is never freed
 * while start() is recreating it (or vice versa). The fetch task never
 * takes it, so release can wait for the fetch to go idle under it. */
static atomic_flag s_lifecycle = ATOMIC_FLAG_INIT;
static void lifecycle_lock(void)
{
    while (atomic_flag_test_and_set_explicit(&s_lifecycle,
                                             memory_order_acquire))
        vTaskDelay(pdMS_TO_TICKS(1));
}
static void lifecycle_unlock(void)
{
    atomic_flag_clear_explicit(&s_lifecycle, memory_order_release);
}

/* ---- ring buffer (call with lock held unless noted) ---- */

static size_t ring_write_locked(const uint8_t *data, size_t len)
{
    size_t space = s_tts.ring_size - s_tts.used;
    if (len > space) len = space;
    size_t first = s_tts.ring_size - s_tts.tail;
    if (first > len) first = len;
    memcpy(s_tts.ring + s_tts.tail, data, first);
    if (len > first) memcpy(s_tts.ring, data + first, len - first);
    s_tts.tail = (s_tts.tail + len) % s_tts.ring_size;
    s_tts.used += len;
    if (len) s_tts.any_audio = true;
    return len;
}

/* Pushes all of `data`, waiting for the consumer to drain. Returns false
 * if the generation moved on (cancelled / superseded) while waiting. */
static bool ring_push_all(const uint8_t *data, size_t len, uint32_t generation)
{
    size_t done = 0;
    while (done < len) {
        xSemaphoreTake(s_tts.lock, portMAX_DELAY);
        if (generation != s_tts.generation || !s_tts.ring) {
            xSemaphoreGive(s_tts.lock);
            return false;
        }
        done += ring_write_locked(data + done, len - done);
        xSemaphoreGive(s_tts.lock);
        if (done < len) vTaskDelay(pdMS_TO_TICKS(20));
    }
    return true;
}

static bool generation_current(uint32_t generation)
{
    xSemaphoreTake(s_tts.lock, portMAX_DELAY);
    bool current = generation == s_tts.generation;
    xSemaphoreGive(s_tts.lock);
    return current;
}

static void set_state(uint32_t generation, muse_tts_state_t state)
{
    xSemaphoreTake(s_tts.lock, portMAX_DELAY);
    if (generation == s_tts.generation) s_tts.state = state;
    xSemaphoreGive(s_tts.lock);
}

/* ---- fetching ---- */

/* GETs one chunk and streams its MP3 into the ring.
 * Returns false on any failure or cancellation. */
static bool fetch_chunk(const char *chunk, size_t chunk_len, uint32_t generation)
{
    char url[2600];
    if (google_tts_build_url(CONFIG_MUSE_GOOGLE_TTS_LANG, chunk, chunk_len,
                             url, sizeof(url)) == 0) {
        ESP_LOGW(TAG, "chunk does not fit URL buffer (%u bytes)",
                 (unsigned)chunk_len);
        return false;
    }

    esp_http_client_config_t config = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 10000,
        /* The endpoint rate-limits (HTTP 429) clients without a
         * browser-like User-Agent. */
        .user_agent = "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 "
                      "(KHTML, like Gecko) Chrome/120.0 Safari/537.36",
    };
    esp_http_client_handle_t http = esp_http_client_init(&config);
    if (!http) return false;

    bool ok = false;
    esp_err_t err = esp_http_client_open(http, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "open failed: %s", esp_err_to_name(err));
        goto out;
    }
    int64_t content_length = esp_http_client_fetch_headers(http);
    int status = esp_http_client_get_status_code(http);
    if (status != 200) {
        ESP_LOGW(TAG, "translate_tts answered HTTP %d", status);
        goto out;
    }
    (void)content_length;

    uint8_t *buf = heap_caps_malloc(HTTP_READ_CHUNK, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) buf = malloc(HTTP_READ_CHUNK);
    if (!buf) goto out;
    ok = true;
    for (;;) {
        if (!generation_current(generation)) {
            ok = false;
            break;
        }
        int n = esp_http_client_read(http, (char *)buf, HTTP_READ_CHUNK);
        if (n < 0) {
            ESP_LOGW(TAG, "read failed");
            ok = false;
            break;
        }
        if (n == 0) {
            if (esp_http_client_is_complete_data_received(http)) break;
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        if (!ring_push_all(buf, (size_t)n, generation)) {
            ok = false;
            break;
        }
    }
    heap_caps_free(buf);
out:
    esp_http_client_close(http);
    esp_http_client_cleanup(http);
    return ok;
}

static void fetch_task(void *arg)
{
    (void)arg;
    for (;;) {
        /* Sleep until start() hands over a reply. */
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        xSemaphoreTake(s_tts.lock, portMAX_DELAY);
        char *text = s_tts.text;
        s_tts.text = NULL;
        uint32_t generation = s_tts.generation;
        s_tts.fetching = text != NULL;
        xSemaphoreGive(s_tts.lock);
        if (!text) continue;

        bool ok = true;
        size_t pos = 0;
        int chunks = 0;
        while (ok && text[pos]) {
            size_t offset = 0;
            size_t len = google_tts_next_chunk(text + pos,
                                               GOOGLE_TTS_MAX_CHUNK_CHARS,
                                               &offset);
            if (len == 0) break;
            ok = fetch_chunk(text + pos + offset, len, generation);
            pos += offset + len;
            chunks++;
        }
        free(text);
        xSemaphoreTake(s_tts.lock, portMAX_DELAY);
        s_tts.fetching = false;
        xSemaphoreGive(s_tts.lock);
        ESP_LOGI(TAG, "fetch stack high-water %u",
                 (unsigned)uxTaskGetStackHighWaterMark(NULL));

        if (!generation_current(generation)) continue; /* superseded */
        if (ok && chunks > 0) {
            ESP_LOGI(TAG, "reply fetched (%d chunk(s))", chunks);
            set_state(generation, MUSE_TTS_DONE);
        } else {
            ESP_LOGW(TAG, "fetch failed; reply falls back to captions");
            set_state(generation, MUSE_TTS_FAILED);
        }
    }
}

/* ---- muse_tts_provider_t ---- */

static bool ensure_resources_locked(void); /* lifecycle held */

static bool tts_start(const char *text)
{
    if (!text || !text[0]) return false;
    /* After google_tts_release() freed the ring for an app/OTA, the
     * next reply recreates ring/task and re-registers the provider
     * instead of TTS staying dead until reboot (audit critical). */
    lifecycle_lock();
    bool ready = ensure_resources_locked();
    lifecycle_unlock();
    if (!ready) return false;
    size_t text_len = strlen(text) + 1;
    char *copy = malloc(text_len);
    if (copy) memcpy(copy, text, text_len);
    if (!copy) return false;

    xSemaphoreTake(s_tts.lock, portMAX_DELAY);
    free(s_tts.text); /* a queued-but-unfetched reply is replaced */
    s_tts.text = copy;
    s_tts.generation++;
    s_tts.head = s_tts.tail = s_tts.used = 0;
    s_tts.any_audio = false;
    s_tts.state = MUSE_TTS_RUNNING;
    xSemaphoreGive(s_tts.lock);

    xTaskNotifyGive(s_tts.task);
    return true;
}

static size_t tts_read(uint8_t *buf, size_t len)
{
    if (!s_tts.lock || !buf) return 0;
    xSemaphoreTake(s_tts.lock, portMAX_DELAY);
    if (!s_tts.ring) { xSemaphoreGive(s_tts.lock); return 0; }
    if (len > s_tts.used) len = s_tts.used;
    size_t first = s_tts.ring_size - s_tts.head;
    if (first > len) first = len;
    memcpy(buf, s_tts.ring + s_tts.head, first);
    if (len > first) memcpy(buf + first, s_tts.ring, len - first);
    s_tts.head = (s_tts.head + len) % s_tts.ring_size;
    s_tts.used -= len;
    xSemaphoreGive(s_tts.lock);
    return len;
}

static muse_tts_state_t tts_state(void)
{
    if (!s_tts.lock) return MUSE_TTS_IDLE;
    xSemaphoreTake(s_tts.lock, portMAX_DELAY);
    muse_tts_state_t state = s_tts.state;
    xSemaphoreGive(s_tts.lock);
    return state;
}

static void tts_cancel(void)
{
    if (!s_tts.lock) return;
    xSemaphoreTake(s_tts.lock, portMAX_DELAY);
    s_tts.generation++;
    free(s_tts.text);
    s_tts.text = NULL;
    s_tts.head = s_tts.tail = s_tts.used = 0;
    s_tts.any_audio = false;
    s_tts.state = MUSE_TTS_IDLE;
    xSemaphoreGive(s_tts.lock);
}

static const muse_tts_provider_t s_provider = {
    .start = tts_start,
    .read = tts_read,
    .state = tts_state,
    .cancel = tts_cancel,
};

/* Lifecycle held. Creates whatever is missing (lock, ring, task) and
 * (re-)registers the provider. Partial failure leaves no dangling
 * task/ring and the next call retries. */
static bool ensure_resources_locked(void)
{
    if (!s_tts.lock) s_tts.lock = xSemaphoreCreateMutex();
    if (!s_tts.lock) return false;
    if (!s_tts.ring) {
        /* After a WASM app, PSRAM is fragmented and the avatar has
         * re-taken its buffers: a flat 16K realloc can fail and the
         * reply goes silent (board 2026-12-30, app -> push-to-talk
         * text only). Shrink the ring, and free avatar buffers to
         * make room before giving up; avatar re-syncs later. */
        static const size_t sizes[] = { RING_SIZE, 8 * 1024, 4 * 1024 };
        for (int pass = 0; pass < 2 && !s_tts.ring; pass++) {
            for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
                s_tts.ring = heap_caps_malloc(sizes[i],
                                              MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                if (s_tts.ring) { s_tts.ring_size = sizes[i]; break; }
            }
            if (!s_tts.ring && pass == 0) {
                extern bool muse_avatar_motion_frees(size_t);
                muse_avatar_motion_frees(128 * 1024);
            }
        }
        if (!s_tts.ring) {
            s_tts.ring = heap_caps_malloc(4 * 1024, MALLOC_CAP_8BIT);
            if (s_tts.ring) s_tts.ring_size = 4 * 1024;
        }
        if (!s_tts.ring) {
            ESP_LOGE(TAG, "no memory for TTS ring (psram %uK blk %uK); replies stay text-only",
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                     (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
            return false;
        }
        ESP_LOGI(TAG, "TTS ring %uK psram %uK", (unsigned)(s_tts.ring_size / 1024),
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
        xSemaphoreTake(s_tts.lock, portMAX_DELAY);
        s_tts.head = s_tts.tail = s_tts.used = 0;
        s_tts.any_audio = false;
        s_tts.state = MUSE_TTS_IDLE;
        xSemaphoreGive(s_tts.lock);
    }
    if (!s_tts.task) {
        /* Stack in PSRAM: internal heap runs ~17 KB free on this board;
         * code/rodata already execute from PSRAM (board sdkconfig), and
         * this task never writes flash/NVS, so its stack is never
         * accessed with the cache disabled. */
        if (xTaskCreateWithCaps(fetch_task, "google_tts", FETCH_TASK_STACK,
                                NULL, FETCH_TASK_PRIO, &s_tts.task,
                                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS &&
            xTaskCreate(fetch_task, "google_tts", FETCH_TASK_STACK, NULL,
                        FETCH_TASK_PRIO, &s_tts.task) != pdPASS) {
            s_tts.task = NULL;
            ESP_LOGE(TAG, "could not start fetch task; replies stay text-only");
            return false;
        }
    }
    muse_tts_set_provider(&s_provider); /* idempotent re-register */
    if (!s_tts.registered) {
        s_tts.registered = true;
        ESP_LOGI(TAG, "Google TTS provider registered (lang %s)",
                 CONFIG_MUSE_GOOGLE_TTS_LANG);
    }
    return true;
}

void google_tts_register(void)
{
    lifecycle_lock();
    (void)ensure_resources_locked();
    lifecycle_unlock();
}

/* Free the ring for an exclusive app/OTA/catalog fetch WITHOUT killing
 * TTS: the task, lock and provider registration survive, and the next
 * tts_start() recreates the ring (ensure_resources_locked). Never
 * vTaskDelete()s a task that may be inside esp_http_client_*, and never
 * frees the ring under an active fetch: cancel bumps the generation,
 * then we wait (bounded by the 10 s HTTP timeout + margin) for the
 * fetch task to report idle; if it somehow does not, the ring is kept
 * rather than risking use-after-free. */
void google_tts_release(void)
{
    lifecycle_lock();
    if (!s_tts.lock) { lifecycle_unlock(); return; }
    tts_cancel();
    bool idle = false;
    for (int i = 0; i < 1300 && !idle; i++) { /* up to ~13 s */
        xSemaphoreTake(s_tts.lock, portMAX_DELAY);
        idle = !s_tts.fetching;
        xSemaphoreGive(s_tts.lock);
        if (!idle) vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (!idle) {
        ESP_LOGW(TAG, "release: fetch still active, keeping ring");
        lifecycle_unlock();
        return;
    }
    xSemaphoreTake(s_tts.lock, portMAX_DELAY);
    heap_caps_free(s_tts.ring); s_tts.ring = NULL; s_tts.ring_size = 0; /* freed with the lock held */
    free(s_tts.text); s_tts.text = NULL;
    s_tts.used = s_tts.head = s_tts.tail = 0;
    s_tts.any_audio = false;
    s_tts.state = MUSE_TTS_IDLE;
    xSemaphoreGive(s_tts.lock);
    lifecycle_unlock();
}

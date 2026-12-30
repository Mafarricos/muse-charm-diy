/* Metrónomo — 40 a 208 BPM, compasso 2/3/4/6, acento no primeiro tempo.
 * Toque: arranca/para. Arrastar cima/baixo: BPM. Esquerda/direita: compasso.
 * Som pelo altifalante (device "speaker") e pulso visual no ecrã.
 * Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"metronomo\",\"title\":\"Metronome\","
                "\"icon\":\"music\",\"color\":\"orange\",\"uses\":[\"speaker\"]}");

static const int32_t beats_options[4] = {2, 3, 4, 6};
static int32_t pulse, bpm_label, beats_label;
static int32_t bpm = 100, beats_idx = 2, beat, running, speaker;
static int32_t next_at_ms, frac;  /* deadline absoluto do próximo tempo */

static void draw(void)
{
    char buf[16];
    fmt_int(buf, bpm);
    ui_set_text(bpm_label, P_TEXT, buf);
    char bbuf[24], num[12];
    int32_t n = 0;
    fmt_int(num, beats_options[beats_idx]);
    const char *p = num;
    while (*p) bbuf[n++] = *p++;
    const char *suf = running ? T(" beats") : T(" beats - tap");
    while (*suf) bbuf[n++] = *suf++;
    bbuf[n] = '\0';
    ui_set_text(beats_label, P_TEXT, bbuf);
}

static void tick(void)
{
    int32_t accent = beat == 0;
    ui_set(pulse, P_BG_COLOR, accent ? COL_AMBER : COL_TEAL);
    ui_set(pulse, P_WIDTH, accent ? 90 : 64);
    ui_set(pulse, P_HEIGHT, accent ? 90 : 64);
    if (speaker > 0) {
        float p[3] = {accent ? 1568.0f : 1046.0f, 90.0f, 90.0f};
        dev_call(speaker, DEV_SPEAKER_TONE, p, sizeof p, "");
    }
    beat = (beat + 1) % beats_options[beats_idx];
    /* Deadline absoluto com resto fracionário: agendar 60000/bpm a
     * partir de cada tick acumulava a latência e o truncamento. */
    int32_t now = sys_millis();
    if (next_at_ms == 0) next_at_ms = now;
    frac += 60000 % bpm;
    next_at_ms += 60000 / bpm + frac / bpm;
    frac %= bpm;
    int32_t delay = next_at_ms - now;
    if (delay < 10) {  /* atrasado demais: rebaseia em vez de disparar já */
        next_at_ms = now + 60000 / bpm;
        delay = 60000 / bpm;
    }
    sys_timer(1, delay, 0);
    sys_timer(2, 120, 0);
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    pulse = ui_create(W_OBJ, UI_ROOT);
    ui_set(pulse, P_WIDTH, 64);
    ui_set(pulse, P_HEIGHT, 64);
    ui_set(pulse, P_RADIUS, RADIUS_CIRCLE);
    ui_set(pulse, P_BG_COLOR, COL_TRACK);
    ui_set(pulse, P_CLICKABLE, 0);
    ui_align(pulse, ALIGN_CENTER, 0, -70);
    bpm_label = make_label(UI_ROOT, "100", FONT_48, COL_TEXT, 30);
    make_label(UI_ROOT, "BPM", FONT_14, COL_DIM, 78);
    beats_label = make_label(UI_ROOT, "", FONT_16, COL_DIM, 112);
    speaker = dev_find(DEV_SPEAKER);
    sys_frame_rate(10);
    sys_keep_awake(1);
    draw();
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    (void)b;
    if (type == EV_TIMER && a == 1 && running) {
        tick();
    } else if (type == EV_TIMER && a == 2) {
        ui_set(pulse, P_BG_COLOR, COL_TRACK);
    } else if (type == EV_TOUCH_DOWN) {
        running = !running;
        if (running) {
            beat = 0;
            next_at_ms = 0;
            frac = 0;
            tick();
        } else {
            sys_timer_stop(1);
            sys_timer_stop(2);
            ui_set(pulse, P_BG_COLOR, COL_TRACK);
        }
        draw();
    } else if (type == EV_GESTURE) {
        if (a == GESTURE_UP && bpm < 208) bpm += bpm >= 120 ? 4 : 2;
        else if (a == GESTURE_DOWN && bpm > 40) bpm -= bpm > 120 ? 4 : 2;
        else if (a == GESTURE_LEFT || a == GESTURE_RIGHT)
            beats_idx = (beats_idx + (a == GESTURE_RIGHT ? 1 : 3)) % 4;
        if (bpm > 208) bpm = 208;
        if (bpm < 40) bpm = 40;
        if (running) {  /* BPM novo vale já do próximo tempo */
            next_at_ms = sys_millis();
            frac = 0;
            sys_timer(1, 60000 / bpm, 0);
        }
        draw();
    }
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms) { (void)now_ms; }

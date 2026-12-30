/* Pomodoro — 25 min de foco, 5 de pausa (15 a cada 4 ciclos).
 * Toque: pausa/retoma. Toque longo ou botão: salta para a fase seguinte.
 * Arrastar esquerda/direita: muda a duração do foco (15/25/35/45).
 * Os ciclos completados ficam guardados entre execuções (state_save).
 * Implementação própria para a sandbox WASM do Muse Gadget SDK. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"pomodoro\",\"title\":\"Pomodoro\","
                "\"icon\":\"timer\",\"color\":\"red\","
                "\"uses\":[\"vibration\",\"speaker\"]}");

#define FOCUS_OPTIONS 4
static const int32_t focus_minutes[FOCUS_OPTIONS] = {15, 25, 35, 45};

static int32_t arc, time_label, phase_label, cycles_label;
static int32_t focus_idx = 1;          /* 25 min */
static int32_t phase;                  /* 0 foco, 1 pausa */
static int32_t running = 1;
static int32_t phase_total_s;
static int32_t deadline_ms;            /* sys_millis() do fim da fase */
static int32_t remaining_ms;           /* quando pausado */
static int32_t cycles;                 /* focos completados (persistente) */
static int32_t load_op, loaded, cycles_buf;
static int32_t last_left_s = -1, last_phase = -1, last_running = -1, last_cycles = -1;
static int32_t buzzer, speaker;

static int32_t phase_seconds(void)
{
    if (phase == 0) return focus_minutes[focus_idx] * 60;
    return (cycles > 0 && cycles % 4 == 0) ? 15 * 60 : 5 * 60;
}

static void buzz(int32_t ms)
{
    if (buzzer > 0) {
        float p[1] = {(float)ms};
        dev_call(buzzer, DEV_VIBRATION_BUZZ, p, sizeof p, "");
    }
}

static void beep(int32_t hz, int32_t ms)
{
    if (speaker > 0) {
        float p[3] = {(float)hz, (float)ms, 60.0f};
        dev_call(speaker, DEV_SPEAKER_TONE, p, sizeof p, "");
    }
}

static void draw(void)
{
    int32_t left_ms = running ? deadline_ms - sys_millis() : remaining_ms;
    if (left_ms < 0) left_ms = 0;
    int32_t left_s = (left_ms + 999) / 1000;
    if (left_s == last_left_s && phase == last_phase &&
        running == last_running && cycles == last_cycles) return;
    last_left_s = left_s; last_phase = phase;
    last_running = running; last_cycles = cycles;
    char buf[16];
    fmt_mmss(buf, left_s);
    ui_set_text(time_label, P_TEXT, buf);
    int32_t total_ms = phase_total_s * 1000;
    int32_t pct = total_ms > 0 ? (int32_t)((int64_t)left_ms * 100 / total_ms) : 0;
    ui_set(arc, P_VALUE, pct);
    int32_t color = phase == 0 ? COL_RED : COL_GREEN;
    ui_style(arc, PART_INDICATOR, P_ARC_COLOR, running ? color : COL_DIM);
    ui_set_text(phase_label, P_TEXT,
                running ? (phase == 0 ? T("Focus") : T("Pause")) : T("Paused"));
    char cbuf[24]; copy_str(cbuf, T("Cycles: "));
    fmt_int(cbuf + str_len(cbuf), cycles);
    ui_set_text(cycles_label, P_TEXT, cbuf);
}

static void start_phase(int32_t next)
{
    phase = next;
    phase_total_s = phase_seconds();
    remaining_ms = phase_total_s * 1000;
    deadline_ms = sys_millis() + remaining_ms;
    running = 1;
    draw();
}

static void phase_done(void)
{
    if (phase == 0) {
        cycles++;
        if (loaded)  /* antes do load, o merge no EV_DONE grava */
            state_save("cycles", &cycles, sizeof cycles);
        buzz(400);
        beep(880, 250);
    } else {
        buzz(200);
        beep(660, 200);
    }
    start_phase(phase == 0 ? 1 : 0);
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    int32_t size = screen_min() * 7 / 10; /* arco menor: menos draw tasks LVGL */
    arc = ui_create(W_ARC, UI_ROOT);
    ui_set(arc, P_WIDTH, size);
    ui_set(arc, P_HEIGHT, size);
    ui_set(arc, P_CLICKABLE, 0);
    ui_set(arc, P_MIN_VALUE, 0);
    ui_set(arc, P_MAX_VALUE, 100);
    ui_set(arc, P_ARC_COLOR, COL_TRACK);
    ui_style(arc, PART_INDICATOR, P_ARC_WIDTH, 10);
    ui_style(arc, PART_KNOB, P_BG_OPA, OPA_TRANSP);
    ui_align(arc, ALIGN_CENTER, 0, 0);

    phase_label = make_label(UI_ROOT, T("Focus"), FONT_20, COL_TEXT, -size / 4);
    time_label = make_label(UI_ROOT, "25:00", FONT_48, COL_TEXT, 0);
    cycles_label = make_label(UI_ROOT, T("Cycles: 0"), FONT_16, COL_DIM, size / 4);

    buzzer = dev_find(DEV_VIBRATION);
    speaker = dev_find(DEV_SPEAKER);
    load_op = state_load("cycles", &cycles_buf, sizeof cycles_buf);
    if (load_op < 0) loaded = 1;
    sys_keep_awake(1);
    sys_timer(1, 1000, 1); /* 1 Hz: redesenhar 4x/s esgotava LVGL (OOM 2026-12-30) */
    start_phase(0);
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_TIMER) {
        if (running && sys_millis() >= deadline_ms)
            phase_done();
        else
            draw();
    } else if (type == EV_TOUCH_DOWN) {
        if (running) {
            remaining_ms = deadline_ms - sys_millis();
            running = 0;
        } else {
            deadline_ms = sys_millis() + remaining_ms;
            running = 1;
        }
        draw();
    } else if (type == EV_BUTTON && b == BTN_LONG) {
        phase_done();
    } else if (type == EV_GESTURE && (a == GESTURE_LEFT || a == GESTURE_RIGHT)) {
        focus_idx = (focus_idx + (a == GESTURE_RIGHT ? 1 : FOCUS_OPTIONS - 1))
                    % FOCUS_OPTIONS;
        if (phase == 0)
            start_phase(0);
    } else if (type == EV_DONE && a == load_op) {
        loaded = 1;
        if (b >= (int32_t)sizeof cycles_buf && cycles_buf > 0)
            cycles += cycles_buf;  /* soma focos feitos antes do load */
        if (cycles > 0)
            state_save("cycles", &cycles, sizeof cycles);
        draw();
    }
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    if (loaded)  /* não pisar os ciclos guardados antes do load */
        state_save("cycles", &cycles, sizeof cycles);
}

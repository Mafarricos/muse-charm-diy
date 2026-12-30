/* Tabata — HIIT por intervalos: trabalho/descanso × rondas.
 * Presets (arrastar esquerda/direita): 20/10×8, 30/15×8, 40/20×6, 15/15×10.
 * Toque: começar/pausar/retomar. Vibração e apito em cada transição.
 * Treinos completados e preset guardados. Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"tabata\",\"title\":\"Tabata\","
                "\"icon\":\"timer\",\"color\":\"orange\","
                "\"requires\":[],\"uses\":[\"vibration\",\"speaker\"]}");

typedef struct { int32_t work_s, rest_s, rounds; } preset_t;
static const preset_t presets[4] = {
    {20, 10, 8}, {30, 15, 8}, {40, 20, 6}, {15, 15, 10},
};

enum { ST_IDLE, ST_PREP, ST_WORK, ST_REST, ST_DONE };

typedef struct { int32_t workouts; int32_t preset; } saved_t;

static int32_t canvas, S, buzzer, speaker;
static saved_t saved;
static int32_t load_op, loaded, preset_touched;
static int32_t preset_idx, state, round, paused;
static int32_t phase_total_ms, deadline_ms, remaining_ms;
static int32_t workouts;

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
        float p[3] = {(float)hz, (float)ms, 65.0f};
        dev_call(speaker, DEV_SPEAKER_TONE, p, sizeof p, "");
    }
}

static void save(void)
{
    if (!loaded) return;
    saved.workouts = workouts;
    saved.preset = preset_idx;
    state_save("treinos", &saved, sizeof saved);
}

static void text_center(int32_t y, int32_t font, int32_t color, const char *t)
{
    int32_t w = S * 76 / 100;
    cv_text(canvas, (S - w) / 2, y, w, font, color, TEXT_ALIGN_CENTER, t);
}

/* "pre<num>suf<num2>suf2" — monta rótulos como "20s/10s x8". */
static void fmt_preset(char *buf)
{
    const preset_t *p = &presets[preset_idx];
    int32_t n = 0;
    char num[12];
    const char *parts[3];
    int32_t vals[3] = {p->work_s, p->rest_s, p->rounds};
    parts[0] = "s/"; parts[1] = "s x"; parts[2] = "";
    for (int32_t i = 0; i < 3; i++) {
        fmt_int(num, vals[i]);
        const char *q = num;
        while (*q) buf[n++] = *q++;
        q = parts[i];
        while (*q) buf[n++] = *q++;
    }
    buf[n] = '\0';
}

static int32_t phase_color(void)
{
    if (paused) return COL_DIM;
    switch (state) {
    case ST_WORK: return COL_RED;
    case ST_REST: return COL_TEAL;
    case ST_PREP: return COL_AMBER;
    case ST_DONE: return COL_GREEN;
    default: return COL_DIM;
    }
}

static const char *phase_name(void)
{
    if (paused) return T("Pause");
    switch (state) {
    case ST_PREP: return T("Get ready");
    case ST_WORK: return T("Work!");
    case ST_REST: return T("Rest");
    case ST_DONE: return T("Done!");
    default: return "Tabata";
    }
}

static void draw(void)
{
    cv_fill(canvas, COL_BG);
    int32_t cx = S / 2, cy = S / 2, r = S * 40 / 100;
    int32_t left_ms = state == ST_IDLE || state == ST_DONE ? 0 :
                      paused ? remaining_ms : deadline_ms - sys_millis();
    if (left_ms < 0) left_ms = 0;

    cv_arc(canvas, cx, cy, r, S * 4 / 100, 0, 360, COL_TRACK);
    if (phase_total_ms > 0 && left_ms > 0) {
        int32_t pct = left_ms * 100 / phase_total_ms;
        cv_arc(canvas, cx, cy, r, S * 4 / 100, 270, 270 + pct * 360 / 100,
               phase_color());
    }

    char buf[40];
    fmt_preset(buf);
    text_center(S * 9 / 100, FONT_16, COL_DIM, buf);
    text_center(cy - S * 24 / 100, FONT_28, phase_color(), phase_name());

    if (state == ST_IDLE) {
        text_center(cy - S * 8 / 100, FONT_20, COL_TEXT, T("Tap to start"));
    } else if (state == ST_DONE) {
        fmt_int(buf, workouts);
        char label[40]; copy_str(label, T("Workouts: "));
        int32_t n = str_len(label);  /* "Workouts: " tem 10, não 9 */
        const char *q = buf;
        while (*q) label[n++] = *q++;
        label[n] = '\0';
        text_center(cy - S * 8 / 100, FONT_20, COL_TEXT, label);
    } else {
        fmt_int(buf, (left_ms + 999) / 1000);
        text_center(cy - S * 14 / 100, FONT_48, COL_TEXT, buf);
    }

    /* Ronda atual e pontos das rondas. */
    const preset_t *p = &presets[preset_idx];
    char rbuf[40]; copy_str(rbuf, T("Round "));
    int32_t n = str_len(rbuf);
    fmt_int(buf, round < 1 ? 1 : round);
    const char *q = buf;
    while (*q) rbuf[n++] = *q++;
    rbuf[n++] = '/';
    fmt_int(buf, p->rounds);
    q = buf;
    while (*q) rbuf[n++] = *q++;
    rbuf[n] = '\0';
    text_center(cy + S * 10 / 100, FONT_20, COL_TEXT, rbuf);

    int32_t dot_r = S * 2 / 100 + 2;
    int32_t gap = dot_r * 3;
    int32_t x0 = cx - gap * (p->rounds - 1) / 2;
    int32_t y = cy + S * 22 / 100;
    for (int32_t i = 0; i < p->rounds; i++) {
        int32_t done = state == ST_DONE || i < round - 1 ||
                       (i == round - 1 && state == ST_REST);
        cv_rect(canvas, x0 + i * gap - dot_r, y - dot_r, dot_r * 2, dot_r * 2,
                RADIUS_CIRCLE, done ? COL_GREEN :
                i == round - 1 ? phase_color() : COL_TRACK);
    }
    text_center(S * 89 / 100, FONT_14, COL_DIM,
                state == ST_IDLE ? T("Drag: preset") : T("Tap: pause"));
}

static void start_phase(int32_t next, int32_t secs)
{
    state = next;
    phase_total_ms = secs * 1000;
    remaining_ms = phase_total_ms;
    deadline_ms = sys_millis() + remaining_ms;
    paused = 0;
    draw();
}

static void finish(void)
{
    state = ST_DONE;
    phase_total_ms = 0;
    workouts++;
    save();
    buzz(500);
    beep(880, 250);
    sys_timer(1, 300, 0);
    sys_keep_awake(0);
    draw();
}

static void phase_done(void)
{
    const preset_t *p = &presets[preset_idx];
    if (state == ST_PREP) {
        round = 1;
        buzz(250);
        beep(880, 200);
        start_phase(ST_WORK, p->work_s);
    } else if (state == ST_WORK) {
        if (round >= p->rounds) {
            finish();
        } else {
            buzz(200);
            beep(520, 200);
            start_phase(ST_REST, p->rest_s);
        }
    } else if (state == ST_REST) {
        round++;
        buzz(250);
        beep(880, 200);
        start_phase(ST_WORK, p->work_s);
    }
}

static void reset_idle(void)
{
    state = ST_IDLE;
    round = 1;
    paused = 0;
    phase_total_ms = 0;
    sys_keep_awake(0);
    draw();
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    S = screen_min();
    canvas = make_canvas(S, S);
    buzzer = dev_find(DEV_VIBRATION);
    speaker = dev_find(DEV_SPEAKER);
    load_op = state_load("treinos", &saved, sizeof saved);
    if (load_op < 0) loaded = 1;
    reset_idle();
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_TOUCH_DOWN) {
        if (state == ST_IDLE || state == ST_DONE) {
            round = 1;
            sys_keep_awake(1);
            buzz(80);
            start_phase(ST_PREP, 3);
        } else if (paused) {
            deadline_ms = sys_millis() + remaining_ms;
            paused = 0;
            draw();
        } else {
            remaining_ms = deadline_ms - sys_millis();
            if (remaining_ms < 0) remaining_ms = 0;
            paused = 1;
            draw();
        }
    } else if (type == EV_GESTURE &&
               (a == GESTURE_LEFT || a == GESTURE_RIGHT)) {
        preset_idx = (preset_idx + (a == GESTURE_RIGHT ? 1 : 3)) % 4;
        preset_touched = 1;
        save();
        reset_idle();
    } else if (type == EV_BUTTON && b == BTN_LONG) {
        reset_idle();
    } else if (type == EV_TIMER && a == 1) {
        beep(1175, 350);        /* segundo tom do fim */
        buzz(300);
    } else if (type == EV_DONE && a == load_op) {
        loaded = 1;
        if (b >= (int32_t)sizeof saved) {
            workouts += saved.workouts;  /* soma treinos feitos antes do load */
            if (!preset_touched && state == ST_IDLE &&
                saved.preset >= 0 && saved.preset < 4)
                preset_idx = saved.preset;
        }
        save();  /* grava o merge */
        draw();
    }
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    if (!paused && state != ST_IDLE && state != ST_DONE) {
        if (now_ms >= deadline_ms)
            phase_done();
        else
            draw();
    }
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    save();
    sys_keep_awake(0);
}

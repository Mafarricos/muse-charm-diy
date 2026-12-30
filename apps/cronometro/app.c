/* Cronómetro e temporizador.
 * Cronómetro: toque arranca/pausa, botão regista volta (até 5 visíveis),
 * toque longo repõe a zero.
 * Arrastar esquerda/direita alterna para temporizador com presets
 * 1/5/10/15 min (arrastar cima/baixo muda o preset); no fim vibra e apita.
 * Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"cronometro\",\"title\":\"Stopwatch\","
                "\"icon\":\"clock\",\"color\":\"blue\","
                "\"uses\":[\"vibration\",\"speaker\"]}");

#define MAX_LAPS 5
static const int32_t presets[4] = {60, 300, 600, 900};

static int32_t arc, time_label, mode_label, lap_labels[MAX_LAPS];
static int32_t mode;                   /* 0 cronómetro, 1 temporizador */
static int32_t running;
static int32_t start_ms;               /* arranque do troço atual */
static int32_t accumulated_ms;         /* cronómetro: tempo já contado */
static int32_t preset_idx = 1;
static int32_t deadline_ms;
static int32_t remaining_ms;           /* temporizador pausado: tempo que falta */
static int32_t laps[MAX_LAPS], lap_count;
static int32_t buzzer, speaker;

static int32_t elapsed_ms(void)
{
    return accumulated_ms + (running ? sys_millis() - start_ms : 0);
}

static void draw(void)
{
    char buf[16];
    if (mode == 0) {
        int32_t e = elapsed_ms();
        fmt_mmss(buf, e / 1000);
        ui_set(arc, P_VALUE, (e / 1000) % 60 * 100 / 60);
    } else {
        int32_t left = running ? deadline_ms - sys_millis()
                       : remaining_ms > 0 ? remaining_ms
                                          : presets[preset_idx] * 1000;
        if (left < 0) left = 0;
        fmt_mmss(buf, (left + 999) / 1000);
        ui_set(arc, P_VALUE,
               (int32_t)((int64_t)left * 100 / (presets[preset_idx] * 1000)));
    }
    ui_set_text(time_label, P_TEXT, buf);
    ui_style(arc, PART_INDICATOR, P_ARC_COLOR, running ? COL_BLUE : COL_DIM);
}

static void draw_laps(void)
{
    for (int32_t i = 0; i < MAX_LAPS; i++) {
        if (i < lap_count) {
            char buf[24], num[12];
            fmt_mmss(num, laps[i] / 1000);
            int32_t n = 0;
            buf[n++] = 'V';
            fmt_int(buf + n, lap_count - i);
            while (buf[n]) n++;
            buf[n++] = ' ';
            const char *p = num;
            while (*p) buf[n++] = *p++;
            buf[n] = '\0';
            ui_set_text(lap_labels[i], P_TEXT, buf);
            ui_set(lap_labels[i], P_HIDDEN, 0);
        } else {
            ui_set(lap_labels[i], P_HIDDEN, 1);
        }
    }
}

static void reset(void)
{
    running = 0;
    accumulated_ms = 0;
    remaining_ms = 0;
    lap_count = 0;
    draw_laps();
    draw();
}

static void timer_done(void)
{
    running = 0;
    remaining_ms = 0;
    if (buzzer > 0) {
        float p[1] = {500.0f};
        dev_call(buzzer, DEV_VIBRATION_BUZZ, p, sizeof p, "");
    }
    if (speaker > 0) {
        float p[3] = {1046.0f, 400.0f, 70.0f};
        dev_call(speaker, DEV_SPEAKER_TONE, p, sizeof p, "");
    }
    ui_set_text(mode_label, P_TEXT, T("Time! Tap to retry"));
    draw();
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    int32_t size = screen_min() * 62 / 100;
    arc = ui_create(W_ARC, UI_ROOT);
    ui_set(arc, P_WIDTH, size);
    ui_set(arc, P_HEIGHT, size);
    ui_set(arc, P_CLICKABLE, 0);
    ui_set(arc, P_MIN_VALUE, 0);
    ui_set(arc, P_MAX_VALUE, 100);
    ui_set(arc, P_ARC_COLOR, COL_TRACK);
    ui_style(arc, PART_INDICATOR, P_ARC_WIDTH, 12);
    ui_style(arc, PART_KNOB, P_BG_OPA, OPA_TRANSP);
    ui_align(arc, ALIGN_CENTER, 0, -72);

    mode_label = make_label(UI_ROOT, T("Stopwatch"), FONT_20, COL_TEXT, -72 - size / 4);
    time_label = make_label(UI_ROOT, "00:00", FONT_48, COL_TEXT, -72);
    for (int32_t i = 0; i < MAX_LAPS; i++) {
        /* Abaixo do arco, as 5 voltas dentro do ecrã (antes a última
         * caía fora: dy até size/2+74 com size=4/5 do ecrã). */
        lap_labels[i] = make_label(UI_ROOT, "", FONT_14, COL_DIM,
                                   -72 + size / 2 + 20 + i * 19);
        ui_set(lap_labels[i], P_HIDDEN, 1);
    }
    buzzer = dev_find(DEV_VIBRATION);
    speaker = dev_find(DEV_SPEAKER);
    sys_keep_awake(1);
    sys_timer(1, 100, 1);
    draw();
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_TIMER) {
        if (mode == 1 && running && sys_millis() >= deadline_ms)
            timer_done();
        else if (running)
            draw();
    } else if (type == EV_TOUCH_DOWN) {
        if (running) {
            if (mode == 0)
                accumulated_ms = elapsed_ms();
            else
                remaining_ms = deadline_ms - sys_millis();
            running = 0;
        } else {
            start_ms = sys_millis();
            if (mode == 1)
                deadline_ms = start_ms + (remaining_ms > 0
                    ? remaining_ms : presets[preset_idx] * 1000);
            running = 1;
            ui_set_text(mode_label, P_TEXT,
                        mode == 0 ? T("Stopwatch") : T("Timer"));
        }
        draw();
    } else if (type == EV_BUTTON && b == BTN_DOWN && mode == 0 && running) {
        for (int32_t i = MAX_LAPS - 1; i > 0; i--)
            laps[i] = laps[i - 1];
        laps[0] = elapsed_ms();
        if (lap_count < MAX_LAPS) lap_count++;
        draw_laps();
    } else if (type == EV_BUTTON && b == BTN_LONG) {
        reset();
    } else if (type == EV_GESTURE) {
        if (a == GESTURE_LEFT || a == GESTURE_RIGHT) {
            mode = mode ? 0 : 1;
            reset();
            ui_set_text(mode_label, P_TEXT,
                        mode == 0 ? T("Stopwatch") : T("Timer"));
            draw();
        } else if (mode == 1 && (a == GESTURE_UP || a == GESTURE_DOWN)) {
            preset_idx = (preset_idx + (a == GESTURE_UP ? 1 : 3)) % 4;
            running = 0;
            remaining_ms = 0;
            draw();
        }
    }
}

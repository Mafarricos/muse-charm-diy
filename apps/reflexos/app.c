/* Reflexos — espera pelo verde e toca o mais depressa que conseguires.
 * Mede o tempo de reação em ms e guarda o melhor. Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"reflexos\",\"title\":\"Reflexes\","
                "\"icon\":\"bolt\",\"color\":\"yellow\"}");

static int32_t disc, status_label, best_label;
static int32_t state;                  /* 0 espera, 1 verde, 2 resultado */
static int32_t green_at, best, best_buf, load_op, loaded;

static void draw_best(void)
{
    char buf[32], num[12];
    int32_t n = 0;
    const char *pre = best > 0 ? T("Best: ") : T("No record yet");
    while (*pre) buf[n++] = *pre++;
    if (best > 0) {
        fmt_int(num, best);
        const char *p = num;
        while (*p) buf[n++] = *p++;
        buf[n++] = ' '; buf[n++] = 'm'; buf[n++] = 's';
    }
    buf[n] = '\0';
    ui_set_text(best_label, P_TEXT, buf);
}

static void arm(void)
{
    state = 0;
    ui_set(disc, P_BG_COLOR, COL_RED);
    ui_set_text(status_label, P_TEXT, T("Wait for green..."));
    sys_timer(1, 1200 + rand_below(2800), 0);
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    int32_t size = screen_min() * 3 / 5;
    disc = ui_create(W_OBJ, UI_ROOT);
    ui_set(disc, P_WIDTH, size);
    ui_set(disc, P_HEIGHT, size);
    ui_set(disc, P_RADIUS, RADIUS_CIRCLE);
    ui_set(disc, P_BG_COLOR, COL_RED);
    ui_set(disc, P_CLICKABLE, 0);
    ui_align(disc, ALIGN_CENTER, 0, -30);
    status_label = make_label(UI_ROOT, "", FONT_20, COL_TEXT, size / 2 + 4);
    best_label = make_label(UI_ROOT, "", FONT_14, COL_DIM, size / 2 + 40);
    load_op = state_load("best", &best_buf, sizeof best_buf);
    if (load_op < 0) loaded = 1;
    draw_best();
    arm();
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_TIMER && a == 1 && state == 0) {
        state = 1;
        green_at = sys_millis();
        ui_set(disc, P_BG_COLOR, COL_GREEN);
        ui_set_text(status_label, P_TEXT, T("TAP!"));
    } else if (type == EV_TOUCH_DOWN) {
        if (state == 0) {
            sys_timer_stop(1);
            state = 2;
            ui_set(disc, P_BG_COLOR, COL_AMBER);
            ui_set_text(status_label, P_TEXT, T("Too soon! Tap to retry"));
        } else if (state == 1) {
            int32_t ms = sys_millis() - green_at;
            state = 2;
            if (best == 0 || ms < best) {
                best = ms;
                if (loaded)  /* não pisar o recorde antes do load */
                    state_save("best", &best, sizeof best);
            }
            char buf[32], num[12];
            fmt_int(num, ms);
            int32_t n = 0;
            const char *p = num;
            while (*p) buf[n++] = *p++;
            const char *suf = T(" ms - tap to retry");
            while (*suf) buf[n++] = *suf++;
            buf[n] = '\0';
            ui_set_text(status_label, P_TEXT, buf);
            draw_best();
        } else {
            arm();
        }
    } else if (type == EV_DONE && a == load_op) {
        loaded = 1;
        if (b >= (int32_t)sizeof best_buf && best_buf > 0 &&
            (best == 0 || best_buf < best))
            best = best_buf;
        if (best > 0 && (b < (int32_t)sizeof best_buf ||
                         best_buf == 0 || best < best_buf))
            state_save("best", &best, sizeof best);
        draw_best();
    }
    (void)b;
}

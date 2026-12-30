/* Simon / Genius — repete a sequência de cores e sons.
 * Toque nos quatro quadrantes. Cada nível acrescenta um passo e acelera.
 * Recorde guardado entre execuções. Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"simon\",\"title\":\"Simon\","
                "\"icon\":\"game\",\"color\":\"green\",\"uses\":[\"speaker\"]}");

#define MAX_SEQ 64
static const int32_t pad_color[4] = {COL_GREEN, COL_RED, COL_AMBER, COL_BLUE};
static const int32_t pad_tone[4] = {392, 330, 262, 494};

static int32_t pads[4], status_label, score_label;
static int32_t seq[MAX_SEQ];
static int32_t level;                  /* comprimento atual */
static int32_t shown;                  /* passos já mostrados */
static int32_t input_pos;
static int32_t state;                  /* 0 mostrar, 1 jogar, 2 fim */
static int32_t best, best_buf, load_op, loaded, speaker;

static void tone(int32_t pad)
{
    if (speaker > 0) {
        float p[3] = {(float)pad_tone[pad], 220.0f, 60.0f};
        dev_call(speaker, DEV_SPEAKER_TONE, p, sizeof p, "");
    }
}

static void flash(int32_t pad, int32_t on)
{
    ui_set(pads[pad], P_BG_COLOR, on ? pad_color[pad] : 0x1E1E24);
    ui_set(pads[pad], P_BORDER_COLOR, pad_color[pad]);
}

static void draw_score(void)
{
    char buf[32], num[12];
    int32_t n = 0;
    const char *pre = T("Level ");
    while (*pre) buf[n++] = *pre++;
    fmt_int(num, level);
    const char *p = num;
    while (*p) buf[n++] = *p++;
    pre = T("  Best ");
    while (*pre) buf[n++] = *pre++;
    fmt_int(num, best);
    p = num;
    while (*p) buf[n++] = *p++;
    buf[n] = '\0';
    ui_set_text(score_label, P_TEXT, buf);
}

static void show_next(void)
{
    if (shown >= level) {
        state = 1;
        input_pos = 0;
        ui_set_text(status_label, P_TEXT, T("Your turn"));
        return;
    }
    int32_t pad = seq[shown++];
    flash(pad, 1);
    tone(pad);
    sys_timer(2, 320, 0);
}

static void new_game(void)
{
    level = 1;
    seq[0] = rand_below(4);
    state = 0;
    shown = 0;
    ui_set_text(status_label, P_TEXT, T("Watch..."));
    draw_score();
    sys_timer(1, 600, 0);
}

static void next_level(void)
{
    if (level > best) best = level;
    if (loaded && best > 0)  /* não pisar o recorde antes do load */
        state_save("best", &best, sizeof best);
    if (level < MAX_SEQ)
        seq[level++] = rand_below(4);
    state = 0;
    shown = 0;
    ui_set_text(status_label, P_TEXT, T("Watch..."));
    draw_score();
    sys_timer(1, 700, 0);
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    int32_t size = screen_min() * 3 / 5;
    int32_t pad = size / 2 - 6;
    static const int8_t off[4][2] = {{-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
    for (int32_t i = 0; i < 4; i++) {
        pads[i] = ui_create(W_BUTTON, UI_ROOT);
        ui_set(pads[i], P_WIDTH, pad);
        ui_set(pads[i], P_HEIGHT, pad);
        ui_set(pads[i], P_RADIUS, pad / 4);
        ui_set(pads[i], P_BORDER_WIDTH, 3);
        ui_align(pads[i], ALIGN_CENTER,
                 off[i][0] * (pad / 2 + 4), -20 + off[i][1] * (pad / 2 + 4));
        ui_on(pads[i], UI_CLICKED);
        flash(i, 0);
    }
    status_label = make_label(UI_ROOT, T("Watch..."), FONT_20, COL_TEXT,
                              size / 2 + 6);
    score_label = make_label(UI_ROOT, "", FONT_14, COL_DIM, size / 2 + 38);
    speaker = dev_find(DEV_SPEAKER);
    load_op = state_load("best", &best_buf, sizeof best_buf);
    if (load_op < 0) loaded = 1;
    new_game();
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_TIMER && a == 1) {
        show_next();
    } else if (type == EV_TIMER && a == 2) {
        for (int32_t i = 0; i < 4; i++) flash(i, 0);
        int32_t gap = 420 - level * 12;
        sys_timer(1, gap < 180 ? 180 : gap, 0);
    } else if (type == EV_UI && b == UI_CLICKED) {
        int32_t pad = -1;
        for (int32_t i = 0; i < 4; i++)
            if (a == pads[i]) pad = i;
        if (pad < 0) return;
        if (state == 2) {
            new_game();
            return;
        }
        if (state != 1) return;
        flash(pad, 1);
        tone(pad);
        sys_timer(3, 180, 0);
        if (pad != seq[input_pos]) {
            state = 2;
            ui_set_text(status_label, P_TEXT, T("Missed! Tap to restart"));
            return;
        }
        if (++input_pos >= level)
            next_level();
    } else if (type == EV_TIMER && a == 3) {
        for (int32_t i = 0; i < 4; i++) flash(i, 0);
    } else if (type == EV_DONE && a == load_op) {
        loaded = 1;
        if (b >= (int32_t)sizeof best_buf && best_buf > best)
            best = best_buf;
        if (best > 0 && (b < (int32_t)sizeof best_buf || best > best_buf))
            state_save("best", &best, sizeof best);
        draw_score();
    }
}

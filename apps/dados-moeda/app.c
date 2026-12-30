/* Dados e moeda — toque ou abana a placa para lançar.
 * Arrastar esquerda/direita alterna entre dado (1-6, com pintas) e
 * moeda (cara/coroa). Usa sys_random() e o evento shake do acelerómetro.
 * Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"dados-moeda\",\"title\":\"Dice\","
                "\"icon\":\"dice\",\"color\":\"purple\",\"uses\":[\"accel\",\"speaker\"]}");

#define PIPS 7
static int32_t face, result_label, mode_label;
static int32_t pips[PIPS];
static int32_t mode;                   /* 0 dado, 1 moeda */
static int32_t rolling;                /* passos de animação restantes */
static int32_t accel, speaker;

/* Posições das pintas numa grelha 3x3, por valor do dado. */
static const int8_t pip_map[7][PIPS] = {
    {0, 0, 0, 0, 0, 0, 0},
    {0, 0, 0, 1, 0, 0, 0},            /* 1: centro */
    {1, 0, 0, 0, 0, 0, 1},            /* 2: cantos */
    {1, 0, 0, 1, 0, 0, 1},            /* 3 */
    {1, 0, 1, 0, 1, 0, 1},            /* 4 */
    {1, 0, 1, 1, 1, 0, 1},            /* 5 */
    {1, 1, 1, 0, 1, 1, 1},            /* 6: duas colunas */
};
/* Índice da grelha (coluna, linha) de cada pinta desenhada. */
static const int8_t pip_pos[PIPS][2] = {
    {0, 0}, {0, 1}, {0, 2}, {1, 1}, {2, 0}, {2, 1}, {2, 2},
};

static void show_die(int32_t value)
{
    int32_t size = screen_min() / 2;
    int32_t step = size / 3;
    for (int32_t i = 0; i < PIPS; i++) {
        int32_t on = pip_map[value][i];
        ui_set(pips[i], P_HIDDEN, on ? 0 : 1);
        if (on)
            ui_align(pips[i], ALIGN_CENTER,
                     (pip_pos[i][0] - 1) * step, (pip_pos[i][1] - 1) * step);
    }
    char buf[4];
    fmt_int(buf, value);
    ui_set_text(result_label, P_TEXT, buf);
}

static void show_coin(int32_t heads)
{
    for (int32_t i = 0; i < PIPS; i++)
        ui_set(pips[i], P_HIDDEN, 1);
    ui_set_text(result_label, P_TEXT, heads ? T("Heads") : T("Tails"));
}

static void roll_step(void)
{
    if (mode == 0)
        show_die(1 + rand_below(6));
    else
        show_coin(rand_below(2));
}

static void start_roll(void)
{
    rolling = 10;
    sys_timer(1, 70, 1);
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    int32_t size = screen_min() * 3 / 5;
    face = ui_create(W_OBJ, UI_ROOT);
    ui_set(face, P_WIDTH, size);
    ui_set(face, P_HEIGHT, size);
    ui_set(face, P_RADIUS, size / 6);
    ui_set(face, P_BG_COLOR, 0x1E1E24);
    ui_set(face, P_BORDER_COLOR, COL_DIM);
    ui_set(face, P_BORDER_WIDTH, 2);
    ui_set(face, P_CLICKABLE, 0);
    ui_align(face, ALIGN_CENTER, 0, -10);

    int32_t pip = size / 7;
    for (int32_t i = 0; i < PIPS; i++) {
        pips[i] = ui_create(W_OBJ, UI_ROOT);
        ui_set(pips[i], P_WIDTH, pip);
        ui_set(pips[i], P_HEIGHT, pip);
        ui_set(pips[i], P_RADIUS, RADIUS_CIRCLE);
        ui_set(pips[i], P_BG_COLOR, COL_TEXT);
        ui_set(pips[i], P_CLICKABLE, 0);
        ui_set(pips[i], P_HIDDEN, 1);
    }

    result_label = make_label(UI_ROOT, "", FONT_28, COL_AMBER, size / 2 + 16);
    mode_label = make_label(UI_ROOT, T("Dice - tap or shake"), FONT_14, COL_DIM,
                            size / 2 + 50);
    speaker = dev_find(DEV_SPEAKER);
    sys_frame_rate(15);
    accel = dev_find(DEV_ACCEL);
    if (accel > 0)
        dev_open(accel, 0);            /* só eventos (shake) */
    show_die(6);
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_TIMER && a == 1) {
        roll_step();
        if (--rolling <= 0) {
            sys_timer_stop(1);
            if (speaker > 0) {
                float p[3] = {880.0f, 120.0f, 80.0f};
                dev_call(speaker, DEV_SPEAKER_TONE, p, sizeof p, "");
            }
        }
    } else if (type == EV_TOUCH_DOWN) {
        start_roll();
    } else if (type == EV_DEV_EVENT && a == accel && b == DEV_ACCEL_SHAKE) {
        start_roll();
    } else if (type == EV_GESTURE && (a == GESTURE_LEFT || a == GESTURE_RIGHT)) {
        mode = mode ? 0 : 1;
        ui_set_text(mode_label, P_TEXT,
                    mode ? T("Coin - tap or shake") : T("Dice - tap or shake"));
        roll_step();
    }
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    if (accel > 0) dev_close(accel);
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms) { (void)now_ms; }

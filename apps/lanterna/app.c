/* Lanterna — ecrã inteiro como fonte de luz.
 * Toque curto muda a cor (branco, âmbar, vermelho noturno), toque longo
 * muda o nível de brilho; arrastar para os lados muda a cor e para
 * cima/baixo o nível. O ecrã fica aceso e o brilho máximo é aplicado
 * enquanto a app corre; ao sair, repõe o brilho do utilizador.
 * Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"lanterna\",\"title\":\"Lanterna\","
                "\"icon\":\"bolt\",\"color\":\"yellow\",\"uses\":[]}");

#define N_COLORS 3
#define N_LEVELS 4

static const int32_t mode_color[N_COLORS] = {0xFFFFFF, 0xFFAA33, 0x8F1010};
static const int32_t mode_text[N_COLORS]  = {0x333333, 0x4A2E00, 0xFFD9D0};
static const char *mode_name[N_COLORS] = {"Branco", "Âmbar", "Vermelho noturno"};
static const int32_t level_pct[N_LEVELS] = {100, 60, 30, 12};

static int32_t mode;                   /* 0 branco, 1 âmbar, 2 vermelho */
static int32_t level;                  /* índice em level_pct */
static int32_t title_label, hint_label;
static int32_t down_at, down_x, down_y, long_fired;

static void show_labels(void)
{
    char buf[48], num[12];
    int32_t n = 0;
    const char *p = mode_name[mode];
    while (*p) buf[n++] = *p++;
    buf[n++] = ' ';
    buf[n++] = '-';
    buf[n++] = ' ';
    fmt_int(num, level_pct[level]);
    p = num;
    while (*p) buf[n++] = *p++;
    buf[n++] = '%';
    buf[n] = '\0';
    ui_set_text(title_label, P_TEXT, buf);
    ui_set(title_label, P_TEXT_COLOR, mode_text[mode]);
    ui_set(hint_label, P_TEXT_COLOR, mode_text[mode]);
    ui_set(title_label, P_HIDDEN, 0);
    ui_set(hint_label, P_HIDDEN, 0);
    sys_timer(1, 1600, 0);             /* esconde as legendas passado 1,6 s */
}

static void apply(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, mode_color[mode]);
    sys_brightness(level_pct[level]);
    show_labels();
}

static void next_color(int32_t dir)
{
    mode = (mode + dir + N_COLORS) % N_COLORS;
    apply();
}

static void next_level(int32_t dir)
{
    /* dir +1: mais brilho; -1: menos. O toque longo desce e dá a volta. */
    level = (level - dir + N_LEVELS) % N_LEVELS;
    apply();
}

GADGET_EXPORT(on_start) void on_start(void)
{
    mode = 0;
    level = 0;
    down_at = 0;
    int32_t size = screen_min();
    title_label = make_label(UI_ROOT, "", FONT_20, mode_text[0], size / 4);
    hint_label = make_label(UI_ROOT, "Toque: cor · Toque longo: nível",
                            FONT_14, mode_text[0], size / 4 + 32);
    sys_keep_awake(1);
    apply();                           /* branco, brilho 100% */
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_TOUCH_DOWN) {
        down_at = sys_millis();
        down_x = a;
        down_y = b;
        long_fired = 0;
    } else if (type == EV_TOUCH_MOVE) {
        if (down_at) {
            int32_t dx = a - down_x, dy = b - down_y;
            if (dx * dx + dy * dy > 24 * 24)
                down_at = 0;           /* é um arrasto, não um toque */
        }
    } else if (type == EV_TOUCH_UP) {
        if (down_at && !long_fired)
            next_color(1);
        down_at = 0;
    } else if (type == EV_GESTURE) {
        down_at = 0;
        if (a == GESTURE_LEFT) next_color(-1);
        else if (a == GESTURE_RIGHT) next_color(1);
        else if (a == GESTURE_UP) next_level(1);
        else if (a == GESTURE_DOWN) next_level(-1);
    } else if (type == EV_BUTTON && b == BTN_DOWN) {
        next_color(1);
    } else if (type == EV_TIMER && a == 1) {
        ui_set(title_label, P_HIDDEN, 1);
        ui_set(hint_label, P_HIDDEN, 1);
    }
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    if (down_at && !long_fired && now_ms - down_at >= 600) {
        long_fired = 1;                /* toque longo: próximo nível */
        next_level(-1);
    }
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    sys_brightness(-1);                /* repõe o brilho do utilizador */
    sys_keep_awake(0);
}

/* Sismógrafo — gráfico ao vivo da magnitude do acelerómetro (em g),
 * com histórico rolante. Em repouso lê ~1,00 g (gravidade). O pico da
 * sessão fica registado; passar o limiar de tremor vibra e avisa.
 * Toque limpa histórico e pico; deslizar cima/baixo ajusta o limiar.
 * Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"sismografo\","
                "\"title\":\"Seismograph\",\"icon\":\"bolt\","
                "\"color\":\"teal\",\"requires\":[\"accel\"],"
                "\"uses\":[\"speaker\",\"vibration\"]}");

#define HIST 120               /* amostras no gráfico (~5 s a 25 Hz) */
#define SCALE_MAX_X100 300     /* topo do gráfico: 3,00 g */

static int32_t canvas, S, ox, oy;
static int32_t accel, buzzer, speaker;
static int32_t hist[HIST];     /* magnitude em centésimos de g */
static int32_t hist_n, hist_pos;       /* anel: pos = próxima escrita */
static int32_t current_x100, peak_x100;
static int32_t threshold_x100;         /* limiar de tremor */
static int32_t tremors;                /* episódios acima do limiar */
static int32_t warn_until, last_buzz, above;
static int32_t have_data;

static void buzz(int32_t ms)
{
    /* A 1.75C não tem motor de vibração: o aviso é som + ecrã; a
     * vibração fica opcional para placas que a tenham. */
    if (speaker > 0) {
        float p[3] = {880.0f, (float)(ms < 300 ? ms : 300), 50.0f};
        dev_call(speaker, DEV_SPEAKER_TONE, p, sizeof p, "");
    }
    if (buzzer > 0) {
        float p[1] = {(float)ms};
        dev_call(buzzer, DEV_VIBRATION_BUZZ, p, sizeof p, "");
    }
}

static float fsqrt(float v)
{
    if (v <= 0.0f) return 0.0f;
    float g = v > 1.0f ? v : 1.0f;
    for (int32_t i = 0; i < 8; i++) g = 0.5f * (g + v / g);
    return g;
}

static void text_center(int32_t y, int32_t font, int32_t color, const char *t)
{
    cv_text(canvas, 0, y, S, font, color, TEXT_ALIGN_CENTER, t);
}

/* "1,23" a partir de centésimos, com prefixo/sufixo, em buf >= 48. */
static void fmt_g(char *buf, const char *pre, int32_t x100, const char *post)
{
    char num[12];
    int32_t n = 0;
    while (*pre) buf[n++] = *pre++;
    fmt_int(num, x100 / 100);
    const char *p = num;
    while (*p) buf[n++] = *p++;
    buf[n++] = ',';
    buf[n++] = (char)('0' + (x100 / 10) % 10);
    buf[n++] = (char)('0' + x100 % 10);
    while (*post) buf[n++] = *post++;
    buf[n] = '\0';
}

static void push_sample(int32_t x100)
{
    hist[hist_pos] = x100;
    hist_pos = (hist_pos + 1) % HIST;
    if (hist_n < HIST) hist_n++;
    current_x100 = x100;
    have_data = 1;
    if (x100 > peak_x100) peak_x100 = x100;
    int32_t now = sys_millis();
    if (x100 >= threshold_x100) {
        warn_until = now + 1500;
        if (!above) {                  /* início de um episódio */
            above = 1;
            tremors++;
        }
        if (now - last_buzz > 2000) {
            last_buzz = now;
            buzz(200);
        }
    } else if (x100 < threshold_x100 - 10) {
        above = 0;                     /* histerese de 0,10 g */
    }
}

static void clear_all(void)
{
    hist_n = 0;
    hist_pos = 0;
    peak_x100 = current_x100;
    tremors = 0;
    warn_until = 0;
    above = 0;
    buzz(30);
}

static void draw(int32_t now)
{
    char buf[48];
    int32_t warning = now < warn_until;
    cv_fill(canvas, warning ? 0x2A1414 : COL_BG);
    text_center(S * 5 / 100, FONT_20, COL_TEXT, T("Seismograph"));

    if (accel <= 0) {
        text_center(S * 42 / 100, FONT_16, COL_RED,
                    T("No accelerometer on this board"));
        return;
    }

    /* Valor atual grande (FONT_48: dígitos, '.' e '%'; usamos "1.23"). */
    {
        char num[16];
        int32_t n = 0;
        fmt_int(num, current_x100 / 100);
        while (num[n]) n++;
        num[n++] = '.';
        num[n++] = (char)('0' + (current_x100 / 10) % 10);
        num[n++] = (char)('0' + current_x100 % 10);
        num[n] = '\0';
        text_center(S * 12 / 100, FONT_48,
                    warning ? COL_RED : COL_TEAL, num);
        text_center(S * 12 / 100 + 52, FONT_14, COL_DIM, T("g (magnitude)"));
    }

    /* Área do gráfico. */
    int32_t gx = S * 14 / 100, gw = S * 72 / 100;
    int32_t gy = S * 38 / 100, gh = S * 34 / 100;
    cv_rect(canvas, gx, gy, gw, gh, 8, 0x17171C);
    cv_border(canvas, gx, gy, gw, gh, 8, 2, COL_TRACK);

    /* Linhas de grelha a 1 g e 2 g; limiar a tracejado (segmentos). */
    for (int32_t g = 100; g < SCALE_MAX_X100; g += 100) {
        int32_t y = gy + gh - g * gh / SCALE_MAX_X100;
        cv_line(canvas, gx + 4, y, gx + gw - 4, y, 1, COL_TRACK);
        fmt_g(buf, "", g, "");
        cv_text(canvas, gx - S * 11 / 100, y - 8, S * 10 / 100,
                FONT_14, COL_DIM, TEXT_ALIGN_RIGHT, buf);
    }
    {
        int32_t y = gy + gh - threshold_x100 * gh / SCALE_MAX_X100;
        if (y > gy + 2 && y < gy + gh - 2)
            for (int32_t x = gx + 4; x < gx + gw - 12; x += 14)
                cv_line(canvas, x, y, x + 8, y, 2,
                        warning ? COL_RED : COL_AMBER);
    }

    /* Linha do histórico (mais antigo à esquerda). */
    if (hist_n > 1) {
        int32_t start = (hist_pos - hist_n + HIST) % HIST;
        int32_t px = 0, py = 0;
        for (int32_t i = 0; i < hist_n; i++) {
            int32_t v = hist[(start + i) % HIST];
            if (v > SCALE_MAX_X100) v = SCALE_MAX_X100;
            int32_t x = gx + 4 + i * (gw - 8) / (HIST - 1);
            int32_t y = gy + gh - 2 - v * (gh - 4) / SCALE_MAX_X100;
            if (i > 0)
                cv_line(canvas, px, py, x, y, 3,
                        warning ? COL_RED : COL_TEAL);
            px = x;
            py = y;
        }
        cv_rect(canvas, px - 4, py - 4, 8, 8, RADIUS_CIRCLE,
                warning ? COL_RED : COL_TEXT);
    } else if (!have_data) {
        cv_text(canvas, gx, gy + gh / 2 - 10, gw, FONT_16, COL_DIM,
                TEXT_ALIGN_CENTER, T("Reading accelerometer..."));
    }

    if (warning) {
        text_center(S * 74 / 100, FONT_20, COL_RED, T("TREMOR!"));
    } else {
        fmt_g(buf, T("Peak "), peak_x100, " g");
        text_center(S * 74 / 100, FONT_16, COL_TEXT, buf);
    }
    fmt_g(buf, T("Threshold "), threshold_x100, T(" g - slide to adjust"));
    text_center(S * 81 / 100, FONT_14, COL_DIM, buf);
    {
        char num[12];
        int32_t n = 0;
        const char *pre = T("Tremors: ");
        while (*pre) buf[n++] = *pre++;
        fmt_int(num, tremors);
        const char *p = num;
        while (*p) buf[n++] = *p++;
        pre = T(" - tap clears");
        while (*pre) buf[n++] = *pre++;
        buf[n] = '\0';
    }
    text_center(S * 88 / 100, FONT_14, COL_DIM, buf);
    (void)ox; (void)oy;
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    S = screen_min();
    ox = (sys_info(INFO_SCREEN_WIDTH) - S) / 2;
    oy = (sys_info(INFO_SCREEN_HEIGHT) - S) / 2;
    canvas = ui_create(W_CANVAS, UI_ROOT);
    ui_set(canvas, P_WIDTH, S);
    ui_set(canvas, P_HEIGHT, S);
    ui_set(canvas, P_CLICKABLE, 0);
    ui_set(canvas, P_SCROLLABLE, 0);
    ui_align(canvas, ALIGN_CENTER, 0, 0);
    threshold_x100 = 140;
    current_x100 = 100;
    peak_x100 = 100;
    accel = dev_find(DEV_ACCEL);
    if (accel > 0) dev_open(accel, 25);
    buzzer = dev_find(DEV_VIBRATION);
    speaker = dev_find(DEV_SPEAKER);
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_DEV_DATA && a == accel) {
        gadget_reading_t batch[16];
        int32_t n = dev_take(accel, batch, sizeof batch);
        for (int32_t i = 0; i < n; i++) {
            if (batch[i].count < 3) continue;
            float x = batch[i].v[DEV_ACCEL_X];
            float y = batch[i].v[DEV_ACCEL_Y];
            float z = batch[i].v[DEV_ACCEL_Z];
            float mag = fsqrt(x * x + y * y + z * z);
            push_sample((int32_t)(mag * 100.0f + 0.5f));
        }
    } else if (type == EV_TOUCH_DOWN) {
        clear_all();
    } else if (type == EV_GESTURE && a == GESTURE_UP) {
        threshold_x100 += 10;
        if (threshold_x100 > 250) threshold_x100 = 250;
        buzz(20);
    } else if (type == EV_GESTURE && a == GESTURE_DOWN) {
        threshold_x100 -= 10;
        if (threshold_x100 < 110) threshold_x100 = 110;
        buzz(20);
    } else if (type == EV_BUTTON && b == BTN_DOWN) {
        clear_all();
    }
    (void)b;
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    draw(now_ms);
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    if (accel > 0) dev_close(accel);
}

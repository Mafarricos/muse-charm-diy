/* Snake — a cobra clássica numa grelha 16x16 dentro do círculo do ecrã.
 * Desliza (gesto) ou toca num lado para mudar de direção. Comer faz crescer
 * e acelera. Pontos e recorde guardado entre execuções. Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"snake\",\"title\":\"Snake\","
                "\"icon\":\"game\",\"color\":\"green\",\"uses\":[\"speaker\"]}");

#define N 16
#define MAX_LEN (N * N)

static int32_t canvas, S, OX, OY, speaker, load_op;
static int32_t bx, by, cell;              /* tabuleiro em píxeis do canvas */
static int8_t sx[MAX_LEN], sy[MAX_LEN];   /* cobra: cabeça no índice 0 */
static int32_t len, dirx, diry;
static int32_t qx[3], qy[3], qn;          /* fila de mudanças de direção */
static int32_t foodx, foody;
static int32_t state;                     /* 0 pronto, 1 a jogar, 2 fim */
static int32_t score, best, tick_ms, acc_ms, over_at, won;
static int32_t best_buf, loaded;  /* buffer do load, separado de best */

static int32_t clampi(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static void tone(int32_t hz, int32_t ms)
{
    if (speaker > 0) {
        float p[3] = {(float)hz, (float)ms, 50.0f};
        dev_call(speaker, DEV_SPEAKER_TONE, p, sizeof p, "");
    }
}

static int32_t app_str(char *buf, int32_t n, const char *s)
{
    while (*s) buf[n++] = *s++;
    buf[n] = '\0';
    return n;
}

static int32_t app_int(char *buf, int32_t n, int32_t v)
{
    char num[12];
    fmt_int(num, v);
    return app_str(buf, n, num);
}

static void text_c(int32_t y, int32_t font, int32_t color, const char *t)
{
    cv_text(canvas, 0, y, S, font, color, TEXT_ALIGN_CENTER, t);
}

static int32_t on_snake(int32_t x, int32_t y, int32_t upto)
{
    for (int32_t i = 0; i < upto; i++)
        if (sx[i] == x && sy[i] == y) return 1;
    return 0;
}

static void place_food(void)
{
    if (len >= MAX_LEN) { foodx = -1; return; }
    for (;;) {
        int32_t x = rand_below(N), y = rand_below(N);
        if (!on_snake(x, y, len)) { foodx = x; foody = y; return; }
    }
}

static void save_best(void)
{
    if (score > best) best = score;
    /* Antes do load terminar, guardar pisaria o recorde guardado com
     * um valor ainda sem o merge: fica só em memória até ao EV_DONE. */
    if (loaded && best > 0)
        state_save("best", &best, sizeof best);
}

static void new_game(void)
{
    len = 4;
    for (int32_t i = 0; i < len; i++) {
        sx[i] = (int8_t)(N / 2 - i);
        sy[i] = (int8_t)(N / 2);
    }
    dirx = 1; diry = 0; qn = 0;
    score = 0; tick_ms = 220; acc_ms = 0; won = 0;
    state = 0;
    place_food();
}

static void game_over(void)
{
    state = 2;
    over_at = sys_millis();
    save_best();
    tone(won ? 1046 : 160, won ? 250 : 350);
}

/* Enfileira uma direção, recusando inversões face à última enfileirada
 * (ou à atual), para dois toques rápidos não virarem a cobra ao contrário. */
static void queue_dir(int32_t dx, int32_t dy)
{
    if (state == 2) return;
    int32_t lx = qn ? qx[qn - 1] : dirx;
    int32_t ly = qn ? qy[qn - 1] : diry;
    if ((dx == lx && dy == ly) || (dx == -lx && dy == -ly)) {
        if (state == 0) state = 1;
        return;
    }
    if (qn < 3) { qx[qn] = dx; qy[qn] = dy; qn++; }
    state = 1;
}

static void tick(void)
{
    if (qn > 0) {
        int32_t dx = qx[0], dy = qy[0];
        for (int32_t i = 1; i < qn; i++) { qx[i - 1] = qx[i]; qy[i - 1] = qy[i]; }
        qn--;
        if (!(dx == -dirx && dy == -diry)) { dirx = dx; diry = dy; }
    }
    int32_t nx = sx[0] + dirx, ny = sy[0] + diry;
    if (nx < 0 || ny < 0 || nx >= N || ny >= N) { game_over(); return; }
    int32_t eating = (nx == foodx && ny == foody);
    /* A cauda sai neste passo (se não comer), por isso não conta p/ colisão. */
    if (on_snake(nx, ny, eating ? len : len - 1)) { game_over(); return; }
    int32_t new_len = eating ? len + 1 : len;
    for (int32_t i = new_len - 1; i > 0; i--) {
        sx[i] = sx[i - 1];
        sy[i] = sy[i - 1];
    }
    sx[0] = (int8_t)nx;
    sy[0] = (int8_t)ny;
    len = new_len;
    if (eating) {
        score += 10;
        tick_ms = clampi(tick_ms - 6, 90, 220);
        tone(880, 60);
        if (len >= MAX_LEN) { won = 1; game_over(); return; }
        place_food();
    }
}

static void draw(void)
{
    cv_fill(canvas, COL_BG);
    int32_t board = cell * N;
    cv_rect(canvas, bx, by, board, board, cell / 2, COL_TRACK);
    char buf[40];
    int32_t n = app_str(buf, 0, T("Score "));
    n = app_int(buf, n, score);
    n = app_str(buf, n, T("   Best "));
    app_int(buf, n, best > score ? best : score);
    text_c(by / 3, FONT_14, COL_DIM, buf);
    if (foodx >= 0)
        cv_rect(canvas, bx + foodx * cell + 2, by + foody * cell + 2,
                cell - 4, cell - 4, RADIUS_CIRCLE, COL_RED);
    for (int32_t i = len - 1; i >= 0; i--) {
        int32_t inset = i == 0 ? 1 : 2;
        int32_t col = i == 0 ? 0x8FD0A4 : (i % 2 ? COL_GREEN : 0x4E8F68);
        if (state == 2 && !won) col = COL_DIM;
        cv_rect(canvas, bx + sx[i] * cell + inset, by + sy[i] * cell + inset,
                cell - 2 * inset, cell - 2 * inset, cell / 3, col);
    }
    if (state == 0) {
        text_c(by + board + 6, FONT_14, COL_TEXT, T("Slide to start"));
    } else if (state == 2) {
        text_c(S / 2 - 34, FONT_28, COL_TEXT, won ? T("You won!") : T("Game over"));
        text_c(S / 2 + 6, FONT_14, COL_TEXT, T("Tap to restart"));
    }
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    S = screen_min();
    OX = (sys_info(INFO_SCREEN_WIDTH) - S) / 2;
    OY = (sys_info(INFO_SCREEN_HEIGHT) - S) / 2;
    canvas = make_canvas(S, S);
    int32_t play = S - 2 * (S * 15 / 100);   /* quadrado inscrito no círculo */
    cell = play / N;
    bx = (S - cell * N) / 2;
    by = bx;
    speaker = dev_find(DEV_SPEAKER);
    load_op = state_load("best", &best_buf, sizeof best_buf);
    if (load_op < 0) loaded = 1;
    sys_keep_awake(1);
    new_game();
    draw();
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    static int32_t last;
    int32_t dt = last ? clampi(now_ms - last, 0, 100) : 0;
    last = now_ms;
    if (state == 1) {
        acc_ms += dt;
        while (acc_ms >= tick_ms && state == 1) {
            acc_ms -= tick_ms;
            tick();
        }
    }
    draw();
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_DONE && a == load_op) {
        loaded = 1;
        if (b >= (int32_t)sizeof best_buf && best_buf > best)
            best = best_buf;
        if (best > 0 && (b < (int32_t)sizeof best_buf || best > best_buf))
            state_save("best", &best, sizeof best);
        return;
    }
    if (state == 2) {
        int32_t act = type == EV_TOUCH_DOWN || type == EV_GESTURE ||
                      (type == EV_BUTTON && b == BTN_DOWN);
        if (act && sys_millis() - over_at > 600) new_game();
        return;
    }
    if (type == EV_GESTURE) {
        if (a == GESTURE_LEFT) queue_dir(-1, 0);
        else if (a == GESTURE_RIGHT) queue_dir(1, 0);
        else if (a == GESTURE_UP) queue_dir(0, -1);
        else if (a == GESTURE_DOWN) queue_dir(0, 1);
    } else if (type == EV_TOUCH_DOWN) {
        /* Toque como D-pad: direção dominante a partir do centro. */
        int32_t dx = (a - OX) - S / 2, dy = (b - OY) - S / 2;
        int32_t adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
        if (adx < S / 10 && ady < S / 10) return;
        if (adx > ady) queue_dir(dx > 0 ? 1 : -1, 0);
        else queue_dir(0, dy > 0 ? 1 : -1);
    } else if (type == EV_BUTTON && b == BTN_DOWN) {
        if (a == BUTTON_LEFT) queue_dir(-1, 0);
        else if (a == BUTTON_RIGHT) queue_dir(1, 0);
        else if (a == BUTTON_UP) queue_dir(0, -1);
        else if (a == BUTTON_DOWN) queue_dir(0, 1);
    }
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    save_best();
    sys_keep_awake(0);
}

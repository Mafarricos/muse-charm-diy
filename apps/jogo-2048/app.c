/* 2048 — desliza para fundir peças iguais; cada peça funde no máximo uma
 * vez por movimento. Peça nova 2 (90%) ou 4. Pontos e recorde guardado.
 * Recomeço: botão «Novo» no ecrã ou toque longo. Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"jogo-2048\",\"title\":\"2048\","
                "\"icon\":\"game\",\"color\":\"orange\",\"uses\":[\"speaker\"]}");

static int32_t canvas, S, OX, OY, speaker, load_op;
static int32_t bx, by, cell, gap, board_px;
static int32_t btn_x, btn_y, btn_w, btn_h;
static int32_t board[4][4];               /* [y][x], 0 = vazio */
static int32_t score, best, over, won, win_until;
static int32_t best_buf, loaded;  /* buffer do load, separado de best */
static int32_t spawn_x, spawn_y, spawn_at;
static int32_t down_at, down_x, down_y;

static int32_t clampi(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static void tone(int32_t hz, int32_t ms)
{
    if (speaker > 0) {
        float p[3] = {(float)hz, (float)ms, 45.0f};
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

static void save_best(void)
{
    if (score > best) best = score;
    /* Antes do load terminar, guardar pisaria o recorde guardado com
     * um valor ainda sem o merge: fica só em memória até ao EV_DONE. */
    if (loaded && best > 0)
        state_save("best", &best, sizeof best);
}

static void spawn_tile(void)
{
    int32_t empty[16], n = 0;
    for (int32_t y = 0; y < 4; y++)
        for (int32_t x = 0; x < 4; x++)
            if (board[y][x] == 0) empty[n++] = y * 4 + x;
    if (n == 0) { spawn_x = -1; return; }
    int32_t pick = empty[rand_below(n)];
    spawn_x = pick % 4;
    spawn_y = pick / 4;
    board[spawn_y][spawn_x] = rand_below(10) == 0 ? 4 : 2;
    spawn_at = sys_millis();
}

static int32_t any_move(void)
{
    for (int32_t y = 0; y < 4; y++)
        for (int32_t x = 0; x < 4; x++) {
            if (board[y][x] == 0) return 1;
            if (x < 3 && board[y][x] == board[y][x + 1]) return 1;
            if (y < 3 && board[y][x] == board[y + 1][x]) return 1;
        }
    return 0;
}

static void new_game(void)
{
    save_best();
    for (int32_t y = 0; y < 4; y++)
        for (int32_t x = 0; x < 4; x++)
            board[y][x] = 0;
    score = 0;
    over = 0;
    won = 0;
    win_until = 0;
    down_at = 0;
    spawn_tile();
    spawn_tile();
}

/* Desliza na direção (dx,dy). Devolve 1 se o tabuleiro mudou. */
static int32_t move_dir(int32_t dx, int32_t dy)
{
    int32_t changed = 0, gained = 0, biggest = 0;
    for (int32_t line = 0; line < 4; line++) {
        int32_t vals[4], out[4] = {0, 0, 0, 0}, m = 0;
        for (int32_t k = 0; k < 4; k++) {
            int32_t x = dx ? (dx > 0 ? 3 - k : k) : line;
            int32_t y = dy ? (dy > 0 ? 3 - k : k) : line;
            vals[k] = board[y][x];
        }
        /* Compacta e funde pares vizinhos; a peça fundida não volta a
         * fundir neste movimento (o índice salta o par consumido). */
        int32_t compact[4], cn = 0;
        for (int32_t k = 0; k < 4; k++)
            if (vals[k]) compact[cn++] = vals[k];
        for (int32_t k = 0; k < cn; k++) {
            if (k + 1 < cn && compact[k] == compact[k + 1]) {
                out[m] = compact[k] * 2;
                gained += out[m];
                if (out[m] > biggest) biggest = out[m];
                m++;
                k++;
            } else {
                out[m++] = compact[k];
            }
        }
        for (int32_t k = 0; k < 4; k++) {
            int32_t x = dx ? (dx > 0 ? 3 - k : k) : line;
            int32_t y = dy ? (dy > 0 ? 3 - k : k) : line;
            if (board[y][x] != out[k]) changed = 1;
            board[y][x] = out[k];
        }
    }
    if (!changed) return 0;
    score += gained;
    if (biggest >= 2048 && !won) {
        won = 1;
        win_until = sys_millis() + 2500;
        tone(1046, 300);
    } else if (biggest > 0) {
        int32_t exp = 0, v = biggest;
        while (v > 2) { v /= 2; exp++; }
        tone(320 + exp * 45, 70);
    } else {
        tone(260, 35);
    }
    spawn_tile();
    if (!any_move()) {
        over = 1;
        save_best();
        tone(160, 350);
    }
    return 1;
}

static int32_t tile_color(int32_t v)
{
    switch (v) {
    case 2:    return 0x3A3A44;
    case 4:    return 0x4A4A3A;
    case 8:    return 0xB07A3E;
    case 16:   return 0xC06A35;
    case 32:   return 0xC05A50;
    case 64:   return 0xB03A30;
    case 128:  return 0xC7A252;
    case 256:  return 0xBFA03E;
    case 512:  return 0xA8A83A;
    case 1024: return 0x5FA87D;
    case 2048: return 0x4FA8A0;
    default:   return 0x5E7FA6;
    }
}

static void draw(void)
{
    cv_fill(canvas, COL_BG);
    char buf[48];
    int32_t n = app_str(buf, 0, T("Score "));
    n = app_int(buf, n, score);
    n = app_str(buf, n, T("   Best "));
    app_int(buf, n, best > score ? best : score);
    text_c(by / 3, FONT_14, COL_DIM, buf);

    cv_rect(canvas, bx, by, board_px, board_px, gap, COL_TRACK);
    int32_t now = sys_millis();
    for (int32_t y = 0; y < 4; y++) {
        for (int32_t x = 0; x < 4; x++) {
            int32_t px = bx + gap + x * (cell + gap);
            int32_t py = by + gap + y * (cell + gap);
            cv_rect(canvas, px, py, cell, cell, gap, 0x1E1E24);
            int32_t v = board[y][x];
            if (!v) continue;
            int32_t inset = 0;
            if (x == spawn_x && y == spawn_y) {
                int32_t age = now - spawn_at;
                if (age < 150) inset = cell / 4 * (150 - age) / 150;
            }
            cv_rect(canvas, px + inset, py + inset, cell - 2 * inset,
                    cell - 2 * inset, gap, tile_color(v));
            char num[12];
            fmt_int(num, v);
            int32_t digits = 0;
            while (num[digits]) digits++;
            int32_t font = digits <= 2 ? FONT_28 :
                           digits == 3 ? FONT_20 : FONT_16;
            int32_t fh = digits <= 2 ? 28 : digits == 3 ? 20 : 16;
            cv_text(canvas, px, py + (cell - fh) / 2 - 2, cell, font,
                    v <= 4 ? COL_TEXT : 0xFFF6E8, TEXT_ALIGN_CENTER, num);
        }
    }

    cv_rect(canvas, btn_x, btn_y, btn_w, btn_h, btn_h / 2, 0x2A2A33);
    cv_border(canvas, btn_x, btn_y, btn_w, btn_h, btn_h / 2, 2, COL_DIM);
    cv_text(canvas, btn_x, btn_y + (btn_h - 16) / 2 - 2, btn_w, FONT_16,
            COL_TEXT, TEXT_ALIGN_CENTER, T("New"));

    if (won && now < win_until) {
        cv_opa(canvas, 200);
        cv_rect(canvas, S / 4, S / 2 - 24, S / 2, 48, 12, 0x000000);
        cv_opa(canvas, OPA_COVER);
        text_c(S / 2 - 13, FONT_20, COL_AMBER, T("2048! Keep going"));
    }
    if (over) {
        cv_opa(canvas, 170);
        cv_rect(canvas, bx, by, board_px, board_px, gap, 0x000000);
        cv_opa(canvas, OPA_COVER);
        text_c(S / 2 - 34, FONT_28, COL_TEXT, T("No motion"));
        text_c(S / 2 + 6, FONT_14, COL_TEXT, T("Tap \"New\""));
    }
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    S = screen_min();
    OX = (sys_info(INFO_SCREEN_WIDTH) - S) / 2;
    OY = (sys_info(INFO_SCREEN_HEIGHT) - S) / 2;
    canvas = make_canvas(S, S);
    int32_t play = S - 2 * (S * 15 / 100);
    gap = clampi(play * 2 / 100, 4, 10);
    cell = (play - gap * 5) / 4;
    board_px = cell * 4 + gap * 5;
    bx = (S - board_px) / 2;
    by = bx;
    btn_w = clampi(S / 3, 90, 140);
    btn_h = clampi(S / 12, 26, 40);
    btn_x = (S - btn_w) / 2;
    btn_y = by + board_px + 6;
    speaker = dev_find(DEV_SPEAKER);
    load_op = state_load("best", &best_buf, sizeof best_buf);
    if (load_op < 0) loaded = 1;
    sys_keep_awake(1);
    new_game();
    draw();
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    if (down_at && now_ms - down_at > 700) {
        down_at = 0;
        tone(520, 80);
        new_game();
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
    if (type == EV_GESTURE) {
        down_at = 0;
        if (over) return;
        if (a == GESTURE_LEFT) move_dir(-1, 0);
        else if (a == GESTURE_RIGHT) move_dir(1, 0);
        else if (a == GESTURE_UP) move_dir(0, -1);
        else if (a == GESTURE_DOWN) move_dir(0, 1);
    } else if (type == EV_TOUCH_DOWN) {
        int32_t x = a - OX, y = b - OY;
        if (x >= btn_x && x < btn_x + btn_w &&
            y >= btn_y && y < btn_y + btn_h) {
            tone(520, 80);
            new_game();
            return;
        }
        down_at = sys_millis();
        down_x = x;
        down_y = y;
    } else if (type == EV_TOUCH_MOVE) {
        int32_t dx = (a - OX) - down_x, dy = (b - OY) - down_y;
        if (dx * dx + dy * dy > 24 * 24) down_at = 0;
    } else if (type == EV_TOUCH_UP) {
        down_at = 0;
    } else if (type == EV_BUTTON && b == BTN_LONG) {
        tone(520, 80);
        new_game();
    } else if (type == EV_BUTTON && b == BTN_DOWN && !over) {
        if (a == BUTTON_LEFT) move_dir(-1, 0);
        else if (a == BUTTON_RIGHT) move_dir(1, 0);
        else if (a == BUTTON_UP) move_dir(0, -1);
        else if (a == BUTTON_DOWN) move_dir(0, 1);
    }
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    save_best();
    sys_keep_awake(0);
}

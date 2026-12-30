/* Invasores — defende a base: arrasta a nave na horizontal, o tiro é
 * automático. As filas descem e disparam; cada nível é mais rápido e mais
 * baixo. 3 vidas, pontos e recorde guardado. Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"invaders\",\"title\":\"Invaders\","
                "\"icon\":\"game\",\"color\":\"purple\","
                "\"uses\":[\"speaker\",\"vibration\"]}");

#define COLS 6
#define MAX_ROWS 5
#define MAX_PB 4
#define MAX_EB 6

static int32_t canvas, S, OX, speaker, buzzer, load_op;
static int32_t bx, by, P;
static int32_t iw, ih, gapx, gapy, fw;    /* invasor e formação */
static int32_t ship_w, ship_h, ship_x, ship_y;
static int8_t alive[MAX_ROWS][COLS];
static int32_t rows, fx, fy, fdir, killed, total;
static int32_t pbx[MAX_PB], pby[MAX_PB], pb_on[MAX_PB];
static int32_t ebx[MAX_EB], eby[MAX_EB], eb_on[MAX_EB];
static int32_t state;                     /* 0 pronto, 1 jogar, 2 fim, 3 nível */
static int32_t score, best, lives, level;
static int32_t best_buf, loaded;  /* buffer do load, separado de best */
static int32_t step_acc, fire_acc, enemy_acc, pause_ms, invuln_ms, over_at;
static int32_t boom_x, boom_y, boom_ms;

static const int32_t row_color[MAX_ROWS] = {
    COL_RED, COL_AMBER, COL_GREEN, COL_TEAL, COL_BLUE
};

static int32_t clampi(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static void tone(int32_t hz, int32_t ms, int32_t vol)
{
    if (speaker > 0) {
        float p[3] = {(float)hz, (float)ms, (float)vol};
        dev_call(speaker, DEV_SPEAKER_TONE, p, sizeof p, "");
    }
}

static void buzz(int32_t ms)
{
    if (buzzer > 0) {
        float p[1] = {(float)ms};
        dev_call(buzzer, DEV_VIBRATION_BUZZ, p, sizeof p, "");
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

static void setup_level(void)
{
    rows = clampi(3 + level, 4, MAX_ROWS);
    total = rows * COLS;
    killed = 0;
    for (int32_t r = 0; r < MAX_ROWS; r++)
        for (int32_t c = 0; c < COLS; c++)
            alive[r][c] = r < rows;
    fx = bx + (P - fw) / 2;
    fy = by + P * (10 + level * 2) / 100;
    if (fy > by + P / 4) fy = by + P / 4;
    fdir = 1;
    for (int32_t i = 0; i < MAX_PB; i++) pb_on[i] = 0;
    for (int32_t i = 0; i < MAX_EB; i++) eb_on[i] = 0;
    step_acc = fire_acc = enemy_acc = 0;
    boom_ms = 0;
}

static void new_game(void)
{
    score = 0;
    lives = 3;
    level = 1;
    ship_x = bx + P / 2;
    invuln_ms = 0;
    setup_level();
    state = 0;
}

static void game_over(void)
{
    state = 2;
    over_at = sys_millis();
    save_best();
    tone(140, 400, 60);
    buzz(250);
}

static void lose_life(void)
{
    lives--;
    tone(140, 300, 60);
    buzz(180);
    for (int32_t i = 0; i < MAX_EB; i++) eb_on[i] = 0;
    if (lives <= 0) {
        game_over();
    } else {
        invuln_ms = 1500;
        /* A formação volta ao topo para dar respiro. */
        fx = bx + (P - fw) / 2;
        fy = by + P * 12 / 100;
    }
}

static int32_t inv_x(int32_t c) { return fx + c * (iw + gapx); }
static int32_t inv_y(int32_t r) { return fy + r * (ih + gapy); }
static int32_t formation_bottom(void)
{
    /* Só filas vivas: filas mortas em baixo não fazem perder vida. */
    for (int32_t r = rows - 1; r >= 0; r--)
        for (int32_t c = 0; c < COLS; c++)
            if (alive[r][c])
                return fy + r * (ih + gapy) + ih;
    return fy;
}

/* Extremos horizontais das colunas vivas (colunas mortas não fazem
 * a formação bater na parede antes do tempo). */
static void formation_extents(int32_t *left, int32_t *right)
{
    int32_t lo = COLS, hi = -1;
    for (int32_t c = 0; c < COLS; c++)
        for (int32_t r = 0; r < rows; r++)
            if (alive[r][c]) {
                if (c < lo) lo = c;
                if (c > hi) hi = c;
            }
    if (hi < 0) { *left = fx; *right = fx + fw; return; }
    *left = fx + lo * (iw + gapx);
    *right = fx + hi * (iw + gapx) + iw;
}

static void formation_step(void)
{
    int32_t dx = fdir * clampi(P * 2 / 100, 3, 8);
    int32_t left, right;
    formation_extents(&left, &right);
    if (left + dx < bx + 2 || right + dx > bx + P - 2) {
        fdir = -fdir;
        fy += clampi(P * 4 / 100, 6, 14);
        if (formation_bottom() >= ship_y - 4) lose_life();
    } else {
        fx += dx;
    }
}

static void player_fire(void)
{
    for (int32_t i = 0; i < MAX_PB; i++) {
        if (!pb_on[i]) {
            pb_on[i] = 1;
            pbx[i] = ship_x;
            pby[i] = ship_y - 4;
            tone(1150, 35, 22);
            return;
        }
    }
}

static void enemy_fire(void)
{
    int32_t c = rand_below(COLS);
    for (int32_t tries = 0; tries < COLS; tries++, c = (c + 1) % COLS) {
        for (int32_t r = rows - 1; r >= 0; r--) {
            if (!alive[r][c]) continue;
            for (int32_t i = 0; i < MAX_EB; i++) {
                if (!eb_on[i]) {
                    eb_on[i] = 1;
                    ebx[i] = inv_x(c) + iw / 2;
                    eby[i] = inv_y(r) + ih + 2;
                    return;
                }
            }
            return;
        }
    }
}

static void update(int32_t dt)
{
    if (boom_ms > 0) boom_ms -= dt;
    if (state == 3) {
        pause_ms -= dt;
        if (pause_ms <= 0) {
            level++;
            setup_level();
            state = 1;
        }
        return;
    }
    if (state != 1) return;
    if (invuln_ms > 0) invuln_ms -= dt;

    step_acc += dt;
    int32_t step_ms = clampi(620 - level * 50 - killed * 10, 170, 620);
    while (step_acc >= step_ms && state == 1) {
        step_acc -= step_ms;
        formation_step();
    }
    if (state != 1) return;

    fire_acc += dt;
    if (fire_acc >= 420) { fire_acc = 0; player_fire(); }
    enemy_acc += dt;
    if (enemy_acc >= clampi(950 - level * 80, 400, 950)) {
        enemy_acc = 0;
        enemy_fire();
    }

    int32_t pb_step = P * 115 / 100 * dt / 1000 + 1;
    int32_t bullet_h = clampi(P * 4 / 100, 6, 14);
    for (int32_t i = 0; i < MAX_PB; i++) {
        if (!pb_on[i]) continue;
        pby[i] -= pb_step;
        if (pby[i] < by) { pb_on[i] = 0; continue; }
        for (int32_t r = 0; r < rows && pb_on[i]; r++) {
            for (int32_t c = 0; c < COLS; c++) {
                if (!alive[r][c]) continue;
                int32_t x = inv_x(c), y = inv_y(r);
                if (pbx[i] >= x && pbx[i] <= x + iw &&
                    pby[i] <= y + ih && pby[i] + bullet_h >= y) {
                    alive[r][c] = 0;
                    pb_on[i] = 0;
                    killed++;
                    score += (MAX_ROWS - r) * 10;
                    boom_x = x + iw / 2;
                    boom_y = y + ih / 2;
                    boom_ms = 160;
                    tone(320, 70, 45);
                    if (killed >= total) {
                        score += 100;
                        state = 3;
                        pause_ms = 1300;
                        tone(880, 200, 50);
                    }
                    break;
                }
            }
        }
    }

    int32_t eb_step = P * 58 / 100 * dt / 1000 + 1;
    for (int32_t i = 0; i < MAX_EB; i++) {
        if (!eb_on[i]) continue;
        eby[i] += eb_step;
        if (eby[i] > by + P) { eb_on[i] = 0; continue; }
        if (invuln_ms <= 0 &&
            ebx[i] >= ship_x - ship_w / 2 && ebx[i] <= ship_x + ship_w / 2 &&
            eby[i] + bullet_h >= ship_y && eby[i] <= ship_y + ship_h) {
            eb_on[i] = 0;
            lose_life();
            if (state != 1) return;
        }
    }
}

static void draw_invader(int32_t x, int32_t y, int32_t color, int32_t legs)
{
    cv_rect(canvas, x, y, iw, ih, ih / 3, color);
    int32_t eye = clampi(iw / 6, 2, 5);
    cv_rect(canvas, x + iw / 4 - eye / 2, y + ih / 3, eye, eye, 1, COL_BG);
    cv_rect(canvas, x + 3 * iw / 4 - eye / 2, y + ih / 3, eye, eye, 1, COL_BG);
    int32_t leg_y = y + ih;
    int32_t off = legs ? iw / 5 : iw / 8;
    cv_rect(canvas, x + off, leg_y, eye, eye, 1, color);
    cv_rect(canvas, x + iw - off - eye, leg_y, eye, eye, 1, color);
}

static void draw(void)
{
    cv_fill(canvas, COL_BG);
    cv_rect(canvas, bx, by, P, P, P / 24, COL_TRACK);
    char buf[48];
    int32_t n = app_str(buf, 0, T("Score "));
    n = app_int(buf, n, score);
    n = app_str(buf, n, T("   Best "));
    app_int(buf, n, best > score ? best : score);
    text_c(by / 3, FONT_14, COL_DIM, buf);
    /* Vidas e nível dentro do topo da área de jogo. */
    for (int32_t i = 0; i < lives; i++) {
        int32_t x = bx + 8 + i * (ship_w / 2 + 6);
        cv_triangle(canvas, x, by + 16, x + ship_w / 4, by + 4,
                    x + ship_w / 2, by + 16, COL_TEAL);
    }
    n = app_str(buf, 0, T("Lv "));
    app_int(buf, n, level);
    cv_text(canvas, bx + P - 64, by + 2, 56, FONT_14, COL_DIM,
            TEXT_ALIGN_RIGHT, buf);

    int32_t legs = (sys_millis() / 400) % 2;
    for (int32_t r = 0; r < rows; r++)
        for (int32_t c = 0; c < COLS; c++)
            if (alive[r][c])
                draw_invader(inv_x(c), inv_y(r), row_color[r], legs);

    int32_t bullet_h = clampi(P * 4 / 100, 6, 14);
    for (int32_t i = 0; i < MAX_PB; i++)
        if (pb_on[i])
            cv_rect(canvas, pbx[i] - 1, pby[i], 3, bullet_h, 1, COL_AMBER);
    for (int32_t i = 0; i < MAX_EB; i++)
        if (eb_on[i])
            cv_rect(canvas, ebx[i] - 1, eby[i], 3, bullet_h, 1, COL_RED);

    if (boom_ms > 0) {
        int32_t r = iw / 2;
        cv_arc(canvas, boom_x, boom_y, r, 3, 0, 360, COL_AMBER);
    }

    if (!(invuln_ms > 0 && (sys_millis() / 140) % 2)) {
        cv_triangle(canvas, ship_x - ship_w / 2, ship_y + ship_h,
                    ship_x, ship_y, ship_x + ship_w / 2, ship_y + ship_h,
                    COL_TEAL);
        cv_rect(canvas, ship_x - 2, ship_y - 5, 4, 7, 2, COL_TEXT);
    }

    if (state == 0) {
        text_c(S / 2 - 16, FONT_20, COL_TEXT, T("Drag the ship"));
        text_c(S / 2 + 14, FONT_14, COL_DIM, T("Tap to start"));
    } else if (state == 3) {
        text_c(S / 2 - 16, FONT_20, COL_TEXT, T("Level cleared! +100"));
    } else if (state == 2) {
        text_c(S / 2 - 34, FONT_28, COL_TEXT, T("Game over"));
        text_c(S / 2 + 6, FONT_14, COL_TEXT, T("Tap to restart"));
    }
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    S = screen_min();
    OX = (sys_info(INFO_SCREEN_WIDTH) - S) / 2;
    canvas = make_canvas(S, S);
    P = S - 2 * (S * 15 / 100);
    bx = by = (S - P) / 2;
    iw = P * 9 / 100;
    ih = P * 6 / 100;
    gapx = P * 3 / 100;
    gapy = P * 4 / 100;
    fw = COLS * iw + (COLS - 1) * gapx;
    ship_w = P * 11 / 100;
    ship_h = P * 7 / 100;
    ship_y = by + P - ship_h - 4;
    speaker = dev_find(DEV_SPEAKER);
    buzzer = dev_find(DEV_VIBRATION);
    load_op = state_load("best", &best_buf, sizeof best_buf);
    if (load_op < 0) loaded = 1;
    sys_keep_awake(1);
    new_game();
    draw();
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    static int32_t last;
    int32_t dt = last ? clampi(now_ms - last, 0, 50) : 0;
    last = now_ms;
    update(dt);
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
    if (type == EV_TOUCH_DOWN || type == EV_TOUCH_MOVE) {
        if (state == 2) {
            if (type == EV_TOUCH_DOWN && sys_millis() - over_at > 600)
                new_game();
            return;
        }
        if (state == 0 && type == EV_TOUCH_DOWN) state = 1;
        ship_x = clampi(a - OX, bx + ship_w / 2, bx + P - ship_w / 2);
    } else if (type == EV_BUTTON && b == BTN_DOWN) {
        if (state == 2) {
            if (sys_millis() - over_at > 600) new_game();
        } else if (a == BUTTON_LEFT) {
            if (state == 0) state = 1;
            ship_x = clampi(ship_x - P / 10, bx + ship_w / 2, bx + P - ship_w / 2);
        } else if (a == BUTTON_RIGHT) {
            if (state == 0) state = 1;
            ship_x = clampi(ship_x + P / 10, bx + ship_w / 2, bx + P - ship_w / 2);
        } else if (a == BUTTON_PRIMARY || a == BUTTON_ENTER) {
            if (state == 0) state = 1;
            else if (state == 1) fire_acc = 420;
        }
    }
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    save_best();
    sys_keep_awake(0);
}

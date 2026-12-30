/* Tetris — poço 10x20 centrado no círculo, 7 tetraminós (saco de 7),
 * peça seguinte, peça fantasma, linhas/pontos/níveis e recorde guardado.
 * Controlos (ecrã redondo pequeno):
 *  - toque no terço esquerdo/direito: move; toque no centro: roda;
 *  - arrastar na horizontal: move passo a passo; arrastar para baixo:
 *    descida suave (+1 ponto/linha); arrastar para cima: roda;
 *  - deslizar (gesto) esquerda/direita: move; cima: roda;
 *    baixo: queda imediata (+2 pontos/linha);
 *  - botões de navegação, se existirem: esquerda/direita/cima/baixo;
 *    botão secundário ou BACK: pausa.
 * Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"tetris\",\"title\":\"Tetris\","
                "\"icon\":\"game\",\"color\":\"purple\","
                "\"uses\":[\"speaker\"]}");

#define COLS 10
#define ROWS 20
#define ST_PLAY 0
#define ST_OVER 1
#define ST_PAUSE 2

/* Células base de cada peça numa caixa n x n (I=4, O=2, restantes=3). */
static const int8_t piece_n[7] = {4, 2, 3, 3, 3, 3, 3};
static const int8_t piece_cells[7][4][2] = {
    {{0, 1}, {1, 1}, {2, 1}, {3, 1}}, /* I */
    {{0, 0}, {1, 0}, {0, 1}, {1, 1}}, /* O */
    {{1, 0}, {0, 1}, {1, 1}, {2, 1}}, /* T */
    {{1, 0}, {2, 0}, {0, 1}, {1, 1}}, /* S */
    {{0, 0}, {1, 0}, {1, 1}, {2, 1}}, /* Z */
    {{0, 0}, {0, 1}, {1, 1}, {2, 1}}, /* J */
    {{2, 0}, {0, 1}, {1, 1}, {2, 1}}, /* L */
};
static const int32_t piece_color[7] = {
    0x35C4D8, 0xC7A252, 0x9B6DD6, 0x5FA87D, 0xC05A50, 0x5E7FA6, 0xD07B3F
};

static int32_t canvas, speaker, scr_w, scr_h, size;
static int32_t cell, well_x, well_y, panel_x, panel_w;
static uint8_t board[ROWS][COLS];
static int32_t bag[7], bag_pos;
static int32_t cur, nxt, rot, px, py;
static int32_t state, score, lines, level, best, load_op;
static int32_t best_buf, loaded;
static int32_t grav_acc, lock_deadline, lock_resets, dirty;
static int32_t touch_x, touch_y, anchor_x, anchor_y, touch_ms, touch_acted;

static void tone(int32_t hz, int32_t ms, int32_t vol)
{
    if (speaker > 0) {
        float p[3] = {(float)hz, (float)ms, (float)vol};
        dev_call(speaker, DEV_SPEAKER_TONE, p, sizeof p, "");
    }
}

static int32_t add_str(char *buf, int32_t n, const char *s)
{
    while (*s) buf[n++] = *s++;
    buf[n] = '\0';
    return n;
}

static int32_t add_int(char *buf, int32_t n, int32_t v)
{
    char num[12];
    fmt_int(num, v);
    return add_str(buf, n, num);
}

/* Célula i da peça em rotação r, coordenadas na caixa. */
static void cell_xy(int32_t piece, int32_t r, int32_t i, int32_t *x, int32_t *y)
{
    int32_t cx = piece_cells[piece][i][0];
    int32_t cy = piece_cells[piece][i][1];
    int32_t n = piece_n[piece];
    for (int32_t k = 0; k < r; k++) {
        int32_t t = cx;
        cx = n - 1 - cy;
        cy = t;
    }
    *x = cx;
    *y = cy;
}

static int32_t collides(int32_t piece, int32_t r, int32_t ox, int32_t oy)
{
    for (int32_t i = 0; i < 4; i++) {
        int32_t cx, cy;
        cell_xy(piece, r, i, &cx, &cy);
        int32_t x = ox + cx, y = oy + cy;
        if (x < 0 || x >= COLS || y >= ROWS) return 1;
        if (y >= 0 && board[y][x]) return 1;
    }
    return 0;
}

static int32_t draw_from_bag(void)
{
    if (bag_pos >= 7) {
        for (int32_t i = 0; i < 7; i++) bag[i] = i;
        for (int32_t i = 6; i > 0; i--) {
            int32_t j = rand_below(i + 1);
            int32_t t = bag[i];
            bag[i] = bag[j];
            bag[j] = t;
        }
        bag_pos = 0;
    }
    return bag[bag_pos++];
}

static int32_t drop_interval(void)
{
    int32_t ms = 800 - (level - 1) * 70;
    return ms < 80 ? 80 : ms;
}

static void save_best(void)
{
    if (score > best) best = score;
    /* Antes do load terminar, guardar pisaria o recorde guardado com
     * um valor ainda sem o merge: fica só em memória até ao EV_DONE. */
    if (loaded && best > 0)
        state_save("best", &best, sizeof best);
}

static void spawn(void)
{
    cur = nxt;
    nxt = draw_from_bag();
    rot = 0;
    px = (COLS - piece_n[cur]) / 2;
    py = cur == 0 ? -1 : 0; /* I nasce uma linha acima */
    grav_acc = 0;
    lock_deadline = 0;
    lock_resets = 0;
    if (collides(cur, rot, px, py)) {
        if (!collides(cur, rot, px, py - 1)) {
            py--;
        } else {
            state = ST_OVER;
            save_best();
            tone(160, 350, 50);
        }
    }
    dirty = 1;
}

static void new_game(void)
{
    for (int32_t y = 0; y < ROWS; y++)
        for (int32_t x = 0; x < COLS; x++)
            board[y][x] = 0;
    score = 0;
    lines = 0;
    level = 1;
    state = ST_PLAY;
    bag_pos = 7;
    nxt = draw_from_bag();
    spawn();
}

static void lock_piece(void)
{
    int32_t above = 0;
    for (int32_t i = 0; i < 4; i++) {
        int32_t cx, cy;
        cell_xy(cur, rot, i, &cx, &cy);
        int32_t x = px + cx, y = py + cy;
        if (y < 0) above = 1;
        else board[y][x] = (uint8_t)(cur + 1);
    }
    if (above) {
        state = ST_OVER;
        save_best();
        tone(160, 350, 50);
        dirty = 1;
        return;
    }
    /* Limpa linhas completas, de baixo para cima. */
    int32_t cleared = 0;
    int32_t dst = ROWS - 1;
    for (int32_t y = ROWS - 1; y >= 0; y--) {
        int32_t full = 1;
        for (int32_t x = 0; x < COLS; x++)
            if (!board[y][x]) full = 0;
        if (full) {
            cleared++;
        } else {
            if (dst != y)
                for (int32_t x = 0; x < COLS; x++)
                    board[dst][x] = board[y][x];
            dst--;
        }
    }
    for (int32_t y = dst; y >= 0; y--)
        for (int32_t x = 0; x < COLS; x++)
            board[y][x] = 0;
    if (cleared) {
        static const int32_t pts[5] = {0, 100, 300, 500, 800};
        score += pts[cleared] * level;
        lines += cleared;
        int32_t new_level = 1 + lines / 10;
        if (new_level > level) {
            level = new_level;
            tone(1046, 140, 45);
        } else {
            tone(cleared == 4 ? 880 : 660, 110, 45);
        }
        if (score > best) best = score;
    } else {
        tone(220, 45, 30);
    }
    spawn();
}

static void note_grounded_action(void)
{
    /* Mover/rodar encostado ao fundo renova o prazo de fixação (máx. 10). */
    if (collides(cur, rot, px, py + 1) && lock_resets < 10) {
        lock_deadline = sys_millis() + 450;
        lock_resets++;
    }
    dirty = 1;
}

static void try_move(int32_t dx)
{
    if (state != ST_PLAY) return;
    if (!collides(cur, rot, px + dx, py)) {
        px += dx;
        note_grounded_action();
    }
}

static void try_rotate(void)
{
    if (state != ST_PLAY) return;
    static const int8_t kicks[6][2] = {
        {0, 0}, {-1, 0}, {1, 0}, {-2, 0}, {2, 0}, {0, -1}
    };
    int32_t nr = (rot + 1) & 3;
    for (int32_t i = 0; i < 6; i++) {
        if (!collides(cur, nr, px + kicks[i][0], py + kicks[i][1])) {
            rot = nr;
            px += kicks[i][0];
            py += kicks[i][1];
            tone(740, 30, 22);
            note_grounded_action();
            return;
        }
    }
}

static void soft_step(void)
{
    if (state != ST_PLAY) return;
    if (!collides(cur, rot, px, py + 1)) {
        py++;
        score++;
        grav_acc = 0;
        dirty = 1;
    }
}

static void hard_drop(void)
{
    if (state != ST_PLAY) return;
    int32_t n = 0;
    while (!collides(cur, rot, px, py + 1)) {
        py++;
        n++;
    }
    score += 2 * n;
    lock_piece();
}

static void draw_cell(int32_t gx, int32_t gy, int32_t color, int32_t ghost)
{
    int32_t x = well_x + gx * cell, y = well_y + gy * cell;
    if (ghost) {
        cv_border(canvas, x + 1, y + 1, cell - 2, cell - 2, 2, 1, color);
    } else {
        cv_rect(canvas, x + 1, y + 1, cell - 2, cell - 2, 2, color);
        cv_rect(canvas, x + cell / 4, y + cell / 4,
                cell / 2 > 2 ? cell / 2 : 2, 2, 1, 0xFFFFFF);
    }
}

static void draw(void)
{
    char buf[48];
    int32_t n;
    cv_fill(canvas, COL_BG);
    /* Poço */
    cv_rect(canvas, well_x - 2, well_y - 2, COLS * cell + 4, ROWS * cell + 4,
            4, 0x1A1A20);
    cv_border(canvas, well_x - 2, well_y - 2, COLS * cell + 4,
              ROWS * cell + 4, 4, 1, COL_TRACK);
    for (int32_t x = 1; x < COLS; x++)
        cv_line(canvas, well_x + x * cell, well_y, well_x + x * cell,
                well_y + ROWS * cell, 1, 0x23232B);
    for (int32_t y = 1; y < ROWS; y++)
        cv_line(canvas, well_x, well_y + y * cell, well_x + COLS * cell,
                well_y + y * cell, 1, 0x23232B);
    for (int32_t y = 0; y < ROWS; y++)
        for (int32_t x = 0; x < COLS; x++)
            if (board[y][x])
                draw_cell(x, y, piece_color[board[y][x] - 1], 0);
    if (state == ST_PLAY) {
        /* Fantasma: onde a peça cai. */
        int32_t gy = py;
        while (!collides(cur, rot, px, gy + 1)) gy++;
        if (gy != py)
            for (int32_t i = 0; i < 4; i++) {
                int32_t cx, cy;
                cell_xy(cur, rot, i, &cx, &cy);
                if (gy + cy >= 0)
                    draw_cell(px + cx, gy + cy, 0x4A4A55, 1);
            }
        for (int32_t i = 0; i < 4; i++) {
            int32_t cx, cy;
            cell_xy(cur, rot, i, &cx, &cy);
            if (py + cy >= 0)
                draw_cell(px + cx, py + cy, piece_color[cur], 0);
        }
    }
    /* Painel lateral: seguinte, pontos, nível, linhas, recorde, ajuda. */
    int32_t ty = well_y;
    cv_text(canvas, panel_x, ty, panel_w, FONT_14, COL_DIM,
            TEXT_ALIGN_LEFT, T("Next"));
    ty += 18;
    int32_t mc = cell - 2 > 6 ? cell - 2 : 6;
    int32_t n_n = piece_n[nxt];
    int32_t ox = panel_x + (panel_w - n_n * mc) / 2;
    for (int32_t i = 0; i < 4; i++) {
        int32_t cx, cy;
        cell_xy(nxt, 0, i, &cx, &cy);
        cv_rect(canvas, ox + cx * mc + 1, ty + cy * mc + 1, mc - 2, mc - 2, 2,
                piece_color[nxt]);
    }
    ty += 4 * mc + 6;
    cv_text(canvas, panel_x, ty, panel_w, FONT_14, COL_DIM,
            TEXT_ALIGN_LEFT, T("Score"));
    n = add_int(buf, 0, score);
    cv_text(canvas, panel_x, ty + 15, panel_w, FONT_16, COL_TEXT,
            TEXT_ALIGN_LEFT, buf);
    ty += 36;
    n = add_str(buf, 0, T("Level "));
    n = add_int(buf, n, level);
    cv_text(canvas, panel_x, ty, panel_w, FONT_14, COL_TEXT,
            TEXT_ALIGN_LEFT, buf);
    n = add_str(buf, 0, T("Lines "));
    n = add_int(buf, n, lines);
    cv_text(canvas, panel_x, ty + 17, panel_w, FONT_14, COL_TEXT,
            TEXT_ALIGN_LEFT, buf);
    ty += 38;
    cv_text(canvas, panel_x, ty, panel_w, FONT_14, COL_DIM,
            TEXT_ALIGN_LEFT, T("Best"));
    n = add_int(buf, 0, best);
    cv_text(canvas, panel_x, ty + 15, panel_w, FONT_16, COL_AMBER,
            TEXT_ALIGN_LEFT, buf);
    ty += 38;
    /* Ajuda curta em 3 linhas: a frase longa transbordava o canvas. */
    cv_text(canvas, panel_x, ty, panel_w, FONT_14, COL_DIM, TEXT_ALIGN_LEFT,
            T("Sides: move"));
    cv_text(canvas, panel_x, ty + 16, panel_w, FONT_14, COL_DIM,
            TEXT_ALIGN_LEFT, T("Centre: turn"));
    cv_text(canvas, panel_x, ty + 32, panel_w, FONT_14, COL_DIM,
            TEXT_ALIGN_LEFT, T("Drag: drop"));
    if (state != ST_PLAY) {
        cv_opa(canvas, 190);
        cv_rect(canvas, well_x - 2, well_y - 2, COLS * cell + 4,
                ROWS * cell + 4, 4, 0x000000);
        cv_opa(canvas, OPA_COVER);
        int32_t mid = well_y + ROWS * cell / 2;
        cv_text(canvas, well_x, mid - 52, COLS * cell, FONT_20, COL_TEXT,
                TEXT_ALIGN_CENTER,
                state == ST_OVER ? T("Game over") : T("Pause"));
        n = add_int(buf, 0, score);
        n = add_str(buf, n, T(" points"));
        cv_text(canvas, well_x, mid - 22, COLS * cell, FONT_16, COL_AMBER,
                TEXT_ALIGN_CENTER, buf);
        cv_text(canvas, well_x, mid + 6, COLS * cell, FONT_14, COL_DIM,
                TEXT_ALIGN_CENTER,
                state == ST_OVER ? T("Tap to restart")
                                 : T("Tap to continue"));
    }
    dirty = 0;
    (void)n;
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    scr_w = sys_info(INFO_SCREEN_WIDTH);
    scr_h = sys_info(INFO_SCREEN_HEIGHT);
    size = screen_min();
    /* Canvas so do poco+painel, nunca ecrã inteiro: 466x466 RGB565
     * = 434K > budget WASM 128K -> ecrã preto/OOM (2026-12-30).
     * cell 12 em 466: canvas 192x240 = 92K, cabe no budget. */
    cell = size * 52 / 100 / ROWS;
    if (cell < 6) cell = 6;
    panel_w = 7 * cell;  /* painel mais largo: a ajuda cabia mal em 5 */
    int32_t total_w = COLS * cell + cell + panel_w;
    well_x = 2;
    well_y = 2;
    panel_x = well_x + COLS * cell + cell;
    canvas = make_canvas(total_w + 4, ROWS * cell + 4);
    speaker = dev_find(DEV_SPEAKER);
    load_op = state_load("best", &best_buf, sizeof best_buf);
    if (load_op < 0) loaded = 1;
    sys_keep_awake(1);
    new_game();
    draw();
    sys_timer(1, 50, 1);
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_TIMER && a == 1) {
        if (state == ST_PLAY) {
            int32_t now = sys_millis();
            if (collides(cur, rot, px, py + 1)) {
                if (!lock_deadline)
                    lock_deadline = now + 450;
                else if (now >= lock_deadline)
                    lock_piece();
            } else {
                lock_deadline = 0;
                grav_acc += 50;
                if (grav_acc >= drop_interval()) {
                    grav_acc = 0;
                    py++;
                    dirty = 1;
                }
            }
        }
        if (dirty) draw();
    } else if (type == EV_TOUCH_DOWN) {
        touch_x = anchor_x = a;
        touch_y = anchor_y = b;
        touch_ms = sys_millis();
        touch_acted = 0;
    } else if (type == EV_TOUCH_MOVE) {
        if (state != ST_PLAY) return;
        int32_t step = size / 24 > 10 ? size / 24 : 10;
        while (a - anchor_x >= step) {
            try_move(1);
            anchor_x += step;
            touch_acted = 1;
        }
        while (anchor_x - a >= step) {
            try_move(-1);
            anchor_x -= step;
            touch_acted = 1;
        }
        while (b - anchor_y >= step) {
            soft_step();
            anchor_y += step;
            touch_acted = 1;
        }
        if (anchor_y - b >= step * 2) {
            try_rotate();
            anchor_y = b;
            touch_acted = 1;
        }
        if (dirty) draw();
    } else if (type == EV_TOUCH_UP) {
        int32_t dx = a - touch_x, dy = b - touch_y;
        int32_t tap = !touch_acted && sys_millis() - touch_ms < 600 &&
                      dx > -24 && dx < 24 && dy > -24 && dy < 24;
        if (tap) {
            if (state == ST_OVER) {
                new_game();
            } else if (state == ST_PAUSE) {
                state = ST_PLAY;
                lock_deadline = 0;
                dirty = 1;
            } else if (a < scr_w / 3) {
                try_move(-1);
            } else if (a > scr_w * 2 / 3) {
                try_move(1);
            } else {
                try_rotate();
            }
            if (dirty) draw();
        }
    } else if (type == EV_GESTURE) {
        if (state == ST_PLAY) {
            if (a == GESTURE_DOWN) {
                hard_drop(); /* mesmo após arrastar suave: deslizar cai já */
            } else if (!touch_acted) {
                if (a == GESTURE_LEFT) try_move(-1);
                else if (a == GESTURE_RIGHT) try_move(1);
                else if (a == GESTURE_UP) try_rotate();
            }
            if (dirty) draw();
        }
    } else if (type == EV_BUTTON && b == BTN_DOWN) {
        if (a == BUTTON_SECONDARY || a == BUTTON_BACK) {
            if (state == ST_PLAY) state = ST_PAUSE;
            else if (state == ST_PAUSE) state = ST_PLAY;
            lock_deadline = 0;
            dirty = 1;
        } else if (state == ST_OVER &&
                   (a == BUTTON_ENTER || a == BUTTON_PRIMARY)) {
            new_game();
        } else if (a == BUTTON_LEFT) {
            try_move(-1);
        } else if (a == BUTTON_RIGHT) {
            try_move(1);
        } else if (a == BUTTON_UP || a == BUTTON_ENTER ||
                   a == BUTTON_PRIMARY) {
            try_rotate();
        } else if (a == BUTTON_DOWN) {
            hard_drop();
        }
        if (dirty) draw();
    } else if (type == EV_DONE && a == load_op) {
        loaded = 1;
        if (b >= (int32_t)sizeof best_buf && best_buf > best)
            best = best_buf;
        if (best > 0 && (b < (int32_t)sizeof best_buf || best > best_buf))
            state_save("best", &best, sizeof best);
        draw();
    }
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    (void)now_ms; /* o ritmo vem do timer de 50 ms; nada a animar por frame */
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    save_best();
    sys_timer_stop(1);
}

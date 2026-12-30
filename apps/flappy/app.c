/* Pássaro — flappy para ecrã redondo.
 * Toque bate a asa; passa entre os canos sem tocar. Um ponto por cano,
 * velocidade e abertura apertam aos poucos, recorde guardado.
 * Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"flappy\",\"title\":\"Bird\","
                "\"icon\":\"game\",\"color\":\"blue\","
                "\"uses\":[\"speaker\"]}");

#define MAX_PIPES 4
enum { ST_READY, ST_PLAY, ST_OVER };

typedef struct { float x, gap_y; int32_t scored, alive; } pipe_t;

static int32_t canvas, S, speaker;
static int32_t state, score, best, best_buf, load_op, loaded;
static float by, vy;                   /* centro do pássaro */
static float speed, spawn_in, scroll;
static int32_t last_ms, over_at, flap_at, dead_spin;
static pipe_t pipes[MAX_PIPES];

static void tone(int32_t hz, int32_t ms, int32_t vol)
{
    if (speaker > 0) {
        float p[3] = {(float)hz, (float)ms, (float)vol};
        dev_call(speaker, DEV_SPEAKER_TONE, p, sizeof p, "");
    }
}

static void cat_num(char *buf, const char *pre, int32_t v, const char *post)
{
    char num[12];
    int32_t n = 0;
    while (*pre) buf[n++] = *pre++;
    fmt_int(num, v);
    const char *p = num;
    while (*p) buf[n++] = *p++;
    while (*post) buf[n++] = *post++;
    buf[n] = '\0';
}

static float bird_x(void) { return (float)S * 0.32f; }
static float bird_r(void) { return (float)S * 0.038f; }
static float ground_y(void) { return (float)S * 0.88f; }
static float pipe_w(void) { return (float)S * 0.15f; }

static float gap_h(void)
{
    float g = (float)S * (0.34f - 0.006f * (float)score);
    float min_g = (float)S * 0.26f;
    return g < min_g ? min_g : g;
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
    for (int32_t i = 0; i < MAX_PIPES; i++) pipes[i].alive = 0;
    by = (float)S * 0.46f;
    vy = 0.0f;
    score = 0;
    speed = (float)S * 0.42f;
    spawn_in = (float)S * 0.55f;
    dead_spin = 0;
    state = ST_PLAY;
}

static void flap(void)
{
    vy = -(float)S * 1.02f;
    flap_at = sys_millis();
    tone(700, 55, 30);
}

static void spawn_pipe(void)
{
    for (int32_t i = 0; i < MAX_PIPES; i++) {
        if (pipes[i].alive) continue;
        float gh = gap_h();
        float lo = gh / 2.0f + (float)S * 0.10f;
        float hi = ground_y() - gh / 2.0f - (float)S * 0.06f;
        pipes[i].gap_y = lo + (hi - lo) * (float)rand_below(1000) / 1000.0f;
        pipes[i].x = (float)S * 1.06f;
        pipes[i].scored = 0;
        pipes[i].alive = 1;
        return;
    }
}

static void game_over(void)
{
    if (state == ST_OVER) return;
    state = ST_OVER;
    over_at = sys_millis();
    save_best();
    tone(180, 320, 55);
}

static void update(int32_t dt, int32_t now)
{
    float fdt = (float)dt / 1000.0f;
    if (state == ST_READY) {
        /* Paira no sítio com um balanço suave (triângulo, sem libm). */
        int32_t ph = now % 1200;
        float tri = ph < 600 ? (float)ph / 600.0f
                             : 1.0f - (float)(ph - 600) / 600.0f;
        by = (float)S * (0.43f + 0.035f * tri);
        scroll += (float)S * 0.12f * fdt;
        return;
    }
    if (state == ST_OVER) {
        /* Cai até ao chão depois de bater. */
        if (by < ground_y() - bird_r()) {
            vy += (float)S * 3.2f * fdt;
            by += vy * fdt;
            if (by > ground_y() - bird_r()) by = ground_y() - bird_r();
            dead_spin += dt;
        }
        return;
    }

    speed = (float)S * (0.42f + 0.008f * (float)score);
    if (speed > (float)S * 0.72f) speed = (float)S * 0.72f;
    scroll += speed * fdt;

    vy += (float)S * 3.1f * fdt;
    if (vy > (float)S * 1.5f) vy = (float)S * 1.5f;
    by += vy * fdt;
    if (by < bird_r() + (float)S * 0.02f) {
        by = bird_r() + (float)S * 0.02f;
        if (vy < 0.0f) vy = 0.0f;
    }
    if (by >= ground_y() - bird_r()) {
        by = ground_y() - bird_r();
        game_over();
        return;
    }

    spawn_in -= speed * fdt;
    if (spawn_in <= 0.0f) {
        spawn_pipe();
        spawn_in = (float)S * 0.78f;
    }

    float bx = bird_x(), br = bird_r() * 0.82f, pw = pipe_w();
    float gh = gap_h();
    for (int32_t i = 0; i < MAX_PIPES; i++) {
        if (!pipes[i].alive) continue;
        pipes[i].x -= speed * fdt;
        if (pipes[i].x + pw < -(float)S * 0.05f) {
            pipes[i].alive = 0;
            continue;
        }
        if (!pipes[i].scored && pipes[i].x + pw < bx) {
            pipes[i].scored = 1;
            score++;
            tone(1046, 90, 42);
        }
        if (bx + br > pipes[i].x && bx - br < pipes[i].x + pw) {
            float gap_top = pipes[i].gap_y - gh / 2.0f;
            float gap_bot = pipes[i].gap_y + gh / 2.0f;
            if (by - br < gap_top || by + br > gap_bot) {
                game_over();
                return;
            }
        }
    }
}

static void text_center(int32_t y, int32_t font, int32_t color, const char *t)
{
    cv_text(canvas, 0, y, S, font, color, TEXT_ALIGN_CENTER, t);
}

static void draw_pipe(float x, float gap_y)
{
    int32_t px = (int32_t)x, pw = (int32_t)pipe_w();
    float gh = gap_h();
    int32_t gap_top = (int32_t)(gap_y - gh / 2.0f);
    int32_t gap_bot = (int32_t)(gap_y + gh / 2.0f);
    int32_t gy = (int32_t)ground_y();
    int32_t lip = S / 36 + 3;
    /* Cano de cima e de baixo, com lábio mais largo na abertura. */
    cv_rect(canvas, px, -4, pw, gap_top + 4, 0, COL_GREEN);
    cv_rect(canvas, px + pw / 6, -4, pw / 5, gap_top + 4, 0, 0x7FC79B);
    cv_rect(canvas, px - lip / 2, gap_top - lip, pw + lip, lip, 3,
            0x4C8A66);
    cv_rect(canvas, px, gap_bot, pw, gy - gap_bot + 4, 0, COL_GREEN);
    cv_rect(canvas, px + pw / 6, gap_bot, pw / 5, gy - gap_bot + 4, 0,
            0x7FC79B);
    cv_rect(canvas, px - lip / 2, gap_bot, pw + lip, lip, 3, 0x4C8A66);
}

static void draw_bird(int32_t now)
{
    float bx = bird_x();
    int32_t r = (int32_t)bird_r();
    int32_t x = (int32_t)bx, y = (int32_t)by;
    /* Inclinação conforme a velocidade vertical (desloca bico/cauda). */
    int32_t tilt = state == ST_OVER ? r
                   : (int32_t)(vy / ((float)S * 1.5f) * (float)r);
    if (tilt > r) tilt = r;
    if (tilt < -r) tilt = -r;

    /* Cauda. */
    cv_triangle(canvas, x - r, y - tilt / 2, x - r * 17 / 10,
                y - tilt - r / 2, x - r * 17 / 10, y - tilt + r / 3,
                0xC77B3F);
    /* Corpo. */
    cv_rect(canvas, x - r, y - r, r * 2, r * 2, RADIUS_CIRCLE, COL_AMBER);
    cv_rect(canvas, x - r / 2, y, r, r * 3 / 4, RADIUS_CIRCLE, 0xE8D9A8);
    /* Asa: sobe logo depois do toque, depois desce. */
    int32_t since = now - flap_at;
    int32_t wing_dy = (state == ST_PLAY && since < 160) ? -r / 2 : r / 4;
    if (state == ST_READY) wing_dy = ((now / 200) % 2) ? -r / 3 : r / 4;
    cv_triangle(canvas, x - r / 4, y + wing_dy, x - r * 5 / 4,
                y + wing_dy + r / 2, x + r / 3, y + wing_dy + r / 2,
                0xC77B3F);
    /* Bico e olho. */
    cv_triangle(canvas, x + r * 3 / 4, y + tilt / 2 - r / 4,
                x + r * 17 / 10, y + tilt / 2 + r / 6,
                x + r * 3 / 4, y + tilt / 2 + r / 2, 0xD96C4A);
    int32_t er = r / 3 + 1;
    cv_rect(canvas, x + r / 4, y - r / 2, er * 2, er * 2, RADIUS_CIRCLE,
            0xFFFFFF);
    cv_rect(canvas, x + r / 4 + er / 2, y - r / 2 + er / 2, er, er,
            RADIUS_CIRCLE, 0x1A1A1E);
    (void)dead_spin;
}

static void draw(int32_t now)
{
    int32_t gy = (int32_t)ground_y();
    cv_fill(canvas, 0x16202E);

    /* Nuvens em parallax. */
    for (int32_t i = 0; i < 5; i++) {
        float cw = (float)S * 0.30f;
        float total = cw * 2.2f;
        float cx = (float)i * total - scroll * 0.3f;
        cx = cx - (float)(int32_t)(cx / (total * 5.0f)) * total * 5.0f;
        if (cx < -cw) cx += total * 5.0f;
        int32_t cy = S * (12 + (i % 3) * 9) / 100;
        int32_t cr = S / 16;
        cv_rect(canvas, (int32_t)cx, cy, cr * 4, cr * 2, RADIUS_CIRCLE,
                0x22344A);
        cv_rect(canvas, (int32_t)cx + cr, cy - cr / 2, cr * 2, cr * 2,
                RADIUS_CIRCLE, 0x22344A);
    }
    /* Colinas ao fundo. */
    int32_t hill_w = S * 3 / 5;
    int32_t off = (int32_t)(scroll * 0.45f) % hill_w;
    for (int32_t x = -off - hill_w; x < S + hill_w; x += hill_w)
        cv_rect(canvas, x, gy - S / 9, hill_w, S / 9 + 4, hill_w / 2,
                0x1E3328);

    for (int32_t i = 0; i < MAX_PIPES; i++)
        if (pipes[i].alive) draw_pipe(pipes[i].x, pipes[i].gap_y);

    /* Chão com riscas a passar. */
    cv_rect(canvas, 0, gy, S, S - gy, 0, 0x3A2E1E);
    cv_rect(canvas, 0, gy, S, S / 60 + 2, 0, COL_GREEN);
    int32_t stripe = S / 8;
    int32_t soff = (int32_t)scroll % stripe;
    for (int32_t x = -soff - stripe; x < S + stripe; x += stripe)
        cv_triangle(canvas, x, S, x + stripe / 2, gy + S / 40,
                    x + stripe, S, 0x2E2417);

    draw_bird(now);

    char buf[48];
    if (state == ST_PLAY || state == ST_OVER) {
        cat_num(buf, "", score, "");
        text_center(S * 7 / 100, FONT_48, COL_TEXT, buf);
    }
    if (state == ST_READY) {
        text_center(S * 20 / 100, FONT_28, COL_TEXT, T("BIRD"));
        text_center(S * 58 / 100, FONT_16, COL_DIM,
                    T("Tap to flap"));
        text_center(S * 65 / 100, FONT_16, COL_DIM,
                    T("and pass between the pipes"));
        cat_num(buf, T("Best "), best, "");
        text_center(S * 74 / 100, FONT_16, COL_AMBER, buf);
    } else if (state == ST_OVER) {
        text_center(S * 26 / 100, FONT_28, COL_RED, T("Crash!"));
        cat_num(buf, T("Best "), best, "");
        text_center(S * 52 / 100, FONT_16, COL_AMBER, buf);
        text_center(S * 62 / 100, FONT_20, COL_GREEN, T("Tap to retry"));
    }
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    S = screen_min();
    canvas = make_canvas(S, S);
    speaker = dev_find(DEV_SPEAKER);
    by = (float)S * 0.46f;
    state = ST_READY;
    flap_at = 0;
    last_ms = sys_millis();
    load_op = state_load("best", &best_buf, sizeof best_buf);
    if (load_op < 0) loaded = 1;
    draw(last_ms);
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_TOUCH_DOWN || (type == EV_BUTTON && b == BTN_DOWN)) {
        if (state == ST_READY) {
            new_game();
            flap();
        } else if (state == ST_OVER) {
            if (sys_millis() - over_at > 700) {
                new_game();
                flap();
            }
        } else {
            flap();
        }
    } else if (type == EV_DONE && a == load_op) {
        loaded = 1;
        if (b >= (int32_t)sizeof best_buf && best_buf > best)
            best = best_buf;
        if (best > 0 && (b < (int32_t)sizeof best_buf || best > best_buf))
            state_save("best", &best, sizeof best);
    }
    (void)a;
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    int32_t dt = now_ms - last_ms;
    last_ms = now_ms;
    if (dt < 0) dt = 0;
    if (dt > 100) dt = 100;
    while (dt > 0) {  /* substeps anti-tunneling nos canos */
        int32_t step = dt > 16 ? 16 : dt;
        update(step, now_ms);
        dt -= step;
    }
    draw(now_ms);
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    save_best();
}

/* Equilíbrio — bola a equilibrar com o acelerómetro, ecrã redondo.
 * Inclina a placa para rolar a bola até ao alvo e mantém-na lá dentro
 * até o anel fechar: cada alvo dá pontos e +3 s. O relógio começa nos
 * 60 s; quando acaba, o jogo termina. Recorde guardado.
 * Toque no início calibra o zero (placa nivelada). Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"equilibrio\","
                "\"title\":\"Balance\",\"icon\":\"target\","
                "\"color\":\"teal\",\"requires\":[\"accel\"],"
                "\"uses\":[\"speaker\",\"vibration\"]}");

enum { ST_READY, ST_PLAY, ST_OVER };
#define TRAIL 14

static int32_t canvas, S, accel, buzzer, speaker;
static int32_t state, score, best, best_buf, load_op, loaded;
static float bx, by, vx, vy;           /* bola */
static float tx, ty;                   /* alvo */
static float tilt_x, tilt_y;           /* inclinação atual (g, ecrã) */
static float zero_x, zero_y;           /* calibração */
static int32_t have_reading;
static int32_t time_left;              /* ms */
static int32_t hold_ms;                /* tempo dentro do alvo */
static int32_t last_ms, over_at, catch_flash, edge_buzz_cd;
static float trail_x[TRAIL], trail_y[TRAIL];
static int32_t trail_pos, trail_cd;

static float fsqrt(float v)
{
    if (v <= 0.0f) return 0.0f;
    float g = v > 1.0f ? v : 1.0f;
    for (int32_t i = 0; i < 8; i++) g = 0.5f * (g + v / g);
    return g;
}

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

static float arena_r(void) { return (float)S * 0.40f; }
static float ball_r(void) { return (float)S * 0.045f; }

static float target_r(void)
{
    float r = (float)S * (0.115f - 0.004f * (float)score);
    float min_r = (float)S * 0.075f;
    return r < min_r ? min_r : r;
}

static void save_best(void)
{
    if (score > best) best = score;
    /* Antes do load terminar, guardar pisaria o recorde guardado com
     * um valor ainda sem o merge: fica só em memória até ao EV_DONE. */
    if (loaded && best > 0)
        state_save("best", &best, sizeof best);
}

static void place_target(void)
{
    float c = (float)S / 2.0f;
    float max_d = arena_r() - target_r() - (float)S * 0.02f;
    for (int32_t tries = 0; tries < 24; tries++) {
        float dx = (float)(rand_below(201) - 100) / 100.0f * max_d;
        float dy = (float)(rand_below(201) - 100) / 100.0f * max_d;
        if (dx * dx + dy * dy > max_d * max_d) continue;
        /* Longe o bastante da bola para obrigar a rolar. */
        float ddx = c + dx - bx, ddy = c + dy - by;
        if (ddx * ddx + ddy * ddy < (float)S * (float)S * 0.045f) continue;
        tx = c + dx;
        ty = c + dy;
        return;
    }
    tx = c;
    ty = c - arena_r() * 0.5f;
}

static void new_game(void)
{
    float c = (float)S / 2.0f;
    bx = c;
    by = c;
    vx = 0.0f;
    vy = 0.0f;
    score = 0;
    time_left = 60000;
    hold_ms = 0;
    catch_flash = 0;
    for (int32_t i = 0; i < TRAIL; i++) { trail_x[i] = bx; trail_y[i] = by; }
    place_target();
    state = ST_PLAY;
    buzz(40);
}

static void game_over(void)
{
    state = ST_OVER;
    over_at = sys_millis();
    save_best();
    buzz(220);
}

static void update(int32_t dt)
{
    float fdt = (float)dt / 1000.0f;
    float c = (float)S / 2.0f;
    if (catch_flash > 0) catch_flash -= dt;
    if (edge_buzz_cd > 0) edge_buzz_cd -= dt;
    if (state != ST_PLAY) return;

    time_left -= dt;
    if (time_left <= 0) {
        time_left = 0;
        game_over();
        return;
    }

    /* Física: a inclinação acelera a bola, com atrito e zona morta. */
    float ax = tilt_x - zero_x;
    float ay = tilt_y - zero_y;
    if (ax < 0.02f && ax > -0.02f) ax = 0.0f;
    if (ay < 0.02f && ay > -0.02f) ay = 0.0f;
    float k = (float)S * 2.6f;         /* px/s^2 por g */
    vx += ax * k * fdt;
    vy += ay * k * fdt;
    float damp = 1.0f - 0.9f * fdt;
    if (damp < 0.0f) damp = 0.0f;
    vx *= damp;
    vy *= damp;
    bx += vx * fdt;
    by += vy * fdt;

    /* Parede circular: reflete a velocidade com perda de energia. */
    float dx = bx - c, dy = by - c;
    float dist = fsqrt(dx * dx + dy * dy);
    float max_d = arena_r() - ball_r();
    if (dist > max_d && dist > 0.0f) {
        float nx = dx / dist, ny = dy / dist;
        bx = c + nx * max_d;
        by = c + ny * max_d;
        float vn = vx * nx + vy * ny;
        if (vn > 0.0f) {
            vx -= 1.55f * vn * nx;
            vy -= 1.55f * vn * ny;
            if (vn > (float)S * 0.35f && edge_buzz_cd <= 0) {
                buzz(35);
                edge_buzz_cd = 250;
            }
        }
    }

    /* Rasto. */
    trail_cd -= dt;
    if (trail_cd <= 0) {
        trail_cd = 40;
        trail_x[trail_pos] = bx;
        trail_y[trail_pos] = by;
        trail_pos = (trail_pos + 1) % TRAIL;
    }

    /* Dentro do alvo: enche o anel; cheio = apanhado. */
    float tdx = bx - tx, tdy = by - ty;
    float tr = target_r();
    if (tdx * tdx + tdy * tdy <= tr * tr) {
        hold_ms += dt;
        if (hold_ms >= 800) {
            score++;
            time_left += 3000;
            if (time_left > 75000) time_left = 75000;
            hold_ms = 0;
            catch_flash = 350;
            buzz(70);
            place_target();
        }
    } else if (hold_ms > 0) {
        hold_ms -= dt * 2;
        if (hold_ms < 0) hold_ms = 0;
    }
}

static void text_center(int32_t y, int32_t font, int32_t color, const char *t)
{
    cv_text(canvas, 0, y, S, font, color, TEXT_ALIGN_CENTER, t);
}

static void draw(int32_t now)
{
    int32_t c = S / 2;
    cv_fill(canvas, COL_BG);

    /* Arena. */
    int32_t ar = (int32_t)arena_r();
    cv_rect(canvas, c - ar, c - ar, ar * 2, ar * 2, RADIUS_CIRCLE, 0x181C22);
    cv_arc(canvas, c, c, ar, 3, 0, 360, COL_TRACK);
    cv_arc(canvas, c, c, ar * 2 / 3, 2, 0, 360, 0x20262F);
    cv_arc(canvas, c, c, ar / 3, 2, 0, 360, 0x20262F);
    cv_line(canvas, c - ar, c, c + ar, c, 1, 0x20262F);
    cv_line(canvas, c, c - ar, c, c + ar, 1, 0x20262F);

    if (state != ST_READY) {
        /* Alvo com anel de progresso. */
        int32_t tr = (int32_t)target_r();
        int32_t txi = (int32_t)tx, tyi = (int32_t)ty;
        cv_rect(canvas, txi - tr, tyi - tr, tr * 2, tr * 2, RADIUS_CIRCLE,
                catch_flash > 0 ? 0x2E4A38 : 0x1E2E28);
        cv_arc(canvas, txi, tyi, tr, 3, 0, 360, COL_GREEN);
        if (hold_ms > 0)
            cv_arc(canvas, txi, tyi, tr - 5, 5, -90,
                   -90 + hold_ms * 360 / 800, COL_AMBER);
        int32_t dot = S / 70 + 2;
        cv_rect(canvas, txi - dot, tyi - dot, dot * 2, dot * 2,
                RADIUS_CIRCLE, COL_GREEN);

        /* Rasto e bola. */
        for (int32_t i = 0; i < TRAIL; i++) {
            int32_t idx = (trail_pos + i) % TRAIL;
            int32_t r = 2 + i * (int32_t)ball_r() / TRAIL;
            cv_rect(canvas, (int32_t)trail_x[idx] - r,
                    (int32_t)trail_y[idx] - r, r * 2, r * 2, RADIUS_CIRCLE,
                    0x2C4A52);
        }
        int32_t br = (int32_t)ball_r();
        int32_t bxi = (int32_t)bx, byi = (int32_t)by;
        cv_rect(canvas, bxi - br, byi - br, br * 2, br * 2, RADIUS_CIRCLE,
                COL_TEAL);
        cv_rect(canvas, bxi - br / 3, byi - br / 2, br * 2 / 3, br * 2 / 3,
                RADIUS_CIRCLE, 0xBFE8E0);
    }

    /* Relógio: arco à volta da arena (verde -> vermelho). */
    if (state == ST_PLAY || state == ST_OVER) {
        int32_t frac = time_left * 360 / 75000;
        if (frac > 360) frac = 360;
        int32_t col = time_left < 10000 ? COL_RED
                      : (time_left < 25000 ? COL_AMBER : COL_GREEN);
        if (frac > 0)
            cv_arc(canvas, c, c, S * 46 / 100, 5, -90, -90 + frac, col);
    }

    char buf[48];
    if (state == ST_PLAY) {
        cat_num(buf, "", score, "");
        text_center(S * 5 / 100, FONT_28, COL_TEXT, buf);
        fmt_mmss(buf, (time_left + 999) / 1000);
        text_center(S * 88 / 100, FONT_20,
                    time_left < 10000 ? COL_RED : COL_DIM, buf);
    } else if (state == ST_READY) {
        /* Bola de exemplo no centro, a seguir a inclinação. */
        int32_t br = (int32_t)ball_r();
        float px = (float)c + (tilt_x - zero_x) * (float)S * 0.55f;
        float py = (float)c + (tilt_y - zero_y) * (float)S * 0.55f;
        float dx = px - (float)c, dy = py - (float)c;
        float d = fsqrt(dx * dx + dy * dy);
        float max_d = arena_r() - ball_r();
        if (d > max_d && d > 0.0f) {
            px = (float)c + dx / d * max_d;
            py = (float)c + dy / d * max_d;
        }
        cv_rect(canvas, (int32_t)px - br, (int32_t)py - br, br * 2, br * 2,
                RADIUS_CIRCLE, COL_TEAL);
        text_center(S * 16 / 100, FONT_28, COL_TEXT, T("BALANCE"));
        text_center(S * 62 / 100, FONT_16, COL_DIM,
                    T("Tilt the board and guide"));
        text_center(S * 69 / 100, FONT_16, COL_DIM,
                    T("the ball to the green target"));
        cat_num(buf, T("Best "), best, "");
        text_center(S * 78 / 100, FONT_16, COL_AMBER, buf);
        text_center(S * 87 / 100, FONT_16, COL_GREEN,
                    have_reading ? T("Level? Tap to start")
                                 : T("No accelerometer..."));
    } else {                           /* ST_OVER */
        text_center(S * 24 / 100, FONT_28, COL_RED, T("Time up"));
        cat_num(buf, T("Targets "), score, "");
        text_center(S * 40 / 100, FONT_20, COL_TEXT, buf);
        cat_num(buf, T("Best "), best, "");
        text_center(S * 50 / 100, FONT_16, COL_AMBER, buf);
        text_center(S * 64 / 100, FONT_20, COL_GREEN, T("Tap to retry"));
    }
    (void)now;
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    S = screen_min();
    canvas = make_canvas(S, S);
    accel = dev_find(DEV_ACCEL);
    if (accel > 0) dev_open(accel, 30);
    buzzer = dev_find(DEV_VIBRATION);
    speaker = dev_find(DEV_SPEAKER);
    float c = (float)S / 2.0f;
    bx = c; by = c; tx = c; ty = c;
    state = ST_READY;
    last_ms = sys_millis();
    load_op = state_load("best", &best_buf, sizeof best_buf);
    if (load_op < 0) loaded = 1;
    draw(last_ms);
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_DEV_DATA && a == accel) {
        gadget_reading_t batch[8];
        int32_t n = dev_take(accel, batch, sizeof batch);
        if (n > 0 && batch[n - 1].count > DEV_ACCEL_Y) {
            /* Sensor x direita/y cima; gravidade no ecrã (y baixo):
             * gx=-ax, gy=+ay (igual ao snow-globe, verificado na placa).
             * Antes estava invertido nos dois eixos. */
            tilt_x = -batch[n - 1].v[DEV_ACCEL_X];
            tilt_y = batch[n - 1].v[DEV_ACCEL_Y];
            have_reading = 1;
        }
    } else if (type == EV_TOUCH_DOWN ||
               (type == EV_BUTTON && b == BTN_DOWN)) {
        if (state == ST_READY) {
            /* Calibra o zero na posição atual e arranca. */
            zero_x = tilt_x;
            zero_y = tilt_y;
            new_game();
        } else if (state == ST_OVER) {
            if (sys_millis() - over_at > 700) {
                zero_x = tilt_x;
                zero_y = tilt_y;
                new_game();
            }
        }
    } else if (type == EV_DONE && a == load_op) {
        loaded = 1;
        if (b >= (int32_t)sizeof best_buf && best_buf > best)
            best = best_buf;
        if (best > 0 && (b < (int32_t)sizeof best_buf || best > best_buf))
            state_save("best", &best, sizeof best);
    }
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    int32_t dt = now_ms - last_ms;
    last_ms = now_ms;
    if (dt < 0) dt = 0;
    if (dt > 100) dt = 100;
    update(dt);
    draw(now_ms);
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    save_best();
    if (accel > 0) dev_close(accel);
}

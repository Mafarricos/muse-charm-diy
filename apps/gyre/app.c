/* Gyre — shooter circular para ecrã redondo.
 * A nave está no centro; os inimigos vêm da borda em direção ao centro.
 * Tocar/arrastar aponta a nave e dispara (automático enquanto o dedo
 * estiver no ecrã). Ondas cada vez maiores, 3 vidas, recorde guardado.
 * Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"gyre\",\"title\":\"Gyre\","
                "\"icon\":\"game\",\"color\":\"purple\","
                "\"uses\":[\"speaker\",\"vibration\"]}");

#define MAX_ENEMIES 24
#define MAX_BULLETS 32
#define MAX_PARTS 48

enum { ST_READY, ST_PLAY, ST_OVER };

typedef struct { float x, y, vx, vy; int32_t hp, kind, alive; } enemy_t;
typedef struct { float x, y, vx, vy; int32_t alive; } bullet_t;
typedef struct { float x, y, vx, vy; int32_t life, color; } part_t;

static int32_t canvas, S, ox, oy;
static int32_t speaker, buzzer;
static int32_t state, score, best, best_buf, load_op, loaded;
static int32_t lives, wave, to_spawn, killed_wave;
static float aim_x, aim_y;             /* direção unitária da mira */
static int32_t touching, fire_cd, spawn_cd, invuln, flash_red;
static int32_t last_ms, over_at, banner_until;
static enemy_t enemies[MAX_ENEMIES];
static bullet_t bullets[MAX_BULLETS];
static part_t parts[MAX_PARTS];

static float fsqrt(float v)
{
    if (v <= 0.0f) return 0.0f;
    float g = v > 1.0f ? v : 1.0f;
    for (int32_t i = 0; i < 8; i++) g = 0.5f * (g + v / g);
    return g;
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

/* Junta prefixo + número (+ sufixo) em buf (>= 48 bytes). */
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

static void save_best(void)
{
    if (score > best) best = score;
    /* Antes do load terminar, guardar pisaria o recorde guardado com
     * um valor ainda sem o merge: fica só em memória até ao EV_DONE. */
    if (loaded && best > 0)
        state_save("best", &best, sizeof best);
}

static void burst(float x, float y, int32_t color, int32_t count)
{
    for (int32_t i = 0; i < MAX_PARTS && count > 0; i++) {
        if (parts[i].life > 0) continue;
        float dx = (float)(rand_below(201) - 100) / 100.0f;
        float dy = (float)(rand_below(201) - 100) / 100.0f;
        float len = fsqrt(dx * dx + dy * dy);
        if (len < 0.1f) { dx = 1.0f; dy = 0.0f; len = 1.0f; }
        float sp = (float)S * (0.10f + (float)rand_below(25) / 100.0f);
        parts[i].x = x; parts[i].y = y;
        parts[i].vx = dx / len * sp; parts[i].vy = dy / len * sp;
        parts[i].life = 320 + rand_below(260);
        parts[i].color = color;
        count--;
    }
}

static void spawn_enemy(void)
{
    for (int32_t i = 0; i < MAX_ENEMIES; i++) {
        if (enemies[i].alive) continue;
        /* Direção aleatória por rejeição, sem libm. */
        float dx, dy, len2;
        do {
            dx = (float)(rand_below(201) - 100) / 100.0f;
            dy = (float)(rand_below(201) - 100) / 100.0f;
            len2 = dx * dx + dy * dy;
        } while (len2 > 1.0f || len2 < 0.09f);
        float len = fsqrt(len2);
        dx /= len; dy /= len;
        float c = (float)S / 2.0f;
        float r = (float)S * 0.52f;
        int32_t roll = rand_below(100);
        int32_t kind = 0;              /* 0 normal, 1 rápido, 2 blindado */
        if (wave >= 2 && roll < 18) kind = 2;
        else if (wave >= 1 && roll < 45) kind = 1;
        float base = (float)S * (0.055f + 0.006f * (float)wave);
        if (base > (float)S * 0.14f) base = (float)S * 0.14f;
        float sp = kind == 1 ? base * 1.8f : (kind == 2 ? base * 0.62f : base);
        enemies[i].x = c + dx * r;
        enemies[i].y = c + dy * r;
        enemies[i].vx = -dx * sp;
        enemies[i].vy = -dy * sp;
        enemies[i].hp = kind == 2 ? 3 : 1;
        enemies[i].kind = kind;
        enemies[i].alive = 1;
        return;
    }
}

static void start_wave(int32_t w)
{
    wave = w;
    to_spawn = 5 + w * 3;
    killed_wave = 0;
    spawn_cd = 500;
    banner_until = sys_millis() + 1400;
}

static void new_game(void)
{
    for (int32_t i = 0; i < MAX_ENEMIES; i++) enemies[i].alive = 0;
    for (int32_t i = 0; i < MAX_BULLETS; i++) bullets[i].alive = 0;
    for (int32_t i = 0; i < MAX_PARTS; i++) parts[i].life = 0;
    score = 0;
    lives = 3;
    invuln = 0;
    flash_red = 0;
    fire_cd = 0;
    state = ST_PLAY;
    start_wave(1);
    tone(660, 90, 45);
}

static void fire(void)
{
    for (int32_t i = 0; i < MAX_BULLETS; i++) {
        if (bullets[i].alive) continue;
        float c = (float)S / 2.0f;
        float sp = (float)S * 1.15f;
        bullets[i].x = c + aim_x * (float)S * 0.055f;
        bullets[i].y = c + aim_y * (float)S * 0.055f;
        bullets[i].vx = aim_x * sp;
        bullets[i].vy = aim_y * sp;
        bullets[i].alive = 1;
        tone(1180, 35, 22);
        return;
    }
}

static float enemy_radius(const enemy_t *e)
{
    return (float)S * (e->kind == 2 ? 0.052f : (e->kind == 1 ? 0.028f : 0.040f));
}

static void update(int32_t dt)
{
    float fdt = (float)dt / 1000.0f;
    float c = (float)S / 2.0f;

    for (int32_t i = 0; i < MAX_PARTS; i++) {
        if (parts[i].life <= 0) continue;
        parts[i].life -= dt;
        parts[i].x += parts[i].vx * fdt;
        parts[i].y += parts[i].vy * fdt;
        parts[i].vx *= 0.92f;
        parts[i].vy *= 0.92f;
    }
    if (state != ST_PLAY) return;

    if (invuln > 0) invuln -= dt;
    if (flash_red > 0) flash_red -= dt;

    if (to_spawn > 0) {
        spawn_cd -= dt;
        if (spawn_cd <= 0) {
            spawn_enemy();
            to_spawn--;
            int32_t gap = 1150 - wave * 90;
            spawn_cd = (gap < 380 ? 380 : gap) + rand_below(350);
        }
    }

    if (touching) {
        fire_cd -= dt;
        if (fire_cd <= 0) {
            fire();
            fire_cd = 150;
        }
    } else if (fire_cd > 0) {
        fire_cd -= dt;
    }

    for (int32_t i = 0; i < MAX_BULLETS; i++) {
        if (!bullets[i].alive) continue;
        bullets[i].x += bullets[i].vx * fdt;
        bullets[i].y += bullets[i].vy * fdt;
        float dx = bullets[i].x - c, dy = bullets[i].y - c;
        if (dx * dx + dy * dy > (float)S * (float)S * 0.30f)
            bullets[i].alive = 0;
    }

    int32_t alive = 0;
    for (int32_t i = 0; i < MAX_ENEMIES; i++) {
        enemy_t *e = &enemies[i];
        if (!e->alive) continue;
        e->x += e->vx * fdt;
        e->y += e->vy * fdt;
        float er = enemy_radius(e);

        /* Colisão bala-inimigo. */
        for (int32_t j = 0; j < MAX_BULLETS && e->alive; j++) {
            if (!bullets[j].alive) continue;
            float dx = bullets[j].x - e->x, dy = bullets[j].y - e->y;
            float rr = er + (float)S * 0.012f;
            if (dx * dx + dy * dy <= rr * rr) {
                bullets[j].alive = 0;
                if (--e->hp <= 0) {
                    e->alive = 0;
                    killed_wave++;
                    score += e->kind == 2 ? 30 : (e->kind == 1 ? 20 : 10);
                    burst(e->x, e->y,
                          e->kind == 2 ? COL_AMBER : COL_RED, 10);
                    tone(e->kind == 2 ? 220 : 340, 70, 40);
                } else {
                    tone(520, 40, 30);
                }
            }
        }
        if (!e->alive) continue;

        /* Chegou ao centro: perde uma vida. */
        float dx = e->x - c, dy = e->y - c;
        float hit = er + (float)S * 0.040f;
        if (dx * dx + dy * dy <= hit * hit) {
            e->alive = 0;
            killed_wave++;
            if (invuln <= 0) {
                lives--;
                invuln = 1200;
                flash_red = 350;
                burst(c, c, COL_RED, 16);
                buzz(160);
                tone(140, 260, 60);
                if (lives <= 0) {
                    state = ST_OVER;
                    over_at = sys_millis();
                    save_best();
                    tone(196, 500, 60);  /* 98 Hz não se ouve neste altifalante */
                    return;
                }
            }
            continue;
        }
        alive++;
    }

    if (to_spawn == 0 && alive == 0) {
        score += 50 * wave;
        tone(880, 120, 45);
        buzz(60);
        start_wave(wave + 1);
    }
}

static void text_center(int32_t y, int32_t font, int32_t color, const char *t)
{
    cv_text(canvas, 0, y, S, font, color, TEXT_ALIGN_CENTER, t);
}

static void draw(int32_t now)
{
    float c = (float)S / 2.0f;
    cv_fill(canvas, flash_red > 0 ? 0x2A1414 : COL_BG);

    /* Estrelas fixas (pseudo-aleatórias mas estáveis). */
    for (int32_t i = 0; i < 42; i++) {
        int32_t sx = (i * 137 + 53) % S;
        int32_t sy = (i * 89 + 31) % S;
        int32_t dx = sx - S / 2, dy = sy - S / 2;
        if (dx * dx + dy * dy < (S / 2 - 4) * (S / 2 - 4))
            cv_rect(canvas, sx, sy, 2, 2, RADIUS_CIRCLE, 0x3A3A44);
    }
    /* Anéis de radar. */
    cv_arc(canvas, S / 2, S / 2, S * 46 / 100, 2, 0, 360, COL_TRACK);
    cv_arc(canvas, S / 2, S / 2, S * 30 / 100, 2, 0, 360, 0x1B1B21);
    cv_arc(canvas, S / 2, S / 2, S * 15 / 100, 2, 0, 360, 0x1B1B21);

    /* Linha de mira. */
    if (state == ST_PLAY && touching) {
        for (int32_t i = 1; i <= 5; i++) {
            float d = (float)S * (0.08f + 0.055f * (float)i);
            cv_rect(canvas, (int32_t)(c + aim_x * d) - 2,
                    (int32_t)(c + aim_y * d) - 2, 4, 4, RADIUS_CIRCLE,
                    COL_DIM);
        }
    }

    for (int32_t i = 0; i < MAX_BULLETS; i++) {
        if (!bullets[i].alive) continue;
        int32_t r = S / 60 + 2;
        cv_rect(canvas, (int32_t)bullets[i].x - r, (int32_t)bullets[i].y - r,
                r * 2, r * 2, RADIUS_CIRCLE, COL_AMBER);
    }

    for (int32_t i = 0; i < MAX_ENEMIES; i++) {
        enemy_t *e = &enemies[i];
        if (!e->alive) continue;
        int32_t r = (int32_t)enemy_radius(e);
        int32_t col = e->kind == 2 ? COL_AMBER
                      : (e->kind == 1 ? 0xC77DBB : COL_RED);
        /* Corpo em losango (dois triângulos) virado para o centro. */
        float dx = c - e->x, dy = c - e->y;
        float len = fsqrt(dx * dx + dy * dy);
        if (len < 1.0f) { dx = 1.0f; dy = 0.0f; len = 1.0f; }
        dx /= len; dy /= len;
        float px = -dy, py = dx;
        int32_t nose_x = (int32_t)(e->x + dx * (float)r * 1.25f);
        int32_t nose_y = (int32_t)(e->y + dy * (float)r * 1.25f);
        int32_t tail_x = (int32_t)(e->x - dx * (float)r);
        int32_t tail_y = (int32_t)(e->y - dy * (float)r);
        int32_t side = r * 3 / 4;
        cv_triangle(canvas, nose_x, nose_y,
                    (int32_t)(e->x + px * (float)side),
                    (int32_t)(e->y + py * (float)side), tail_x, tail_y, col);
        cv_triangle(canvas, nose_x, nose_y,
                    (int32_t)(e->x - px * (float)side),
                    (int32_t)(e->y - py * (float)side), tail_x, tail_y, col);
        if (e->kind == 2) {            /* pontos de vida do blindado */
            for (int32_t h = 0; h < e->hp; h++)
                cv_rect(canvas, (int32_t)e->x - 9 + h * 8,
                        (int32_t)e->y - r - 10, 5, 5, RADIUS_CIRCLE, COL_TEXT);
        }
    }

    for (int32_t i = 0; i < MAX_PARTS; i++) {
        if (parts[i].life <= 0) continue;
        int32_t r = parts[i].life > 220 ? 3 : 2;
        cv_rect(canvas, (int32_t)parts[i].x - r, (int32_t)parts[i].y - r,
                r * 2, r * 2, RADIUS_CIRCLE, parts[i].color);
    }

    /* Nave no centro (pisca quando invulnerável). */
    if (state != ST_OVER && !(invuln > 0 && (now / 120) % 2 == 0)) {
        float px = -aim_y, py = aim_x;
        float nose = (float)S * 0.062f, back = (float)S * 0.042f;
        float wing = (float)S * 0.040f;
        cv_triangle(canvas,
                    (int32_t)(c + aim_x * nose), (int32_t)(c + aim_y * nose),
                    (int32_t)(c - aim_x * back + px * wing),
                    (int32_t)(c - aim_y * back + py * wing),
                    (int32_t)(c - aim_x * back - px * wing),
                    (int32_t)(c - aim_y * back - py * wing), COL_TEAL);
        int32_t cr = S / 45 + 2;
        cv_rect(canvas, S / 2 - cr, S / 2 - cr, cr * 2, cr * 2,
                RADIUS_CIRCLE, COL_TEXT);
    }

    /* HUD: pontos em cima, vidas e onda em baixo (dentro do círculo). */
    char buf[48];
    cat_num(buf, "", score, "");
    text_center(S * 7 / 100, FONT_28, COL_TEXT, buf);
    for (int32_t i = 0; i < 3; i++) {
        int32_t lx = S / 2 - S / 12 + i * (S / 12);
        int32_t ly = S * 86 / 100;
        int32_t r = S / 55 + 2;
        if (i < lives)
            cv_triangle(canvas, lx, ly - r, lx - r, ly + r, lx + r, ly + r,
                        COL_TEAL);
        else
            cv_border(canvas, lx - r, ly - r, r * 2, r * 2, RADIUS_CIRCLE, 2,
                      COL_TRACK);
    }
    cat_num(buf, T("Wave "), wave, "");
    text_center(S * 90 / 100, FONT_14, COL_DIM, buf);

    if (state == ST_PLAY && now < banner_until) {
        cat_num(buf, T("Wave "), wave, "");
        text_center(S * 30 / 100, FONT_28, COL_AMBER, buf);
    } else if (state == ST_READY) {
        text_center(S * 26 / 100, FONT_28, COL_TEXT, "GYRE");
        text_center(S * 42 / 100, FONT_16, COL_DIM,
                    T("Aim with your finger"));
        text_center(S * 50 / 100, FONT_16, COL_DIM,
                    T("and hold to shoot"));
        cat_num(buf, T("Best "), best, "");
        text_center(S * 62 / 100, FONT_16, COL_AMBER, buf);
        text_center(S * 72 / 100, FONT_20, COL_GREEN, T("Tap to start"));
    } else if (state == ST_OVER) {
        text_center(S * 28 / 100, FONT_28, COL_RED, T("Game over"));
        cat_num(buf, T("Score "), score, "");
        text_center(S * 44 / 100, FONT_20, COL_TEXT, buf);
        cat_num(buf, T("Best "), best, "");
        text_center(S * 54 / 100, FONT_16, COL_AMBER, buf);
        text_center(S * 68 / 100, FONT_20, COL_GREEN, T("Tap to retry"));
    }
}

static void set_aim(int32_t tx, int32_t ty)
{
    float dx = (float)(tx - ox) - (float)S / 2.0f;
    float dy = (float)(ty - oy) - (float)S / 2.0f;
    float len = fsqrt(dx * dx + dy * dy);
    if (len < (float)S * 0.03f) return;   /* toque no centro: mantém mira */
    aim_x = dx / len;
    aim_y = dy / len;
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    S = screen_min();
    ox = (sys_info(INFO_SCREEN_WIDTH) - S) / 2;
    oy = (sys_info(INFO_SCREEN_HEIGHT) - S) / 2;
    canvas = make_canvas(S, S);
    speaker = dev_find(DEV_SPEAKER);
    buzzer = dev_find(DEV_VIBRATION);
    aim_x = 0.0f;
    aim_y = -1.0f;
    state = ST_READY;
    wave = 1;
    lives = 3;
    last_ms = sys_millis();
    load_op = state_load("best", &best_buf, sizeof best_buf);
    if (load_op < 0) loaded = 1;
    draw(last_ms);
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_TOUCH_DOWN) {
        if (state == ST_READY) {
            new_game();
        } else if (state == ST_OVER) {
            if (sys_millis() - over_at > 700) new_game();
            return;
        }
        touching = 1;
        set_aim(a, b);
        if (fire_cd <= 0) { fire(); fire_cd = 150; }
    } else if (type == EV_TOUCH_MOVE) {
        if (state == ST_PLAY) { touching = 1; set_aim(a, b); }
    } else if (type == EV_TOUCH_UP) {
        touching = 0;
    } else if (type == EV_BUTTON && b == BTN_DOWN) {
        if (state != ST_PLAY) new_game();
        else { touching = 1; }
    } else if (type == EV_BUTTON && b == BTN_UP) {
        touching = 0;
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
}

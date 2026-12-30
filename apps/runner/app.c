/* Corredor — corredor infinito lateral para ecrã redondo.
 * Toque salta (segundo toque no ar = salto duplo), deslizar para baixo
 * faz cair depressa. Obstáculos no chão, velocidade sempre a subir,
 * pontos por distância e recorde guardado. Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"runner\",\"title\":\"Runner\","
                "\"icon\":\"bolt\",\"color\":\"orange\","
                "\"uses\":[\"speaker\"]}");

#define MAX_OBS 6
enum { ST_READY, ST_PLAY, ST_OVER };

typedef struct { float x, w, h; int32_t kind, alive; } obs_t;

static int32_t canvas, S, speaker;
static int32_t state, score, best, best_buf, load_op, loaded;
static float py, vy;                   /* pés do corredor (y do chão=0) */
static int32_t jumps;
static float speed, dist, spawn_in, scroll;
static int32_t last_ms, over_at, next_milestone, leg_phase;
static obs_t obs[MAX_OBS];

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

static float ground_y(void) { return (float)S * 0.78f; }
static float player_x(void) { return (float)S * 0.30f; }
static float player_size(void) { return (float)S * 0.085f; }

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
    for (int32_t i = 0; i < MAX_OBS; i++) obs[i].alive = 0;
    py = 0.0f;
    vy = 0.0f;
    jumps = 0;
    dist = 0.0f;
    score = 0;
    speed = (float)S * 0.62f;
    spawn_in = (float)S * 0.85f;
    next_milestone = 100;
    state = ST_PLAY;
    tone(660, 80, 40);
}

static void jump(void)
{
    if (state != ST_PLAY) return;
    if (py <= 0.0f) {
        vy = (float)S * 1.55f;
        jumps = 1;
        tone(520, 70, 35);
    } else if (jumps < 2) {
        vy = (float)S * 1.35f;
        jumps = 2;
        tone(760, 70, 35);
    }
}

static void spawn_obs(void)
{
    for (int32_t i = 0; i < MAX_OBS; i++) {
        if (obs[i].alive) continue;
        int32_t kind = rand_below(3);  /* 0 cacto, 1 pedra, 2 cacto duplo */
        obs[i].kind = kind;
        obs[i].w = (float)S * (kind == 2 ? 0.11f : 0.055f);
        obs[i].h = (float)S * (kind == 1 ? 0.075f
                               : 0.10f + (float)rand_below(5) * 0.012f);
        obs[i].x = (float)S * 1.05f;
        obs[i].alive = 1;
        return;
    }
}

static void game_over(void)
{
    state = ST_OVER;
    over_at = sys_millis();
    save_best();
    tone(160, 350, 55);
}

static void update(int32_t dt)
{
    float fdt = (float)dt / 1000.0f;
    if (state == ST_READY) {           /* corredor a aquecer no sítio */
        leg_phase += dt;
        scroll += (float)S * 0.25f * fdt;
        return;
    }
    if (state != ST_PLAY) return;

    speed += (float)S * 0.012f * fdt;
    if (speed > (float)S * 1.55f) speed = (float)S * 1.55f;
    dist += speed * fdt / ((float)S * 0.06f);   /* ~metros */
    score = (int32_t)dist;
    scroll += speed * fdt;
    leg_phase += (int32_t)(speed * fdt * 0.55f);
    if (score >= next_milestone) {
        next_milestone += 100;
        tone(990, 90, 40);
    }

    /* Física do salto. */
    vy -= (float)S * 4.4f * fdt;
    py += vy * fdt;
    if (py <= 0.0f) {
        py = 0.0f;
        vy = 0.0f;
        jumps = 0;
    }

    spawn_in -= speed * fdt;
    if (spawn_in <= 0.0f) {
        spawn_obs();
        /* Intervalo cresce com a velocidade para continuar jogável. */
        spawn_in = speed * (0.95f + (float)rand_below(70) / 100.0f);
    }

    float px = player_x(), ps = player_size();
    for (int32_t i = 0; i < MAX_OBS; i++) {
        if (!obs[i].alive) continue;
        obs[i].x -= speed * fdt;
        if (obs[i].x + obs[i].w < -(float)S * 0.05f) {
            obs[i].alive = 0;
            continue;
        }
        /* Colisão com margens generosas (caixa encolhida). */
        float ox0 = obs[i].x + obs[i].w * 0.18f;
        float ox1 = obs[i].x + obs[i].w * 0.82f;
        float px0 = px - ps * 0.32f, px1 = px + ps * 0.32f;
        if (px1 > ox0 && px0 < ox1 && py < obs[i].h - (float)S * 0.012f) {
            game_over();
            return;
        }
    }
}

static void text_center(int32_t y, int32_t font, int32_t color, const char *t)
{
    cv_text(canvas, 0, y, S, font, color, TEXT_ALIGN_CENTER, t);
}

static void draw_runner(float px, float feet_y, int32_t now)
{
    float ps = player_size();
    int32_t x = (int32_t)px, feet = (int32_t)feet_y;
    int32_t body_w = (int32_t)(ps * 0.62f);
    int32_t body_h = (int32_t)(ps * 0.95f);
    int32_t bob = (py <= 0.0f && state != ST_OVER)
                      ? ((leg_phase / 90) % 2 ? -2 : 0) : 0;
    int32_t hip_y = feet - body_h / 2 + bob;
    int32_t head_r = (int32_t)(ps * 0.30f);

    /* Pernas: alternam a correr; no ar vão dobradas. */
    int32_t swing = (int32_t)(ps * 0.42f);
    int32_t ph = (leg_phase / 70) % 2;
    if (py > 0.0f) {
        cv_line(canvas, x, hip_y, x + swing / 2, feet - body_h / 5, 5,
                COL_BLUE);
        cv_line(canvas, x, hip_y, x - swing / 2, feet - body_h / 3, 5,
                COL_BLUE);
    } else if (state == ST_OVER) {
        cv_line(canvas, x, hip_y, x + swing / 2, feet, 5, COL_BLUE);
        cv_line(canvas, x, hip_y, x - swing / 2, feet, 5, COL_BLUE);
    } else {
        int32_t a = ph ? swing : -swing;
        cv_line(canvas, x, hip_y, x + a, feet, 5, COL_BLUE);
        cv_line(canvas, x, hip_y, x - a, feet, 5, COL_BLUE);
    }
    /* Tronco e braços. */
    cv_rect(canvas, x - body_w / 2, hip_y - body_h / 2, body_w, body_h,
            body_w / 3, 0xD98A4A);
    int32_t arm = py > 0.0f ? -swing / 2 : (ph ? -swing / 2 : swing / 2);
    cv_line(canvas, x, hip_y - body_h / 3, x + arm,
            hip_y + body_h / 6, 4, COL_AMBER);
    /* Cabeça com faixa. */
    int32_t head_y = hip_y - body_h / 2 - head_r + 2;
    cv_rect(canvas, x - head_r, head_y - head_r, head_r * 2, head_r * 2,
            RADIUS_CIRCLE, 0xD9B48F);
    cv_rect(canvas, x - head_r, head_y - head_r, head_r * 2, head_r * 2 / 3,
            head_r / 2, COL_RED);
    (void)now;
}

static void draw(int32_t now)
{
    float gy = ground_y();
    cv_fill(canvas, 0x141820);

    /* Lua e estrelas. */
    cv_rect(canvas, S * 70 / 100, S * 14 / 100, S / 9, S / 9,
            RADIUS_CIRCLE, 0xE8E0C8);
    cv_rect(canvas, S * 70 / 100 + S / 28, S * 14 / 100 - S / 60, S / 9,
            S / 9, RADIUS_CIRCLE, 0x141820);
    for (int32_t i = 0; i < 26; i++) {
        int32_t sx = (i * 151 + 37) % S;
        int32_t sy = (i * 67 + 19) % (S * 55 / 100);
        cv_rect(canvas, sx, sy, 2, 2, RADIUS_CIRCLE, 0x454B5C);
    }

    /* Colinas em parallax (dois ritmos). */
    for (int32_t layer = 0; layer < 2; layer++) {
        float par = layer == 0 ? 0.25f : 0.5f;
        float hill_w = (float)S * (layer == 0 ? 0.85f : 0.6f);
        float hill_h = (float)S * (layer == 0 ? 0.16f : 0.10f);
        int32_t col = layer == 0 ? 0x1C2432 : 0x232E42;
        float off = scroll * par;
        int32_t base = (int32_t)(off / hill_w);
        for (int32_t i = -1; i < 4; i++) {
            float hx = (float)(base + i) * hill_w - off;
            int32_t hh = (int32_t)(hill_h * (0.7f + 0.15f *
                                 (float)((base + i + 40) % 3)));
            cv_rect(canvas, (int32_t)hx, (int32_t)gy - hh, (int32_t)hill_w,
                    hh + 4, (int32_t)hill_w / 2, col);
        }
    }

    /* Chão e traços a passar. */
    cv_rect(canvas, 0, (int32_t)gy, S, S - (int32_t)gy, 0, 0x2A2118);
    cv_line(canvas, 0, (int32_t)gy, S, (int32_t)gy, 3, COL_AMBER);
    int32_t dash_w = S / 9;
    int32_t dash_off = (int32_t)scroll % dash_w;
    for (int32_t x = -dash_off; x < S; x += dash_w)
        cv_rect(canvas, x, (int32_t)gy + S / 28, dash_w / 2, 3, 1, 0x4A3A26);

    /* Obstáculos. */
    for (int32_t i = 0; i < MAX_OBS; i++) {
        if (!obs[i].alive) continue;
        int32_t x = (int32_t)obs[i].x;
        int32_t w = (int32_t)obs[i].w;
        int32_t h = (int32_t)obs[i].h;
        int32_t top = (int32_t)gy - h;
        if (obs[i].kind == 1) {        /* pedra */
            cv_rect(canvas, x, top, w, h, w / 3, 0x6B6F7A);
            cv_rect(canvas, x + w / 5, top + h / 5, w / 3, h / 4, 3,
                    0x8A8F9C);
        } else {                       /* cacto (simples ou duplo) */
            int32_t trunks = obs[i].kind == 2 ? 2 : 1;
            for (int32_t t = 0; t < trunks; t++) {
                int32_t tx = x + t * (w / 2);
                int32_t tw = trunks == 2 ? w / 2 - 3 : w;
                int32_t th = t == 1 ? h * 3 / 4 : h;
                cv_rect(canvas, tx, (int32_t)gy - th, tw, th, tw / 2,
                        COL_GREEN);
                cv_rect(canvas, tx - tw / 2, (int32_t)gy - th * 2 / 3,
                        tw / 2 + 2, tw / 2, tw / 4, COL_GREEN);
                cv_rect(canvas, tx + tw - 2, (int32_t)gy - th / 2,
                        tw / 2 + 2, tw / 2, tw / 4, COL_GREEN);
            }
        }
    }

    /* Sombra do corredor. */
    float px = player_x();
    float shadow_w = player_size() * (py > (float)S * 0.25f ? 0.5f : 0.9f);
    cv_rect(canvas, (int32_t)(px - shadow_w / 2.0f), (int32_t)gy + 3,
            (int32_t)shadow_w, 5, RADIUS_CIRCLE, 0x171208);

    draw_runner(px, gy - py, now);

    /* HUD. */
    char buf[48];
    cat_num(buf, "", score, " m");
    text_center(S * 8 / 100, FONT_28, COL_TEXT, buf);
    cat_num(buf, T("Best "), best, " m");
    text_center(S * 17 / 100, FONT_14, COL_DIM, buf);

    if (state == ST_READY) {
        text_center(S * 30 / 100, FONT_28, COL_TEXT, T("RUNNER"));
        text_center(S * 44 / 100, FONT_16, COL_DIM,
                    T("Tap jumps, tap again"));
        text_center(S * 51 / 100, FONT_16, COL_DIM,
                    T("time in air double-jumps"));
        text_center(S * 63 / 100, FONT_20, COL_GREEN, T("Tap to run"));
    } else if (state == ST_OVER) {
        text_center(S * 28 / 100, FONT_28, COL_RED, T("You tripped!"));
        cat_num(buf, T("Distance "), score, " m");
        text_center(S * 42 / 100, FONT_20, COL_TEXT, buf);
        cat_num(buf, T("Best "), best, " m");
        text_center(S * 52 / 100, FONT_16, COL_AMBER, buf);
        text_center(S * 64 / 100, FONT_20, COL_GREEN, T("Tap to retry"));
    }
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    S = screen_min();
    canvas = make_canvas(S, S);
    speaker = dev_find(DEV_SPEAKER);
    state = ST_READY;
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
        } else if (state == ST_OVER) {
            if (sys_millis() - over_at > 700) new_game();
        } else {
            jump();
        }
    } else if (type == EV_GESTURE && a == GESTURE_DOWN) {
        if (state == ST_PLAY && py > 0.0f) vy = -(float)S * 2.2f;
    } else if (type == EV_DONE && a == load_op) {
        loaded = 1;
        if (b >= (int32_t)sizeof best_buf && best_buf > best)
            best = best_buf;
        if (best > 0 && (b < (int32_t)sizeof best_buf || best > best_buf))
            state_save("best", &best, sizeof best);
    }
    (void)b;
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    int32_t dt = now_ms - last_ms;
    last_ms = now_ms;
    if (dt < 0) dt = 0;
    if (dt > 100) dt = 100;
    /* Substeps: a velocidade máxima um frame de 100 ms salta por cima
     * de um obstáculo estreito sem colidir (tunneling). */
    while (dt > 0) {
        int32_t step = dt > 16 ? 16 : dt;
        update(step);
        dt -= step;
        if (state == ST_OVER) break;
    }
    draw(now_ms);
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    save_best();
}

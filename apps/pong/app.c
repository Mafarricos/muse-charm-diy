/* Pong — tu à esquerda (arrasta o dedo na vertical), IA à direita.
 * O ângulo de saída depende de onde a bola bate na raquete; a bola acelera
 * a cada troca. Primeiro a 7 ganha. Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"pong\",\"title\":\"Pong\","
                "\"icon\":\"game\",\"color\":\"blue\",\"uses\":[\"speaker\"]}");

#define WIN_SCORE 7

static int32_t canvas, S, OY, speaker;
static int32_t bx, by, P;                 /* área de jogo (quadrado inscrito) */
static int32_t pad_w, pad_h, ball_r;
static int32_t player_y, ai_y;            /* centro das raquetes */
static int32_t ball_x, ball_y;            /* píxeis x256 (ponto fixo) */
static int32_t vel_x, vel_y;              /* píxeis/s x256 */
static int32_t speed;                     /* píxeis/s */
static int32_t score_p, score_a;
static int32_t state;                     /* 0 serviço, 1 a jogar, 2 fim */
static int32_t serve_ms, serve_dir, over_at, ai_err;

static int32_t clampi(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static int32_t absi(int32_t v) { return v < 0 ? -v : v; }

static void tone(int32_t hz, int32_t ms)
{
    if (speaker > 0) {
        float p[3] = {(float)hz, (float)ms, 50.0f};
        dev_call(speaker, DEV_SPEAKER_TONE, p, sizeof p, "");
    }
}

static void text_c(int32_t y, int32_t font, int32_t color, const char *t)
{
    cv_text(canvas, 0, y, S, font, color, TEXT_ALIGN_CENTER, t);
}

static void serve(int32_t dir)
{
    state = 0;
    serve_ms = 800;
    serve_dir = dir;
    ball_x = (bx + P / 2) * 256;
    ball_y = (by + P / 2) * 256;
    speed = P * 55 / 100;
    ai_err = rand_below(P / 4) - P / 8;
}

static void launch(void)
{
    state = 1;
    vel_x = serve_dir * speed * 256;
    vel_y = (rand_below(81) - 40) * speed * 256 / 100;
}

static void new_game(void)
{
    score_p = 0;
    score_a = 0;
    player_y = ai_y = by + P / 2;
    serve(rand_below(2) ? 1 : -1);
}

static void point(int32_t player_scored)
{
    if (player_scored) score_p++; else score_a++;
    tone(player_scored ? 880 : 220, 180);
    if (score_p >= WIN_SCORE || score_a >= WIN_SCORE) {
        state = 2;
        over_at = sys_millis();
    } else {
        serve(player_scored ? 1 : -1);    /* serviço para quem sofreu */
    }
}

/* Ressalto numa raquete: ratio -1000..1000 = onde bateu (centro..ponta). */
static void bounce(int32_t pad_cy, int32_t dir)
{
    int32_t ratio = clampi((ball_y / 256 - pad_cy) * 2000 / pad_h, -1000, 1000);
    speed = clampi(speed * 104 / 100 + 2, P * 55 / 100, P * 140 / 100);
    vel_y = ratio * speed * 256 / 1333;              /* até ~0,75 x speed */
    vel_x = dir * speed * 256 * (1000 - absi(ratio) * 35 / 100) / 1000;
    ai_err = rand_below(P / 4) - P / 8;
    tone(440, 50);
}

static void update(int32_t dt)
{
    if (state == 0) {
        serve_ms -= dt;
        if (serve_ms <= 0) launch();
        return;
    }
    if (state != 1) return;

    /* IA: persegue a bola quando ela vem para o seu lado, com erro e
     * velocidade máxima limitados para ser batível. */
    int32_t target = vel_x > 0 ? ball_y / 256 + ai_err : by + P / 2;
    int32_t step = P * 62 / 100 * dt / 1000;
    if (step < 1) step = 1;
    ai_y += clampi(target - ai_y, -step, step);
    ai_y = clampi(ai_y, by + pad_h / 2, by + P - pad_h / 2);

    ball_x += vel_x * dt / 1000;
    ball_y += vel_y * dt / 1000;
    int32_t px = ball_x / 256, py = ball_y / 256;

    if (py - ball_r < by) {
        ball_y = (by + ball_r) * 256;
        vel_y = absi(vel_y);
        tone(330, 40);
    } else if (py + ball_r > by + P) {
        ball_y = (by + P - ball_r) * 256;
        vel_y = -absi(vel_y);
        tone(330, 40);
    }
    py = ball_y / 256;

    int32_t face_p = bx + pad_w + ball_r;             /* face da tua raquete */
    int32_t face_a = bx + P - pad_w - ball_r;         /* face da IA */
    if (vel_x < 0 && px <= face_p && px > bx - ball_r &&
        absi(py - player_y) <= pad_h / 2 + ball_r) {
        ball_x = face_p * 256;
        bounce(player_y, 1);
    } else if (vel_x > 0 && px >= face_a && px < bx + P + ball_r &&
               absi(py - ai_y) <= pad_h / 2 + ball_r) {
        ball_x = face_a * 256;
        bounce(ai_y, -1);
    } else if (px < bx - ball_r * 2) {
        point(0);
    } else if (px > bx + P + ball_r * 2) {
        point(1);
    }
}

static void draw(void)
{
    cv_fill(canvas, COL_BG);
    cv_rect(canvas, bx, by, P, P, P / 24, COL_TRACK);
    for (int32_t y = by + 6; y < by + P - 10; y += 18)
        cv_rect(canvas, bx + P / 2 - 2, y, 4, 10, 2, 0x3A3A44);
    char buf[24], num[12];
    int32_t n = 0;
    fmt_int(num, score_p);
    const char *p = num;
    while (*p) buf[n++] = *p++;
    buf[n++] = ' '; buf[n++] = ':'; buf[n++] = ' ';
    fmt_int(num, score_a);
    p = num;
    while (*p) buf[n++] = *p++;
    buf[n] = '\0';
    text_c(by / 4, FONT_28, COL_TEXT, buf);
    cv_rect(canvas, bx, player_y - pad_h / 2, pad_w, pad_h, pad_w / 2, COL_BLUE);
    cv_rect(canvas, bx + P - pad_w, ai_y - pad_h / 2, pad_w, pad_h,
            pad_w / 2, COL_RED);
    cv_rect(canvas, ball_x / 256 - ball_r, ball_y / 256 - ball_r,
            ball_r * 2, ball_r * 2, RADIUS_CIRCLE, COL_TEXT);
    if (state == 2) {
        text_c(S / 2 - 52, FONT_28, COL_TEXT,
               score_p > score_a ? T("You won!") : T("You lost"));
        text_c(S / 2 + 26, FONT_14, COL_TEXT, T("Tap to restart"));
    } else if (score_p == 0 && score_a == 0 && state == 0) {
        text_c(by + P + 6, FONT_14, COL_DIM, T("Drag to move the paddle"));
    }
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    S = screen_min();
    OY = (sys_info(INFO_SCREEN_HEIGHT) - S) / 2;
    canvas = ui_create(W_CANVAS, UI_ROOT);
    ui_set(canvas, P_WIDTH, S);
    ui_set(canvas, P_HEIGHT, S);
    ui_set(canvas, P_CLICKABLE, 0);
    ui_align(canvas, ALIGN_CENTER, 0, 0);
    P = S - 2 * (S * 15 / 100);
    bx = by = (S - P) / 2;
    pad_w = clampi(P / 28, 6, 14);
    pad_h = P / 5;
    ball_r = clampi(P / 36, 4, 10);
    speaker = dev_find(DEV_SPEAKER);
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
    if (type == EV_TOUCH_DOWN || type == EV_TOUCH_MOVE) {
        if (state == 2) {
            if (type == EV_TOUCH_DOWN && sys_millis() - over_at > 600)
                new_game();
            return;
        }
        player_y = clampi(b - OY, by + pad_h / 2, by + P - pad_h / 2);
    } else if (type == EV_BUTTON && b == BTN_DOWN) {
        if (state == 2 && sys_millis() - over_at > 600) new_game();
        else if (a == BUTTON_UP)
            player_y = clampi(player_y - P / 8, by + pad_h / 2, by + P - pad_h / 2);
        else if (a == BUTTON_DOWN)
            player_y = clampi(player_y + P / 8, by + pad_h / 2, by + P - pad_h / 2);
    }
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    sys_keep_awake(0);
}

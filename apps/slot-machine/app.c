/* Slot machine — 3 rolos (7, estrela, sino, cereja), aposta de 5 créditos.
 * Toque gira; os rolos param um a um. Créditos guardados entre execuções;
 * sem créditos para a aposta, toque longo repõe 100. Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"slot-machine\",\"title\":\"Slot\","
                "\"icon\":\"game\",\"color\":\"yellow\","
                "\"uses\":[\"speaker\",\"vibration\"]}");

#define BET 5
#define START_CREDITS 100
#define STRIP_LEN 10
/* Fita de cada rolo: 1×7, 2×estrela, 3×sino, 4×cereja. */
enum { REEL_SEVEN, REEL_STAR, REEL_BELL, REEL_CHERRY };
static const int8_t strip[STRIP_LEN] = {
    REEL_SEVEN, REEL_CHERRY, REEL_BELL, REEL_STAR, REEL_CHERRY,
    REEL_BELL, REEL_CHERRY, REEL_STAR, REEL_BELL, REEL_CHERRY
};
/* Prémio (total devolvido) por três iguais; par devolve PAIR_PRIZE. */
static const int32_t triple_prize[4] = {150, 60, 30, 15};
#define PAIR_PRIZE 4
static const int32_t stop_ms[3] = {900, 1400, 1900};
static const int32_t spin_steps[3] = {12, 17, 22};

static int32_t canvas, S, speaker, buzzer;
static int32_t credits, saved_credits, load_op, loaded;
static int32_t spinning, spin_start, final_pos[3], stopped[3];
static int32_t last_prize, win_until, tick_at;
static int32_t touch_down, down_at, down_x, down_y, long_fired;
static char message[48];

static void set_message(const char *text)
{
    int32_t n = 0;
    while (text[n] && n < (int32_t)sizeof message - 1) {
        message[n] = text[n];
        n++;
    }
    message[n] = '\0';
}

/* Junta prefixo + número + sufixo em buf (>= 48 bytes). */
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

static void save_credits(void)
{
    if (loaded)
        state_save("credits", &credits, sizeof credits);
}

/* ---- Símbolos desenhados (sem depender de glifos da fonte) ---- */

static void draw_seven(int32_t cx, int32_t cy, int32_t r, int32_t color)
{
    int32_t w = r * 2, t = r / 3 + 2;
    cv_rect(canvas, cx - r, cy - r, w, t, t / 2, color);          /* barra */
    cv_line(canvas, cx + r - t / 2, cy - r + t / 2,
            cx - r / 3, cy + r, t, color);                          /* diagonal */
}

static void draw_star(int32_t cx, int32_t cy, int32_t r, int32_t color)
{
    /* Vértices de estrela de 5 pontas (externos/internos alternados). */
    static const float vx[10] = {
        0.000f, 0.224f, 0.951f, 0.363f, 0.588f,
        0.000f, -0.588f, -0.363f, -0.951f, -0.224f
    };
    static const float vy[10] = {
        -1.000f, -0.309f, -0.309f, 0.118f, 0.809f,
        0.382f, 0.809f, 0.118f, -0.309f, -0.309f
    };
    for (int32_t i = 0; i < 10; i++) {
        int32_t j = (i + 1) % 10;
        cv_triangle(canvas, cx, cy,
                    cx + (int32_t)(vx[i] * (float)r),
                    cy + (int32_t)(vy[i] * (float)r),
                    cx + (int32_t)(vx[j] * (float)r),
                    cy + (int32_t)(vy[j] * (float)r), color);
    }
}

static void draw_bell(int32_t cx, int32_t cy, int32_t r, int32_t color)
{
    int32_t dome = r * 5 / 4;
    cv_rect(canvas, cx - dome / 2, cy - r, dome, dome, RADIUS_CIRCLE, color);
    cv_triangle(canvas, cx - r, cy + r * 2 / 3, cx + r, cy + r * 2 / 3,
                cx, cy - r / 2, color);                             /* saia */
    cv_rect(canvas, cx - r, cy + r * 2 / 3 - 2, r * 2, r / 4 + 2,
            r / 8, color);                                          /* bordo */
    int32_t clap = r / 3 + 2;
    cv_rect(canvas, cx - clap / 2, cy + r - clap / 2, clap, clap,
            RADIUS_CIRCLE, color);                                  /* badalo */
    int32_t knob = r / 3 + 2;
    cv_rect(canvas, cx - knob / 2, cy - r - knob / 2, knob, knob,
            RADIUS_CIRCLE, color);
}

static void draw_cherry(int32_t cx, int32_t cy, int32_t r, int32_t dim)
{
    int32_t red = dim ? 0x4A2A28 : COL_RED;
    int32_t green = dim ? 0x2C3A30 : COL_GREEN;
    int32_t stem = dim ? 0x33302A : 0x7A6A4A;
    int32_t d1 = r * 11 / 10, d2 = r * 9 / 10;
    int32_t x1 = cx - r / 2, y1 = cy + r / 3;
    int32_t x2 = cx + r * 3 / 5, y2 = cy + r * 3 / 5;
    cv_line(canvas, x1, y1 - d1 / 3, cx + r / 4, cy - r, 3, stem);
    cv_line(canvas, x2, y2 - d2 / 3, cx + r / 4, cy - r, 3, stem);
    cv_rect(canvas, cx + r / 4, cy - r - r / 6, r * 3 / 4, r / 3,
            RADIUS_CIRCLE, green);                                  /* folha */
    cv_rect(canvas, x1 - d1 / 2, y1 - d1 / 2, d1, d1, RADIUS_CIRCLE, red);
    cv_rect(canvas, x2 - d2 / 2, y2 - d2 / 2, d2, d2, RADIUS_CIRCLE, red);
    if (!dim) {                                                     /* brilho */
        int32_t g = r / 4 + 2;
        cv_rect(canvas, x1 - d1 / 4, y1 - d1 / 4, g, g, RADIUS_CIRCLE,
                0xE8B4AE);
    }
}

static void draw_symbol(int32_t sym, int32_t cx, int32_t cy, int32_t r,
                        int32_t dim)
{
    static const int32_t bright[4] = {COL_AMBER, 0xF2D16B, COL_TEAL, COL_RED};
    static const int32_t dull[4] = {0x4A3E26, 0x4D4426, 0x26403C, 0x4A2A28};
    int32_t color = dim ? dull[sym] : bright[sym];
    if (sym == REEL_SEVEN) draw_seven(cx, cy, r, color);
    else if (sym == REEL_STAR) draw_star(cx, cy, r, color);
    else if (sym == REEL_BELL) draw_bell(cx, cy, r, color);
    else draw_cherry(cx, cy, r, dim);
}

/* Posição (em símbolos, fracionária) do rolo i no instante now. */
static float reel_pos(int32_t i, int32_t now)
{
    if (!spinning || stopped[i])
        return (float)final_pos[i];
    int32_t e = now - spin_start;
    if (e >= stop_ms[i])
        return (float)final_pos[i];
    float p = (float)e / (float)stop_ms[i];
    float ease = 1.0f - (1.0f - p) * (1.0f - p);   /* abranda até parar */
    return (float)(final_pos[i] - spin_steps[i])
           + ease * (float)spin_steps[i];
}

static void text_center(int32_t y, int32_t font, int32_t color, const char *t)
{
    cv_text(canvas, 0, y, S, font, color, TEXT_ALIGN_CENTER, t);
}

static void draw(int32_t now)
{
    cv_fill(canvas, COL_BG);
    int32_t reel_w = S * 26 / 100, reel_h = S * 34 / 100;
    int32_t gap = S * 3 / 100;
    int32_t total_w = reel_w * 3 + gap * 2;
    int32_t x0 = (S - total_w) / 2, y0 = S * 30 / 100;
    int32_t r = (reel_w < reel_h ? reel_w : reel_h) * 32 / 100;

    /* Caixas dos rolos. */
    for (int32_t i = 0; i < 3; i++)
        cv_rect(canvas, x0 + i * (reel_w + gap), y0, reel_w, reel_h,
                S / 24, 0x1E1E24);

    /* Símbolos (vizinhos esbatidos, a rolar na vertical). */
    for (int32_t i = 0; i < 3; i++) {
        int32_t cx = x0 + i * (reel_w + gap) + reel_w / 2;
        int32_t cy = y0 + reel_h / 2;
        float pos = reel_pos(i, now);
        int32_t base = (int32_t)pos;
        if ((float)base > pos) base--;              /* floor p/ negativos */
        for (int32_t k = base - 1; k <= base + 2; k++) {
            int32_t sy = cy + (int32_t)(((float)k - pos) * (float)reel_h);
            if (sy < y0 - r || sy > y0 + reel_h + r)
                continue;
            int32_t idx = ((k % STRIP_LEN) + STRIP_LEN) % STRIP_LEN;
            draw_symbol(strip[idx], cx, sy, r, k != base || pos != (float)k);
        }
    }

    /* Máscara: corta o que sai das caixas, depois molduras. */
    cv_rect(canvas, 0, 0, S, y0, 0, COL_BG);
    cv_rect(canvas, 0, y0 + reel_h, S, S - y0 - reel_h, 0, COL_BG);
    int32_t frame = (last_prize > 0 && now < win_until
                     && (now / 250) % 2 == 0) ? COL_AMBER : COL_TRACK;
    for (int32_t i = 0; i < 3; i++)
        cv_border(canvas, x0 + i * (reel_w + gap), y0, reel_w, reel_h,
                  S / 24, 3, frame);
    /* Linha de prémio. */
    cv_line(canvas, x0 - gap, y0 + reel_h / 2, x0 - 2, y0 + reel_h / 2,
            3, COL_AMBER);
    cv_line(canvas, x0 + total_w + 2, y0 + reel_h / 2,
            x0 + total_w + gap, y0 + reel_h / 2, 3, COL_AMBER);

    text_center(S * 6 / 100, FONT_28, COL_AMBER, "Slot");
    char buf[48];
    cat_num(buf, "Créditos ", credits, "");
    text_center(S * 17 / 100, FONT_20, COL_TEXT, buf);
    text_center(y0 + reel_h + S * 4 / 100, FONT_20,
                last_prize > 0 && now < win_until ? COL_GREEN : COL_TEXT,
                message);
    text_center(S * 82 / 100, FONT_14, COL_DIM,
                "777=150  estrela=60  sino=30");
    text_center(S * 88 / 100, FONT_14, COL_DIM,
                "cereja=15  par=4  aposta=5");
}

static void finish_spin(void)
{
    spinning = 0;
    int32_t s0 = strip[final_pos[0]], s1 = strip[final_pos[1]];
    int32_t s2 = strip[final_pos[2]];
    int32_t prize = 0;
    if (s0 == s1 && s1 == s2)
        prize = triple_prize[s0];
    else if (s0 == s1 || s1 == s2 || s0 == s2)
        prize = PAIR_PRIZE;
    last_prize = prize;
    if (prize > 0) {
        credits += prize;
        win_until = sys_millis() + 3000;
        char buf[48];
        cat_num(buf, s0 == s1 && s1 == s2 && s0 == REEL_SEVEN
                    ? "777! Ganhaste +" : "Ganhaste +", prize, "");
        set_message(buf);
        buzz(prize >= 60 ? 250 : 90);
        sys_timer(1, 140, 1);       /* arpejo de vitória (4 notas) */
    } else if (credits >= BET) {
        set_message("Sem prémio. Toque para girar");
        tone(220, 160, 35);
    } else {
        set_message("Sem créditos: toque longo repõe");
        tone(196, 260, 40);
        buzz(160);
    }
    save_credits();
}

static void start_spin(void)
{
    if (spinning || !loaded)
        return;
    if (credits < BET) {
        set_message("Sem créditos: toque longo repõe");
        tone(196, 200, 40);
        buzz(120);
        draw(sys_millis());
        return;
    }
    credits -= BET;
    last_prize = 0;
    win_until = 0;
    for (int32_t i = 0; i < 3; i++) {
        final_pos[i] = rand_below(STRIP_LEN);
        stopped[i] = 0;
    }
    spinning = 1;
    spin_start = sys_millis();
    tick_at = spin_start;
    set_message("A girar…");
    tone(880, 70, 40);
    buzz(40);
    save_credits();
}

static void reset_credits(void)
{
    if (spinning || !loaded || credits >= BET)
        return;
    credits = START_CREDITS;
    last_prize = 0;
    set_message("Créditos repostos. Toque para girar");
    tone(660, 120, 45);
    buzz(80);
    save_credits();
    draw(sys_millis());
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    S = screen_min();
    canvas = ui_create(W_CANVAS, UI_ROOT);
    ui_set(canvas, P_WIDTH, S);
    ui_set(canvas, P_HEIGHT, S);
    ui_set(canvas, P_CLICKABLE, 0);
    ui_set(canvas, P_SCROLLABLE, 0);
    ui_align(canvas, ALIGN_CENTER, 0, 0);
    speaker = dev_find(DEV_SPEAKER);
    buzzer = dev_find(DEV_VIBRATION);
    credits = START_CREDITS;
    final_pos[0] = 0;               /* 7, estrela, sino à vista */
    final_pos[1] = 3;
    final_pos[2] = 2;
    stopped[0] = stopped[1] = stopped[2] = 1;
    set_message("A carregar…");
    load_op = state_load("credits", &saved_credits, sizeof saved_credits);
    if (load_op < 0) {
        loaded = 1;
        set_message("Toque para girar");
    } else {
        sys_timer(3, 1500, 0);      /* rede de segurança se EV_DONE falhar */
    }
    sys_frame_rate(30);
    draw(sys_millis());
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_TOUCH_DOWN) {
        touch_down = 1;
        long_fired = 0;
        down_at = sys_millis();
        down_x = a;
        down_y = b;
        sys_timer(2, 700, 0);       /* toque longo */
    } else if (type == EV_TOUCH_UP) {
        sys_timer_stop(2);
        int32_t dx = a - down_x, dy = b - down_y;
        if (touch_down && !long_fired
            && sys_millis() - down_at < 700
            && dx * dx + dy * dy < 40 * 40)
            start_spin();
        touch_down = 0;
        draw(sys_millis());
    } else if (type == EV_TIMER && a == 2) {
        if (touch_down && !long_fired) {
            long_fired = 1;
            reset_credits();
        }
    } else if (type == EV_TIMER && a == 1) {
        /* Arpejo de vitória: 4 notas ascendentes. */
        static int32_t note;
        static const int32_t arp[4] = {659, 784, 988, 1319};
        tone(arp[note], 150, 50);
        if (++note >= 4) {
            note = 0;
            sys_timer_stop(1);
        }
    } else if (type == EV_TIMER && a == 3) {
        if (!loaded) {
            loaded = 1;
            load_op = -1;
            set_message("Toque para girar");
            draw(sys_millis());
        }
    } else if (type == EV_BUTTON && b == BTN_DOWN) {
        start_spin();
    } else if (type == EV_BUTTON && b == BTN_LONG) {
        reset_credits();
    } else if (type == EV_DONE && a == load_op) {
        loaded = 1;
        load_op = -1;
        sys_timer_stop(3);
        if (b >= (int32_t)sizeof saved_credits
            && saved_credits >= 0 && saved_credits <= 100000)
            credits = saved_credits;
        set_message(credits >= BET ? "Toque para girar"
                                   : "Sem créditos: toque longo repõe");
        draw(sys_millis());
    }
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    if (spinning) {
        for (int32_t i = 0; i < 3; i++) {
            if (!stopped[i] && now_ms - spin_start >= stop_ms[i]) {
                stopped[i] = 1;
                tone(180, 70, 55);          /* baque do rolo a parar */
                buzz(35);
            }
        }
        if (stopped[0] && stopped[1] && stopped[2]) {
            finish_spin();
        } else if (now_ms - tick_at >= 90) {
            tick_at = now_ms;
            tone(1250, 15, 18);             /* tique a rolar */
        }
        draw(now_ms);
    } else if (last_prize > 0 && now_ms < win_until) {
        draw(now_ms);                       /* moldura a piscar no prémio */
    }
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    save_credits();
}

/* Morse — treino de código Morse em dois modos.
 * Ouvir: a app toca uma letra (ponto/traço) e mostra 4 opções; toque na
 * certa. Tocar no círculo central repete o som. Pontos e sequência certa
 * contam; o recorde (pontos e melhor sequência) fica guardado.
 * Chave: toque curto = ponto, toque longo = traço; a app descodifica a
 * letra ao fim de uma pausa. Segurar >1 s limpa. Deslizar (ou tocar no
 * título) muda de modo. Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"morse\",\"title\":\"Morse\","
                "\"icon\":\"music\",\"color\":\"blue\","
                "\"requires\":[],\"uses\":[\"speaker\",\"vibration\"]}");

#define UNIT_MS 110            /* duração do ponto; traço = 3 unidades */
#define DASH_MS 300            /* limiar toque curto/longo na chave */

static const char *code_of[26] = {
    ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---",
    "-.-", ".-..", "--", "-.", "---", ".--.", "--.-", ".-.", "...", "-",
    "..-", "...-", ".--", "-..-", "-.--", "--.."
};

static int32_t canvas, S, ox, oy;
static int32_t speaker, buzzer;
static int32_t mode;                   /* 0 ouvir, 1 chave */
static int32_t score, streak, best_score, best_streak;
static int32_t save_buf[2], load_buf[2], load_op, loaded;

/* Modo ouvir */
static int32_t target, options[4], picked;   /* picked: -1 por responder */
static int32_t playing, play_idx, sounding, flash;
static int32_t feedback;               /* 0 a jogar, 1 certo, 2 errado */

/* Modo chave */
static char key_buf[8];                /* símbolos ".", "-" + '\0' */
static int32_t key_len, decoded;       /* decoded: 0-25, -1 nenhum, -2 ? */
static int32_t down_at, touching;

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

static void text_center(int32_t y, int32_t font, int32_t color, const char *t)
{
    cv_text(canvas, 0, y, S, font, color, TEXT_ALIGN_CENTER, t);
}

/* "pre" + número + "mid" + número + "post" em buf (>= 64 bytes). */
static void cat2(char *buf, const char *pre, int32_t a,
                 const char *mid, int32_t b, const char *post)
{
    char num[12];
    int32_t n = 0;
    while (*pre) buf[n++] = *pre++;
    fmt_int(num, a);
    const char *p = num;
    while (*p) buf[n++] = *p++;
    while (*mid) buf[n++] = *mid++;
    fmt_int(num, b);
    p = num;
    while (*p) buf[n++] = *p++;
    while (*post) buf[n++] = *post++;
    buf[n] = '\0';
}

static void save_best(void)
{
    if (score > best_score) best_score = score;
    if (streak > best_streak) best_streak = streak;
    if (!loaded) return;  /* não pisar o recorde antes do load/merge */
    save_buf[0] = best_score;
    save_buf[1] = best_streak;
    state_save("best", save_buf, sizeof save_buf);
}

/* ---- Modo ouvir ---- */

static void play_letter(void)
{
    playing = 1;
    play_idx = 0;
    sounding = 0;
    flash = 0;
    sys_timer(1, 250, 0);
}

static void new_round(void)
{
    target = rand_below(26);
    options[0] = target;
    for (int32_t i = 1; i < 4; i++) {
        int32_t v;
        int32_t clash;
        do {
            v = rand_below(26);
            clash = 0;
            for (int32_t j = 0; j < i; j++)
                if (options[j] == v) clash = 1;
        } while (clash);
        options[i] = v;
    }
    for (int32_t i = 3; i > 0; i--) {          /* baralha */
        int32_t j = rand_below(i + 1);
        int32_t t = options[i];
        options[i] = options[j];
        options[j] = t;
    }
    picked = -1;
    feedback = 0;
    play_letter();
}

static void answer(int32_t idx)
{
    if (playing || feedback != 0) return;
    picked = idx;
    if (options[idx] == target) {
        feedback = 1;
        streak++;
        score += 10 + (streak > 1 ? streak : 0);
        tone(880, 120, 55);
        buzz(40);
        save_best();
        sys_timer(2, 1000, 0);
    } else {
        feedback = 2;
        streak = 0;
        tone(220, 260, 55);
        buzz(180);
        save_best();
        sys_timer(2, 1800, 0);
    }
}

/* Geometria das 4 opções (2x2 na metade inferior). */
static void option_rect(int32_t i, int32_t *x, int32_t *y,
                        int32_t *w, int32_t *h)
{
    int32_t m = S * 16 / 100;
    int32_t gap = S * 3 / 100;
    *w = (S - 2 * m - gap) / 2;
    *h = S * 15 / 100;
    *x = m + (i % 2) * (*w + gap);
    *y = S * 56 / 100 + (i / 2) * (*h + gap);
}

static void draw_listen(void)
{
    char buf[64];
    /* Círculo central: pisca com o som; tocar repete. */
    int32_t cx = S / 2, cy = S * 36 / 100, r = S * 13 / 100;
    int32_t col = flash ? COL_AMBER : COL_TRACK;
    if (feedback == 1) col = COL_GREEN;
    if (feedback == 2) col = COL_RED;
    cv_rect(canvas, cx - r, cy - r, 2 * r, 2 * r, RADIUS_CIRCLE, col);
    cv_border(canvas, cx - r, cy - r, 2 * r, 2 * r, RADIUS_CIRCLE, 3,
              COL_DIM);
    if (feedback != 0) {
        char letter[2] = {(char)('A' + target), '\0'};
        cv_text(canvas, cx - r, cy - 24, 2 * r, FONT_28, COL_BG,
                TEXT_ALIGN_CENTER, letter);
        /* Código da letra, com pontos e traços legíveis. */
        char pretty[16];
        int32_t n = 0;
        for (const char *p = code_of[target]; *p; p++) {
            if (n) pretty[n++] = ' ';
            pretty[n++] = *p == '.' ? '.' : '-';
            if (*p == '-') { pretty[n++] = '-'; pretty[n++] = '-'; }
        }
        pretty[n] = '\0';
        text_center(S * 50 / 100, FONT_20, COL_TEXT, pretty);
    } else {
        cv_text(canvas, cx - r, cy - 14, 2 * r, FONT_28,
                flash ? COL_BG : COL_TEXT, TEXT_ALIGN_CENTER,
                playing ? "..." : "?");
        text_center(S * 50 / 100, FONT_14, COL_DIM,
                    playing ? T("Listen...") : T("Which letter? (circle repeats)"));
    }

    for (int32_t i = 0; i < 4; i++) {
        int32_t x, y, w, h;
        option_rect(i, &x, &y, &w, &h);
        int32_t bg = 0x1E1E24, bd = COL_DIM;
        if (feedback != 0 && options[i] == target) {
            bg = COL_GREEN; bd = COL_GREEN;
        } else if (feedback == 2 && i == picked) {
            bg = COL_RED; bd = COL_RED;
        }
        cv_rect(canvas, x, y, w, h, h / 4, bg);
        cv_border(canvas, x, y, w, h, h / 4, 2, bd);
        char letter[2] = {(char)('A' + options[i]), '\0'};
        cv_text(canvas, x, y + h / 2 - 14, w, FONT_28,
                feedback != 0 && (options[i] == target || i == picked)
                    ? COL_BG : COL_TEXT,
                TEXT_ALIGN_CENTER, letter);
    }
    cat2(buf, T("Score "), score, T("  Streak "), streak, "");
    text_center(S * 90 / 100, FONT_14, COL_DIM, buf);
}

/* ---- Modo chave ---- */

static void key_clear(void)
{
    key_len = 0;
    key_buf[0] = '\0';
    decoded = -1;
}

static int32_t decode_key(void)
{
    for (int32_t i = 0; i < 26; i++) {
        const char *c = code_of[i];
        int32_t j = 0;
        while (c[j] && key_buf[j] && c[j] == key_buf[j]) j++;
        if (!c[j] && !key_buf[j]) return i;
    }
    return -2;
}

static void draw_key(int32_t now)
{
    char buf[64];
    text_center(S * 24 / 100, FONT_14, COL_DIM,
                T("Short tap = dot - long = dash"));
    /* Símbolos registados, grandes. */
    char pretty[24];
    int32_t n = 0;
    for (int32_t i = 0; i < key_len; i++) {
        if (n) pretty[n++] = ' ';
        if (key_buf[i] == '.') {
            pretty[n++] = '.';
        } else {
            pretty[n++] = '-'; pretty[n++] = '-'; pretty[n++] = '-';
        }
    }
    if (touching) {                     /* símbolo a nascer */
        if (n) pretty[n++] = ' ';
        if (now - down_at >= DASH_MS) {
            pretty[n++] = '-'; pretty[n++] = '-'; pretty[n++] = '-';
        } else {
            pretty[n++] = '.';
        }
    }
    pretty[n] = '\0';
    text_center(S * 34 / 100, FONT_28, COL_AMBER,
                n ? pretty : "-  -  -  -");

    if (decoded >= 0) {
        char letter[2] = {(char)('A' + decoded), '\0'};
        text_center(S * 48 / 100, FONT_28, COL_GREEN, letter);
    } else if (decoded == -2) {
        text_center(S * 48 / 100, FONT_28, COL_RED, "?");
        text_center(S * 66 / 100, FONT_14, COL_DIM,
                    T("Not a letter A-Z"));
    } else {
        text_center(S * 56 / 100, FONT_16, COL_DIM,
                    key_len ? T("Pause to decode...")
                            : T("Press anywhere"));
    }
    text_center(S * 78 / 100, FONT_14, COL_DIM,
                T("Hold 1 s to clear"));
    cat2(buf, T("Best "), best_score, T(" pts - streak "), best_streak, "");
    text_center(S * 90 / 100, FONT_14, COL_DIM, buf);
}

static void draw(int32_t now)
{
    cv_fill(canvas, COL_BG);
    text_center(S * 6 / 100, FONT_20, COL_TEXT,
                mode == 0 ? T("Morse - Listen") : T("Morse - Key"));
    text_center(S * 13 / 100, FONT_14, COL_DIM,
                T("slide to change mode"));
    if (mode == 0) draw_listen();
    else draw_key(now);
}

static void set_mode(int32_t m)
{
    mode = m;
    sys_timer_stop(1);
    sys_timer_stop(2);
    sys_timer_stop(3);
    playing = 0;
    flash = 0;
    touching = 0;
    if (mode == 0) new_round();
    else key_clear();
    buzz(30);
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
    load_op = state_load("best", load_buf, sizeof load_buf);
    if (load_op < 0) loaded = 1;
    mode = 0;
    key_clear();
    new_round();
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_TIMER && a == 1) {           /* reprodução da letra */
        const char *code = code_of[target];
        if (sounding) {
            sounding = 0;
            flash = 0;
            play_idx++;
            sys_timer(1, UNIT_MS, 0);           /* pausa entre símbolos */
        } else if (code[play_idx]) {
            int32_t dur = code[play_idx] == '.' ? UNIT_MS : 3 * UNIT_MS;
            tone(700, dur, 60);
            sounding = 1;
            flash = 1;
            sys_timer(1, dur, 0);
        } else {
            playing = 0;
            flash = 0;
        }
    } else if (type == EV_TIMER && a == 2) {
        if (mode == 0) new_round();
    } else if (type == EV_TIMER && a == 3) {    /* pausa na chave */
        if (mode == 1 && key_len > 0) {
            decoded = decode_key();
            if (decoded >= 0) tone(880, 90, 45);
            else buzz(120);
        }
    } else if (type == EV_GESTURE &&
               (a == GESTURE_LEFT || a == GESTURE_RIGHT)) {
        set_mode(mode ^ 1);
    } else if (type == EV_TOUCH_DOWN) {
        int32_t x = a - ox, y = b - oy;
        if (y < S * 18 / 100) {                 /* título: muda de modo */
            set_mode(mode ^ 1);
            return;
        }
        if (mode == 0) {
            int32_t cx = S / 2, cy = S * 36 / 100, r = S * 15 / 100;
            int32_t dx = x - cx, dy = y - cy;
            if (dx * dx + dy * dy <= r * r) {
                if (!playing && feedback == 0) play_letter();
                return;
            }
            for (int32_t i = 0; i < 4; i++) {
                int32_t rx, ry, w, h;
                option_rect(i, &rx, &ry, &w, &h);
                if (x >= rx && x < rx + w && y >= ry && y < ry + h)
                    answer(i);
            }
        } else {
            touching = 1;
            down_at = sys_millis();
            sys_timer_stop(3);
            if (decoded != -1) key_clear();  /* letra nova, não colar à anterior */
        }
    } else if (type == EV_TOUCH_UP) {
        if (mode == 1 && touching) {
            touching = 0;
            int32_t held = sys_millis() - down_at;
            if (held >= 1000) {
                key_clear();
                buzz(80);
            } else if (key_len < 6) {
                int32_t dash = held >= DASH_MS;
                key_buf[key_len++] = dash ? '-' : '.';
                key_buf[key_len] = '\0';
                decoded = -1;
                tone(700, dash ? 3 * UNIT_MS : UNIT_MS, 55);
                sys_timer(3, 900, 0);
            }
        }
    } else if (type == EV_BUTTON && b == BTN_DOWN) {
        set_mode(mode ^ 1);
    } else if (type == EV_DONE && a == load_op) {
        loaded = 1;
        if (b >= (int32_t)sizeof load_buf) {
            if (load_buf[0] > best_score) best_score = load_buf[0];
            if (load_buf[1] > best_streak) best_streak = load_buf[1];
        }
        save_best();  /* grava o merge se a sessão já tinha batido o recorde */
    }
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    draw(now_ms);
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    save_best();
}

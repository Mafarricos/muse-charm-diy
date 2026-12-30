/* Tamagotchi — bichinho virtual desenhado no canvas.
 * Necessidades (fome, tédio, sujidade, sono) de 0 a 100: 0 = satisfeito,
 * 100 = crítico. Sobem com o tempo, também entre sessões (relógio de
 * parede, guardado em state). Botões no ecrã: Comer, Brincar, Limpar.
 * Virar a placa de face para baixo (face-down) põe-no a dormir e o sono
 * desce; face para cima acorda. Idade em dias guardada.
 * Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"tamagotchi\",\"title\":\"Pet\","
                "\"icon\":\"game\",\"color\":\"green\","
                "\"uses\":[\"accel\",\"speaker\",\"vibration\"]}");

#define NEED_FOME 0
#define NEED_TEDIO 1
#define NEED_SUJO 2
#define NEED_SONO 3
#define N_NEEDS 4
#define SAVE_MAGIC 0x54414D41          /* "TAMA" */

typedef struct {
    int32_t magic;
    int32_t need_x10[N_NEEDS];
    int32_t age_days;
    int32_t sleeping;
    int64_t born_ms;                   /* sys_time da T("born"), 0 se sem relógio */
    int64_t last_ms;                   /* sys_time do último save */
} save_t;

static int32_t canvas, size, accel, speaker, vibration;
static float need[N_NEEDS];
static int32_t age_days, sleeping, load_op, loaded;
static int64_t born_ms;
static save_t save_buf;                /* estático: buffer do state_load */
static int32_t last_ms, anim_until, anim_kind;   /* 1 comer 2 brincar 3 limpar */
static int32_t last_warn_ms, last_save_ms;
static int32_t was_critical;

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static void tone(int32_t hz, int32_t ms)
{
    if (speaker > 0) {
        float p[3] = {(float)hz, (float)ms, 55.0f};
        dev_call(speaker, DEV_SPEAKER_TONE, p, sizeof p, "");
    }
}

static void buzz(int32_t ms)
{
    if (vibration > 0) {
        float p[1] = {(float)ms};
        dev_call(vibration, DEV_VIBRATION_BUZZ, p, sizeof p, "");
    }
}

static void persist(void)
{
    if (!loaded) return;  /* não pisar o bicho guardado com os defaults */
    save_t s;
    s.magic = SAVE_MAGIC;
    for (int32_t i = 0; i < N_NEEDS; i++)
        s.need_x10[i] = (int32_t)(clampf(need[i], 0.0f, 100.0f) * 10.0f);
    s.age_days = age_days;
    s.sleeping = sleeping;
    s.born_ms = born_ms;
    s.last_ms = sys_time();
    state_save("pet", &s, sizeof s);
    last_save_ms = sys_millis();
}

/* Taxas por hora a subir (acordado). A dormir o sono desce depressa e o
 * resto sobe a metade. São lentas de propósito: é um bicho de dias. */
static const float rate_h[N_NEEDS] = {7.0f, 9.0f, 4.0f, 6.0f};

static void advance(float hours)
{
    if (hours <= 0.0f)
        return;
    if (hours > 96.0f)
        hours = 96.0f;                 /* ausência longa: crítico, não morto */
    for (int32_t i = 0; i < N_NEEDS; i++) {
        if (sleeping && i == NEED_SONO)
            need[i] -= 45.0f * hours;  /* ~2 h de sono repõem tudo */
        else
            need[i] += rate_h[i] * hours * (sleeping ? 0.5f : 1.0f);
        need[i] = clampf(need[i], 0.0f, 100.0f);
    }
    if (sleeping && need[NEED_SONO] <= 0.0f)
        sleeping = 0;                  /* acordou sozinho, descansado */
}

static float worst_need(void)
{
    float w = 0.0f;
    for (int32_t i = 0; i < N_NEEDS; i++)
        if (need[i] > w) w = need[i];
    return w;
}

static const char *mood_text(void)
{
    if (sleeping) return T("Sleeping...");
    float w = worst_need();
    if (w >= 85.0f) return T("Needs you!");
    if (need[NEED_FOME] >= 65.0f) return T("Hungry");
    if (need[NEED_SONO] >= 65.0f) return T("Sleepy");
    if (need[NEED_SUJO] >= 65.0f) return T("All dirty");
    if (need[NEED_TEDIO] >= 65.0f) return T("Bored");
    if (w < 35.0f) return T("Happy!");
    return T("OK");
}

static void circle(int32_t cx, int32_t cy, int32_t r, int32_t color)
{
    if (r < 1) r = 1;
    cv_rect(canvas, cx - r, cy - r, 2 * r, 2 * r, RADIUS_CIRCLE, color);
}

static void append_str(char *buf, int32_t *n, const char *s)
{
    while (*s)
        buf[(*n)++] = *s++;
    buf[*n] = '\0';
}

static void draw(void)
{
    int32_t s = size;
    int32_t now = sys_millis();
    cv_fill(canvas, COL_BG);

    /* Barras de necessidades (dentro do círculo inscrito). */
    static const char *labels[N_NEEDS] = {"Hunger", "Boredom", "Dirty", "Sleep"};
    int32_t bar_x = s * 30 / 100, bar_w = s * 42 / 100;
    for (int32_t i = 0; i < N_NEEDS; i++) {
        int32_t y = s * 11 / 100 + i * s * 7 / 100;
        cv_text(canvas, s * 14 / 100, y - 2, s * 16 / 100, FONT_14,
                COL_DIM, TEXT_ALIGN_RIGHT, T(labels[i]));
        cv_rect(canvas, bar_x, y, bar_w, s / 36 + 3, 4, COL_TRACK);
        int32_t fill = (int32_t)(bar_w * clampf(need[i], 0.0f, 100.0f) / 100.0f);
        int32_t col = need[i] >= 85.0f ? COL_RED
                    : need[i] >= 60.0f ? COL_AMBER : COL_GREEN;
        if (fill > 3)
            cv_rect(canvas, bar_x, y, fill, s / 36 + 3, 4, col);
    }

    /* Bicho. Salta quando brinca; ressona quando dorme. */
    int32_t cx = s / 2, cy = s * 57 / 100, r = s * 17 / 100;
    int32_t bounce = 0;
    if (anim_kind == 2 && now < anim_until)
        bounce = -((now / 90) % 2) * s / 40;
    if (sleeping)
        bounce = ((now / 700) % 2) * 2;
    cy += bounce;

    int32_t body = sleeping ? 0x7FB069 : 0x9BC53D;
    if (worst_need() >= 85.0f && !sleeping)
        body = 0xB5A642;
    /* Orelhas, pés, corpo, barriga. */
    circle(cx - r * 3 / 4, cy - r * 4 / 5, r / 3, body);
    circle(cx + r * 3 / 4, cy - r * 4 / 5, r / 3, body);
    circle(cx - r * 3 / 4, cy - r * 4 / 5, r / 6, 0xE8A2B4);
    circle(cx + r * 3 / 4, cy - r * 4 / 5, r / 6, 0xE8A2B4);
    cv_rect(canvas, cx - r * 3 / 4, cy + r * 4 / 5, r * 3 / 5, r / 3,
            RADIUS_CIRCLE, body);
    cv_rect(canvas, cx + r / 5, cy + r * 4 / 5, r * 3 / 5, r / 3,
            RADIUS_CIRCLE, body);
    circle(cx, cy, r, body);
    circle(cx, cy + r / 3, r * 3 / 5, 0xEAF2D3);

    /* Sujidade: manchas castanhas conforme a necessidade. */
    int32_t spots = (int32_t)(need[NEED_SUJO] / 14.0f);
    for (int32_t i = 0; i < spots && i < 7; i++) {
        int32_t sx = cx - r / 2 + (i * 37) % r;
        int32_t sy = cy - r / 3 + (i * 53) % (r * 4 / 3);
        circle(sx, sy, r / 9 + 1, 0x6B4F2A);
    }

    /* Olhos: fechados a dormir, a piscar de vez em quando. */
    int32_t eye_dx = r * 2 / 5, eye_y = cy - r / 4;
    int32_t blink = (now % 3600) < 160;
    if (sleeping || blink) {
        cv_line(canvas, cx - eye_dx - r / 7, eye_y, cx - eye_dx + r / 7,
                eye_y, 3, 0x22301A);
        cv_line(canvas, cx + eye_dx - r / 7, eye_y, cx + eye_dx + r / 7,
                eye_y, 3, 0x22301A);
    } else {
        circle(cx - eye_dx, eye_y, r / 6, 0x22301A);
        circle(cx + eye_dx, eye_y, r / 6, 0x22301A);
        circle(cx - eye_dx + 2, eye_y - 2, r / 14 + 1, 0xFFFFFF);
        circle(cx + eye_dx + 2, eye_y - 2, r / 14 + 1, 0xFFFFFF);
    }
    /* Bochechas. */
    circle(cx - r * 3 / 5, cy + r / 8, r / 7, 0xE8A2B4);
    circle(cx + r * 3 / 5, cy + r / 8, r / 7, 0xE8A2B4);

    /* Boca conforme o humor / animação. */
    int32_t mouth_y = cy + r / 6;
    if (anim_kind == 1 && now < anim_until) {
        circle(cx, mouth_y + r / 10, r / 5, 0x5A3226);   /* a mastigar */
        circle(cx + r * 4 / 5, mouth_y + r / 4, r / 5, COL_RED); /* maçã */
        cv_line(canvas, cx + r * 4 / 5, mouth_y + r / 4 - r / 5,
                cx + r * 4 / 5 + 3, mouth_y - r / 12, 2, 0x2E6B4F);
    } else if (sleeping) {
        circle(cx, mouth_y + r / 8, r / 10, 0x5A3226);
        cv_text(canvas, cx + r * 3 / 4, cy - r, s / 4, FONT_20, COL_TEAL,
                TEXT_ALIGN_LEFT, "Z z");
    } else if (worst_need() >= 65.0f) {
        cv_arc(canvas, cx, mouth_y + r / 3, r / 3, 3, 205, 335, 0x22301A);
    } else if (worst_need() < 35.0f) {
        cv_arc(canvas, cx, mouth_y - r / 8, r / 3, 3, 25, 155, 0x22301A);
    } else {
        cv_line(canvas, cx - r / 5, mouth_y + r / 10, cx + r / 5,
                mouth_y + r / 10, 3, 0x22301A);
    }

    /* Bolhas ao limpar; bola ao brincar. */
    if (anim_kind == 3 && now < anim_until) {
        for (int32_t i = 0; i < 8; i++) {
            int32_t bx = cx - r + (i * 29 + (now / 12) % 17) % (2 * r);
            int32_t by = cy - r / 2 + (i * 43) % r;
            cv_border(canvas, bx, by, r / 4, r / 4, RADIUS_CIRCLE, 2,
                      0xBFE3F2);
        }
    }
    if (anim_kind == 2 && now < anim_until)
        circle(cx + r * 6 / 5, cy + r / 2 - ((now / 120) % 3) * s / 50,
               r / 4, COL_RED);

    /* Humor e idade. */
    int32_t mood_col = worst_need() >= 85.0f && !sleeping ? COL_RED : COL_TEXT;
    cv_text(canvas, s / 5, s * 40 / 100, s * 3 / 5, FONT_16, mood_col,
            TEXT_ALIGN_CENTER, mood_text());
    char buf[40], num[12];
    int32_t n = 0;
    append_str(buf, &n, T("Age: "));
    fmt_int(num, age_days);
    append_str(buf, &n, num);
    append_str(buf, &n, age_days == 1 ? T(" day") : T(" days"));
    cv_text(canvas, s / 5, s * 74 / 100, s * 3 / 5, FONT_14, COL_DIM,
            TEXT_ALIGN_CENTER, buf);

    /* Botões: Comer / Brincar / Limpar. Largura/altura contidas para
     * os cantos ficarem dentro da corda do ecrã redondo (antes
     * 3x24% a 83-94% da altura: cantos cortados pela moldura). */
    static const char *btns[3] = {"Eat", "Play", "Clean"};
    int32_t bw = s * 18 / 100, bh = s * 9 / 100;
    int32_t bx0 = s / 2 - (3 * bw + 2 * s / 50) / 2;
    int32_t by = s * 80 / 100;
    for (int32_t i = 0; i < 3; i++) {
        int32_t x = bx0 + i * (bw + s / 50);
        int32_t active = anim_kind == i + 1 && now < anim_until;
        cv_rect(canvas, x, by, bw, bh, bh / 3,
                sleeping ? COL_TRACK : active ? COL_TEAL : 0x1E2A24);
        cv_border(canvas, x, by, bw, bh, bh / 3, 2,
                  sleeping ? COL_DIM : COL_GREEN);
        cv_text(canvas, x, by + bh / 2 - s / 36, bw, FONT_14,
                sleeping ? COL_DIM : COL_TEXT, TEXT_ALIGN_CENTER, T(btns[i]));
    }
    if (sleeping)
        cv_text(canvas, s / 5, s * 90 / 100, s * 3 / 5, FONT_14, COL_DIM,
                TEXT_ALIGN_CENTER, T("Turn face up to wake"));
}

static void do_action(int32_t which)   /* 0 comer 1 brincar 2 limpar */
{
    if (!loaded) return;  /* o load ainda vai substituir o estado */
    if (sleeping) {
        tone(330, 120);
        return;
    }
    anim_kind = which + 1;
    anim_until = sys_millis() + 1600;
    if (which == 0) {
        need[NEED_FOME] = clampf(need[NEED_FOME] - 40.0f, 0.0f, 100.0f);
        need[NEED_SUJO] = clampf(need[NEED_SUJO] + 4.0f, 0.0f, 100.0f);
        tone(660, 140);
    } else if (which == 1) {
        need[NEED_TEDIO] = clampf(need[NEED_TEDIO] - 40.0f, 0.0f, 100.0f);
        need[NEED_FOME] = clampf(need[NEED_FOME] + 5.0f, 0.0f, 100.0f);
        need[NEED_SONO] = clampf(need[NEED_SONO] + 4.0f, 0.0f, 100.0f);
        tone(880, 140);
        buzz(60);
    } else {
        need[NEED_SUJO] = clampf(need[NEED_SUJO] - 50.0f, 0.0f, 100.0f);
        tone(520, 140);
    }
    persist();
    draw();
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    size = screen_min();
    canvas = make_canvas(size, size);

    need[NEED_FOME] = 30.0f;
    need[NEED_TEDIO] = 30.0f;
    need[NEED_SUJO] = 20.0f;
    need[NEED_SONO] = 25.0f;
    age_days = 0;
    sleeping = 0;
    loaded = 0;

    accel = dev_find(DEV_ACCEL);
    if (accel > 0)
        dev_open(accel, 0);            /* só eventos face-up/face-down */
    speaker = dev_find(DEV_SPEAKER);
    vibration = dev_find(DEV_VIBRATION);
    load_op = state_load("pet", &save_buf, sizeof save_buf);
    last_ms = sys_millis();
    last_save_ms = last_ms;
    sys_frame_rate(20);
    draw();
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_DONE && a == load_op) {
        loaded = 1;
        if (b >= (int32_t)sizeof save_buf && save_buf.magic == SAVE_MAGIC) {
            for (int32_t i = 0; i < N_NEEDS; i++)
                need[i] = clampf((float)save_buf.need_x10[i] / 10.0f,
                                 0.0f, 100.0f);
            age_days = save_buf.age_days < 0 ? 0 : save_buf.age_days;
            sleeping = save_buf.sleeping ? 1 : 0;
            born_ms = save_buf.born_ms;
            int64_t now = sys_time();
            if (now > 0 && save_buf.last_ms > 0 && now > save_buf.last_ms)
                advance((float)(now - save_buf.last_ms) / 3600000.0f);
            if (now > 0 && born_ms > 0 && now > born_ms)
                age_days = (int32_t)((now - born_ms) / 86400000LL);
        } else {
            born_ms = sys_time();      /* bicho novo */
            persist();
        }
        if (born_ms == 0)
            born_ms = sys_time();
        draw();
    } else if (type == EV_TOUCH_DOWN) {
        /* Toque absoluto -> coordenadas do canvas centrado. */
        int32_t ox = (sys_info(INFO_SCREEN_WIDTH) - size) / 2;
        int32_t oy = (sys_info(INFO_SCREEN_HEIGHT) - size) / 2;
        int32_t x = a - ox, y = b - oy;
        int32_t bw = size * 18 / 100, bh = size * 9 / 100;
        int32_t bx0 = size / 2 - (3 * bw + 2 * size / 50) / 2;
        int32_t by = size * 80 / 100;
        if (y >= by - 6 && y <= by + bh + 6) {
            for (int32_t i = 0; i < 3; i++) {
                int32_t bx = bx0 + i * (bw + size / 50);
                if (x >= bx - 4 && x <= bx + bw + 4)
                    do_action(i);
            }
        }
    } else if (type == EV_DEV_EVENT && a == accel && loaded) {
        if (b == DEV_ACCEL_FACE_DOWN && !sleeping) {
            sleeping = 1;
            anim_kind = 0;
            tone(392, 200);
            persist();
            draw();
        } else if (b == DEV_ACCEL_FACE_UP && sleeping) {
            sleeping = 0;
            tone(784, 160);
            buzz(50);
            persist();
            draw();
        }
    }
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    int32_t dt_ms = now_ms - last_ms;
    last_ms = now_ms;
    if (dt_ms < 0) dt_ms = 0;
    if (dt_ms > 5000) dt_ms = 5000;
    advance((float)dt_ms / 3600000.0f);

    /* Aviso quando alguma necessidade fica crítica (no máximo 1/30 s). */
    int32_t critical = worst_need() >= 85.0f && !sleeping;
    if (critical && (!was_critical || now_ms - last_warn_ms > 30000)) {
        last_warn_ms = now_ms;
        tone(988, 180);
        buzz(120);
    }
    was_critical = critical;

    if (loaded && now_ms - last_save_ms > 30000)
        persist();
    draw();
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    if (loaded)
        persist();
    if (accel > 0)
        dev_close(accel);
}

/* Bola Mágica — pensa numa pergunta, abana a placa (shake) ou toca,
 * e o triângulo revela a resposta. Lista própria em pt-PT.
 * Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"bola-magica\","
                "\"title\":\"Magic Ball\",\"icon\":\"dice\",\"color\":\"purple\","
                "\"requires\":[],\"uses\":[\"accel\",\"speaker\"]}");

#define N_ANSWERS 20
static const char *answers[N_ANSWERS] = {
    "Yes, definitely",
    "It is very likely",
    "Signs point to yes",
    "You may rely on it",
    "Yes",
    "Everything points to yes",
    "Most likely",
    "As I see it, yes",
    "Reply hazy, try again",
    "Ask again later",
    "Better not tell you now",
    "Cannot predict now",
    "Concentrate and ask again",
    "Don't count on it",
    "My reply is no",
    "Outlook not so good",
    "Very doubtful",
    "No",
    "Signs point to no",
    "No way",
};

static int32_t canvas, S, accel, speaker;
static int32_t answer = -1;            /* -1 = ainda sem resposta */
static int32_t reveal_start_ms;        /* 0 = sem animação a decorrer */
#define REVEAL_MS 900

static void beep(int32_t hz, int32_t ms)
{
    if (speaker > 0) {
        float p[3] = {(float)hz, (float)ms, 55.0f};
        dev_call(speaker, DEV_SPEAKER_TONE, p, sizeof p, "");
    }
}

static void text_center(int32_t y, int32_t font, int32_t color, const char *t)
{
    /* Largura segura do circulo a esta altura (corda a 94%). */
    int32_t dy = y - S / 2; if (dy < 0) dy = -dy;
    int32_t w = S * 72 / 100;
    int32_t chord = 0, r = S / 2;
    if (dy < r) {
        while ((chord + 1) * (chord + 1) <= 4 * (r * r - dy * dy)) chord++;
        chord = chord * 94 / 100;
        if (chord > 40 && w > chord) w = chord;
    }
    cv_text(canvas, (S - w) / 2, y, w, font, color, TEXT_ALIGN_CENTER, t);
}

static void draw(int32_t now)
{
    cv_fill(canvas, COL_BG);
    int32_t cx = S / 2, cy = S / 2;
    int32_t r = S * 40 / 100;

    /* Progresso da revelação [0,1]; em repouso, pulso lento. */
    float p = 1.0f;
    if (reveal_start_ms != 0) {
        p = (float)(now - reveal_start_ms) / (float)REVEAL_MS;
        if (p >= 1.0f) { p = 1.0f; reveal_start_ms = 0; }
        if (p < 0.0f) p = 0.0f;
    }
    float ease = p * p * (3.0f - 2.0f * p);

    /* Bola: círculo escuro com aro roxo. */
    cv_rect(canvas, cx - r, cy - r, r * 2, r * 2, RADIUS_CIRCLE, 0x1B1626);
    cv_border(canvas, cx - r, cy - r, r * 2, r * 2, RADIUS_CIRCLE,
              S * 2 / 100 + 2, 0x7A5FA6);
    /* Brilho no canto superior esquerdo. */
    cv_opa(canvas, 70);
    int32_t hr = r / 5;
    cv_rect(canvas, cx - r * 55 / 100 - hr, cy - r * 62 / 100 - hr,
            hr * 2, hr * 2, RADIUS_CIRCLE, COL_TEXT);
    cv_opa(canvas, OPA_COVER);

    if (answer < 0) {
        text_center(cy - S * 12 / 100, FONT_48, COL_TEXT, "8");
        text_center(S * 84 / 100, FONT_16, COL_DIM,
                    T("Think of a question..."));
        text_center(S * 91 / 100, FONT_14, COL_DIM, T("Shake or tap"));
        return;
    }

    /* Triângulo (janela da resposta) a crescer com a animação. */
    int32_t tw = (int32_t)((float)(S * 62 / 100) * (0.55f + 0.45f * ease));
    int32_t th = tw * 86 / 100;
    int32_t top_y = cy - th * 58 / 100;
    cv_opa(canvas, (int32_t)(255.0f * ease));
    cv_triangle(canvas, cx, top_y, cx - tw / 2, top_y + th,
                cx + tw / 2, top_y + th, 0x2E4A7A);
    cv_line(canvas, cx, top_y, cx - tw / 2, top_y + th, 3, COL_BLUE);
    cv_line(canvas, cx, top_y, cx + tw / 2, top_y + th, 3, COL_BLUE);
    cv_line(canvas, cx - tw / 2, top_y + th, cx + tw / 2, top_y + th, 3,
            COL_BLUE);

    /* Resposta na metade larga do triângulo. */
    int32_t w = S * 44 / 100;
    cv_text(canvas, cx - w / 2, cy - S * 2 / 100, w, FONT_16, COL_TEXT,
            TEXT_ALIGN_CENTER, T(answers[answer]));
    cv_opa(canvas, OPA_COVER);
    text_center(S * 91 / 100, FONT_14, COL_DIM, T("Shake or tap again"));
}

static void reveal(void)
{
    int32_t next = rand_below(N_ANSWERS);
    if (next == answer) next = (next + 1 + rand_below(N_ANSWERS - 1)) % N_ANSWERS;
    answer = next;
    reveal_start_ms = sys_millis();
    if (reveal_start_ms == 0) reveal_start_ms = 1;
    beep(660, 120);
    sys_timer(1, 140, 0);       /* segundo tom, mais agudo */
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
    accel = dev_find(DEV_ACCEL);
    if (accel > 0) dev_open(accel, 0);   /* só eventos (shake) */
    draw(sys_millis());
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_TOUCH_DOWN) {
        reveal();
    } else if (type == EV_DEV_EVENT && a == accel && b == DEV_ACCEL_SHAKE) {
        reveal();
    } else if (type == EV_TIMER && a == 1) {
        beep(990, 160);
    }
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    if (reveal_start_ms != 0)
        draw(now_ms);
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    if (accel > 0) dev_close(accel);
}

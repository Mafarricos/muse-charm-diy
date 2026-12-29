/* Respirar — respiração guiada com círculo que expande/contrai.
 * Padrões (toque alterna): 4-4-6, caixa 4-4-4-4 e 4-7-8.
 * Vibração suave em cada transição; botão pausa/retoma.
 * Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"respirar\",\"title\":\"Breathe\","
                "\"icon\":\"target\",\"color\":\"teal\","
                "\"requires\":[],\"uses\":[\"speaker\",\"vibration\"]}");

/* kind: 0 inspira (cresce), 1 segura cheio, 2 expira (encolhe), 3 segura vazio */
typedef struct { int32_t kind; int32_t secs; } phase_t;
typedef struct { const char *name; int32_t n; phase_t ph[4]; } pattern_t;
static const pattern_t patterns[3] = {
    {"4-4-6",       3, {{0, 4}, {1, 4}, {2, 6}, {3, 0}}},
    {"Box 4-4-4-4", 4, {{0, 4}, {1, 4}, {2, 4}, {3, 4}}},
    {"4-7-8",       3, {{0, 4}, {1, 7}, {2, 8}, {3, 0}}},
};
static const char *phase_name[4] = {"Breathe in", "Hold", "Breathe out", "Hold"};
static const int32_t phase_color[4] = {COL_TEAL, COL_BLUE, COL_GREEN, COL_AMBER};

static int32_t canvas, S, buzzer, speaker;
static int32_t pattern, phase_idx, cycles, paused;
static int32_t phase_start_ms, paused_elapsed_ms;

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

static void text_center(int32_t y, int32_t font, int32_t color, const char *t)
{
    int32_t w = S * 72 / 100;
    cv_text(canvas, (S - w) / 2, y, w, font, color, TEXT_ALIGN_CENTER, t);
}

static void start_phase(int32_t now, int32_t vibrate)
{
    phase_start_ms = now;
    if (vibrate) buzz(60);
}

/* Avança fases vencidas; devolve o progresso [0,1] na fase atual. */
static float advance(int32_t now)
{
    const pattern_t *pat = &patterns[pattern];
    int32_t elapsed = paused ? paused_elapsed_ms : now - phase_start_ms;
    if (elapsed < 0) elapsed = 0;
    while (!paused && elapsed >= pat->ph[phase_idx].secs * 1000) {
        elapsed -= pat->ph[phase_idx].secs * 1000;
        phase_idx++;
        if (phase_idx >= pat->n) {
            phase_idx = 0;
            cycles++;
        }
        phase_start_ms = now - elapsed;
        buzz(60);
    }
    int32_t dur = pat->ph[phase_idx].secs * 1000;
    float p = dur > 0 ? (float)elapsed / (float)dur : 1.0f;
    return p > 1.0f ? 1.0f : p;
}

static void draw(int32_t now)
{
    const pattern_t *pat = &patterns[pattern];
    float p = advance(now);
    int32_t kind = pat->ph[phase_idx].kind;
    /* Suaviza (smoothstep) para o círculo não arrancar/parar de repente. */
    float e = p * p * (3.0f - 2.0f * p);
    float level = kind == 0 ? e : kind == 1 ? 1.0f : kind == 2 ? 1.0f - e : 0.0f;

    cv_fill(canvas, COL_BG);
    int32_t cx = S / 2, cy = S / 2;
    int32_t r_max = S * 34 / 100, r_min = S * 15 / 100;
    int32_t r = r_min + (int32_t)((float)(r_max - r_min) * level);

    cv_arc(canvas, cx, cy, r_max + S * 3 / 100, 3, 0, 360, COL_TRACK);
    cv_opa(canvas, 90);
    cv_rect(canvas, cx - r, cy - r, r * 2, r * 2, RADIUS_CIRCLE,
            phase_color[kind]);
    cv_opa(canvas, OPA_COVER);
    cv_border(canvas, cx - r, cy - r, r * 2, r * 2, RADIUS_CIRCLE, 3,
              phase_color[kind]);

    text_center(S * 8 / 100, FONT_16, COL_DIM, T(pat->name));
    text_center(cy - S * 9 / 100, FONT_28, COL_TEXT,
                paused ? T("Pause") : T(phase_name[kind]));

    int32_t left = pat->ph[phase_idx].secs -
                   (int32_t)(p * (float)pat->ph[phase_idx].secs);
    if (left < 1) left = 1;
    char num[12];
    fmt_int(num, left);
    text_center(cy + S * 3 / 100, FONT_20, COL_DIM, num);

    char buf[32]; copy_str(buf, T("Cycles: "));
    fmt_int(buf + 8, cycles);
    text_center(S * 82 / 100, FONT_16, COL_DIM, buf);
    text_center(S * 89 / 100, FONT_14, COL_DIM, T("Tap: pattern"));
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
    buzzer = dev_find(DEV_VIBRATION);
    speaker = dev_find(DEV_SPEAKER);
    pattern = 0;
    phase_idx = 0;
    cycles = 0;
    paused = 0;
    sys_keep_awake(1);
    start_phase(sys_millis(), 0);
    draw(sys_millis());
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_TOUCH_DOWN) {
        pattern = (pattern + 1) % 3;
        phase_idx = 0;
        paused = 0;
        start_phase(sys_millis(), 1);
        draw(sys_millis());
    } else if (type == EV_BUTTON && b == BTN_DOWN) {
        if (paused) {
            phase_start_ms = sys_millis() - paused_elapsed_ms;
            paused = 0;
        } else {
            paused_elapsed_ms = sys_millis() - phase_start_ms;
            paused = 1;
        }
        draw(sys_millis());
    }
    (void)a;
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    draw(now_ms);
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    sys_keep_awake(0);
}

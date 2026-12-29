/* Roda das Decisões — roda da sorte com conjuntos pré-definidos.
 * Toque gira a roda (física com desaceleração, cliques ao passar fatias
 * pelo ponteiro) e ela pára numa opção destacada, com som e vibração.
 * Toque longo (ou arrastar para os lados) muda o conjunto:
 * Sim/Não/Talvez, almoço e tarefas. Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"roda-decisoes\","
                "\"title\":\"Roda das Decisões\",\"icon\":\"dice\","
                "\"color\":\"purple\",\"uses\":[\"speaker\",\"vibration\"]}");

#define N_SETS 3
#define N_SLICES 6

static const char *set_name[N_SETS] = {"Decisão", "Almoço", "Tarefas"};
static const char *options[N_SETS][N_SLICES] = {
    {"Sim", "Não", "Talvez", "Sim", "Não", "Talvez"},
    {"Sopa", "Massa", "Pizza", "Salada", "Sushi", "Frango"},
    {"Loiça", "Roupa", "Estudar", "Treinar", "Telefonar", "Descansar"},
};
static const int32_t slice_color[N_SLICES] = {
    COL_GREEN, COL_RED, COL_AMBER, COL_BLUE, COL_TEAL, 0x8A6FA8,
};
static const int32_t slice_bright[N_SLICES] = {
    0x8FD0A8, 0xE88A7E, 0xF0CD7E, 0x93B4D8, 0x82D0C6, 0xB79CD4,
};

static int32_t canvas, S;
static int32_t speaker, buzzer;
static int32_t set_idx;
static float angle;                    /* rotação da roda, graus */
static float velocity;                 /* graus por segundo, com sinal */
static int32_t spinning, has_result, winner;
static int32_t last_ms, last_tick_idx, last_tick_at;
static int32_t down_at, down_x, down_y, long_fired;

/* Seno de graus sem libm: redução ao quadrante + polinómio de Taylor. */
static float fsin_deg(float deg)
{
    while (deg > 180.0f) deg -= 360.0f;
    while (deg < -180.0f) deg += 360.0f;
    float sign = 1.0f;
    if (deg < 0.0f) { sign = -1.0f; deg = -deg; }
    if (deg > 90.0f) deg = 180.0f - deg;
    float x = deg * 0.01745329f;      /* graus para radianos */
    float x2 = x * x;
    return sign * x * (1.0f - x2 / 6.0f + x2 * x2 / 120.0f
                       - x2 * x2 * x2 / 5040.0f);
}

static float fcos_deg(float deg)
{
    return fsin_deg(deg + 90.0f);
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

/* Fatia sob o ponteiro (topo do ecrã, 270 graus na convenção do canvas). */
static int32_t slice_at_pointer(void)
{
    float rel = 270.0f - angle;
    while (rel < 0.0f) rel += 360.0f;
    while (rel >= 360.0f) rel -= 360.0f;
    int32_t idx = (int32_t)(rel / (360.0f / (float)N_SLICES));
    return idx < N_SLICES ? idx : N_SLICES - 1;
}

static void spin(void)
{
    if (spinning) return;
    spinning = 1;
    has_result = 0;
    float speed = 720.0f + (float)rand_below(560);   /* 2 a 3,6 voltas/s */
    velocity = rand_below(2) ? speed : -speed;
    last_tick_idx = slice_at_pointer();
    last_tick_at = sys_millis();
    tone(520, 60, 40);
    buzz(30);
}

static void next_set(int32_t dir)
{
    if (spinning) return;
    set_idx = (set_idx + dir + N_SETS) % N_SETS;
    has_result = 0;
    angle = 0.0f;
    tone(660, 70, 40);
    buzz(40);
}

static void finish_spin(void)
{
    spinning = 0;
    velocity = 0.0f;
    winner = slice_at_pointer();
    has_result = 1;
    tone(880, 220, 55);
    buzz(140);
    sys_timer(1, 240, 0);              /* segunda nota da fanfarra */
}

static void update(int32_t dt, int32_t now)
{
    if (!spinning) return;
    float fdt = (float)dt / 1000.0f;
    angle += velocity * fdt;
    while (angle >= 360.0f) angle -= 360.0f;
    while (angle < 0.0f) angle += 360.0f;

    /* Desaceleração: atrito proporcional + travão constante. */
    float speed = velocity < 0.0f ? -velocity : velocity;
    speed -= (speed * 0.55f + 150.0f) * fdt;
    if (speed <= 6.0f) {
        finish_spin();
        return;
    }
    velocity = velocity < 0.0f ? -speed : speed;

    int32_t idx = slice_at_pointer();
    if (idx != last_tick_idx) {
        last_tick_idx = idx;
        if (now - last_tick_at >= 45) {  /* clique ao passar uma fatia */
            last_tick_at = now;
            tone(1250, 18, 22);
        }
    }
}

static void draw(int32_t now)
{
    int32_t cx = S / 2, cy = S * 46 / 100;
    int32_t r = S * 34 / 100;
    float seg = 360.0f / (float)N_SLICES;
    cv_fill(canvas, COL_BG);

    cv_text(canvas, 0, S * 4 / 100, S, FONT_20, COL_TEXT,
            TEXT_ALIGN_CENTER, set_name[set_idx]);

    /* Fatias: leques de triângulos do centro até ao arco. */
    for (int32_t i = 0; i < N_SLICES; i++) {
        int32_t col = (has_result && i == winner) ? slice_bright[i]
                                                  : slice_color[i];
        float start = angle + (float)i * seg;
        for (int32_t step = 0; step < 10; step++) {
            float a1 = start + seg * (float)step / 10.0f;
            float a2 = start + seg * (float)(step + 1) / 10.0f;
            cv_triangle(canvas, cx, cy,
                        cx + (int32_t)(fcos_deg(a1) * (float)r),
                        cy + (int32_t)(fsin_deg(a1) * (float)r),
                        cx + (int32_t)(fcos_deg(a2) * (float)r),
                        cy + (int32_t)(fsin_deg(a2) * (float)r), col);
        }
        /* Separador entre fatias. */
        cv_line(canvas, cx, cy,
                cx + (int32_t)(fcos_deg(start) * (float)r),
                cy + (int32_t)(fsin_deg(start) * (float)r), 2, COL_BG);
    }
    cv_arc(canvas, cx, cy, r, 3, 0, 360, COL_TRACK);

    /* Destaque pulsante da fatia vencedora. */
    if (has_result) {
        int32_t start = (int32_t)(angle + (float)winner * seg);
        int32_t width = ((now / 300) % 2 == 0) ? 6 : 3;
        cv_arc(canvas, cx, cy, r - 3, width, start, start + (int32_t)seg,
               0xFFFFFF);
    }

    /* Rótulos a meio de cada fatia. */
    for (int32_t i = 0; i < N_SLICES; i++) {
        float mid = angle + ((float)i + 0.5f) * seg;
        int32_t lx = cx + (int32_t)(fcos_deg(mid) * (float)r * 0.64f);
        int32_t ly = cy + (int32_t)(fsin_deg(mid) * (float)r * 0.64f);
        int32_t col = (has_result && i == winner) ? 0x121214 : COL_TEXT;
        cv_text(canvas, lx - S / 6, ly - 9, S / 3, FONT_14, col,
                TEXT_ALIGN_CENTER, options[set_idx][i]);
    }

    /* Cubo central e ponteiro no topo. */
    int32_t hub = S / 22 + 4;
    cv_rect(canvas, cx - hub, cy - hub, hub * 2, hub * 2, RADIUS_CIRCLE,
            COL_TRACK);
    cv_border(canvas, cx - hub, cy - hub, hub * 2, hub * 2, RADIUS_CIRCLE,
              2, COL_DIM);
    int32_t pw = S / 26 + 4, ph = S / 18 + 6;
    cv_triangle(canvas, cx - pw, cy - r - ph, cx + pw, cy - r - ph,
                cx, cy - r + ph / 3, COL_AMBER);

    if (has_result)
        cv_text(canvas, 0, S * 84 / 100, S, FONT_28, COL_AMBER,
                TEXT_ALIGN_CENTER, options[set_idx][winner]);
    else
        cv_text(canvas, 0, S * 86 / 100, S, FONT_16, COL_DIM,
                TEXT_ALIGN_CENTER,
                spinning ? "A girar…" : "Toca para girar");
    cv_text(canvas, 0, S * 93 / 100, S, FONT_14, COL_DIM,
            TEXT_ALIGN_CENTER, "Toque longo: mudar conjunto");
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
    set_idx = 0;
    angle = 0.0f;
    velocity = 0.0f;
    spinning = 0;
    has_result = 0;
    down_at = 0;
    last_ms = sys_millis();
    draw(last_ms);
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_TOUCH_DOWN) {
        down_at = sys_millis();
        down_x = a;
        down_y = b;
        long_fired = 0;
    } else if (type == EV_TOUCH_MOVE) {
        if (down_at) {
            int32_t dx = a - down_x, dy = b - down_y;
            if (dx * dx + dy * dy > 24 * 24)
                down_at = 0;           /* é um arrasto, não um toque */
        }
    } else if (type == EV_TOUCH_UP) {
        if (down_at && !long_fired)
            spin();
        down_at = 0;
    } else if (type == EV_GESTURE) {
        down_at = 0;
        if (a == GESTURE_LEFT) next_set(-1);
        else if (a == GESTURE_RIGHT) next_set(1);
        else spin();
    } else if (type == EV_BUTTON && b == BTN_DOWN) {
        spin();
    } else if (type == EV_TIMER && a == 1) {
        tone(1175, 260, 55);
    }
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    int32_t dt = now_ms - last_ms;
    last_ms = now_ms;
    if (dt < 0) dt = 0;
    if (dt > 100) dt = 100;
    if (down_at && !long_fired && now_ms - down_at >= 650) {
        long_fired = 1;                /* toque longo: próximo conjunto */
        next_set(1);
    }
    update(dt, now_ms);
    draw(now_ms);
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    sys_timer_stop(1);
}

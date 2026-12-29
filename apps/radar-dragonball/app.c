/* Radar das Esferas — brincadeira estilo Dragon Ball: radar circular
 * verde com varrimento rotativo e 7 esferas escondidas em posições
 * pseudo-aleatórias fixas nesta sessão. Bip quando o varrimento passa
 * por uma esfera (mais agudo quanto mais perto do centro).
 * Toque curto: alterna o zoom (x1/x2/x4). Arrastar (ou gestos) move o
 * centro do mapa. Sem GPS nem sensores reais: é só faz-de-conta.
 * Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"radar-dragonball\","
                "\"title\":\"Radar\",\"icon\":\"target\",\"color\":\"green\","
                "\"uses\":[\"speaker\"]}");

#define BALLS 7
#define WORLD 100.0f                   /* meia-extensão do mapa (zoom x1) */

static int32_t canvas, size, speaker;
static float ball_x[BALLS], ball_y[BALLS];
static int32_t ball_seen_ms[BALLS];    /* última passagem do varrimento */
static float center_x, center_y;       /* centro do mapa em coords. mundo */
static int32_t zoom_idx;               /* 0,1,2 -> x1,x2,x4 */
static float sweep_deg;
static int32_t last_ms;
static int32_t touch_x, touch_y, touch_ms, dragging, last_tx, last_ty;

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* Seno/cosseno próprios (sem libm): redução ao quadrante + série. */
static float sin_rad(float x)
{
    float x2 = x * x;
    return x * (1.0f - x2 / 6.0f + x2 * x2 / 120.0f - x2 * x2 * x2 / 5040.0f);
}

static void sincos_deg(float deg, float *sn, float *cs)
{
    while (deg >= 360.0f) deg -= 360.0f;
    while (deg < 0.0f) deg += 360.0f;
    int32_t quad = (int32_t)(deg / 90.0f);
    float rem = (deg - (float)quad * 90.0f) * 3.14159265f / 180.0f;
    float s = sin_rad(rem);
    float c = sin_rad(1.57079633f - rem);
    switch (quad) {
    case 0:  *sn = s;  *cs = c;  break;
    case 1:  *sn = c;  *cs = -s; break;
    case 2:  *sn = -s; *cs = -c; break;
    default: *sn = -c; *cs = s;  break;
    }
}

static float zoom_factor(void)
{
    return zoom_idx == 0 ? 1.0f : zoom_idx == 1 ? 2.0f : 4.0f;
}

static void tone(int32_t hz, int32_t ms)
{
    if (speaker > 0) {
        float p[3] = {(float)hz, (float)ms, 50.0f};
        dev_call(speaker, DEV_SPEAKER_TONE, p, sizeof p, "");
    }
}

static void place_balls(void)
{
    for (int32_t i = 0; i < BALLS; i++) {
        float x = 0.0f, y = 0.0f;
        for (int32_t t = 0; t < 24; t++) {
            x = ((float)rand_below(2000) / 1000.0f - 1.0f) * WORLD * 0.92f;
            y = ((float)rand_below(2000) / 1000.0f - 1.0f) * WORLD * 0.92f;
            float d2 = x * x + y * y;
            if (d2 < 18.0f * 18.0f || d2 > WORLD * WORLD * 0.9f)
                continue;              /* nem colada ao centro nem fora */
            int32_t ok = 1;
            for (int32_t j = 0; j < i; j++) {
                float dx = x - ball_x[j], dy = y - ball_y[j];
                if (dx * dx + dy * dy < 26.0f * 26.0f)
                    ok = 0;
            }
            if (ok)
                break;
        }
        ball_x[i] = x;
        ball_y[i] = y;
        ball_seen_ms[i] = -100000;
    }
}

static void circle(int32_t cx, int32_t cy, int32_t r, int32_t color)
{
    if (r < 1) r = 1;
    cv_rect(canvas, cx - r, cy - r, 2 * r, 2 * r, RADIUS_CIRCLE, color);
}

static void draw(void)
{
    int32_t s = size;
    int32_t cx = s / 2, cy = s * 52 / 100;
    int32_t r = s * 38 / 100;
    float scale = (float)r / (WORLD / zoom_factor());   /* px por unidade */

    cv_fill(canvas, 0x06120A);
    circle(cx, cy, r, 0x0A2413);

    /* Anéis e cruz. */
    for (int32_t i = 1; i <= 3; i++)
        cv_border(canvas, cx - r * i / 3, cy - r * i / 3, 2 * r * i / 3,
                  2 * r * i / 3, RADIUS_CIRCLE, 1, 0x1E5C33);
    cv_border(canvas, cx - r, cy - r, 2 * r, 2 * r, RADIUS_CIRCLE, 3, 0x2E9E57);
    cv_line(canvas, cx - r, cy, cx + r, cy, 1, 0x1E5C33);
    cv_line(canvas, cx, cy - r, cx, cy + r, 1, 0x1E5C33);
    /* Marcas nos pontos cardeais. */
    for (int32_t i = 0; i < 12; i++) {
        float sn, cs;
        sincos_deg((float)i * 30.0f, &sn, &cs);
        int32_t inner = i % 3 == 0 ? r - s / 28 : r - s / 50;
        cv_line(canvas, cx + (int32_t)(cs * (float)inner),
                cy + (int32_t)(sn * (float)inner),
                cx + (int32_t)(cs * (float)r), cy + (int32_t)(sn * (float)r),
                2, 0x2E9E57);
    }

    /* Rasto do varrimento: linhas atrás do feixe, cada vez mais ténues. */
    static const int32_t trail_col[6] = {
        0x3DFF7A, 0x2BD964, 0x1FA84D, 0x177A38, 0x115C2A, 0x0C401D
    };
    for (int32_t i = 5; i >= 0; i--) {
        float sn, cs;
        sincos_deg(sweep_deg - (float)i * 7.0f, &sn, &cs);
        cv_line(canvas, cx, cy, cx + (int32_t)(cs * (float)r),
                cy + (int32_t)(sn * (float)r), i == 0 ? 3 : 2, trail_col[i]);
    }

    /* Esferas: brilham quando o feixe passa e vão apagando (persistência
     * de radar). Fora do alcance do zoom atual não se desenham. */
    int32_t now = sys_millis();
    int32_t visible = 0;
    for (int32_t i = 0; i < BALLS; i++) {
        float dx = (ball_x[i] - center_x) * scale;
        float dy = (ball_y[i] - center_y) * scale;
        if (dx * dx + dy * dy > (float)(r - 4) * (float)(r - 4))
            continue;
        visible++;
        int32_t age = now - ball_seen_ms[i];
        int32_t col = age < 400 ? 0xFFB020 : age < 1500 ? 0xD98A1E
                    : age < 3500 ? 0x8A5A1E : 0x4A3A20;
        int32_t bx = cx + (int32_t)dx, by = cy + (int32_t)dy;
        int32_t br = s / 36 + 3;
        if (age < 400)
            circle(bx, by, br + 4, 0x5C4A12);          /* halo do bip */
        circle(bx, by, br, col);
        char num[4];
        fmt_int(num, i + 1);           /* estrelas da esfera: 1..7 */
        cv_text(canvas, bx - br, by - s / 50, 2 * br, FONT_14, 0x3A2405,
                TEXT_ALIGN_CENTER, num);
    }

    circle(cx, cy, 3, 0x3DFF7A);

    cv_text(canvas, s / 5, s * 4 / 100, s * 3 / 5, FONT_16, 0x3DFF7A,
            TEXT_ALIGN_CENTER, T("Dragon Radar"));
    char buf[48], num[12];
    int32_t n = 0;
    const char *pre = T("Zoom x");
    while (*pre) buf[n++] = *pre++;
    fmt_int(num, (int32_t)zoom_factor());
    const char *p = num;
    while (*p) buf[n++] = *p++;
    pre = " · ";
    while (*pre) buf[n++] = *pre++;
    fmt_int(num, visible);
    p = num;
    while (*p) buf[n++] = *p++;
    pre = T("/7 in range");
    while (*pre) buf[n++] = *pre++;
    buf[n] = '\0';
    cv_text(canvas, s / 6, s * 90 / 100, s * 2 / 3, FONT_14, 0x2E9E57,
            TEXT_ALIGN_CENTER, buf);
    cv_text(canvas, s / 6, s * 95 / 100, s * 2 / 3, FONT_14, 0x1E7A44,
            TEXT_ALIGN_CENTER, T("Just for fun: no GPS"));
}

/* O feixe cruzou a esfera i entre prev_deg e sweep_deg? Compara o sinal
 * do produto vetorial (y para baixo, ângulos no sentido horário). */
static int32_t crossed(float prev_deg, float dx, float dy)
{
    float ps, pc, cs, cc;
    sincos_deg(prev_deg, &ps, &pc);
    sincos_deg(sweep_deg, &cs, &cc);
    float cross_prev = pc * dy - ps * dx;
    float cross_now = cc * dy - cs * dx;
    float dot = cc * dx + cs * dy;
    return cross_prev < 0.0f && cross_now >= 0.0f && dot > 0.0f;
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, 0x06120A);
    size = screen_min();
    canvas = ui_create(W_CANVAS, UI_ROOT);
    ui_set(canvas, P_WIDTH, size);
    ui_set(canvas, P_HEIGHT, size);
    ui_set(canvas, P_CLICKABLE, 0);
    ui_align(canvas, ALIGN_CENTER, 0, 0);
    center_x = 0.0f;
    center_y = 0.0f;
    zoom_idx = 0;
    sweep_deg = 270.0f;
    place_balls();
    speaker = dev_find(DEV_SPEAKER);
    last_ms = sys_millis();
    draw();
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    int32_t ox = (sys_info(INFO_SCREEN_WIDTH) - size) / 2;
    int32_t oy = (sys_info(INFO_SCREEN_HEIGHT) - size) / 2;
    if (type == EV_TOUCH_DOWN) {
        touch_x = last_tx = a - ox;
        touch_y = last_ty = b - oy;
        touch_ms = sys_millis();
        dragging = 0;
    } else if (type == EV_TOUCH_MOVE) {
        int32_t x = a - ox, y = b - oy;
        int32_t dx = x - touch_x, dy = y - touch_y;
        if (dx * dx + dy * dy > 144)
            dragging = 1;
        if (dragging) {
            /* Arrastar o mapa: o centro anda ao contrário do dedo. */
            float scale = (float)(size * 38 / 100) / (WORLD / zoom_factor());
            center_x = clampf(center_x - (float)(x - last_tx) / scale,
                              -WORLD, WORLD);
            center_y = clampf(center_y - (float)(y - last_ty) / scale,
                              -WORLD, WORLD);
        }
        last_tx = x;
        last_ty = y;
    } else if (type == EV_TOUCH_UP) {
        if (!dragging && sys_millis() - touch_ms < 500) {
            zoom_idx = (zoom_idx + 1) % 3;
            tone(700 + zoom_idx * 200, 70);
        }
        dragging = 0;
    } else if (type == EV_GESTURE) {
        float step = 30.0f / zoom_factor();
        if (a == GESTURE_LEFT) center_x = clampf(center_x - step, -WORLD, WORLD);
        if (a == GESTURE_RIGHT) center_x = clampf(center_x + step, -WORLD, WORLD);
        if (a == GESTURE_UP) center_y = clampf(center_y - step, -WORLD, WORLD);
        if (a == GESTURE_DOWN) center_y = clampf(center_y + step, -WORLD, WORLD);
    }
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    int32_t dt_ms = now_ms - last_ms;
    last_ms = now_ms;
    if (dt_ms < 0) dt_ms = 0;
    if (dt_ms > 100) dt_ms = 100;
    float prev = sweep_deg;
    sweep_deg += (float)dt_ms * 0.075f;        /* volta completa ~4,8 s */
    if (sweep_deg >= 360.0f)
        sweep_deg -= 360.0f;

    float r = (float)(size * 38 / 100);
    float scale = r / (WORLD / zoom_factor());
    for (int32_t i = 0; i < BALLS; i++) {
        float dx = (ball_x[i] - center_x) * scale;
        float dy = (ball_y[i] - center_y) * scale;
        float d2 = dx * dx + dy * dy;
        if (d2 > r * r || d2 < 16.0f)
            continue;
        if (crossed(prev, dx, dy)) {
            ball_seen_ms[i] = now_ms;
            /* Perto do centro: bip mais agudo. */
            float frac = d2 / (r * r);
            tone(1400 - (int32_t)(frac * 700.0f), 90);
        }
    }
    draw();
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
}

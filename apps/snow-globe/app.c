/* Globo de neve — ~120 flocos com física simples dentro de um globo.
 * A gravidade segue a inclinação da placa (acelerómetro): os flocos caem
 * para o lado baixo e assentam em monte contra o vidro desse lado.
 * Abanar a placa (shake) ou tocar no ecrã agita a neve. Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"snow-globe\",\"title\":\"Snow Globe\","
                "\"icon\":\"game\",\"color\":\"blue\",\"requires\":[\"accel\"]}");

#define FLAKES 120
static int32_t canvas, accel, size;
static float fx[FLAKES], fy[FLAKES], vx[FLAKES], vy[FLAKES], fr[FLAKES];
static float grav_x, grav_y;           /* gravidade no ecrã, em g (y para baixo) */
static int32_t last_ms;
static int32_t seeded;

static float frand(void)               /* [0,1) */
{
    return (float)(rand_below(10000)) / 10000.0f;
}

static void globe_geom(float *cx, float *cy, float *r)
{
    *cx = (float)size * 0.5f;
    *cy = (float)size * 0.46f;
    *r = (float)size * 0.36f;
}

static void seed_flakes(void)
{
    float cx, cy, r;
    globe_geom(&cx, &cy, &r);
    for (int32_t i = 0; i < FLAKES; i++) {
        /* Ponto aleatório dentro do círculo (rejeição simples). */
        float x = 0.0f, y = 0.0f;
        for (int32_t t = 0; t < 8; t++) {
            x = (frand() * 2.0f - 1.0f) * r * 0.92f;
            y = (frand() * 2.0f - 1.0f) * r * 0.92f;
            if (x * x + y * y < r * r * 0.85f)
                break;
        }
        fx[i] = cx + x;
        fy[i] = cy + y;
        vx[i] = (frand() - 0.5f) * 30.0f;
        vy[i] = (frand() - 0.5f) * 30.0f;
        fr[i] = 1.6f + frand() * 2.2f;
    }
    seeded = 1;
}

static void agitar(float forca)
{
    for (int32_t i = 0; i < FLAKES; i++) {
        /* Impulso contra a gravidade mais dispersão aleatória. */
        vx[i] += -grav_x * forca * (0.5f + frand())
               + (frand() - 0.5f) * forca * 1.4f;
        vy[i] += -grav_y * forca * (0.5f + frand())
               + (frand() - 0.5f) * forca * 1.4f;
    }
}

static void step(float dt)
{
    float cx, cy, r;
    globe_geom(&cx, &cy, &r);
    float gx = grav_x, gy = grav_y;
    if (gx * gx + gy * gy < 0.04f)    /* placa deitada: cai devagar */
        gy += 0.18f;
    float acc = (float)size * 0.85f;   /* px/s^2 por g */
    for (int32_t i = 0; i < FLAKES; i++) {
        /* Flutuação: arrasto forte, velocidade terminal baixa, deriva. */
        vx[i] += gx * acc * dt;
        vy[i] += gy * acc * dt;
        float drag = 1.0f - 2.6f * dt;
        if (drag < 0.0f) drag = 0.0f;
        vx[i] = vx[i] * drag + (frand() - 0.5f) * 14.0f * dt * 10.0f * 0.1f;
        vy[i] = vy[i] * drag;
        fx[i] += vx[i] * dt;
        fy[i] += vy[i] * dt;
        /* Colisão com o vidro: projeta para dentro e mata a componente
         * radial da velocidade, com atrito tangencial — é assim que os
         * flocos assentam em monte no lado para onde a gravidade aponta. */
        float dx = fx[i] - cx, dy = fy[i] - cy;
        float lim = r - fr[i] - 2.0f;
        float d2 = dx * dx + dy * dy;
        if (d2 > lim * lim) {
            float d = d2;
            /* Raiz por Newton (sem libm): 4 iterações bastam aqui. */
            float g = lim;
            for (int32_t k = 0; k < 4; k++)
                g = 0.5f * (g + d / g);
            d = g;
            float nx = dx / d, ny = dy / d;
            fx[i] = cx + nx * lim;
            fy[i] = cy + ny * lim;
            float vr = vx[i] * nx + vy[i] * ny;
            if (vr > 0.0f) {
                vx[i] -= vr * nx;
                vy[i] -= vr * ny;
            }
            vx[i] *= 0.82f;            /* atrito contra o vidro/Monte */
            vy[i] *= 0.82f;
        }
    }
}

static void circle(int32_t cx, int32_t cy, int32_t r, int32_t color)
{
    if (r < 1) r = 1;
    cv_rect(canvas, cx - r, cy - r, 2 * r, 2 * r, RADIUS_CIRCLE, color);
}

static void draw(void)
{
    float fcx, fcy, frad;
    globe_geom(&fcx, &fcy, &frad);
    int32_t cx = (int32_t)fcx, cy = (int32_t)fcy, r = (int32_t)frad;
    int32_t s = size;

    cv_fill(canvas, 0x10131C);
    /* Céu do globo e halo. */
    circle(cx, cy, r + 3, 0x2A3A55);
    circle(cx, cy, r, 0x1B2A44);
    circle(cx - r / 3, cy - r / 2, r / 3, 0x22365A);

    /* Estrelas fixas (posições pseudo-aleatórias determinísticas). */
    for (int32_t i = 0; i < 26; i++) {
        int32_t sx = cx - r + (int32_t)((i * 67 + 31) % (2 * r - 8)) + 4;
        int32_t sy = cy - r + (int32_t)((i * 41 + 17) % (r)) + 4;
        int32_t dx = sx - cx, dy = sy - cy;
        if (dx * dx + dy * dy < (r - 6) * (r - 6))
            circle(sx, sy, 1, 0xB9C8E2);
    }
    /* Lua. */
    circle(cx + r / 2, cy - r * 3 / 5, r / 9, 0xE8E2C8);
    circle(cx + r / 2 + r / 16, cy - r * 3 / 5 - r / 24, r / 11, 0x1B2A44);

    /* Chão de neve: faixa arredondada dentro da corda do globo. */
    int32_t ground_y = cy + r * 3 / 5;
    cv_rect(canvas, cx - r * 4 / 5, ground_y, r * 8 / 5, r * 2 / 5,
            r / 5, 0xE9EEF4);
    cv_rect(canvas, cx - r * 3 / 5, ground_y - r / 12, r * 6 / 5, r / 4,
            r / 6, 0xF4F7FA);

    /* Casa com janela acesa. */
    int32_t hx = cx + r / 5, hy = ground_y - r / 12;
    int32_t hw = r * 2 / 5, hh = r / 3;
    cv_rect(canvas, hx, hy - hh, hw, hh, 2, 0x7A4A3A);
    cv_triangle(canvas, hx - 4, hy - hh, hx + hw + 4, hy - hh,
                hx + hw / 2, hy - hh - r / 4, 0x4A3226);
    cv_rect(canvas, hx + hw / 5, hy - hh * 2 / 3, hw / 4, hh / 3, 1, 0xF2C14E);
    cv_rect(canvas, hx + hw * 3 / 5, hy - hh / 2, hw / 4, hh / 2, 1, 0x3A2A20);

    /* Pinheiros. */
    static const int8_t tree_x[3] = {-3, -2, 3};   /* em quartos de r */
    for (int32_t i = 0; i < 3; i++) {
        int32_t tx = cx + tree_x[i] * r / 4;
        int32_t th = r * (i == 1 ? 3 : 2) / 5;
        int32_t tw = r / 3;
        cv_rect(canvas, tx - 2, ground_y - r / 16, 4, r / 10, 1, 0x4A3226);
        for (int32_t k = 0; k < 3; k++) {
            int32_t w = tw - k * tw / 4;
            int32_t base = ground_y - r / 16 - k * th / 3;
            cv_triangle(canvas, tx - w / 2, base, tx + w / 2, base,
                        tx, base - th / 2, k == 2 ? 0x2E6B4F : 0x265C43);
        }
        circle(tx, ground_y - r / 16 - th + 2, 2, 0xE9EEF4);
    }

    /* Flocos. */
    for (int32_t i = 0; i < FLAKES; i++)
        circle((int32_t)fx[i], (int32_t)fy[i], (int32_t)(fr[i] + 0.5f),
               0xFFFFFF);

    /* Vidro: contorno e reflexo. */
    cv_border(canvas, cx - r, cy - r, 2 * r, 2 * r, RADIUS_CIRCLE, 2, 0x9FB6D8);
    cv_arc(canvas, cx, cy, r - 5, 3, 195, 245, 0xD7E4F5);

    /* Base do globo. */
    int32_t base_y = cy + r - s / 40;
    cv_triangle(canvas, cx - r / 2, base_y, cx + r / 2, base_y,
                cx + r * 3 / 5, base_y + s / 11, 0x5A3A2A);
    cv_triangle(canvas, cx - r / 2, base_y, cx - r * 3 / 5, base_y + s / 11,
                cx + r * 3 / 5, base_y + s / 11, 0x5A3A2A);
    cv_rect(canvas, cx - r * 3 / 5, base_y + s / 11, r * 6 / 5, s / 28,
            3, 0x3E281C);
    cv_text(canvas, cx - r / 2, base_y + s / 40, r, FONT_14, 0xE8DCC8,
            TEXT_ALIGN_CENTER, T("Snow"));

    cv_text(canvas, s / 5, s * 92 / 100, s * 3 / 5, FONT_14, COL_DIM,
            TEXT_ALIGN_CENTER, T("Shake or tap"));
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, 0x10131C);
    size = screen_min();
    canvas = ui_create(W_CANVAS, UI_ROOT);
    ui_set(canvas, P_WIDTH, size);
    ui_set(canvas, P_HEIGHT, size);
    ui_set(canvas, P_CLICKABLE, 0);
    ui_align(canvas, ALIGN_CENTER, 0, 0);
    grav_x = 0.0f;
    grav_y = 1.0f;
    seed_flakes();
    agitar(90.0f);                     /* começa com a neve no ar */
    accel = dev_find(DEV_ACCEL);
    if (accel > 0)
        dev_open(accel, 20);
    last_ms = sys_millis();
    draw();
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_DEV_DATA && a == accel) {
        gadget_reading_t batch[8];
        int32_t n = dev_take(accel, batch, sizeof batch);
        if (n > 0 && batch[n - 1].count > DEV_ACCEL_Y) {
            /* Sensor: x direita, y cima. Gravidade no ecrã (y baixo):
             * gx = -ax, gy = +ay (verificado nos extremos: direito e
             * de pernas para o ar). Suaviza para não tremer. */
            float gx = -batch[n - 1].v[DEV_ACCEL_X];
            float gy = batch[n - 1].v[DEV_ACCEL_Y];
            grav_x += (gx - grav_x) * 0.35f;
            grav_y += (gy - grav_y) * 0.35f;
        }
    } else if (type == EV_DEV_EVENT && a == accel && b == DEV_ACCEL_SHAKE) {
        agitar(150.0f);
    } else if (type == EV_TOUCH_DOWN) {
        agitar(120.0f);
    }
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    int32_t dt_ms = now_ms - last_ms;
    last_ms = now_ms;
    if (dt_ms <= 0)
        dt_ms = 16;
    if (dt_ms > 50)
        dt_ms = 50;
    if (!seeded)
        seed_flakes();
    float dt = (float)dt_ms / 1000.0f;
    step(dt * 0.5f);
    step(dt * 0.5f);
    draw();
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    if (accel > 0)
        dev_close(accel);
}

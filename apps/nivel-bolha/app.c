/* Nível de bolha — usa o acelerómetro (device "accel") e, se existir,
 * a orientação (roll/pitch) para mostrar os graus.
 * Toque: calibra o zero na posição atual (fica guardado).
 * A bolha centra-se quando a placa está nivelada; o anel fica verde
 * dentro de ~1 grau. Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"nivel-bolha\",\"title\":\"Level\","
                "\"icon\":\"target\",\"color\":\"teal\","
                "\"requires\":[\"accel\"],\"uses\":[\"orientation\"]}");

static int32_t ring, bubble, deg_label, hint_label;
static int32_t accel, orientation;
static int32_t ring_size, bubble_size;
static float zero_x, zero_y;           /* calibração (persistente) */
static float last_x, last_y;
static int32_t load_op, loaded, calibrated;
static float zero_buf[2];

static int32_t clampi(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static void draw_bubble(void)
{
    float dx = last_x - zero_x, dy = last_y - zero_y;
    /* ~0,017 g por grau; escala para a bolha chegar à borda aos ~12 graus. */
    int32_t travel = ring_size / 2 - bubble_size / 2 - 10;
    int32_t px = clampi((int32_t)(dx * (float)travel / 0.21f), -travel, travel);
    int32_t py = clampi((int32_t)(-dy * (float)travel / 0.21f), -travel, travel);
    ui_align(bubble, ALIGN_CENTER, px, py - 10);  /* mesmo centro do anel/mira */
    float tilt = dx * dx + dy * dy;
    int32_t level = tilt < 0.0003f;    /* < ~1 grau */
    ui_style(ring, PART_INDICATOR, P_ARC_COLOR, level ? COL_GREEN : COL_TEAL);
    ui_set(bubble, P_BG_COLOR, level ? COL_GREEN : COL_AMBER);
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    ring_size = screen_min() * 3 / 4;
    bubble_size = ring_size / 5;

    ring = ui_create(W_ARC, UI_ROOT);
    ui_set(ring, P_WIDTH, ring_size);
    ui_set(ring, P_HEIGHT, ring_size);
    ui_set(ring, P_CLICKABLE, 0);
    ui_set(ring, P_MIN_VALUE, 0);
    ui_set(ring, P_MAX_VALUE, 100);
    ui_set(ring, P_VALUE, 100);
    ui_set(ring, P_ARC_COLOR, COL_TRACK);
    ui_style(ring, PART_INDICATOR, P_ARC_WIDTH, 8);
    ui_style(ring, PART_KNOB, P_BG_OPA, OPA_TRANSP);
    ui_align(ring, ALIGN_CENTER, 0, -10);

    /* Mira central */
    int32_t cross = ui_create(W_OBJ, UI_ROOT);
    ui_set(cross, P_WIDTH, bubble_size + 16);
    ui_set(cross, P_HEIGHT, bubble_size + 16);
    ui_set(cross, P_RADIUS, RADIUS_CIRCLE);
    ui_set(cross, P_BG_OPA, OPA_TRANSP);
    ui_set(cross, P_BORDER_COLOR, COL_DIM);
    ui_set(cross, P_BORDER_WIDTH, 2);
    ui_set(cross, P_CLICKABLE, 0);
    ui_align(cross, ALIGN_CENTER, 0, -10);

    bubble = ui_create(W_OBJ, UI_ROOT);
    ui_set(bubble, P_WIDTH, bubble_size);
    ui_set(bubble, P_HEIGHT, bubble_size);
    ui_set(bubble, P_RADIUS, RADIUS_CIRCLE);
    ui_set(bubble, P_BG_COLOR, COL_AMBER);
    ui_set(bubble, P_CLICKABLE, 0);
    ui_align(bubble, ALIGN_CENTER, 0, -10);

    deg_label = make_label(UI_ROOT, "", FONT_20, COL_TEXT, ring_size / 2 + 18);
    hint_label = make_label(UI_ROOT, T("Tap to calibrate"), FONT_14, COL_DIM,
                            ring_size / 2 + 48);

    accel = dev_find(DEV_ACCEL);
    if (accel > 0)
        dev_open(accel, 20);
    else
        ui_set_text(hint_label, P_TEXT, T("No accelerometer on this board"));
    orientation = dev_find(DEV_ORIENTATION);
    if (orientation > 0)
        dev_open(orientation, 10);

    /* O buffer tem de ficar reservado até EV_DONE: é estático. */
    load_op = state_load("zero", zero_buf, sizeof zero_buf);
    if (load_op < 0) loaded = 1;
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_DEV_DATA && a == accel) {
        gadget_reading_t batch[8];
        int32_t n = dev_take(accel, batch, sizeof batch);
        if (n > 0) {
            last_x = batch[n - 1].v[DEV_ACCEL_X];
            last_y = batch[n - 1].v[DEV_ACCEL_Y];
            draw_bubble();
        }
    } else if (type == EV_DEV_DATA && a == orientation) {
        gadget_reading_t batch[4];
        int32_t n = dev_take(orientation, batch, sizeof batch);
        if (n > 0 && batch[n - 1].count > DEV_ORIENTATION_PITCH) {
            char buf[32], num[12];
            fmt_int(num, (int32_t)batch[n - 1].v[DEV_ORIENTATION_ROLL]);
            int32_t i = 0;
            const char *pre = "Roll ";
            while (*pre) buf[i++] = *pre++;
            const char *p = num;
            while (*p) buf[i++] = *p++;
            buf[i++] = ' ';
            pre = "Pitch ";
            while (*pre) buf[i++] = *pre++;
            fmt_int(num, (int32_t)batch[n - 1].v[DEV_ORIENTATION_PITCH]);
            p = num;
            while (*p) buf[i++] = *p++;
            buf[i] = '\0';
            ui_set_text(deg_label, P_TEXT, buf);
        }
    } else if (type == EV_TOUCH_DOWN) {
        zero_x = last_x;
        zero_y = last_y;
        calibrated = 1;
        if (loaded) {  /* zero_buf é o buffer do load até ao EV_DONE */
            zero_buf[0] = zero_x;
            zero_buf[1] = zero_y;
            state_save("zero", zero_buf, sizeof zero_buf);
        }
        ui_set_text(hint_label, P_TEXT, T("Calibrated. Tap to recalibrate"));
        draw_bubble();
    } else if (type == EV_DONE && a == load_op) {
        loaded = 1;
        if (calibrated) {
            /* Calibrou antes do load: a escolha do utilizador ganha. */
            zero_buf[0] = zero_x;
            zero_buf[1] = zero_y;
            state_save("zero", zero_buf, sizeof zero_buf);
        } else if (b >= (int32_t)sizeof zero_buf) {
            zero_x = zero_buf[0];
            zero_y = zero_buf[1];
        }
        draw_bubble();
    }
    (void)b;
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    if (accel > 0) dev_close(accel);
    if (orientation > 0) dev_close(orientation);
}

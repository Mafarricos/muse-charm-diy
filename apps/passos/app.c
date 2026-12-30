/* Passos — contador do device "steps" (passos desde dev_open) somado ao
 * total guardado do dia. Meta diária ajustável: toque nos lados (-/+ 500)
 * ou arrastar na horizontal. Celebra (vibração + anel verde) ao atingir.
 * O total e a meta ficam guardados com o dia. A API só dá sys_time em
 * UTC (sem fuso/offset em sys_info), por isso o dia é o dia UTC: perto
 * da meia-noite local a viragem pode cair 1-2 h ao lado. Sem relógio,
 * guarda sem data e retoma tal e qual. Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"passos\",\"title\":\"Steps\","
                "\"icon\":\"bolt\",\"color\":\"green\","
                "\"requires\":[\"steps\"],\"uses\":[\"speaker\",\"vibration\"]}");

typedef struct {
    int32_t day;        /* dias desde 1970 (UTC), 0 = sem relógio */
    int32_t total;      /* total do dia até ao último save */
    int32_t goal;
    int32_t celebrated; /* já celebrou a meta neste dia */
} saved_t;

static int32_t canvas, S, ox, buzzer, speaker, steps_dev;
static saved_t saved;          /* buffer de load/save: fica reservado */
static int32_t load_op, loaded, goal_touched;
static int32_t base;           /* total herdado de execuções anteriores hoje */
static int32_t session;        /* passos desde dev_open nesta execução */
static int32_t goal = 8000;
static int32_t celebrated, dirty;
static int32_t down_x, down_goal, dragging;

static int32_t today(void)
{
    int64_t t = sys_time();
    return t > 0 ? (int32_t)(t / 86400000) : 0;
}

static int32_t total_today(void)
{
    int32_t t = base + session;
    return t < 0 ? 0 : t;
}

static void save(void)
{
    if (!loaded) { dirty = 1; return; }  /* não pisar o buffer do load */
    saved.day = today();
    saved.total = total_today();
    saved.goal = goal;
    saved.celebrated = celebrated;
    state_save("day", &saved, sizeof saved);  /* chave fixa, nunca traduzida */
    dirty = 0;
}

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
    int32_t w = S * 76 / 100;
    cv_text(canvas, (S - w) / 2, y, w, font, color, TEXT_ALIGN_CENTER, t);
}

/* "prefixo<num>sufixo" para buf (>= 40 bytes). */
static void fmt_label(char *buf, const char *pre, int32_t v, const char *suf)
{
    int32_t n = 0;
    while (*pre) buf[n++] = *pre++;
    char num[12];
    fmt_int(num, v);
    const char *p = num;
    while (*p) buf[n++] = *p++;
    while (*suf) buf[n++] = *suf++;
    buf[n] = '\0';
}

static void draw(void)
{
    int32_t total = total_today();
    int32_t pct = goal > 0 ? total * 100 / goal : 100;
    if (pct > 100) pct = 100;
    int32_t done = total >= goal;

    cv_fill(canvas, COL_BG);
    int32_t cx = S / 2, cy = S / 2, r = S * 40 / 100;
    cv_arc(canvas, cx, cy, r, S * 4 / 100, 0, 360, COL_TRACK);
    if (pct > 0)
        cv_arc(canvas, cx, cy, r, S * 4 / 100, 270, 270 + pct * 360 / 100,
               done ? COL_GREEN : COL_TEAL);

    if (done) {
        /* Confete simples à volta do anel. */
        static const int8_t dot[8][2] = {
            {-30, -22}, {30, -22}, {-36, 6}, {36, 6},
            {-24, 30}, {24, 30}, {0, -38}, {0, 38},
        };
        static const int32_t dot_col[4] = {COL_GREEN, COL_AMBER, COL_TEAL,
                                           COL_BLUE};
        for (int32_t i = 0; i < 8; i++) {
            int32_t dx = cx + dot[i][0] * S / 100;
            int32_t dy = cy + dot[i][1] * S / 100;
            int32_t dr = S * 2 / 100 + 2;
            cv_rect(canvas, dx - dr, dy - dr, dr * 2, dr * 2, RADIUS_CIRCLE,
                    dot_col[i % 4]);
        }
    }

    char buf[40];
    fmt_int(buf, total);
    text_center(cy - S * 16 / 100, FONT_48, COL_TEXT, buf);
    text_center(cy + S * 2 / 100, FONT_16, COL_DIM,
                done ? T("Goal reached!") : T("steps today"));
    fmt_label(buf, T("Goal "), goal, "");
    text_center(cy + S * 11 / 100, FONT_20, done ? COL_GREEN : COL_TEXT, buf);
    fmt_label(buf, "", pct, "%");
    text_center(cy + S * 20 / 100, FONT_16, COL_DIM, buf);

    /* Zonas - / + nos lados. */
    cv_text(canvas, S * 6 / 100, cy - S * 4 / 100, S * 14 / 100, FONT_28,
            COL_DIM, TEXT_ALIGN_CENTER, "-");
    cv_text(canvas, S * 80 / 100, cy - S * 4 / 100, S * 14 / 100, FONT_28,
            COL_DIM, TEXT_ALIGN_CENTER, "+");
    text_center(S * 88 / 100, FONT_14, COL_DIM, T("Tap -/+ or drag"));
    if (steps_dev <= 0)
        text_center(S * 8 / 100, FONT_14, COL_RED, T("No step counter"));
}

static void set_goal(int32_t g)
{
    if (g < 1000) g = 1000;
    if (g > 30000) g = 30000;
    if (g == goal) return;
    goal = g;
    goal_touched = 1;
    if (total_today() < goal) celebrated = 0;
    dirty = 1;
    draw();
}

static void check_goal(void)
{
    if (!celebrated && total_today() >= goal) {
        celebrated = 1;
        buzz(300);
        sys_timer(1, 350, 0);   /* segundo pulso da celebração */
        save();
    }
}

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, COL_BG);
    S = screen_min();
    ox = (sys_info(INFO_SCREEN_WIDTH) - S) / 2;
    canvas = make_canvas(S, S);
    buzzer = dev_find(DEV_VIBRATION);
    speaker = dev_find(DEV_SPEAKER);
    steps_dev = dev_find(DEV_STEPS);
    if (steps_dev > 0) dev_open(steps_dev, 1);
    load_op = state_load("day", &saved, sizeof saved);
    if (load_op < 0) loaded = 1;
    sys_timer(2, 5000, 1);      /* save periódico se houver novidades */
    draw();
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_DEV_DATA && a == steps_dev) {
        gadget_reading_t batch[4];
        int32_t n = dev_take(steps_dev, batch, sizeof batch);
        if (n > 0 && batch[n - 1].count > DEV_STEPS_COUNT) {
            int32_t v = (int32_t)batch[n - 1].v[DEV_STEPS_COUNT];
            if (v != session) {
                session = v;
                dirty = 1;
                check_goal();
                draw();
            }
        }
    } else if (type == EV_TOUCH_DOWN) {
        down_x = a - ox;
        down_goal = goal;
        dragging = 0;
    } else if (type == EV_TOUCH_MOVE) {
        int32_t dx = (a - ox) - down_x;
        if (dx > S / 20 || dx < -S / 20) dragging = 1;
        if (dragging)
            set_goal(down_goal + (dx / (S / 10)) * 500);
    } else if (type == EV_TOUCH_UP) {
        if (!dragging) {
            int32_t x = a - ox;
            if (x < S / 3) set_goal(goal - 500);
            else if (x > S * 2 / 3) set_goal(goal + 500);
        } else if (dirty) {
            save();
        }
        dragging = 0;
    } else if (type == EV_TIMER && a == 1) {
        buzz(300);
    } else if (type == EV_TIMER && a == 2) {
        /* Viragem do dia com a app aberta: recomeça a contagem. */
        int32_t d = today();
        if (loaded && d != 0 && saved.day != 0 && d != saved.day) {
            base = -session;
            celebrated = 0;
            saved.day = d;
            dirty = 1;
            draw();
        }
        if (dirty) save();
    } else if (type == EV_DONE && a == load_op) {
        loaded = 1;
        if (b >= (int32_t)sizeof saved) {
            int32_t d = today();
            if (d == 0 || saved.day == 0 || saved.day == d) {
                base = saved.total;
                celebrated = celebrated || saved.celebrated;
            } else {
                base = 0;       /* dia novo: total recomeça */
                celebrated = 0;
            }
            if (!goal_touched && saved.goal >= 1000 && saved.goal <= 30000)
                goal = saved.goal;
        }
        draw();
    }
    (void)b;
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    if (loaded) save();
    if (steps_dev > 0) dev_close(steps_dev);
}

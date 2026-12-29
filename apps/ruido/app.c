/* Ruído branco/rosa/castanho para dormir ou concentrar.
 * Gerado em buffers de 1 s (int16 mono 16 kHz) encadeados sem falhas via
 * EV_SOUND, com o estado do filtro a continuar entre buffers.
 * Toque muda o tipo, arrastar na vertical muda o volume, toque longo
 * pausa/retoma, toque na faixa de baixo muda o temporizador de desligar
 * (off/15/30/60 min). Tipo, volume e temporizador guardados.
 * Implementação própria. */
#include "../common.h"

GADGET_MANIFEST("{\"api\":\"1.5\",\"name\":\"ruido\",\"title\":\"Ruído\","
                "\"icon\":\"music\",\"color\":\"blue\","
                "\"uses\":[\"speaker\"]}");

#define SAMPLES 16000               /* 1 s a 16 kHz */
#define BARS 28
enum { NOISE_WHITE, NOISE_PINK, NOISE_BROWN };
static const char *type_name[3] = {"Branco", "Rosa", "Castanho"};
static const int32_t type_color[3] = {COL_TEXT, 0xD48AA6, 0xB08A5E};
static const int32_t timer_min[4] = {0, 15, 30, 60};

static int32_t canvas, S;
static int32_t noise_type, volume, timer_idx;   /* volume 0..100 */
static int32_t saved[3], load_op, loaded;
static int32_t want_play, inflight, cut_expected, speaker_busy;
static int32_t deadline_ms;                     /* 0 = sem temporizador */
static int16_t buffer[SAMPLES];
static int32_t peaks[BARS];                     /* 0..100, p/ visualização */
static uint32_t rng_state;
static float pink_b0, pink_b1, pink_b2, brown_last;
static float last_gain;
static int32_t fade_left;                       /* amostras de fade-in */
static int32_t touch_down, down_at, down_x, down_y, last_y, moved;
static int32_t long_fired, volume_changed;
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

static void save_settings(void)
{
    if (!loaded)
        return;
    saved[0] = noise_type;
    saved[1] = volume;
    saved[2] = timer_idx;
    state_save("settings", saved, sizeof saved);
}

/* ---- Geração de ruído ---- */

static float white_sample(void)     /* uniforme em [-1, 1) */
{
    uint32_t x = rng_state;         /* xorshift32 */
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return (float)(x >> 8) / 8388608.0f - 1.0f;
}

static float noise_sample(void)
{
    float w = white_sample();
    if (noise_type == NOISE_WHITE)
        return w * 0.62f;
    if (noise_type == NOISE_PINK) {
        /* Filtro de Paul Kellet (aprox. -3 dB/oitava). */
        pink_b0 = 0.99765f * pink_b0 + w * 0.0990460f;
        pink_b1 = 0.96300f * pink_b1 + w * 0.2965164f;
        pink_b2 = 0.57000f * pink_b2 + w * 1.0526913f;
        return (pink_b0 + pink_b1 + pink_b2 + w * 0.1848f) * 0.19f;
    }
    /* Castanho: integrador com fuga (-6 dB/oitava). */
    brown_last = (brown_last + 0.02f * w) / 1.02f;
    return brown_last * 5.2f;
}

/* Limitador suave: acima de 0,8 comprime em vez de cortar a direito. */
static float soft_limit(float x)
{
    float a = x < 0.0f ? -x : x;
    if (a <= 0.8f)
        return x;
    float t = a - 0.8f;
    float y = 0.8f + 0.2f * t / (t + 0.2f);
    return x < 0.0f ? -y : y;
}

static float volume_gain(void)      /* curva quadrática, mais natural */
{
    float v = (float)volume / 100.0f;
    return v * v;
}

/* Enche o buffer; o ganho interpola do buffer anterior para o atual
 * (sem saltos de volume) e o fade-in evita estalidos no arranque. */
static void generate(void)
{
    float gain = volume_gain();
    for (int32_t i = 0; i < BARS; i++)
        peaks[i] = 0;
    for (int32_t i = 0; i < SAMPLES; i++) {
        float g = last_gain + (gain - last_gain) * (float)i / (float)SAMPLES;
        float x = soft_limit(noise_sample()) * g;
        if (fade_left > 0) {
            x *= 1.0f - (float)fade_left / 800.0f;
            fade_left--;
        }
        int32_t v = (int32_t)(x * 30000.0f);
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        buffer[i] = (int16_t)v;
        int32_t a = v < 0 ? -v : v;
        int32_t bar = i * BARS / SAMPLES;
        int32_t pct = a * 100 / 30000;
        if (pct > peaks[bar])
            peaks[bar] = pct;
    }
    last_gain = gain;
}

static void reset_filter(void)
{
    pink_b0 = pink_b1 = pink_b2 = 0.0f;
    brown_last = 0.0f;
    for (int32_t i = 0; i < 4000; i++)      /* aquece o filtro */
        (void)noise_sample();
}

/* ---- Reprodução encadeada (fila de 2: a tocar + seguinte) ---- */

static int32_t queue_buffer(void)
{
    generate();
    int32_t ret = snd_play(buffer, (int32_t)sizeof buffer);
    if (ret > 0) {
        inflight = ret;
        speaker_busy = 0;
    }
    return ret;
}

static void start_playback(void)
{
    want_play = 1;
    fade_left = 800;                /* 50 ms */
    last_gain = volume_gain();
    int32_t ret = queue_buffer();
    if (ret > 0) {
        queue_buffer();             /* enche a fila: sem falhas entre buffers */
        set_message("");
    } else {
        speaker_busy = 1;
        set_message("Altifalante ocupado…");
        sys_timer(2, 700, 0);       /* tenta outra vez */
    }
}

/* Pára já (os EV_SOUND de corte são ignorados via cut_expected). */
static void stop_now(void)
{
    cut_expected = inflight;
    inflight = 0;
    snd_stop();
}

/* Reinicia já com tipo/volume novos, sem esperar pela fila. */
static void restart_playback(void)
{
    if (!want_play)
        return;
    stop_now();
    start_playback();
}

static void pause_playback(void)
{
    want_play = 0;
    speaker_busy = 0;
    sys_timer_stop(2);
    stop_now();
    set_message("Pausa — toque para retomar");
}

static void arm_deadline(void)
{
    deadline_ms = timer_min[timer_idx] > 0
        ? sys_millis() + timer_min[timer_idx] * 60000 : 0;
}

/* ---- Desenho ---- */

static void text_center(int32_t y, int32_t font, int32_t color, const char *t)
{
    cv_text(canvas, 0, y, S, font, color, TEXT_ALIGN_CENTER, t);
}

static void draw(void)
{
    cv_fill(canvas, COL_BG);
    int32_t color = type_color[noise_type];
    text_center(S * 7 / 100, FONT_20, COL_DIM, "Ruído");
    text_center(S * 14 / 100, FONT_28, want_play ? color : COL_DIM,
                type_name[noise_type]);

    /* Barras com os picos do último buffer gerado. */
    int32_t area_w = S * 76 / 100, x0 = (S - area_w) / 2;
    int32_t base = S * 56 / 100, max_h = S * 22 / 100;
    int32_t bw = area_w / BARS;
    for (int32_t i = 0; i < BARS; i++) {
        int32_t h = 3 + peaks[i] * max_h / 100;
        if (!want_play)
            h = 3 + h / 4;
        cv_rect(canvas, x0 + i * bw + 1, base - h, bw - 2, h, 2,
                want_play ? color : COL_TRACK);
    }
    cv_line(canvas, x0, base + 2, x0 + area_w, base + 2, 2, COL_TRACK);

    /* Volume. */
    char buf[48];
    cat_num(buf, "Volume ", volume, "%");
    text_center(S * 60 / 100, FONT_16, COL_TEXT, buf);
    int32_t bar_w = S * 60 / 100, bar_x = (S - bar_w) / 2;
    int32_t bar_y = S * 67 / 100;
    cv_rect(canvas, bar_x, bar_y, bar_w, 8, 4, COL_TRACK);
    if (volume > 0)
        cv_rect(canvas, bar_x, bar_y, bar_w * volume / 100, 8, 4, COL_TEAL);

    if (message[0])
        text_center(S * 72 / 100, FONT_16, COL_AMBER, message);
    else
        text_center(S * 72 / 100, FONT_14, COL_DIM,
                    "Toque: tipo · arrastar: volume · longo: pausa");

    /* Faixa do temporizador (toque aqui muda). */
    int32_t pill_y = S * 82 / 100, pill_h = S * 11 / 100;
    int32_t pill_w = S * 72 / 100, pill_x = (S - pill_w) / 2;
    cv_rect(canvas, pill_x, pill_y, pill_w, pill_h, pill_h / 2, COL_TRACK);
    if (timer_min[timer_idx] == 0) {
        text_center(pill_y + pill_h / 2 - 10, FONT_16, COL_DIM,
                    "Desligar: nunca");
    } else {
        int32_t remain = deadline_ms > 0
            ? (deadline_ms - sys_millis()) / 1000 : timer_min[timer_idx] * 60;
        if (remain < 0) remain = 0;
        char mmss[8];
        fmt_mmss(mmss, remain);
        int32_t n = 0;
        const char *pre = "Desligar em ";
        while (*pre) buf[n++] = *pre++;
        const char *p = mmss;
        while (*p) buf[n++] = *p++;
        buf[n] = '\0';
        text_center(pill_y + pill_h / 2 - 10, FONT_16, COL_TEXT, buf);
    }
}

/* ---- Ações ---- */

static void cycle_type(void)
{
    noise_type = (noise_type + 1) % 3;
    reset_filter();
    save_settings();
    restart_playback();
    draw();
}

static void cycle_timer(void)
{
    timer_idx = (timer_idx + 1) % 4;
    arm_deadline();
    save_settings();
    draw();
}

static void toggle_pause(void)
{
    if (want_play)
        pause_playback();
    else
        start_playback();
    draw();
}

static void set_volume(int32_t v)
{
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    if (v == volume)
        return;
    volume = v;
    volume_changed = 1;
    draw();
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
    rng_state = (uint32_t)sys_random();
    if (rng_state == 0)
        rng_state = 0x9E3779B9u;
    noise_type = NOISE_PINK;
    volume = 50;
    timer_idx = 0;
    set_message("A carregar…");
    load_op = state_load("settings", saved, sizeof saved);
    if (load_op < 0) {
        loaded = 1;
        reset_filter();
        start_playback();
    } else {
        sys_timer(3, 1500, 0);      /* arranca mesmo se EV_DONE falhar */
    }
    sys_timer(1, 1000, 1);          /* contagem do temporizador */
    sys_frame_rate(0);              /* sem animação contínua: poupa bateria */
    draw();
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_SOUND) {
        if (b == 0 && cut_expected > 0) {
            cut_expected--;         /* corte pedido por nós: ignorar */
            return;
        }
        inflight = a;
        if (!want_play)
            return;
        if (b == 0) {               /* cortado de fora (chamada, etc.) */
            want_play = 0;
            inflight = 0;
            set_message("Interrompido — toque para retomar");
            draw();
            return;
        }
        /* Um buffer acabou: enfileira o seguinte, fila sempre cheia. */
        if (queue_buffer() < 0 && inflight == 0) {
            speaker_busy = 1;
            set_message("Altifalante ocupado…");
            sys_timer(2, 700, 0);
            draw();
        } else {
            draw();                 /* barras do novo buffer */
        }
    } else if (type == EV_TIMER && a == 1) {
        if (deadline_ms > 0 && sys_millis() >= deadline_ms) {
            deadline_ms = 0;
            if (want_play)
                pause_playback();
            set_message("Temporizador: desligado");
        }
        draw();
    } else if (type == EV_TIMER && a == 2) {
        if (want_play && speaker_busy)
            start_playback();
        draw();
    } else if (type == EV_TIMER && a == 3) {
        if (!loaded) {
            loaded = 1;
            load_op = -1;
            reset_filter();
            start_playback();
            draw();
        }
    } else if (type == EV_TOUCH_DOWN) {
        touch_down = 1;
        moved = 0;
        long_fired = 0;
        volume_changed = 0;
        down_at = sys_millis();
        down_x = a;
        down_y = b;
        last_y = b;
        sys_timer(4, 700, 0);       /* toque longo */
    } else if (type == EV_TOUCH_MOVE) {
        if (!touch_down)
            return;
        int32_t dx = a - down_x, dy = b - down_y;
        if (dx * dx + dy * dy > 14 * 14)
            moved = 1;
        if (moved) {
            sys_timer_stop(4);
            /* Arrastar na vertical: cima sobe o volume. */
            set_volume(volume + (last_y - b) * 120 / S);
        }
        last_y = b;
    } else if (type == EV_TOUCH_UP) {
        sys_timer_stop(4);
        if (touch_down && !long_fired && !moved
            && sys_millis() - down_at < 700 && loaded) {
            if (down_y > S * 80 / 100)
                cycle_timer();      /* faixa de baixo: temporizador */
            else if (!want_play)
                toggle_pause();     /* em pausa, toque retoma */
            else
                cycle_type();
        } else if (volume_changed) {
            save_settings();
            restart_playback();     /* volume novo já, sem esperar a fila */
            draw();
        }
        touch_down = 0;
    } else if (type == EV_TIMER && a == 4) {
        if (touch_down && !moved && !long_fired && loaded) {
            long_fired = 1;
            toggle_pause();
        }
    } else if (type == EV_GESTURE
               && (a == GESTURE_LEFT || a == GESTURE_RIGHT)) {
        if (loaded)
            cycle_timer();
    } else if (type == EV_BUTTON && b == BTN_DOWN) {
        if (a == BUTTON_UP)
            set_volume(volume + 10);
        else if (a == BUTTON_DOWN)
            set_volume(volume - 10);
        else if (loaded)
            toggle_pause();
        if (volume_changed) {
            save_settings();
            restart_playback();
            volume_changed = 0;
            draw();
        }
    } else if (type == EV_DONE && a == load_op) {
        loaded = 1;
        load_op = -1;
        sys_timer_stop(3);
        if (b >= (int32_t)sizeof saved) {
            if (saved[0] >= 0 && saved[0] < 3)
                noise_type = saved[0];
            if (saved[1] >= 0 && saved[1] <= 100)
                volume = saved[1];
            if (saved[2] >= 0 && saved[2] < 4)
                timer_idx = saved[2];
        }
        arm_deadline();
        reset_filter();
        start_playback();
        draw();
    }
}

GADGET_EXPORT(on_frame) void on_frame(int32_t now_ms)
{
    (void)now_ms;                   /* frame rate 0: redesenho por eventos */
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    save_settings();
    snd_stop();
}

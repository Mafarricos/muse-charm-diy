/* Helpers partilhados das mini apps de comunidade (implementação própria).
 * Sem stdio: a sandbox não o oferece, por isso os números são formatados à mão. */
#ifndef CHARM_APPS_COMMON_H
#define CHARM_APPS_COMMON_H

#include "sdk/gadget.h"
#include "i18n_table.h"

#define COL_BG     0x121214
#define COL_TRACK  0x23232B
#define COL_TEXT   0xD8D5CC
#define COL_DIM    0x8A877E
#define COL_GREEN  0x5FA87D
#define COL_BLUE   0x5E7FA6
#define COL_AMBER  0xC7A252
#define COL_RED    0xC05A50
#define COL_TEAL   0x4FA8A0

static __attribute__((unused)) int32_t screen_min(void)
{
    int32_t w = sys_info(INFO_SCREEN_WIDTH), h = sys_info(INFO_SCREEN_HEIGHT);
    return w < h ? w : h;
}

/* Round screen: a centred label wraps inside the chord at its dy
 * (94%), never the full diameter, so text near the top/bottom edges
 * stays on the glass instead of being cut by the bezel. */
static __attribute__((unused)) int32_t safe_width(int32_t dy)
{
    int32_t S = screen_min(), r = S / 2;
    int32_t d = dy < 0 ? -dy : dy;
    if (d >= r) return S / 3;
    int32_t chord = 0;
    while ((chord + 1) * (chord + 1) <= 4 * (r * r - d * d)) chord++;
    chord = chord * 94 / 100;
    return chord < 80 ? 80 : chord;
}
/* ui_set/ui_create podem falhar (ERR_NO_MEMORY etc.): nunca ignorar em
 * silêncio nas criações — regista no log da app. Devolve 1 se correu bem. */
static __attribute__((unused)) int32_t ui_ok(int32_t ret, const char *what)
{
    if (ret < 0) {
        sys_log(what);
        return 0;
    }
    return 1;
}

static __attribute__((unused)) int32_t make_label(int32_t parent, const char *text, int32_t font,
                          int32_t color, int32_t dy)
{
    int32_t l = ui_create(W_LABEL, parent);
    if (!ui_ok(l, "ui_create label failed")) return l;
    ui_ok(ui_set_text(l, P_TEXT, text), "label text failed");
    ui_ok(ui_set(l, P_TEXT_FONT, font), "label font failed");
    ui_ok(ui_set(l, P_TEXT_COLOR, color), "label color failed");
    ui_ok(ui_set(l, P_WIDTH, safe_width(dy)), "label width failed");
    ui_ok(ui_set(l, P_TEXT_ALIGN, TEXT_ALIGN_CENTER), "label align failed");
    ui_ok(ui_set(l, P_LONG_MODE, LONG_WRAP), "label wrap failed");
    ui_ok(ui_align(l, ALIGN_CENTER, 0, dy), "label place failed");
    return l;
}

/* "MM:SS" (minutos podem passar de 59) para buf com pelo menos 8 bytes. */
static __attribute__((unused)) void fmt_mmss(char *buf, int32_t total_seconds)
{
    if (total_seconds < 0) total_seconds = 0;
    int32_t m = total_seconds / 60, s = total_seconds % 60;
    char *p = buf;
    if (m >= 100) *p++ = (char)('0' + (m / 100) % 10);
    *p++ = (char)('0' + (m / 10) % 10);
    *p++ = (char)('0' + m % 10);
    *p++ = ':';
    *p++ = (char)('0' + s / 10);
    *p++ = (char)('0' + s % 10);
    *p = '\0';
}

/* Inteiro com sinal para buf com pelo menos 12 bytes. */
static __attribute__((unused)) void fmt_int(char *buf, int32_t v)
{
    char tmp[12];
    int32_t n = 0;
    uint32_t u = v < 0 ? (uint32_t)(-(v + 1)) + 1u : (uint32_t)v;
    do { tmp[n++] = (char)('0' + u % 10); u /= 10; } while (u);
    char *p = buf;
    if (v < 0) *p++ = '-';
    while (n) *p++ = tmp[--n];
    *p = '\0';
}

/* Aleatório em [0, n) a partir de sys_random(). */
static __attribute__((unused)) int32_t rand_below(int32_t n)
{
    uint32_t r = (uint32_t)sys_random();
    return (int32_t)(r % (uint32_t)n);
}

static __attribute__((unused)) void copy_str(char *dst, const char *src)
{ while ((*dst++ = *src++)) {} }

static __attribute__((unused)) int32_t str_len(const char *s)
{ int32_t n = 0; while (s[n]) n++; return n; }

/* Language: host INFO_LANGUAGE (packed 2-letter code); English fallback. */
static __attribute__((unused)) const char *T(const char *en)
{
    int32_t lang = sys_info(INFO_LANGUAGE);
    if (lang <= 0) return en;
    for (unsigned i = 0; i < sizeof(APP_I18N) / sizeof(APP_I18N[0]); i++) {
        if (APP_I18N[i].lang != lang) continue;
        const char *a = APP_I18N[i].en, *b = en;
        while (*a && *a == *b) { a++; b++; }
        if (*a == *b) return APP_I18N[i].tr;
    }
    return en;
}

/* Canvas centrado w x h com retorno verificado: pedir 466x466 pode
 * falhar por budget; antes a app desenhava num canvas inválido e o
 * ecrã ficava preto sem sinal. Agora: log + aviso visível, e o handle
 * devolvido (inválido) faz os cv_* falharem sem crash. */
static __attribute__((unused)) int32_t make_canvas(int32_t w, int32_t h)
{
    int32_t c = ui_create(W_CANVAS, UI_ROOT);
    if (!ui_ok(c, "ui_create canvas failed")) {
        make_label(UI_ROOT, T("Canvas unavailable"), FONT_16, COL_RED, 0);
        return c;
    }
    int32_t ok = ui_ok(ui_set(c, P_WIDTH, w), "canvas width failed");
    ok = ui_ok(ui_set(c, P_HEIGHT, h), "canvas height failed") && ok;
    ui_ok(ui_set(c, P_CLICKABLE, 0), "canvas clickable failed");
    ui_ok(ui_set(c, P_SCROLLABLE, 0), "canvas scrollable failed");
    ui_ok(ui_align(c, ALIGN_CENTER, 0, 0), "canvas place failed");
    if (!ok)
        make_label(UI_ROOT, T("Canvas unavailable"), FONT_16, COL_RED, 0);
    return c;
}

#endif

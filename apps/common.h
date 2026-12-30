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
static __attribute__((unused)) int32_t make_label(int32_t parent, const char *text, int32_t font,
                          int32_t color, int32_t dy)
{
    int32_t l = ui_create(W_LABEL, parent);
    ui_set_text(l, P_TEXT, text);
    ui_set(l, P_TEXT_FONT, font);
    ui_set(l, P_TEXT_COLOR, color);
    ui_set(l, P_WIDTH, safe_width(dy));
    ui_set(l, P_TEXT_ALIGN, TEXT_ALIGN_CENTER);
    ui_set(l, P_LONG_MODE, LONG_WRAP);
    ui_align(l, ALIGN_CENTER, 0, dy);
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

#endif

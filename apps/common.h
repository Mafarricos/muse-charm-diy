/* Helpers partilhados das mini apps de comunidade (implementação própria).
 * Sem stdio: a sandbox não o oferece, por isso os números são formatados à mão. */
#ifndef CHARM_APPS_COMMON_H
#define CHARM_APPS_COMMON_H

#include "sdk/gadget.h"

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

static __attribute__((unused)) int32_t make_label(int32_t parent, const char *text, int32_t font,
                          int32_t color, int32_t dy)
{
    int32_t l = ui_create(W_LABEL, parent);
    ui_set_text(l, P_TEXT, text);
    ui_set(l, P_TEXT_FONT, font);
    ui_set(l, P_TEXT_COLOR, color);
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

#endif

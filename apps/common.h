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

/* ---- Canvas robusto (auditoria 2026-12-30) ----
 * Um canvas 466x466 RGB565 pede 434312 bytes, acima do budget de
 * 128 KiB observado nesta placa: a criação falhava e, sem verificar
 * retornos, as apps desenhavam num canvas sem buffer (ecrã preto).
 * make_canvas() pede um buffer físico reduzido (divisor 2 ou 3,
 * conforme o budget), escala o objeto para o tamanho lógico com
 * P_TRANSFORM_SCALE e os wrappers cv_* abaixo dividem coordenadas,
 * tamanhos e fontes pelo mesmo divisor. Se a criação/fill falhar,
 * tenta um divisor maior; se tudo falhar, mostra um label LVGL
 * visível em vez de ecrã preto e devolve -1 (wrappers são no-op). */
static int32_t canvas_div = 1;

static __attribute__((unused)) int32_t canvas_scale_coord(int32_t v)
{
    return v / canvas_div;
}
static __attribute__((unused)) int32_t canvas_scale_size(int32_t v)
{
    if (v <= 0) return 0;
    int32_t r = (v + canvas_div - 1) / canvas_div;
    return r < 1 ? 1 : r;
}
static __attribute__((unused)) int32_t canvas_scale_radius(int32_t v)
{
    if (v == RADIUS_CIRCLE || v <= 0) return v;
    return canvas_scale_size(v);
}
static __attribute__((unused)) int32_t canvas_scale_font(int32_t font)
{
    if (canvas_div <= 1) return font;
    if (canvas_div >= 3) return font == FONT_48 ? FONT_20 : FONT_14;
    if (font == FONT_48) return FONT_28;
    if (font == FONT_28) return FONT_16;
    return FONT_14;
}

static __attribute__((unused)) int32_t make_canvas(int32_t w, int32_t h)
{
    int32_t budget = sys_info(INFO_MEM_BUDGET);
    if (budget <= 0) budget = 128 * 1024;
    int32_t div = 1;
    while (div < 4) {
        int32_t pw = (w + div - 1) / div, ph = (h + div - 1) / div;
        int64_t bytes = (int64_t)pw * ph * 2;   /* RGB565 */
        if (pw <= 260 && ph <= 260 && bytes <= budget / 2) break;
        div++;
    }
    for (; div <= 4; div++) {
        int32_t pw = (w + div - 1) / div, ph = (h + div - 1) / div;
        int32_t c = ui_create(W_CANVAS, UI_ROOT);
        if (c < 0) continue;
        if (ui_set(c, P_WIDTH, pw) < 0 || ui_set(c, P_HEIGHT, ph) < 0 ||
            cv_fill(c, COL_BG) < 0) {
            ui_delete(c);
            continue;
        }
        canvas_div = div;
        if (div > 1) {
            ui_set(c, P_TRANSFORM_PIVOT_X, pw / 2);
            ui_set(c, P_TRANSFORM_PIVOT_Y, ph / 2);
            /* Se o transform falhar, o canvas fica pequeno mas visível. */
            ui_set(c, P_TRANSFORM_SCALE, div * 100);
        }
        return c;
    }
    canvas_div = 1;
    make_label(UI_ROOT, T("Canvas unavailable"), FONT_20, COL_TEXT, 0);
    return -1;
}

static __attribute__((unused)) int32_t scaled_cv_fill(int32_t c, int32_t color)
{ return c < 0 ? ERR_HANDLE : cv_fill(c, color); }
static __attribute__((unused)) int32_t scaled_cv_opa(int32_t c, int32_t opa)
{ return c < 0 ? ERR_HANDLE : cv_opa(c, opa); }
static __attribute__((unused)) int32_t scaled_cv_rect(int32_t c, int32_t x,
    int32_t y, int32_t w, int32_t h, int32_t radius, int32_t color)
{
    if (c < 0 || w <= 0 || h <= 0) return ERR_HANDLE;
    return cv_rect(c, canvas_scale_coord(x), canvas_scale_coord(y),
                   canvas_scale_size(w), canvas_scale_size(h),
                   canvas_scale_radius(radius), color);
}
static __attribute__((unused)) int32_t scaled_cv_border(int32_t c, int32_t x,
    int32_t y, int32_t w, int32_t h, int32_t radius, int32_t width,
    int32_t color)
{
    if (c < 0 || w <= 0 || h <= 0) return ERR_HANDLE;
    return cv_border(c, canvas_scale_coord(x), canvas_scale_coord(y),
                     canvas_scale_size(w), canvas_scale_size(h),
                     canvas_scale_radius(radius),
                     canvas_scale_size(width), color);
}
static __attribute__((unused)) int32_t scaled_cv_line(int32_t c, int32_t x1,
    int32_t y1, int32_t x2, int32_t y2, int32_t width, int32_t color)
{
    if (c < 0) return ERR_HANDLE;
    return cv_line(c, canvas_scale_coord(x1), canvas_scale_coord(y1),
                   canvas_scale_coord(x2), canvas_scale_coord(y2),
                   canvas_scale_size(width), color);
}
static __attribute__((unused)) int32_t scaled_cv_arc(int32_t c, int32_t cx,
    int32_t cy, int32_t r, int32_t width, int32_t start, int32_t end,
    int32_t color)
{
    if (c < 0 || r <= 0) return ERR_HANDLE;
    return cv_arc(c, canvas_scale_coord(cx), canvas_scale_coord(cy),
                  canvas_scale_size(r), canvas_scale_size(width),
                  start, end, color);
}
static __attribute__((unused)) int32_t scaled_cv_triangle(int32_t c,
    int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t x3, int32_t y3,
    int32_t color)
{
    if (c < 0) return ERR_HANDLE;
    return cv_triangle(c, canvas_scale_coord(x1), canvas_scale_coord(y1),
                       canvas_scale_coord(x2), canvas_scale_coord(y2),
                       canvas_scale_coord(x3), canvas_scale_coord(y3), color);
}
static __attribute__((unused)) int32_t scaled_cv_text(int32_t c, int32_t x,
    int32_t y, int32_t w, int32_t font, int32_t color, int32_t align,
    const char *text)
{
    if (c < 0 || w <= 0) return ERR_HANDLE;
    return cv_text(c, canvas_scale_coord(x), canvas_scale_coord(y),
                   canvas_scale_size(w), canvas_scale_font(font),
                   color, align, text);
}
#define cv_fill scaled_cv_fill
#define cv_opa scaled_cv_opa
#define cv_rect scaled_cv_rect
#define cv_border scaled_cv_border
#define cv_line scaled_cv_line
#define cv_arc scaled_cv_arc
#define cv_triangle scaled_cv_triangle
#define cv_text scaled_cv_text

#endif

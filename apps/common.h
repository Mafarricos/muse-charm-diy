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

/* Area segura circular (auditoria 2026-12-30): largura da corda do
 * circulo a altura y (centro do texto), com margem. Texto centrado
 * mais largo que isto sai cortado nas bordas do ecra redondo. */
static __attribute__((unused)) int32_t safe_chord_width(int32_t s, int32_t y)
{
    int32_t w = ui_span(y, s / 32);
    if (w <= 0) w = s / 4;
    return w < s / 4 ? s / 4 : w;
}

static __attribute__((unused)) int32_t make_label(int32_t parent, const char *text, int32_t font,
                          int32_t color, int32_t dy)
{
    int32_t s = screen_min();
    int32_t l = ui_create(W_LABEL, parent);
    ui_set_text(l, P_TEXT, text);
    ui_set(l, P_TEXT_FONT, font);
    ui_set(l, P_TEXT_COLOR, color);
    ui_set(l, P_TEXT_ALIGN, TEXT_ALIGN_CENTER);
    ui_set(l, P_LONG_MODE, LONG_WRAP);
    ui_set(l, P_WIDTH, safe_chord_width(s, s / 2 + dy));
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

/* Acentos (auditoria 2026-12-30): a fonte Montserrat do host (labels LVGL
 * e cv_text, FONT_14..28) nao tem glifos alem de ASCII + simbolos LVGL;
 * o SDK diz "Keep text to ASCII: the fonts may lack anything else
 * (accented letters, curly quotes, emoji)". Na placa, ç/í saem como
 * quadrado. As strings estao certas em UTF-8; o limite e da fonte.
 * Ultimo recurso do lado das apps, assinalado: transliterar para ASCII
 * em runtime, mantendo o PT-PT correto em i18n_table.h. Quando o host
 * tiver fonte com Latin-1, basta T() voltar a devolver a string tal
 * qual. Anel de buffers: ha chamadas com dois T() na mesma expressao. */
static __attribute__((unused)) const char *ascii_fold(const char *s)
{
    static char ring[8][96];
    static unsigned next;
    char *out = ring[next++ & 7];
    unsigned o = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p && o < sizeof(ring[0]) - 4) {
        if (*p < 0x80) { out[o++] = (char)*p++; continue; }
        uint32_t cp;
        if ((*p & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) {
            cp = ((uint32_t)(*p & 0x1F) << 6) | (p[1] & 0x3F); p += 2;
        } else if ((*p & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 &&
                   (p[2] & 0xC0) == 0x80) {
            cp = ((uint32_t)(*p & 0x0F) << 12) |
                 ((uint32_t)(p[1] & 0x3F) << 6) | (p[2] & 0x3F); p += 3;
        } else { out[o++] = '?'; p++; continue; }
        const char *rep = "?";
        if (cp >= 0xC0 && cp <= 0xC5) rep = "A";
        else if (cp == 0xC6) rep = "AE";
        else if (cp == 0xC7) rep = "C";
        else if (cp >= 0xC8 && cp <= 0xCB) rep = "E";
        else if (cp >= 0xCC && cp <= 0xCF) rep = "I";
        else if (cp == 0xD0) rep = "D";
        else if (cp == 0xD1) rep = "N";
        else if (cp >= 0xD2 && cp <= 0xD6) rep = "O";
        else if (cp == 0xD8) rep = "O";
        else if (cp >= 0xD9 && cp <= 0xDC) rep = "U";
        else if (cp == 0xDD) rep = "Y";
        else if (cp == 0xDE) rep = "TH";
        else if (cp == 0xDF) rep = "ss";
        else if (cp >= 0xE0 && cp <= 0xE5) rep = "a";
        else if (cp == 0xE6) rep = "ae";
        else if (cp == 0xE7) rep = "c";
        else if (cp >= 0xE8 && cp <= 0xEB) rep = "e";
        else if (cp >= 0xEC && cp <= 0xEF) rep = "i";
        else if (cp == 0xF0) rep = "d";
        else if (cp == 0xF1) rep = "n";
        else if (cp >= 0xF2 && cp <= 0xF6) rep = "o";
        else if (cp == 0xF8) rep = "o";
        else if (cp >= 0xF9 && cp <= 0xFC) rep = "u";
        else if (cp == 0xFD || cp == 0xFF) rep = "y";
        else if (cp == 0xFE) rep = "th";
        else if (cp == 0xAA) rep = "a";        /* ª */
        else if (cp == 0xBA) rep = "o";        /* º */
        else if (cp == 0xAB || cp == 0xBB) rep = "\""; /* « » */
        else if (cp == 0xB7) rep = ".";        /* · */
        else if (cp == 0xD7) rep = "x";
        else if (cp == 0xF7) rep = "/";
        else if (cp == 0x20AC) rep = "EUR";    /* € */
        else if (cp == 0x2013 || cp == 0x2014 || cp == 0x2212) rep = "-";
        else if (cp == 0x2018 || cp == 0x2019) rep = "'";
        else if (cp == 0x201C || cp == 0x201D) rep = "\"";
        else if (cp == 0x2026) rep = "...";    /* … */
        while (*rep) out[o++] = *rep++;
    }
    out[o] = '\0';
    return out;
}

/* Language: host INFO_LANGUAGE (packed 2-letter code); English fallback. */
static __attribute__((unused)) const char *T(const char *en)
{
    int32_t lang = sys_info(INFO_LANGUAGE);
    if (lang > 0) {
        for (unsigned i = 0; i < sizeof(APP_I18N) / sizeof(APP_I18N[0]); i++) {
            if (APP_I18N[i].lang != lang) continue;
            const char *a = APP_I18N[i].en, *b = en;
            while (*a && *a == *b) { a++; b++; }
            if (*a == *b) return ascii_fold(APP_I18N[i].tr);
        }
    }
    return ascii_fold(en);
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

/* Texto em canvas escalado: a fonte minima do buffer e FONT_14, que a
 * divisor 2/3 sai a 28/42 px logicos e corta nas bordas (ex.: Bola 8,
 * «abana ou toca» so se lia parte). Com divisor > 1 o texto vai para
 * labels LVGL por cima do canvas, no tamanho logico pedido, com a
 * caixa limitada a corda segura do circulo e fonte reduzida se preciso
 * (ui_fit_text). Pool reutilizado a cada cv_fill (inicio do desenho). */
static int32_t overlay_labels[24];
static int32_t overlay_used;
static int32_t overlay_opa = OPA_COVER;

static __attribute__((unused)) int32_t scaled_cv_fill(int32_t c, int32_t color)
{
    for (int32_t i = 0; i < overlay_used; i++)
        if (overlay_labels[i] > 0) ui_set(overlay_labels[i], P_OPA, OPA_TRANSP);
    overlay_used = 0;
    overlay_opa = OPA_COVER;
    return c < 0 ? ERR_HANDLE : cv_fill(c, color);
}
static __attribute__((unused)) int32_t scaled_cv_opa(int32_t c, int32_t opa)
{
    overlay_opa = opa;
    return c < 0 ? ERR_HANDLE : cv_opa(c, opa);
}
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
    if (canvas_div <= 1)
        return cv_text(c, x, y, w, font, color, align, text);
    if (overlay_used >= (int32_t)(sizeof(overlay_labels) /
                                  sizeof(overlay_labels[0])))
        return cv_text(c, canvas_scale_coord(x), canvas_scale_coord(y),
                       canvas_scale_size(w), canvas_scale_font(font),
                       color, align, text);
    int32_t s = screen_min();
    int32_t safe = safe_chord_width(s, y + 10);
    if (w > safe) { x += (w - safe) / 2; w = safe; }
    if (x < (s - safe) / 2) x = (s - safe) / 2;
    if (x + w > (s + safe) / 2) x = (s + safe) / 2 - w;
    int32_t l = overlay_labels[overlay_used];
    if (l <= 0) {
        l = ui_create(W_LABEL, UI_ROOT);
        if (l <= 0) return ERR_HANDLE;
        overlay_labels[overlay_used] = l;
        ui_set(l, P_CLICKABLE, 0);
        ui_set(l, P_SCROLLABLE, 0);
        ui_set(l, P_LONG_MODE, LONG_WRAP);
    }
    overlay_used++;
    ui_set_text(l, P_TEXT, text);
    ui_set(l, P_TEXT_FONT, font);
    ui_set(l, P_TEXT_COLOR, color);
    ui_set(l, P_TEXT_ALIGN, align == TEXT_ALIGN_AUTO ? TEXT_ALIGN_LEFT : align);
    ui_set(l, P_TEXT_OPA, overlay_opa);
    ui_set(l, P_OPA, OPA_COVER);
    ui_set(l, P_WIDTH, w);
    ui_align(l, ALIGN_TOP_LEFT, x, y);
    ui_fit_text(l, w, font);
    return 0;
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

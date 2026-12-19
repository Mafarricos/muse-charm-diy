/* google_tts_text.c - see google_tts_text.h. No ESP-IDF dependencies. */
#include "google_tts_text.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

/* Bytes in the UTF-8 sequence starting with `c`, or 1 if `c` cannot start
 * a valid sequence. Continuation bytes are not validated beyond shape. */
static size_t utf8_seq_len(unsigned char c)
{
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

size_t google_tts_utf8_count(const char *s, size_t len)
{
    size_t count = 0;
    size_t i = 0;
    while (i < len) {
        size_t step = utf8_seq_len((unsigned char)s[i]);
        if (i + step > len) step = 1;
        i += step;
        count++;
    }
    return count;
}

static bool is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static bool is_sentence_end(char c)
{
    return c == '.' || c == '!' || c == '?' || c == ';' || c == ':' || c == ',';
}

size_t google_tts_next_chunk(const char *text, size_t max_chars, size_t *offset)
{
    size_t start = 0;
    while (text[start] && is_space(text[start])) start++;
    *offset = start;
    if (!text[start]) return 0;

    /* Walk up to max_chars code points, remembering the best break:
     * after sentence punctuation first, then at a space. */
    size_t i = start;
    size_t chars = 0;
    size_t best_sentence = 0; /* byte offset just past the punctuation */
    size_t best_space = 0;    /* byte offset of the space itself */
    while (text[i] && chars < max_chars) {
        size_t step = utf8_seq_len((unsigned char)text[i]);
        /* Only ASCII bytes can be punctuation/space; multi-byte sequences
         * have the high bit set on every byte, so this is safe. */
        if (step == 1 && is_sentence_end(text[i])) {
            /* "..." or "?!" - only break at the end of the run. */
            if (!is_sentence_end(text[i + 1])) best_sentence = i + 1;
        } else if (step == 1 && is_space(text[i])) {
            best_space = i;
        }
        i += step;
        chars++;
    }

    size_t end;
    if (!text[i]) {
        end = i; /* the rest fits */
    } else if (best_sentence > start) {
        end = best_sentence;
    } else if (best_space > start) {
        end = best_space;
    } else {
        end = i; /* one very long word: hard cut on a code point boundary */
    }

    while (end > start && is_space(text[end - 1])) end--;
    return end - start;
}

size_t google_tts_url_encode(const char *src, size_t len, char *dst, size_t dst_cap)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t out = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)src[i];
        bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                          (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                          c == '.' || c == '~';
        size_t need = unreserved ? 1 : 3;
        if (out + need + 1 > dst_cap) return 0;
        if (unreserved) {
            dst[out++] = (char)c;
        } else {
            dst[out++] = '%';
            dst[out++] = hex[c >> 4];
            dst[out++] = hex[c & 0x0F];
        }
    }
    if (out + 1 > dst_cap) return 0;
    dst[out] = '\0';
    return out;
}

size_t google_tts_build_url(const char *lang, const char *chunk, size_t chunk_len,
                            char *dst, size_t dst_cap)
{
    /* Worst case every byte percent-encodes to 3. A 180-char chunk of
     * 4-byte code points is 720 bytes -> 2160 encoded. */
    char encoded[2304];
    if (google_tts_url_encode(chunk, chunk_len, encoded, sizeof(encoded)) == 0) {
        return 0;
    }
    size_t chars = google_tts_utf8_count(chunk, chunk_len);
    int n = snprintf(dst, dst_cap,
                     "https://translate.google.com/translate_tts"
                     "?ie=UTF-8&client=tw-ob&tl=%s&q=%s&textlen=%u&total=1&idx=0",
                     lang, encoded, (unsigned)chars);
    if (n < 0 || (size_t)n >= dst_cap) return 0;
    return (size_t)n;
}

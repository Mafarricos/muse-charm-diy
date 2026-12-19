/* Host tests for google_tts_text.c (no ESP-IDF needed).
 * Build & run: tests/run.sh  (or see README). */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "google_tts_text.h"

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            failures++;                                                 \
        }                                                               \
    } while (0)

/* Splits `text` fully; returns chunk count, checks the invariants. */
static int split_all(const char *text, size_t max_chars)
{
    int chunks = 0;
    size_t pos = 0;
    while (text[pos]) {
        size_t offset = 0;
        size_t len = google_tts_next_chunk(text + pos, max_chars, &offset);
        if (len == 0) break;
        CHECK(google_tts_utf8_count(text + pos + offset, len) <= max_chars);
        CHECK(text[pos + offset] != ' ');
        CHECK(text[pos + offset + len - 1] != ' ');
        pos += offset + len;
        chunks++;
        CHECK(chunks < 1000);
    }
    return chunks;
}

int main(void)
{
    /* UTF-8 counting: accents and emoji are one code point each. */
    CHECK(google_tts_utf8_count("Olá, ção 😀", strlen("Olá, ção 😀")) == 10);

    /* Short text: one chunk, whitespace trimmed. */
    size_t offset = 99;
    size_t len = google_tts_next_chunk("  Olá mundo.  ", 180, &offset);
    CHECK(offset == 2 && len == strlen("Olá mundo."));

    /* Empty / whitespace only. */
    CHECK(google_tts_next_chunk("   ", 180, &offset) == 0);
    CHECK(google_tts_next_chunk("", 180, &offset) == 0);

    /* Long reply: several chunks, each within the limit, breaking at
     * sentence ends where possible. */
    const char *reply =
        "Claro que sim. Amanhã de manhã está previsto céu limpo em "
        "Portugal, com temperaturas entre os doze e os dezoito graus. "
        "Se fores sair cedo, leva um casaco leve, porque o vento de "
        "norte vai fazer-se sentir até ao meio-dia. À tarde o tempo "
        "aquece e fica perfeito para um passeio à beira-mar com os gatos.";
    int chunks = split_all(reply, GOOGLE_TTS_MAX_CHUNK_CHARS);
    CHECK(chunks >= 2);
    printf("reply split into %d chunks\n", chunks);

    /* First chunk of a small limit ends at a sentence boundary. */
    len = google_tts_next_chunk("Um dois três. Quatro cinco seis sete.", 20, &offset);
    CHECK(len == strlen("Um dois três."));

    /* One very long word: hard cut, still valid UTF-8 boundaries. */
    char word[512];
    memset(word, 'a', 400);
    word[400] = '\0';
    CHECK(split_all(word, 180) == 3);

    /* Accented long word: never split inside a UTF-8 sequence. */
    char accented[1024] = "";
    for (int i = 0; i < 200; i++) strcat(accented, "á");
    size_t pos = 0;
    while (accented[pos]) {
        size_t off = 0;
        size_t n = google_tts_next_chunk(accented + pos, 180, &off);
        CHECK(n > 0 && n % 2 == 0); /* each á is 2 bytes */
        pos += off + n;
    }

    /* URL encoding. */
    char enc[256];
    CHECK(google_tts_url_encode("Olá, mundo!", strlen("Olá, mundo!"),
                                enc, sizeof(enc)) > 0);
    CHECK(strcmp(enc, "Ol%C3%A1%2C%20mundo%21") == 0);
    CHECK(google_tts_url_encode("abc", 3, enc, 3) == 0); /* too small */

    /* Full URL for pt-PT. */
    char url[2600];
    const char *chunk = "Olá, isto é um teste.";
    CHECK(google_tts_build_url("pt-PT", chunk, strlen(chunk),
                               url, sizeof(url)) > 0);
    CHECK(strstr(url, "https://translate.google.com/translate_tts?") == url);
    CHECK(strstr(url, "client=tw-ob") != NULL);
    CHECK(strstr(url, "tl=pt-PT") != NULL);
    CHECK(strstr(url, "textlen=21") != NULL);
    printf("url: %s\n", url);

    if (failures) {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("all tests passed\n");
    return 0;
}

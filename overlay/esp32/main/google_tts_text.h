/*
 * google_tts_text.h - text helpers for the Google Translate TTS provider.
 *
 * Platform-independent (no ESP-IDF headers) so the chunking and URL
 * encoding can be unit-tested on a host machine: see tests/ in the
 * muse-charm-diy repository.
 *
 * The unofficial translate_tts endpoint accepts roughly 200 characters
 * per request, so reply text is split into chunks of at most
 * GOOGLE_TTS_MAX_CHUNK_CHARS Unicode code points, preferring to break
 * after sentence punctuation, then at a space, and only as a last
 * resort in the middle of a word (never inside a UTF-8 sequence).
 */
#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Characters (code points) per request. The endpoint's documented-by-use
 * ceiling is ~200; 180 leaves margin for how it counts. */
#define GOOGLE_TTS_MAX_CHUNK_CHARS 180

/* Number of UTF-8 code points in the first `len` bytes of `s`.
 * Invalid bytes count as one each. */
size_t google_tts_utf8_count(const char *s, size_t len);

/*
 * Length in bytes of the next chunk of `text` (NUL-terminated), skipping
 * leading whitespace. Returns 0 when nothing speakable remains.
 * `*offset` receives the byte offset where the chunk starts, so the
 * caller advances by *offset + returned length. The chunk itself has no
 * leading/trailing whitespace and at most max_chars code points.
 */
size_t google_tts_next_chunk(const char *text, size_t max_chars, size_t *offset);

/*
 * Percent-encodes `len` bytes of `src` into `dst` (capacity `dst_cap`,
 * including the NUL). Unreserved characters [A-Za-z0-9-_.~] pass through;
 * everything else becomes %XX. Returns the encoded length, or 0 if it
 * does not fit.
 */
size_t google_tts_url_encode(const char *src, size_t len, char *dst, size_t dst_cap);

/*
 * Builds the translate_tts URL for one chunk into `dst`.
 * `lang` is a Google language code such as "pt-PT".
 * Returns the URL length, or 0 if it does not fit.
 */
size_t google_tts_build_url(const char *lang, const char *chunk, size_t chunk_len,
                            char *dst, size_t dst_cap);

#ifdef __cplusplus
}
#endif

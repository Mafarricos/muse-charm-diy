#!/usr/bin/env bash
# Compila e corre os testes de host da lógica de texto do TTS.
set -euo pipefail
cd "$(dirname "$0")"
gcc -std=c11 -Wall -Wextra -Werror \
    -I../overlay/esp32/main \
    test_google_tts_text.c ../overlay/esp32/main/google_tts_text.c \
    -o /tmp/test_google_tts_text
/tmp/test_google_tts_text

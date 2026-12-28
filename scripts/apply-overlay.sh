#!/usr/bin/env bash
# Aplica o overlay muse-charm-diy sobre um clone do Muse Gadget SDK.
#
# Uso: scripts/apply-overlay.sh [caminho-do-clone]
#   Sem argumento, clona o SDK para ./muse-gadget-sdk (ignorado pelo git).
#
# O que faz:
#   1. copia overlay/esp32/... para <clone>/esp32/...
#   2. aplica patches/0001-register-google-tts.patch na raiz do clone
# É idempotente o suficiente para repetir: se o patch já estiver
# aplicado, diz isso e não falha.
set -euo pipefail

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SDK_DIR="${1:-$REPO_DIR/muse-gadget-sdk}"
SDK_URL="https://github.com/facebookincubator/muse-gadget-sdk.git"
# Versão do SDK testada. Atualizar de propósito: correr
# scripts/check-sdk.sh, subir este pin, compilar e só então publicar.
SDK_PIN="cda38d43"

if [ ! -d "$SDK_DIR/esp32" ]; then
    echo "A clonar o Muse Gadget SDK para $SDK_DIR ..."
    git clone "$SDK_URL" "$SDK_DIR"
    git -C "$SDK_DIR" checkout -q "$SDK_PIN"
fi

echo "A copiar o overlay para $SDK_DIR/esp32 ..."
cp -v "$REPO_DIR/overlay/esp32/main/google_tts.c" \
      "$REPO_DIR/overlay/esp32/main/google_tts.h" \
      "$REPO_DIR/overlay/esp32/main/google_tts_text.c" \
      "$REPO_DIR/overlay/esp32/main/google_tts_text.h" \
      "$REPO_DIR/overlay/esp32/main/charm_ota.c" \
      "$REPO_DIR/overlay/esp32/main/charm_ota.h" \
      "$SDK_DIR/esp32/main/"
cp -v "$REPO_DIR/overlay/esp32/devices/sdkconfig.muse-charm-google-tts" \
      "$SDK_DIR/esp32/devices/"

cd "$SDK_DIR"
if git apply --check "$REPO_DIR/patches/0001-register-google-tts.patch" 2>/dev/null; then
    git apply "$REPO_DIR/patches/0001-register-google-tts.patch"
    echo "Patch aplicado."
elif git apply --check --reverse "$REPO_DIR/patches/0001-register-google-tts.patch" 2>/dev/null; then
    echo "Patch já estava aplicado; nada a fazer."
else
    echo "ERRO: o patch não aplica limpo. O SDK mudou desde que foi feito;" >&2
    echo "resolve à mão os 3 pontos (CMakeLists, Kconfig.projbuild, main.c)" >&2
    echo "seguindo patches/0001-register-google-tts.patch." >&2
    exit 1
fi

echo
echo "Pronto. Compila com: scripts/build-175c.sh"

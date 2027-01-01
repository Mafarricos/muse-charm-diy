#!/usr/bin/env bash
# Aplica o overlay muse-charm-diy sobre um clone do Muse Gadget SDK.
#
# Uso: scripts/apply-overlay.sh [caminho-do-clone]
#   Sem argumento, clona o SDK para ./muse-gadget-sdk (ignorado pelo git).
#
# O que faz:
#   1. copia overlay/esp32/... para <clone>/esp32/...
#   2. aplica patches/0001-*.patch e 0002-ui-pt-pt.patch na raiz do clone
# É idempotente o suficiente para repetir: se o patch já estiver
# aplicado, diz isso e não falha.
set -euo pipefail

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SDK_DIR="${1:-$REPO_DIR/muse-gadget-sdk}"
SDK_URL="https://github.com/facebookincubator/muse-gadget-sdk.git"
# Versão do SDK testada. Atualizar de propósito: correr
# scripts/check-sdk.sh, subir este pin, compilar e só então publicar.
SDK_PIN="04ecfc85"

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
      "$REPO_DIR/overlay/esp32/main/charm_extras.c" \
      "$REPO_DIR/overlay/esp32/main/charm_extras.h" \
      "$REPO_DIR/overlay/esp32/main/charm_catalog_abi.h" \
      "$SDK_DIR/esp32/main/"
cp -v "$REPO_DIR/overlay/esp32/partitions_charm_32mb.csv" "$SDK_DIR/esp32/"
cp -v "$REPO_DIR/overlay/esp32/devices/sdkconfig.muse-charm-google-tts" \
      "$REPO_DIR/overlay/esp32/devices/sdkconfig.muse-charm" \
      "$REPO_DIR/overlay/esp32/devices/sdkconfig.muse-charm-avatar" \
      "$SDK_DIR/esp32/devices/"

python3 "$REPO_DIR/scripts/gen-i18n.py" "$REPO_DIR/i18n" \
    "$SDK_DIR/esp32/components/muse/muse_lang_tables.h"

cd "$SDK_DIR"
for PATCH in 0001-register-google-tts 0002-ui-pt-pt 0003-battery-time-left 0004-charm-extras 0005-avatar-status 0006-aec-toggle 0007-ota-psram-stack 0008-updates-menu 0009-avatar-camera-updates 0010-avatar-decode-fit 0011-bluetooth-switch 0012-native-tools 0013-catalog-ota-wifi 0014-wasm-language 0015-wasm-launch-budget 0016-debug-console 0017-canvas-scaled-buffer 0018-apps-pt-font 0019-canvas-text-scale 0020-lang-rebuild-home 0021-options-pt-font 0022-rotation-video-options-close; do
    if git apply --check "$REPO_DIR/patches/$PATCH.patch" 2>/dev/null; then
        git apply "$REPO_DIR/patches/$PATCH.patch"
        echo "Patch $PATCH aplicado."
    elif git apply --check --reverse "$REPO_DIR/patches/$PATCH.patch" 2>/dev/null; then
        echo "Patch $PATCH já estava aplicado; nada a fazer."
    else
        echo "ERRO: o patch $PATCH não aplica limpo. O SDK mudou desde" >&2
        echo "que foi feito; resolve à mão seguindo patches/$PATCH.patch." >&2
        exit 1
    fi
done

echo
echo "Pronto. Compila com: scripts/build-175c.sh"

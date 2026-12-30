#!/usr/bin/env bash
# Compila (e opcionalmente grava) o firmware para a Waveshare
# ESP32-S3-Touch-AMOLED-1.75C com o TTS da Google ligado.
#
# Uso:
#   scripts/build-175c.sh                 # só compila
#   scripts/build-175c.sh flash /dev/ttyACM0
#   GOOGLE_TTS=0 scripts/build-175c.sh    # compila SEM voz (só legendas)
#   REALTIME=1 scripts/build-175c.sh      # + live voice calls (experimental,
#                                         #   voz nativa; toque inicia chamada)
#   WAKEWORD=0 / APPS=0 / AVATAR=0        # sem wake word / apps WASM /
#                                         # avatar animado (ligados por
#                                         # omissão; toggles no aparelho)
#   WIFI_PORTAL=0 scripts/build-175c.sh   # sem portal Wi-Fi pelo telemóvel
#                                         #   (ligado por omissão)
#
# Requer ESP-IDF v6.0.3 ativo no terminal (. ~/esp/esp-idf-v6/export.sh)
# e o overlay aplicado (scripts/apply-overlay.sh).
# O token do SDK é lido de ~/.config/muse-gadgets/sdkconfig.sdk_token
# (fora do repo; ver secrets.example). Sem ele, a build sai sem token e
# ele pode ser dado depois por serial ou pelo web flasher.
set -euo pipefail

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SDK_DIR="${SDK_DIR:-$REPO_DIR/muse-gadget-sdk}"
TOKEN_FRAGMENT="${MUSE_SDK_TOKEN_FRAGMENT:-$HOME/.config/muse-gadgets/sdkconfig.sdk_token}"

command -v idf.py >/dev/null || {
    echo "idf.py não encontrado. Ativa o ESP-IDF v6.0.3:" >&2
    echo "  . ~/esp/esp-idf-v6/export.sh" >&2
    exit 1
}
[ -d "$SDK_DIR/esp32" ] || {
    echo "SDK não encontrado em $SDK_DIR. Corre scripts/apply-overlay.sh primeiro." >&2
    exit 1
}

DEFAULTS="sdkconfig.defaults;devices/sdkconfig.muse;devices/sdkconfig.muse-waveshare-s3-175c;devices/sdkconfig.muse-charm"
BUILD_DIR="build-175c"
if [ "${GOOGLE_TTS:-1}" = "1" ]; then
    DEFAULTS="$DEFAULTS;devices/sdkconfig.muse-charm-google-tts"
    BUILD_DIR="$BUILD_DIR-google-tts"
fi
if [ "${REALTIME:-0}" = "1" ]; then
    DEFAULTS="$DEFAULTS;devices/sdkconfig.muse-realtime-voice"
    BUILD_DIR="$BUILD_DIR-realtime"
fi
if [ "${WAKEWORD:-1}" = "1" ]; then
    DEFAULTS="$DEFAULTS;devices/sdkconfig.muse-wakeword"
    BUILD_DIR="$BUILD_DIR-wake"
fi
if [ "${APPS:-1}" = "1" ]; then
    DEFAULTS="$DEFAULTS;devices/sdkconfig.muse-apps"
    BUILD_DIR="$BUILD_DIR-apps"
fi
if [ "${AVATAR:-1}" = "1" ]; then
    DEFAULTS="$DEFAULTS;devices/sdkconfig.muse-avatar-rendering;devices/sdkconfig.muse-avatar-sync;devices/sdkconfig.muse-charm-avatar"
    BUILD_DIR="$BUILD_DIR-avatar"
fi
if [ "${WIFI_PORTAL:-1}" = "1" ]; then
    DEFAULTS="$DEFAULTS;devices/sdkconfig.muse-waveshare-s3-175c-wifi-portal"
    BUILD_DIR="$BUILD_DIR-portal"
fi
# Versao OTA vem de FIRMWARE_VERSION, nao do SHA do commit: commits so
# de apps/catalogo/docs nao geram OTA nova (placa instalou df1d845 com
# firmware igual, 2026-12-30). Bump manual neste ficheiro em cada commit
# que mude firmware (overlay/patches/i18n/build).
if [ -f "$REPO_DIR/FIRMWARE_VERSION" ]; then
    CHARM_VERSION="$(tr -d ' \n' < "$REPO_DIR/FIRMWARE_VERSION")"
    export CHARM_VERSION
    if [ -n "${GITHUB_ENV:-}" ]; then
        echo "CHARM_VERSION=$CHARM_VERSION" >> "$GITHUB_ENV"
    fi
fi
if [ -n "${CHARM_VERSION:-}" ]; then
    # Só reescrever se mudou: tocar no sdkconfig força rebuild total.
    if ! grep -qx "CONFIG_MUSE_CHARM_VERSION=\"$CHARM_VERSION\"" \
            "$SDK_DIR/esp32/devices/sdkconfig.charm-version" 2>/dev/null; then
        printf 'CONFIG_MUSE_CHARM_VERSION="%s"\n' "$CHARM_VERSION" \
            > "$SDK_DIR/esp32/devices/sdkconfig.charm-version"
    fi
    DEFAULTS="$DEFAULTS;devices/sdkconfig.charm-version"
fi
if [ -f "$TOKEN_FRAGMENT" ]; then
    DEFAULTS="$DEFAULTS;$TOKEN_FRAGMENT"
else
    echo "Aviso: sem token em $TOKEN_FRAGMENT (build sem token)." >&2
fi

cd "$SDK_DIR/esp32"
idf.py -B "$BUILD_DIR" -DIDF_TARGET=esp32s3 \
    -DSDKCONFIG="$BUILD_DIR/sdkconfig" \
    -DSDKCONFIG_DEFAULTS="$DEFAULTS" build

if [ "${1:-}" = "flash" ]; then
    PORT="${2:?Uso: build-175c.sh flash /dev/ttyACM0}"
    idf.py -B "$BUILD_DIR" -p "$PORT" flash monitor
fi

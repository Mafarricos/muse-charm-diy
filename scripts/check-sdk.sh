#!/usr/bin/env bash
# Diz se há SDK mais recente que o pin em apply-overlay.sh.
set -euo pipefail
PIN="$(grep -o 'SDK_PIN="[^"]*"' "$(dirname "$0")/apply-overlay.sh" | cut -d'"' -f2)"
LATEST="$(git ls-remote https://github.com/facebookincubator/muse-gadget-sdk.git HEAD | cut -c1-8)"
echo "pin:    $PIN"
echo "latest: $LATEST"
if [ "$PIN" = "$LATEST" ]; then echo "SDK em dia."; else echo "Há SDK novo: subir o pin, compilar e publicar."; fi

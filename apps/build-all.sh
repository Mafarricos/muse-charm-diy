#!/usr/bin/env bash
# Compila e empacota todas as mini apps de apps/ com o build.py do SDK
# (vendored em apps/sdk/, pin cda38d43 do meta/muse-gadget-sdk).
# Cada app fica em apps/<nome>/app.wasm, verificada como a placa a verifica.
#
# Uso: bash apps/build-all.sh [app ...]     (sem argumentos: todas)
# Requer: python3 e o compilador do SDK (ziglang 0.17.1, ver apps/sdk/zig.txt)
#   python3 -m venv ~/gadget-venv
#   ~/gadget-venv/bin/pip install --require-hashes -r apps/sdk/zig.txt
#   PYTHON=~/gadget-venv/bin/python bash apps/build-all.sh
set -euo pipefail

APPS_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PYTHON="${PYTHON:-python3}"
export ZIG_GLOBAL_CACHE_DIR="${ZIG_GLOBAL_CACHE_DIR:-$APPS_DIR/.zig-cache}"

if [ "$#" -gt 0 ]; then
    TARGETS=("$@")
else
    TARGETS=()
    for d in "$APPS_DIR"/*/; do
        [ -f "$d/app.c" ] && TARGETS+=("$(basename "$d")")
    done
fi

fail=0
for app in "${TARGETS[@]}"; do
    echo "== $app"
    if ! "$PYTHON" "$APPS_DIR/sdk/build.py" "$APPS_DIR/$app"; then
        echo "FALHOU: $app" >&2
        fail=1
    else
        # Convenção do catálogo da main: apps/<id>.wasm ao lado das pastas.
        cp "$APPS_DIR/$app/app.wasm" "$APPS_DIR/$app.wasm"
    fi
done
exit "$fail"

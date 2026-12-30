#!/usr/bin/env bash
# Assemble the GitHub Pages site with BOTH OTA channels present.
# Usage: assemble-site.sh <stable|beta> <build-dir> <version> [site-dir]
# The channel being published comes from the fresh build; the other
# channel is preserved byte-for-byte from the currently served site
# (PAGES_BASE, default the project Pages URL), so a beta deploy can
# never erase stable and vice versa. If the other channel does not
# exist yet (404), only the new channel is published.
set -euo pipefail
CHANNEL="${1:?stable|beta}"; B="${2:?build dir}"; VER="${3:?version}"
SITE="${4:-site}"; BASE="${PAGES_BASE:-https://mafarricos.github.io/muse-charm-diy}"
REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
mkdir -p "$SITE/firmware" "$SITE/firmware-beta"
cp "$REPO_DIR/docs/index.html" "$SITE/"

fetch() { # path dest ; 0 ok, 1 absent(404), fail otherwise
  local code
  code=$(curl -sSL -w '%{http_code}' -o "$2.tmp" "$BASE/$1?t=$(date +%s)") || return 2
  if [ "$code" = 200 ]; then mv "$2.tmp" "$2"; return 0; fi
  rm -f "$2.tmp"; [ "$code" = 404 ] && return 1; return 2
}
preserve() { # manifest-name ; downloads manifest + its firmware url
  local man="$1" url
  fetch "$man" "$SITE/$man" || return $?
  url=$(python3 -c "import json,sys;print(json.load(open(sys.argv[1]))['url'])" "$SITE/$man")
  mkdir -p "$SITE/$(dirname "$url")"
  fetch "$url" "$SITE/$url"
}
manifest() { # file url bin
  local sha size
  sha=$(sha256sum "$3" | cut -d' ' -f1); size=$(stat -c%s "$3")
  printf '{"version":"%s","url":"%s","sha256":"%s","size":%s}' "$VER" "$2" "$sha" "$size" > "$1"
  echo "$1 version=$VER size=$size sha256=$sha"
}

if [ "$CHANNEL" = stable ]; then
  cp "$B/bootloader/bootloader.bin" "$B/partition_table/partition-table.bin" \
     "$B/ota_data_initial.bin" "$B/muse-gadget.bin" "$SITE/firmware/"
  printf '{"name":"Muse Charm DIY","version":"%s","new_install_prompt_erase":true,"builds":[{"chipFamily":"ESP32-S3","parts":[{"path":"firmware/bootloader.bin","offset":0},{"path":"firmware/partition-table.bin","offset":65536},{"path":"firmware/ota_data_initial.bin","offset":118784},{"path":"firmware/muse-gadget.bin","offset":131072}]}]}' "$VER" > "$SITE/manifest.json"
  manifest "$SITE/ota.json" "firmware/muse-gadget.bin" "$SITE/firmware/muse-gadget.bin"
  if preserve ota-beta.json; then echo "beta channel preserved";
  elif [ $? = 1 ]; then echo "no beta channel yet"; else exit 1; fi
else
  cp "$B/muse-gadget.bin" "$SITE/firmware-beta/muse-gadget.bin"
  manifest "$SITE/ota-beta.json" "firmware-beta/muse-gadget.bin" "$SITE/firmware-beta/muse-gadget.bin"
  # Stable must survive a beta deploy: manifest, flasher manifest and
  # every firmware part it references. Missing stable = hard error.
  preserve ota.json
  fetch manifest.json "$SITE/manifest.json"
  python3 - "$SITE/manifest.json" <<'PY' | while read -r part; do
import json,sys
for b in json.load(open(sys.argv[1]))["builds"]:
    for p in b["parts"]: print(p["path"])
PY
    [ -f "$SITE/$part" ] || fetch "$part" "$SITE/$part"
  done
fi
ls -R "$SITE"

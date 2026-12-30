#!/usr/bin/env python3
"""Generate apps/catalog-manifest.json from apps/catalog.json.

The board fetches this manifest (and apps/wasm-b64/<id>.b64) from
raw.githubusercontent, so app fixes ship by committing wasm-b64+manifest
only -- no firmware OTA.

Source of truth for names is apps/catalog.json ("name" PT-PT, "name_en").
This script deliberately does NOT repair double-encoded (mojibake) names:
9 names once shipped double-encoded in catalog.json and were silently
masked here by a latin1->utf8 fix(). A mojibake name now fails the run so
it gets fixed in catalog.json, where every other consumer also sees it.

Wasm bytes: apps/<id>.wasm is gitignored. When present (after build-all)
it is used and the .b64 is rewritten. When absent (fresh clone / CI) the
committed .b64 is decoded and verified against the previous manifest's
sha256/bytes; a mismatch fails instead of silently re-publishing stale
hashes. Either way sha256/bytes/version in the new manifest are computed
from the exact bytes the board will download.

Each entry also carries "api", "permissions", "requires" and "uses" from
catalog.json so the on-device catalog can show/check them without opening
the wasm. They go AFTER the fields old firmware parses (id/name/name_en/
version/sha256/bytes/wasm/b64): the board parser (overlay charm_extras.c,
and the b9c034d parser before it) searches fields by name inside the
object text bounded by the next "id", with a 640-byte object buffer, so
extra trailing fields are ignored by old firmware as long as each entry
stays well under 640 bytes -- asserted below.
"""
import base64
import hashlib
import json
import pathlib
import sys

root = pathlib.Path(__file__).resolve().parent.parent
cat = json.loads((root / "apps/catalog.json").read_text(encoding="utf-8"))
manifest_path = root / "apps/catalog-manifest.json"
previous = {}
if manifest_path.exists():
    previous = {a["id"]: a for a in
                json.loads(manifest_path.read_text(encoding="utf-8"))["apps"]}


def fail(msg):
    sys.exit(f"gen-catalog-manifest: {msg}")


def check_name(app_id, field, name):
    if not isinstance(name, str) or not name.strip():
        fail(f"{app_id}: {field} vazio")
    if '"' in name or "\\" in name:
        fail(f"{app_id}: {field} {name!r} com aspas/barra (parser da placa)")
    # Double-encoded UTF-8 (UTF-8 bytes read as latin1 and re-encoded).
    # Detect, never repair silently.
    try:
        repaired = name.encode("latin1").decode("utf-8")
    except (UnicodeEncodeError, UnicodeDecodeError):
        repaired = name
    if repaired != name:
        fail(f"{app_id}: {field} {name!r} com dupla codificação "
             f"(devia ser {repaired!r}); corrige apps/catalog.json")


apps = []
seen = set()
from_wasm = from_b64 = 0
for a in cat["apps"]:
    app_id = a["id"]
    if app_id in seen:
        fail(f"id duplicado {app_id}")
    seen.add(app_id)
    check_name(app_id, "name", a.get("name"))
    check_name(app_id, "name_en", a.get("name_en"))
    if not isinstance(a.get("permissions"), list):
        fail(f"{app_id}: permissions tem de ser lista")
    devices = a.get("devices") or {}
    for field in ("requires", "uses"):
        if not isinstance(devices.get(field), list):
            fail(f"{app_id}: devices.{field} tem de ser lista")

    wasm_path = root / a["wasm"]
    b64_path = root / "apps/wasm-b64" / (app_id + ".b64")
    if wasm_path.exists():
        data = wasm_path.read_bytes()
        b64_path.parent.mkdir(exist_ok=True)
        b64_path.write_text(base64.b64encode(data).decode() + "\n")
        from_wasm += 1
    elif b64_path.exists():
        try:
            data = base64.b64decode(b64_path.read_text(), validate=False)
        except Exception as e:
            fail(f"{app_id}: {b64_path} ilegível ({e})")
        prev = previous.get(app_id)
        if prev is not None:
            sha = hashlib.sha256(data).hexdigest()
            if sha != prev["sha256"] or len(data) != prev["bytes"]:
                fail(f"{app_id}: wasm-b64 não confere com o manifesto "
                     f"anterior (sha {sha[:8]} vs {prev['sha256'][:8]}, "
                     f"{len(data)} vs {prev['bytes']} bytes); "
                     f"corre build-all ou repõe o .b64")
        from_b64 += 1
    else:
        fail(f"{app_id}: sem {a['wasm']} nem apps/wasm-b64/{app_id}.b64")

    sha = hashlib.sha256(data).hexdigest()
    entry = {"id": app_id, "name": a["name"], "name_en": a["name_en"],
             "version": sha[:8], "sha256": sha, "bytes": len(data),
             "wasm": a["wasm"], "b64": "apps/wasm-b64/" + app_id + ".b64",
             "api": cat["api"], "permissions": a["permissions"],
             "requires": devices["requires"], "uses": devices["uses"]}
    # Firmware copies each object into char obj[640] bounded by the next
    # "id"; an entry near/over that truncates tail fields on the board.
    blob = json.dumps(entry, ensure_ascii=False, separators=(",", ":"))
    if len(blob.encode("utf-8")) >= 600:
        fail(f"{app_id}: entrada do manifesto com "
             f"{len(blob.encode('utf-8'))} bytes (>=600; buffer da placa 640)")
    if blob.count('"id"') != 1:
        fail(f"{app_id}: valor com '\"id\"' partiria o parser da placa")
    apps.append(entry)

out = {"catalog": 1, "api": cat["api"], "apps": apps}
# Compact separators are REQUIRED: firmware <= b9c034d parses exactly
# '"id":"..."' (no space after ':'); an indented manifest parsed 0 apps.
manifest_path.write_text(
    json.dumps(out, ensure_ascii=False, separators=(",", ":")) + "\n",
    encoding="utf-8")
print(f"{len(apps)} apps -> apps/catalog-manifest.json "
      f"({from_wasm} de .wasm, {from_b64} de wasm-b64 verificado)")
if from_b64 and not from_wasm:
    print("nota: sem .wasm locais; sha256/bytes vieram dos .b64 "
          "committados e conferem com o manifesto anterior")

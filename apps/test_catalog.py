#!/usr/bin/env python3
"""Consistência entre catalog.json e o GADGET_MANIFEST de cada app.c.
Corre sem hardware: python3 apps/test_catalog.py"""
import json, pathlib, re, sys

APPS = pathlib.Path(__file__).resolve().parent
catalog = json.loads((APPS / "catalog.json").read_text(encoding="utf-8"))
errors = []
seen = set()
for entry in catalog["apps"]:
    name = entry["id"]
    seen.add(name)
    src = APPS / name / "app.c"
    if not src.exists():
        errors.append(f"{name}: falta app.c")
        continue
    m = re.search(r'GADGET_MANIFEST\("((?:[^"\\]|\\.)*)"', src.read_text(encoding="utf-8"))
    # O manifesto está partido em literais C consecutivos; junta-os todos.
    block = re.search(r'GADGET_MANIFEST\((.*?)\);', src.read_text(encoding="utf-8"), re.S)
    literals = re.findall(r'"((?:[^"\\]|\\.)*)"', block.group(1)) if block else []
    try:
        manifest = json.loads("".join(literals).encode().decode("unicode_escape"))
    except Exception as e:
        errors.append(f"{name}: manifesto ilegível ({e})")
        continue
    if entry.get("wasm") != f"apps/{name}.wasm":
        errors.append(f"{name}: wasm {entry.get('wasm')!r} fora da convenção da main")
    if manifest.get("name") != name:
        errors.append(f"{name}: manifesto diz {manifest.get('name')!r}")
    if manifest.get("api") != catalog["api"]:
        errors.append(f"{name}: api {manifest.get('api')} != catálogo {catalog['api']}")
    for key in ("requires", "uses"):
        if sorted(manifest.get(key, [])) != sorted(entry["devices"][key]):
            errors.append(f"{name}: devices.{key} diverge do catálogo")
    for perm in ("chat.read", "chat.send", "files.home", "files.gadget"):
        if perm in manifest.get("uses", []) and perm not in entry["permissions"]:
            errors.append(f"{name}: permissão {perm} não declarada no catálogo")
    mf = APPS / name / "manifest.json"
    if not mf.exists():
        errors.append(f"{name}: falta manifest.json")
    else:
        mj = json.loads(mf.read_text(encoding="utf-8"))
        if mj.get("name") != name:
            errors.append(f"{name}: manifest.json diz {mj.get('name')!r}")
        for key in ("requires", "uses"):
            if sorted(mj.get(key, [])) != sorted(entry["devices"][key]):
                errors.append(f"{name}: manifest.json {key} diverge do catálogo")
for d in APPS.iterdir():
    if (d / "app.c").exists() and d.name not in seen:
        errors.append(f"{d.name}: app sem entrada no catálogo")
if errors:
    print("\n".join(errors)); sys.exit(1)
print(f"catalog OK: {len(seen)} apps")

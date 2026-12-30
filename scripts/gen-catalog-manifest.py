#!/usr/bin/env python3
"""Generate apps/catalog-manifest.json from apps/catalog.json + .wasm files.
The board fetches this manifest (and the .wasm) from raw.githubusercontent,
so app fixes ship by committing wasm+manifest only -- no firmware OTA."""
import base64, hashlib, json, pathlib
root = pathlib.Path(__file__).resolve().parent.parent
cat = json.loads((root / "apps/catalog.json").read_text())
EN = {"pomodoro":"Pomodoro","nivel-bolha":"Level","dados-moeda":"Dice","cronometro":"Stopwatch","metronomo":"Metronome","simon":"Simon","reflexos":"Reflexes","snow-globe":"Snow Globe","tamagotchi":"Pet","radar-dragonball":"Radar","slot-machine":"Slot","gyre":"Gyre","runner":"Runner","flappy":"Flappy","equilibrio":"Balance","snake":"Snake","pong":"Pong","invaders":"Invaders","jogo-2048":"2048","tetris":"Tetris","ruido":"Noise","respirar":"Breathing","passos":"Steps","bola-magica":"Magic 8-Ball","tabata":"Tabata","morse":"Morse","sismografo":"Seismograph","lanterna":"Flashlight","roda-decisoes":"Decision Wheel"}
def fix(name):
    try: return name.encode("latin1").decode("utf8")
    except Exception: return name
apps = []
for a in cat["apps"]:
    data = (root / a["wasm"]).read_bytes()
    sha = hashlib.sha256(data).hexdigest()
    # .wasm is gitignored/binary: serve base64 text, board decodes+verifies.
    b64 = root / "apps/wasm-b64" / (a["id"] + ".b64")
    b64.parent.mkdir(exist_ok=True)
    b64.write_text(base64.b64encode(data).decode() + "\n")
    apps.append({"id": a["id"], "name": fix(a["name"]), "name_en": EN.get(a["id"], fix(a["name"])),
                 "version": sha[:8], "sha256": sha, "bytes": len(data),
                 "wasm": a["wasm"], "b64": "apps/wasm-b64/" + a["id"] + ".b64"})
out = {"catalog": 1, "apps": apps}
# Compact separators are REQUIRED: firmware <= b9c034d parses exactly
# '"id":"..."' (no space after ':'); an indented manifest parsed 0 apps.
(root / "apps/catalog-manifest.json").write_text(
    json.dumps(out, ensure_ascii=False, separators=(",", ":")) + "\n")
print(f"{len(apps)} apps -> apps/catalog-manifest.json")

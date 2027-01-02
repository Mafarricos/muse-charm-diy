English · **[Português (pt-PT)](README.pt-PT.md)**

# Muse Charm DIY — Waveshare ESP32-S3-Touch-AMOLED-1.75C with voice (Google TTS)

A project to turn the **Waveshare ESP32-S3-Touch-AMOLED-1.75C** board
(ESP32-S3R8, round 1.75" 466×466 AMOLED touch display, CNC aluminium
case, dual microphones with echo cancellation, speaker, QMI8658 IMU,
AXP2101, MX1.25 battery) into a home-made "Muse Charm", using the
[official Muse Gadget SDK](https://github.com/facebookincubator/muse-gadget-sdk)
and adding **spoken replies** via Google Translate TTS.

## Buying the board

Complete board with battery included (the one ordered):
AliExpress https://a.aliexpress.com/_bM3FCIQC or Mauser (Waveshare
33691) https://mauser.pt/095-9590/waveshare-33691-kit-desenvolvimento-esp32-s3-com-ecra-amoled-1-75
Amazon alternative: https://link.amazon/B05M6wA8R — there the battery
is bought separately. Without a battery it runs on USB-C. Exact
original battery format: **702530** (30×25×7 mm), 3.7V 500mAh,
MX1.25 / 1.25-2P connector. Before closing the case, check the
polarity (red on the board's +); some MX1.25 batteries have reversed
wires. Watch out for similar formats (e.g. 602040) and JST 2.0
connectors: they are not the original format/connector.

## Install (web flasher)

Board on USB-C to your computer, open
**https://mafarricos.github.io/muse-charm-diy/** in Chrome/Edge,
"Install firmware" and pick the port. Then pair in the Muse app
(Settings > Devices > Developer mode > Allow community devices) and
join 2.4 GHz Wi-Fi in Settings > Wi-Fi > Set up with phone (QR).
Before pairing, generate an SDK token at
https://gadgets.muse.ai/settings/sdk-tokens and give it to the board
over serial: `>sdk_token=YOUR_TOKEN` (replies `@sdk_token ok` and
reboots; stored in NVS, never in the repo). Tap = live voice call;
hold = voice note with pt-PT TTS.
Updates arrive on their own over OTA. Full guide for agents/humans:
[AGENTS.md](AGENTS.md).

## Why this repo exists

In the official SDK, push-to-talk sends the voice note, Muse
transcribes it and replies **in text/captions** — spoken replies are
not built in. The SDK does, however, expose a hook for exactly that:
`components/muse/muse_tts.h` defines a `muse_tts_provider_t`
(`start`/`read`/`state`/`cancel`) that receives each reply's text and
returns MP3; the decoder, speaker, volume and accompanying captions
are already wired up in `start_tts` in
`components/muse/muse_chat_session.cpp`. This repo implements that
provider with Google's free, keyless `translate_tts` endpoint.

## How it is organised (overlay, not a fork)

Instead of copying the whole SDK, this repo keeps only what is ours
and applies it over a clean SDK clone. Updating the SDK is therefore
`git pull` + reapply, and the difference from the official SDK reads
in minutes.

```
overlay/esp32/main/google_tts.c        TTS provider (fetch task + ring buffer)
overlay/esp32/main/google_tts.h
overlay/esp32/main/google_tts_text.c   chunking/URL (no ESP-IDF, host-testable)
overlay/esp32/main/google_tts_text.h
overlay/esp32/devices/sdkconfig.muse-charm-google-tts   enables TTS (pt-PT)
patches/0001-register-google-tts.patch 3 wiring points in the SDK:
                                       CMakeLists, Kconfig, registration in app_main
scripts/apply-overlay.sh               clones the SDK + copies overlay + applies patch
scripts/build-175c.sh                  builds/flashes for the 1.75C
tests/                                 host tests for the text logic
docs/checklist-chegada.md              what to test when the board arrives
secrets.example                        where the token lives (outside the repo)
```

## How the TTS works

1. Muse replies in text; the session calls `start(text)`.
2. The text is split into chunks of **≤180 characters** (the endpoint
   accepts ~200 per request), preferably cutting at sentence ends.
3. A dedicated task GETs each chunk:
   `https://translate.google.com/translate_tts?ie=UTF-8&client=tw-ob&tl=pt-PT&q=…`
   and pushes the MP3 into a 128 KB ring buffer in PSRAM.
4. The session reads the MP3 as it arrives and plays it on the
   speaker, with captions alongside. MP3 from consecutive chunks
   concatenates as a single stream.
5. If the fetch fails before any audio (no network, HTTP 429, etc.),
   the reply shows silently, as in the stock SDK. It never hangs.

### Enable / disable

- **On:** build with the `sdkconfig.muse-charm-google-tts` overlay
  (what `scripts/build-175c.sh` does by default).
- **Off:** `GOOGLE_TTS=0 scripts/build-175c.sh` builds the official
  SDK without voice, or drop the overlay from the `idf.py` command.
- **Live voice (experimental):** `REALTIME=1 scripts/build-175c.sh`
  adds the official `sdkconfig.muse-realtime-voice` overlay: tapping
  the button starts a live call with Muse's native voice, holding
  still sends a voice note (captions/TTS). Mic is off while Muse
  speaks; the call drops after 45 s of silence or 15 min.
- **Another language/voice:** `CONFIG_MUSE_GOOGLE_TTS_LANG` in the
  overlay (e.g. `"pt-BR"`). Verified 2026-12-19: `tl=pt-PT` returns a
  European voice distinct from `pt`/`pt-BR`.

## ⚠️ Privacy

With TTS on, **the full text of every Muse reply leaves the board to
Google** (that is how the endpoint works; no key or account, but there
is the IP and the text). Do not use it for replies with sensitive
data, and say so in the video if you show it. Without the overlay,
nothing leaves: replies stay as captions only.

## Known limits

- **Unofficial endpoint:** `translate_tts` is not a public Google
  API; it can change, rate-limit (HTTP 429) or disappear without
  notice. For serious use, the supported path would be Google Cloud
  TTS (key + billing) or ElevenLabs — both fit the same provider.
- **Latency:** one HTTPS request per ~180-character chunk; the first
  word typically comes 0.5–2 s after the reply arrives. Long replies
  start speaking before the rest arrives (streaming), but there may
  be pauses between chunks on weak networks.
- **Voice:** it is the Google Translate voice, not a premium natural
  voice; numbers, acronyms and mixed English may come out
  mispronounced. Asking for short replies ("answer in one sentence")
  helps a lot.
- **Push-to-talk only:** replies to typed turns (console) are not
  spoken — that is SDK behaviour, not this overlay's.
- **2.4 GHz Wi-Fi** and internet are needed for both Muse and TTS.

## Build and flash

Prerequisites: **ESP-IDF v6.0.3** (the version the SDK asks for;
others are not supported), a USB-C data cable and an **SDK token**
from [gadgets.muse.ai](https://gadgets.muse.ai/settings/sdk-tokens)
kept outside the repo (see `secrets.example`).

```sh
# 1. Install ESP-IDF v6.0.3 (once; SDK instructions)
git clone -b v6.0.3 --recursive https://github.com/espressif/esp-idf.git ~/esp/esp-idf-v6
~/esp/esp-idf-v6/install.sh esp32s3
. ~/esp/esp-idf-v6/export.sh        # in every new terminal

# 2. Clone the SDK and apply the overlay
scripts/apply-overlay.sh

# 3. Build for the 1.75C (with TTS)
scripts/build-175c.sh

# 4. Flash and watch the log (adjust the port)
scripts/build-175c.sh flash /dev/ttyACM0
```

Under the hood, the build is the SDK's manual command for this board
(`devices/README.md`: `sdkconfig.muse` +
`sdkconfig.muse-waveshare-s3-175c` overlays, "by hand"), with our
overlay last:

```sh
cd muse-gadget-sdk/esp32
idf.py -B build-175c-google-tts -DIDF_TARGET=esp32s3 \
  -DSDKCONFIG=build-175c-google-tts/sdkconfig \
  -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;devices/sdkconfig.muse;devices/sdkconfig.muse-waveshare-s3-175c;devices/sdkconfig.muse-charm-google-tts;$HOME/.config/muse-gadgets/sdkconfig.sdk_token" \
  build
```

No-build alternative: the SDK's **web flasher** flashes the official
firmware (no TTS) and handles the token — good for validating the
board and pairing before building the voice version.

## Pairing

1. In the Muse app: **Settings > Devices > Developer mode > Allow
   community devices**, then **Settings > Devices > Add Device**.
2. The gadget shows up as `MuseGadget-XXXXXX`; confirm on
   screen/button when asked and join your home Wi-Fi (2.4 GHz).
3. Top button (hold): records the voice note; release sends. The
   reply appears as captions and, with this overlay, is spoken.
4. Dragging up/down on the avatar changes the volume; zero = mute.

Never show the token in videos/screenshots. Firmware built with the
token contains it: do not share the `.bin` or the build folder.

## Validation status

- ✅ Text logic (UTF-8 chunking, URL) host-tested: `tests/run.sh` —
  all tests pass.
- ✅ `google_tts.c` passes syntax/type checking with stubs of the
  ESP-IDF/FreeRTOS APIs used.
- ✅ Endpoint confirmed live 2026-12-19: `tl=pt-PT` returns MP3
  (HTTP 200, `audio/mpeg`) with a voice distinct from `pt`/`pt-BR`.
- ✅ **Full build 2026-12-28** (ESP-IDF v6.0.3, SDK `cda38d4`,
  `REALTIME=1`): `muse-gadget.bin` 0x261000 bytes, 41% of the
  partition free, no token. Patch regenerated that day (the SDK
  still ships no built-in TTS provider: "the SDK ships none"; the
  native spoken path is the experimental live voice).
- ⏳ **Flash and test on the board** (arrived 2026-12-28): see
  `docs/checklist-chegada.md`.

## Licence

The overlay and scripts in this repo are our code, for Carlos's use.
The Muse Gadget SDK is Meta's, Apache-2.0, and is **not** included
here — it is cloned separately by `scripts/apply-overlay.sh`.

## Languages / translations (community)

The interface is in English by default; in Settings, "Language"
cycles EN + every language in `i18n/` and the choice is stored on the
board. Each language is an `i18n/<code>.txt` file (English text <TAB>
translation, in [status]/[messages]/[menu] sections); at build time,
`scripts/gen-i18n.py` (called by `scripts/apply-overlay.sh`) detects
the files, generates the tables and the registry — no C code touched.

To fix or improve: edit the language file and open a PR. Do not
change the left-hand side or the `%s`/`%d`. For a new language: copy
`i18n/pt-PT.txt` to `i18n/<code>.txt` (e.g. `es.txt`, `fr.txt`),
translate the right-hand side and open a PR — it enters the selector
automatically in the next firmware. Note: the font glyphs cover basic/
western Latin (accents such as ã ç õ í é à ú); characters outside
that (e.g. Cyrillic, CJK) render as boxes until there is a font for
them.

## Extras (offline commit 2026-12-29, to validate on the board)

Settings: All messages (push with captions+TTS, off by default),
Idle clock (on by default: dim pocket clock, relative to the screen
timeout, until the display turns off; SNTP time; 5 faces — Classic,
Digital, Minimal, Analog, Neon — in Settings > Display > Clock face,
under Idle clock, persisted; Touch to wake next to it, off by
default to keep the saving: on vetoes the battery display_pause/
CST9217 deep sleep so a tap always wakes through the clock/cover,
but CPU-low and Wi-Fi nap stay off while asleep on battery too —
that standby cost is the trade),
Night mode (22:00–07:00, half brightness, on by default), Beta updates
(`ota-beta.json`), Avatar reactions (shake=dizzy, sleepy Zzz,
tickle), background Timer, Reset settings (keeps
pairing/token/Wi-Fi/language), Flashlight, Noise meter, Steps,
Diagnostics, Breathing, Metronome, Motion radar (Wi-Fi CSI, only
while open). Gestures: vertical drag on the central/right avatar
area = volume with indicator (as in the SDK); swipe down from the
top edge (first 70 px) = tools drawer (tappable 3x3 app grid:
Flashlight, Noise, Steps, Breathing, Metronome, Radar, Diagnostics,
Timer, Apps), without touching the volume; Settings has a single
"Local apps" entry opening the same grid, no per-app settings rows;
swipe up or tap closes the tool and returns to the avatar. History:
last-reply tile (swipe left). Battery: time remaining.
Watchdogs on (windows from the official gadget profile); boot guard
off for now. Avatar sync (source "My Muse" by default; if the face
stays the built-in Jollybot, check Settings > Avatar > Source =
My Muse, then Refresh now with Wi-Fi/phone connected), offline notes (resend), AEC barge-in
(Settings > Sound > "Interrupt Muse (AEC)", **off by default**
until calibrated on this board; turn it on only to test), Wi-Fi video (Settings > Phone camera, SDK test
app) and UI theme enabled. BLE HID/mouse NOT included: it needs the
standalone BLE profile, which kills Wi-Fi/OTA/realtime and creates
bonding that then demands an encrypted link — real exclusive modes
would need separate firmware. Internet radio, weather and guest QR
were left out (no stream player/QR encoder/weather service for this
board in the SDK). Accelerometer in WASM apps: `accel` device
(see `apps/README.md`). Find my Charm: a "Find my Charm" message
with All messages on rings/flashes for 60 s. Sound/light patterns by
origin (the board has no vibration motor).

**32 MB partitions:** 6 MB OTA slots (`partitions_charm_32mb.csv`),
nvs/otadata at the same offsets. Existing boards need ONE USB flash
via the web flasher; installed apps/files are lost in that migration,
pairing/settings stay (without erasing flash). OTA as normal after
that. Beta channel: publish `ota-beta.json` + beta binary on Pages
(beta branch); stable stays `ota.json`.

---

## 👨‍💻 About Me & Acknowledgments

Hi, I'm **Carlos Correia**! I'm a tech enthusiast, geek, and developer who has always been passionate about the Android TV box ecosystem. For years, I have actively advocated for and recommended certified Google TV and Android TV devices to friends, family, and the community.

Building my own Muse Charm on the Waveshare ESP32-S3-Touch-AMOLED-1.75C motivated me to create this open repository — a thin, translatable overlay on the official Muse Gadget SDK, with a web flasher, OTA updates and practical extras, so anyone can build and maintain their own gadget.

### Support My Work:
If you find this project useful and want to support it:
- 📺 **Subscribe and check out my YouTube channel:** [@Carlos___Correia](https://www.youtube.com/@Carlos___Correia)
- ⭐ Star this repository and share it with the Muse Gadget community!

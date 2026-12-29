# Mini apps de comunidade — Muse Charm DIY

Apps WebAssembly para a sandbox «Run apps» do Muse Gadget SDK
(`esp32/components/muse_apps`, API 1.5 no pin `cda38d43` que este repo
fixa em `scripts/apply-overlay.sh`). O firmware já compila com apps
ligadas por omissão (`APPS=1` em `scripts/build-175c.sh`, que junta
`devices/sdkconfig.muse-apps`); é preciso ativar «Run apps» nas
Settings da placa.

Critério: funcionalidades práticas e úteis primeiro. Implementação
própria, limpa, inspirada nas ideias da comunidade — nenhum código de
terceiros foi copiado (ver «Licenças»).

## Catálogo

| App | O que faz | Permissões | Devices |
|---|---|---|---|
| `pomodoro` | 25 min de foco / 5 de pausa (15 a cada 4 ciclos); toque pausa/retoma, toque longo salta a fase, arrastar muda o foco (15/25/35/45); ciclos guardados | — | `vibration`, `speaker` (opcionais) |
| `nivel-bolha` | Nível de bolha com o acelerómetro, roll/pitch em graus, toque calibra o zero (guardado) | — | `accel` (obrigatório), `orientation` |
| `dados-moeda` | Dado 1–6 com pintas e moeda cara/coroa; toque ou abana a placa | — | `accel` (shake, opcional) |
| `cronometro` | Cronómetro com voltas (botão) e temporizador 1/5/10/15 min com vibração e apito | — | `vibration`, `speaker` (opcionais) |
| `metronomo` | 40–208 BPM, compassos 2/3/4/6, acento no primeiro tempo | — | `speaker` (opcional) |
| `simon` | Genius: repete a sequência de cores/sons, acelera e guarda o recorde | — | `speaker` (opcional) |
| `reflexos` | Tempo de reação: espera pelo verde e toca; guarda o melhor | — | — |

O manifesto de permissões de cada app vai dentro do próprio `.wasm`
(`GADGET_MANIFEST` no `app.c`) e está resumido em `catalog.json`.
Nenhuma app pede `chat.read`, `chat.send`, `files.home` nem
`files.gadget`: não leem o chat nem ficheiros. O estado guardado
(ciclos, recorde, calibração) usa `state_save`/`state_load`, que vive
na VM do Muse associada à placa.

## Compilar e empacotar

O compilador é o do SDK: Zig's clang via pacote `ziglang==0.17.1`
fixado com hashes em `sdk/zig.txt`, e o verificador é o `sdk/build.py`
do SDK (vendored, com a licença Apache-2.0 da Meta intacta), que
rejeita imports fora da API, manifestos inválidos e módulos >256 KB —
as mesmas verificações que a placa faz.

```sh
python3 -m venv ~/gadget-venv
~/gadget-venv/bin/pip install --require-hashes -r apps/sdk/zig.txt
PYTHON=~/gadget-venv/bin/python bash apps/build-all.sh        # todas
PYTHON=~/gadget-venv/bin/python bash apps/build-all.sh pomodoro
```

Cada app fica em `apps/<nome>/app.wasm`.

## Instalar na placa

Com a placa ligada por USB e firmware com apps, a partir de um clone
do SDK (o `apply-overlay.sh` cria `./muse-gadget-sdk`):

```sh
cd muse-gadget-sdk/esp32
python3 tools/muse/app.py --install-file ../../apps/pomodoro/app.wasm
python3 tools/muse/app.py --list
python3 tools/muse/app.py --run pomodoro
```

Ou, sem cabo, pedindo ao Muse da placa para instalar a partir da VM
(`app.install`), depois de lá pôr o `.wasm`. As apps instaladas
aparecem no launcher «Apps» nas Settings.

## O que a API permite — e o que não permite

Confirmado no `gadget.h` do pin (API 1.5): widgets LVGL via `ui_*`,
canvas `cv_*`, touch/gestos/botões, timers, `sys_random`, estado
persistente na VM, e devices por nome com `dev_find`/`dev_open`/
`dev_take`/`dev_call` — incluindo `accel` (x/y/z em g, eventos
tap/double-tap/shake/face up/down/tilt), `orientation`
(roll/pitch/yaw + quaternion), `gyro`, `steps`, `battery`,
`vibration` e `speaker` (tons). Som de amostras (`snd_play`) existe
desde a 1.5.

Não existe na API: HID/BLE (gamepad, clicker, jiggler), GPS/bússola,
nem acesso direto a GPIO. Essas ideias precisam de host functions
novas no firmware (componente `muse_apps` do SDK) — ficam como
proposta, não foram simuladas.

### Lista de ideias avaliada

| Ideia | Dá com a API atual? | Estado |
|---|---|---|
| Pomodoro, cronómetro, temporizador, nível de bolha, dados, moeda, metrónomo | Sim | **Feitas** |
| Simon/Genius, reflexos | Sim | **Feitas** |
| Snow Globe (física ao abanar/inclinar) | Sim: `accel` + canvas | Próxima ronda |
| Tamagotchi (fome/tédio/sujidade/sono, virar para dormir) | Sim: `state_*` + `accel` face-down + timers | Próxima ronda |
| Radar Dragon Ball (bip, zoom, sem GPS) | Sim como brincadeira visual/sonora; sem posição real | Próxima ronda |
| Slot machine, GYRE, runner, flappy, snake, equilíbrio, 2048, invaders, tetris, pong | Sim: canvas/widgets + touch (+ `accel` no equilíbrio) | Próxima ronda, por prioridade |
| Ruído (gerador de ruído) | Parcial: `snd_play` toca amostras de ficheiro; gerar ruído contínuo pede ficheiro `.raw` junto à app | Avaliar |
| HID gamepad/media/clicker/jiggler, gamepad BLE por inclinação | **Não**: sem HID/BLE na API | Precisa de firmware novo |

## Licenças

- As apps em `apps/<nome>/` e `apps/common.h`: implementação própria
  para este repo, mesma licença do repo.
- `apps/sdk/gadget.h`, `apps/sdk/build.py`, `apps/sdk/zig.txt`:
  cópias do Muse Gadget SDK da Meta, Apache-2.0, cabeçalhos intactos,
  pin `cda38d43`. Ao subir o `SDK_PIN`, refrescar estes três ficheiros
  e recompilar.
- Ideias da comunidade (fabioc-aloha/muse-gadget-mods, Tamagooshi e
  outros catálogos) serviram de inspiração de funcionalidades; nenhum
  código foi copiado, por isso não há licenças de terceiros a incluir.

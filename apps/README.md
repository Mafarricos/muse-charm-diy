# Mini apps de comunidade — Muse Charm DIY

Apps WebAssembly para a sandbox «Run apps» do Muse Gadget SDK
(`esp32/components/muse_apps`, API 1.5 no pin `cda38d43` que este repo
fixa em `scripts/apply-overlay.sh`). O firmware já compila com apps
ligadas por omissão (`APPS=1` em `scripts/build-175c.sh`, que junta
`devices/sdkconfig.muse-apps`); é preciso ativar «Run apps» nas
Settings da placa. As mini apps abrem pelo tile **Apps** da gaveta
de ferramentas e pela entrada **«Apps locais»** nas Definições.
Cada app tem pasta com `manifest.json` (nome, descrição, permissões
`requires`/`uses`, formato do catálogo da main) e fonte `app.c` com o
manifesto embebido que o build verifica. Apps, vídeo e HID são modos
exclusivos: nunca em simultâneo. O `apps/timer/manifest.json` vindo
do pacote de extras do firmware corresponde ao temporizador que vive
dentro do `cronometro`.

Critério: funcionalidades práticas e úteis primeiro, depois a lista
completa de ideias da comunidade e ideias próprias adicionais.
Implementação própria, limpa — nenhum código de terceiros foi copiado
(ver «Licenças»).

> **Limite de hardware:** a Waveshare ESP32-S3-Touch-AMOLED-1.75C
> **não tem motor de vibração**, apesar de a API WASM expor o device
> `vibration`. Nesta placa nenhum aviso depende de vibração: os
> alertas são sempre som (`speaker`) e luz/texto no ecrã. Onde o
> código chama `vibration`, é opcional e só tem efeito em placas que
> tenham motor.

## Catálogo — primeiro conjunto prático

| App | O que faz | Devices |
|---|---|---|
| `pomodoro` | 25 min de foco e 5 de pausa (15 a cada 4 ciclos); toque pausa/retoma, arrastar muda a duração do foco, ciclos guardados. Aviso com som e ecrã. | `vibration`, `speaker` |
| `nivel-bolha` | Nível de bolha com o acelerómetro, graus de roll/pitch e calibração do zero guardada. | `accel` (obrigatório); `orientation` |
| `dados-moeda` | Dado de 6 faces com pintas e moeda cara/coroa; toque ou abana a placa para lançar. | `accel` |
| `cronometro` | Cronómetro com voltas e temporizador com presets de 1/5/10/15 min; aviso com som e ecrã no fim. | `vibration`, `speaker` |
| `metronomo` | 40 a 208 BPM, compassos 2/3/4/6 com acento no primeiro tempo, som e pulso visual. | `speaker` |
| `simon` | Repete a sequência de cores e sons; acelera a cada nível e guarda o recorde. | `speaker` |
| `reflexos` | Espera pelo verde e toca; mede o tempo de reação e guarda o melhor. | — |

## Catálogo — resto da lista da comunidade

| App | O que faz | Devices |
|---|---|---|
| `snow-globe` | Globo de neve com ~120 flocos: a gravidade segue a inclinação da placa e abanar levanta a neve. | `accel` (obrigatório) |
| `tamagotchi` | Bichinho virtual com fome, tédio, sujidade e sono guardados; alimentar, brincar, limpar e virar a placa para baixo para dormir. | `accel`, `speaker`, `vibration` |
| `radar-dragonball` | Radar circular estilo Dragon Ball com varrimento, bip e zoom; brincadeira visual, sem GPS nem posição real. | `speaker` |
| `slot-machine` | Caça-níqueis de 3 rolos com créditos guardados e tabela de prémios; toque gira. | `speaker`, `vibration` |
| `gyre` | Shooter circular: nave no centro, inimigos vêm da borda, tocar/arrastar aponta e dispara; recorde guardado. | `speaker`, `vibration` |
| `runner` | Corredor infinito: toque salta (duplo salto), obstáculos, velocidade crescente e recorde guardado. | `speaker` |
| `flappy` | Pássaro entre canos: toque bate a asa, um ponto por cano, recorde guardado. | `speaker` |
| `equilibrio` | Bola a equilibrar com o acelerómetro até ao alvo; pontos, tempo extra e recorde guardado. Aviso com som e ecrã. | `accel` (obrigatório); `speaker`, `vibration` |
| `snake` | Cobra clássica em grelha 16x16, gestos ou toque nos lados, recorde guardado. | `speaker` |
| `pong` | Pong contra IA: arrasta a raquete na vertical, primeiro a 7 ganha. | `speaker` |
| `invaders` | Invasores a descer e a disparar; arrasta a nave, tiro automático, vidas, níveis e recorde guardado. | `speaker`, `vibration` |
| `jogo-2048` | 2048 clássico: desliza para fundir peças, pontos e recorde guardado. | `speaker` |
| `tetris` | Tetris 10x20 com saco de 7, peça seguinte e fantasma, linhas, níveis e recorde guardado. | `speaker` |
| `ruido` | Ruído branco, rosa e castanho gerado na app em loop contínuo, volume e temporizador de desligar. | `speaker` |

## Catálogo — ideias novas além da lista

| App | O que faz | Devices |
|---|---|---|
| `respirar` | Respiração guiada com círculo a expandir/contrair e padrões 4-4-6, caixa e 4-7-8; aviso com som e ecrã. Ideia nova. | `speaker`, `vibration` |
| `passos` | Contador de passos com meta diária ajustável e total do dia guardado. Ideia nova. | `steps` (obrigatório); `speaker`, `vibration` |
| `bola-magica` | Bola mágica em pt-PT: pensa na pergunta, abana a placa ou toca. Ideia nova. | `accel`, `speaker` |
| `tabata` | HIIT por intervalos com presets, rondas e aviso com som e ecrã nas transições. Ideia nova. | `vibration`, `speaker` |
| `morse` | Treino de Morse: ouvir e escolher a letra, e chave de toque curto/longo que descodifica. Ideia nova. | `speaker`, `vibration` |
| `sismografo` | Gráfico ao vivo da magnitude do acelerómetro com pico da sessão e limiar de tremor. Ideia nova. | `accel` (obrigatório); `speaker`, `vibration` |
| `lanterna` | Lanterna de ecrã branco, âmbar e vermelho noturno com níveis de brilho. Ideia nova. | — |
| `roda-decisoes` | Roda de decisões com conjuntos pré-definidos; toque gira, toque longo muda o conjunto. Ideia nova. | `speaker`, `vibration` |

O manifesto de permissões de cada app vai dentro do próprio `.wasm`
(`GADGET_MANIFEST` no `app.c`) e está resumido em `catalog.json`
(consistência verificada por `test_catalog.py`). Nenhuma app pede
`chat.read`, `chat.send`, `files.home` nem `files.gadget`: não leem o
chat nem ficheiros. O estado guardado (recordes, créditos, meta,
necessidades do bichinho) usa `state_save`/`state_load`, que vive na
VM do Muse associada à placa.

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
python3 apps/test_catalog.py                                  # catálogo
```

Cada app fica em `apps/<nome>/app.wasm` e é copiada para
`apps/<nome>.wasm`, o caminho que o `catalog.json` da main anuncia
à placa. Os `.wasm` são artefactos de build (gitignored); publicar o
catálogo na placa pede os binários compilados nesse caminho.

O catálogo que a placa lê é `apps/catalog-manifest.json` +
`apps/wasm-b64/<id>.b64`, gerado de `apps/catalog.json` (fonte dos
nomes PT `name` e EN `name_en`, `api`, `permissions` e
`requires`/`uses`) com:

```sh
python3 scripts/gen-catalog-manifest.py
```

Sem `.wasm` locais, o gerador usa os `.b64` committados e verifica-os
contra o manifesto anterior (falha se divergirem); com `.wasm`,
reescreve os `.b64`. Nomes com dupla codificação UTF-8 fazem o gerador
falhar — corrigem-se em `catalog.json`, nunca com reparação silenciosa
no gerador. Depois de mexer em código/`i18n_table.h` das apps, o
`wasm-b64` servido só muda com `build-all.sh` + este gerador.

## Instalar na placa

Com a placa ligada por USB e firmware com apps, a partir de um clone
do SDK (o `apply-overlay.sh` cria `./muse-gadget-sdk`):

```sh
cd muse-gadget-sdk/esp32
python3 tools/muse/app.py --install-file ../../apps/pomodoro/app.wasm
python3 tools/muse/app.py --list
python3 tools/muse/app.py --run pomodoro
```

Ou, sem cabo, pedindo ao Muse da placa por voz/chat («instala a app
Pomodoro do catálogo») ou via `app.install` a partir da VM, depois de
lá pôr o `.wasm`. As apps instaladas abrem pelo tile Apps da gaveta
de ferramentas e por «Apps locais» nas Definições.

## O que a API permite — e o que não permite

Confirmado no `gadget.h` do pin (API 1.5): widgets LVGL via `ui_*`,
canvas `cv_*`, touch/gestos/botões, timers, `sys_random`, estado
persistente na VM, e devices por nome com `dev_find`/`dev_open`/
`dev_take`/`dev_call` — incluindo `accel` (x/y/z em g, eventos
tap/double-tap/shake/face up/down/tilt), `orientation`
(roll/pitch/yaw + quaternion), `gyro`, `steps`, `battery`,
`vibration` e `speaker` (tons). Som de amostras (`snd_play`, int16
mono a 16 kHz gerado na app) existe desde a 1.5 — é assim que o
`ruido` gera branco/rosa/castanho sem ficheiros.

Não existe na API: HID/BLE (gamepad, clicker, jiggler), GPS/bússola,
nem acesso direto a GPIO. E a placa 1.75C não tem motor de vibração
(ver nota no topo).

### Lista de ideias avaliada

| Ideia | Dá com a API atual? | Estado |
|---|---|---|
| Pomodoro, cronómetro, temporizador, nível de bolha, dados, moeda, metrónomo, Simon, reflexos | Sim | **Feitas** |
| Snow Globe, Tamagotchi, radar Dragon Ball, slot machine, GYRE, runner, flappy, snake, equilíbrio, 2048, invaders, tetris, pong | Sim | **Feitas** |
| Ruído branco/rosa/castanho | Sim: amostras geradas na app via `snd_play` | **Feita** |
| Respirar guiado, passos com meta, bola mágica, Tabata, Morse, sismógrafo, lanterna, roda de decisões | Sim | **Feitas** (ideias novas) |
| HID gamepad/media/clicker/jiggler, gamepad BLE por inclinação | **Não**: sem HID/BLE na API | Precisa de firmware novo (host functions no componente `muse_apps`); proposta, não simulado |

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

## Línguas / Languages

Apps follow the system language via host `sys_info(INFO_LANGUAGE)`
(packed 2-letter code). English is the source and fallback; pt-PT is
guaranteed. Strings in code are English keys wrapped in `T("...")`.
To add a language: copy `apps/i18n/pt-PT.txt` to `apps/i18n/<code>.txt`,
translate the right-hand side, run `python3 apps/i18n/gen.py`, then
`bash apps/build-all.sh`. Missing entries stay English.

**[English](README.md)** · Português (pt-PT)

# Muse Charm DIY — Waveshare ESP32-S3-Touch-AMOLED-1.75C com voz (Google TTS)

Projeto para transformar a placa **Waveshare ESP32-S3-Touch-AMOLED-1.75C**
(ESP32-S3R8, AMOLED redondo 1,75" 466×466 touch, caixa CNC de alumínio,
dual-microfone com cancelamento de eco, altifalante, IMU QMI8658,
AXP2101, bateria MX1.25) num "Muse Charm" caseiro, usando o
[Muse Gadget SDK oficial](https://github.com/facebookincubator/muse-gadget-sdk)
e acrescentando-lhe **resposta falada** via Google Translate TTS.

## Comprar a placa

Placa completa, com bateria incluída (a que foi mandada vir):
AliExpress https://a.aliexpress.com/_bM3FCIQC ou Mauser (Waveshare
33691) https://mauser.pt/095-9590/waveshare-33691-kit-desenvolvimento-esp32-s3-com-ecra-amoled-1-75
Alternativa Amazon: https://link.amazon/B05M6wA8R — aí a bateria
compra-se à parte. Sem bateria funciona ligada por USB-C. Formato exato da
bateria original: **702530** (30×25×7 mm), 3,7V 500mAh, conector
MX1.25 / 1,25-2P. Antes de fechar a caixa, confirmar a polaridade
(vermelho no + da placa); há baterias MX1.25 com os fios trocados.
Atenção a formatos parecidos (ex.: 602040) e a conectores JST 2.0:
não são o formato/conector originais.

## Instalar (flashador web)

Placa por USB-C ao computador, abrir
**https://mafarricos.github.io/muse-charm-diy/** em Chrome/Edge,
«Instalar firmware» e escolher a porta. Depois emparelhar na app Muse
(Settings > Devices > Developer mode > Allow community devices) e
ligar o Wi-Fi 2,4 GHz em Settings > Wi-Fi > Set up with phone (QR).
Antes de emparelhar, gerar o token do SDK em
https://gadgets.muse.ai/settings/sdk-tokens e dá-lo à placa por
serial: `>sdk_token=O_TEU_TOKEN` (responde `@sdk_token ok` e reinicia;
fica na NVS, nunca no repo). Toque = chamada de voz ao vivo; segurar
= nota de voz com TTS pt-PT.
Updates chegam sozinhos por OTA. Guia completo para agentes/humanos:
[AGENTS.md](AGENTS.md).

## Porquê este repo existe

No SDK oficial, o push-to-talk envia a nota de voz, o Muse transcreve e
responde **em texto/legendas** — a resposta falada não é de origem. O SDK
expõe, porém, um hook próprio para isso: `components/muse/muse_tts.h`
define um `muse_tts_provider_t` (`start`/`read`/`state`/`cancel`) que
recebe o texto de cada resposta e devolve MP3; o descodificador, o
altifalante, o volume e as legendas a acompanhar já estão ligados no
`start_tts` de `components/muse/muse_chat_session.cpp`. Este repo
implementa esse provider com o endpoint gratuito e sem chave
`translate_tts` da Google.

## Como está organizado (overlay, não fork)

Em vez de copiar o SDK inteiro, este repo guarda só o que é nosso e
aplica-o sobre um clone limpo do SDK. Assim, atualizar o SDK é
`git pull` + reaplicar, e a diferença face ao oficial lê-se em minutos.

```
overlay/esp32/main/google_tts.c        provider TTS (tarefa de fetch + ring buffer)
overlay/esp32/main/google_tts.h
overlay/esp32/main/google_tts_text.c   chunking/URL (sem ESP-IDF, testável no host)
overlay/esp32/main/google_tts_text.h
overlay/esp32/devices/sdkconfig.muse-charm-google-tts   liga o TTS (pt-PT)
patches/0001-register-google-tts.patch 3 pontos de ligação no SDK:
                                       CMakeLists, Kconfig, registo no app_main
scripts/apply-overlay.sh               clona o SDK + copia overlay + aplica patch
scripts/build-175c.sh                  compila/grava para a 1.75C
tests/                                 testes de host da lógica de texto
docs/checklist-chegada.md              o que testar quando a placa chegar
secrets.example                        onde vive o token (fora do repo)
```

## Como o TTS funciona

1. O Muse responde em texto; a sessão chama `start(texto)`.
2. O texto é partido em pedaços de **≤180 caracteres** (o endpoint aceita
   ~200 por pedido), cortando preferencialmente no fim de frases.
3. Uma tarefa própria faz GET a cada pedaço:
   `https://translate.google.com/translate_tts?ie=UTF-8&client=tw-ob&tl=pt-PT&q=…`
   e empurra o MP3 para um ring buffer de 128 KB em PSRAM.
4. A sessão lê o MP3 à medida que chega e toca-o no altifalante, com as
   legendas a acompanhar. MP3 de pedaços consecutivos concatena-se como
   um stream só.
5. Se o fetch falhar antes de haver áudio (sem rede, HTTP 429, etc.), a
   resposta aparece em silêncio, como no SDK de origem. Nunca fica preso.

### Ativar / desativar

- **Ligado:** compilar com o overlay `sdkconfig.muse-charm-google-tts`
  (é o que `scripts/build-175c.sh` faz por omissão).
- **Desligado:** `GOOGLE_TTS=0 scripts/build-175c.sh` compila o SDK
  oficial sem voz, ou retirar o overlay do comando `idf.py`.
- **Live voice (experimental):** `REALTIME=1 scripts/build-175c.sh`
  junta o overlay oficial `sdkconfig.muse-realtime-voice`: toque no
  botão inicia chamada ao vivo com voz nativa do Muse, segurar
  continua nota de voz (legendas/TTS). Mic desligado enquanto o Muse
  fala; chamada cai após 45 s de silêncio ou 15 min.
- **Outra língua/voz:** `CONFIG_MUSE_GOOGLE_TTS_LANG` no overlay
  (ex.: `"pt-BR"`). Verificado a 2026-12-19: `tl=pt-PT` devolve uma voz
  europeia distinta de `pt`/`pt-BR`.

## ⚠️ Privacidade

Com o TTS ligado, **o texto completo de cada resposta do Muse sai da
placa para a Google** (é assim que o endpoint funciona; não há chave nem
conta, mas há o IP e o texto). Não uses isto para respostas com dados
sensíveis, e diz isso no vídeo se o mostrares. Sem o overlay, nada sai:
as respostas ficam só em legendas.

## Limites conhecidos

- **Endpoint não oficial:** `translate_tts` não é uma API pública da
  Google; pode mudar, limitar (HTTP 429) ou desaparecer sem aviso. Para
  uso a sério, o caminho suportado seria Google Cloud TTS (com chave e
  faturação) ou ElevenLabs — ambos cabem no mesmo provider.
- **Latência:** há um pedido HTTPS por pedaço de ~180 caracteres; a
  primeira palavra demora tipicamente 0,5–2 s depois de a resposta
  chegar. Respostas longas começam a falar antes de o resto chegar
  (streaming), mas pode haver pausas entre pedaços em redes fracas.
- **Voz:** é a voz do Google Translate, não uma voz natural premium;
  números, siglas e inglês misturado podem sair mal pronunciados.
  Pedir respostas curtas ("responde numa frase") ajuda muito.
- **Só push-to-talk:** respostas a turnos escritos (consola) não são
  faladas — é o comportamento do SDK, não deste overlay.
- **Wi-Fi 2,4 GHz** e internet são precisos tanto para o Muse como
  para o TTS.

## Compilar e gravar

Pré-requisitos: **ESP-IDF v6.0.3** (a versão que o SDK pede; outras não
são suportadas), cabo USB-C de dados e um **token do SDK** de
[gadgets.muse.ai](https://gadgets.muse.ai/settings/sdk-tokens)
guardado fora do repo (ver `secrets.example`).

```sh
# 1. Instalar o ESP-IDF v6.0.3 (uma vez; instruções do SDK)
git clone -b v6.0.3 --recursive https://github.com/espressif/esp-idf.git ~/esp/esp-idf-v6
~/esp/esp-idf-v6/install.sh esp32s3
. ~/esp/esp-idf-v6/export.sh        # em cada terminal novo

# 2. Clonar o SDK e aplicar o overlay
scripts/apply-overlay.sh

# 3. Compilar para a 1.75C (com TTS)
scripts/build-175c.sh

# 4. Gravar e ver o log (ajusta a porta)
scripts/build-175c.sh flash /dev/ttyACM0
```

Por baixo, a compilação é o comando manual do SDK para esta placa
(`devices/README.md`: overlays `sdkconfig.muse` +
`sdkconfig.muse-waveshare-s3-175c`, "by hand"), com o nosso overlay no
fim:

```sh
cd muse-gadget-sdk/esp32
idf.py -B build-175c-google-tts -DIDF_TARGET=esp32s3 \
  -DSDKCONFIG=build-175c-google-tts/sdkconfig \
  -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;devices/sdkconfig.muse;devices/sdkconfig.muse-waveshare-s3-175c;devices/sdkconfig.muse-charm-google-tts;$HOME/.config/muse-gadgets/sdkconfig.sdk_token" \
  build
```

Alternativa sem compilar: o **web flasher** do SDK grava o firmware
oficial (sem TTS) e trata do token — bom para validar a placa e o
emparelhamento antes de compilar a versão com voz.

## Emparelhar

1. Na app Muse: **Settings > Devices > Developer mode > Allow community
   devices**, depois **Settings > Devices > Add Device**.
2. O gadget aparece como `MuseGadget-XXXXXX`; confirma no ecrã/botão
   quando ele pedir e liga-o ao Wi-Fi de casa (2,4 GHz).
3. Botão de cima (segurar): grava a nota de voz; largar envia. A
   resposta aparece em legendas e, com este overlay, é falada.
4. Arrastar para cima/baixo no avatar muda o volume; zero = mudo.

Nunca mostres o token em vídeo/prints. Um firmware compilado com o
token contém-no: não partilhes o `.bin` nem a pasta de build.

## Estado de validação

- ✅ Lógica de texto (chunking UTF-8, URL) testada no host:
  `tests/run.sh` — todos os testes passam.
- ✅ `google_tts.c` passa verificação de sintaxe/tipos com stubs das
  APIs ESP-IDF/FreeRTOS usadas.
- ✅ Endpoint confirmado ao vivo a 2026-12-19: `tl=pt-PT` devolve MP3
  (HTTP 200, `audio/mpeg`) com voz distinta de `pt`/`pt-BR`.
- ✅ **Compilação completa a 2026-12-28** (ESP-IDF v6.0.3, SDK
  `cda38d4`, `REALTIME=1`): `muse-gadget.bin` 0x261000 bytes, 41% da
  partição livre, sem token. Patch regenerado nesse dia (o SDK
  continua sem provider TTS de origem: "the SDK ships none"; a via
  nativa falada é a live voice experimental).
- ⏳ **Gravar e testar na placa** (chegou a 2026-12-28): ver
  `docs/checklist-chegada.md`.

## Licença

O overlay e os scripts deste repo são código nosso, para uso do Carlos.
O Muse Gadget SDK é da Meta, Apache-2.0, e **não** está incluído aqui —
é clonado à parte por `scripts/apply-overlay.sh`.

## Línguas / traduções (comunidade)

A interface vem em inglês por omissão; nas Settings, «Língua» circula
EN + todas as línguas em `i18n/` e a escolha fica guardada na placa.
Cada língua é um ficheiro `i18n/<código>.txt` (texto inglês <TAB>
tradução, por secções [status]/[messages]/[menu]); no build,
`scripts/gen-i18n.py` (chamado por `scripts/apply-overlay.sh`) deteta
os ficheiros, gera as tabelas e o registo — sem tocar em código C.

Para corrigir ou melhorar: editar o ficheiro da língua e abrir PR.
Não mudar o lado esquerdo nem os `%s`/`%d`. Para uma língua nova:
copiar `i18n/pt-PT.txt` para `i18n/<código>.txt` (ex.: `es.txt`,
`fr.txt`), traduzir o lado direito e abrir PR — entra no seletor
automaticamente no próximo firmware. Nota: os glifos da fonte cobrem
o latim básico/ocidental (acentos como ã ç õ í é à ú); caracteres fora
disso (ex.: cirílico, CJK) saem como caixas até haver fonte para eles.


## Extras (commit offline 2026-12-29, por validar na placa)

Settings: All messages (push com legendas+TTS, desligado por omissão),
Idle clock (ligado por omissão: relógio de bolso esbatido, relativo ao
timeout, até o ecrã apagar; hora SNTP; 5 faces — Clássico, Digital,
Minimal, Analógico, Neon — em Definições > Ecrã > Face do relógio, por
baixo do relógio em repouso, persistente; Acordar ao toque ao lado,
desligado por omissão para manter a poupança: ligado veta a
poupança display_pause/deep sleep CST9217 na bateria para o toque
acordar sempre através do relógio/cover, mas CPU-low e Wi-Fi nap
também ficam desligados a dormir na bateria — é esse o custo em
standby), Night mode (22h–7h, metade do brilho, ligado por omissão), Beta updates
(`ota-beta.json`), Avatar reactions (abanar=tonto, sonolento Zzz,
cócegas), Timer em segundo plano, Reset settings (mantém
emparelhamento/token/Wi-Fi/língua), Flashlight, Noise meter, Steps,
Diagnostics, Breathing, Metronome, Motion radar (Wi-Fi CSI, só
aberto). Gestos: arrastar vertical na zona central/direita do avatar
= volume com indicador (como no SDK); swipe para baixo a partir da
borda superior (primeiros 70 px) = gaveta de ferramentas (grelha
3x3 tocável: Lanterna, Ruído, Passos, Respiração, Metrónomo, Radar,
Diagnóstico, Temporizador, Apps), sem tocar no volume; nas
Definições há uma única entrada «Apps locais» que abre a mesma
grelha, sem cada app solta na listagem; swipe para cima ou toque fecha a ferramenta e volta ao
avatar. Histórico:
tile de última resposta (swipe esquerda). Bateria: tempo restante.
Watchdogs ligados (janelas do perfil gadget oficial); boot guard
desligado por agora. Avatar sync (fonte «O meu Muse» por omissão; se
a cara ficar o Jollybot incorporado, confirmar Definições > Avatar >
Fonte = O meu Muse e «Atualizar agora» com Wi-Fi/telemóvel ligados), notas offline (resend), AEC
barge-in (Definições > Som > «Interromper o Muse (AEC)», **desligado
por omissão** até calibrar nesta placa; ligar só para testar), vídeo Wi-Fi (Settings > Phone camera,
app de testes do SDK) e tema UI ligados. HID/rato BLE NÃO: exige o
perfil BLE standalone, que mata Wi-Fi/OTA/realtime e cria bonding
que depois exige link encriptado — modos exclusivos a sério pediam
firmware separado. Rádio internet, meteorologia e QR de convidados
ficaram de fora (sem player de streams/encoder QR/serviço de tempo
nesta placa no SDK). Acelerómetro nas apps WASM: device `accel`
(ver `apps/README.md`). Encontrar o Charm: mensagem «Find my Charm»
com All messages ligado toca/flasha 60 s. Padrões de som/luz por
origem (a placa não tem motor de vibração).

**Partições 32 MB:** slots OTA de 6 MB (`partitions_charm_32mb.csv`),
nvs/otadata nos mesmos offsets. Quem já tem a placa precisa de UMA
gravação USB pelo flashador web; apps/ficheiros instalados perdem-se
nessa migração, emparelhamento/definições ficam (sem apagar flash).
Depois, OTA normal. Canal beta: publicar `ota-beta.json` + binário
beta no Pages (branch beta); estável continua `ota.json`.

---

## 👨‍💻 Sobre o Autor & Agradecimentos

Olá, sou o **Carlos Correia**! Sou entusiasta de tecnologia e programador, apaixonado pelo ecossistema Android TV e Google TV. Construir o meu próprio Muse Charm na Waveshare ESP32-S3-Touch-AMOLED-1.75C motivou-me a criar este repositório aberto — um overlay fino e traduzível sobre o SDK oficial Muse Gadget, com flashador web, atualizações OTA e extras práticos, para qualquer pessoa construir e manter o seu próprio gadget.

### Apoie o Projeto:
- 📺 **Subscreva o meu canal no YouTube:** [@Carlos___Correia](https://www.youtube.com/@Carlos___Correia)
- ⭐ Deixe uma estrela neste repositório e partilhe-o com a comunidade Muse Gadget!

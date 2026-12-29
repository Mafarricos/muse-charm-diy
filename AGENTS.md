# AGENTS.md — ajudar a instalar o Muse Charm DIY

README por defeito em inglês ([README.md](README.md)), versão
portuguesa em [README.pt-PT.md](README.pt-PT.md); flashador web
EN/PT (inglês por omissão, seletor guarda a escolha).

Guia para um agente (ou humano) instalar este firmware numa Waveshare
ESP32-S3-Touch-AMOLED-1.75C. Segue por esta ordem; não saltes verificações.

## O que é

Overlay fino sobre o Muse Gadget SDK oficial (clonado em cada build,
versão fixada em `scripts/apply-overlay.sh` — `SDK_PIN`). Acrescenta:
chamada de voz ao vivo (toque), nota de voz com Google TTS pt-PT
(segurar), portal Wi-Fi pelo telemóvel e OTA própria via GitHub Pages.
O firmware publicado NÃO leva token do SDK; o emparelhamento faz-se na
app Muse depois de gravar.

## Comprar a placa

Placa completa com bateria: AliExpress
https://a.aliexpress.com/_bM3FCIQC ou Mauser (Waveshare 33691)
https://mauser.pt/095-9590/waveshare-33691-kit-desenvolvimento-esp32-s3-com-ecra-amoled-1-75
Alternativa Amazon https://link.amazon/B05M6wA8R, com a bateria à
parte. Sem bateria funciona por USB-C. Formato exato original: 702530 (30×25×7 mm), 3,7V 500mAh,
conector MX1.25 / 1,25-2P. Confirmar a polaridade antes de fechar
a caixa (vermelho no +). Formatos parecidos (ex.: 602040) e
conectores JST 2.0 não são os originais.

## Instalação (caminho preferido: flashador web)

1. Placa ligada ao computador por USB-C.
2. Abrir https://mafarricos.github.io/muse-charm-diy/ em Chrome ou
   Edge no computador (Web Serial não existe no telemóvel/Safari).
3. «Instalar firmware», escolher a porta série da placa, confirmar.
   Apagar a flash quando perguntado é seguro numa placa nova.
4. Depois de gravar, a placa reinicia com a UI do Muse.

Se o flashador não vir a porta: trocar cabo USB (tem de ser de dados),
outra porta USB, e no Windows confirmar no Gestor de Dispositivos que
aparece uma porta COM (ESP32-S3 usa USB nativo; não precisa de driver
CH340). Se a placa não entrar em modo de gravação, segurar BOOT ao
ligar o USB e tentar outra vez.

## Token do SDK (obrigatório para emparelhar)

Cada gadget precisa de um token do SDK, mesmo os caseiros:

1. Ir a https://gadgets.muse.ai/settings/sdk-tokens (Account > SDK
   tokens), ler os Gadget SDK Terms e gerar um token.
2. Este firmware é publicado SEM token. Dar o token à placa depois de
   gravar: no próprio flashador web, secção «2. Dar o token do SDK à
   placa» — colar o token e enviar (vai do browser para a placa por
   USB, sem servidor). Alternativa manual: terminal série a 115200,
   enviar a linha `>sdk_token=O_TEU_TOKEN`. A placa responde
   `@sdk_token ok` e reinicia com ele guardado na NVS.
3. Só depois emparelhar na app Muse (Settings > Devices > Developer
   mode > Allow community devices > Add Device). Sem token, o
   emparelhamento não avança.
4. O token é um identificador da tua conta: nunca o metas no repo,
   num firmware partilhado nem em screenshots. Se vazar, revoga em
   gadgets.muse.ai, gera outro, repete o passo 2 e emparelha de novo
   (segurar o botão 5 s e emparelhar na app).

## Emparelhamento e Wi-Fi

1. App Muse > Settings > Devices > Developer mode > Allow community
   devices > Add Device, e seguir o emparelhamento (token do SDK de
   gadgets.muse.ai quando pedido; nunca o metas no repo nem no
   firmware publicado).
2. Wi-Fi só 2,4 GHz. Na placa: Settings > Wi-Fi > Set up with phone,
   ler o QR com o telemóvel, escolher a rede, e confirmar «Join
   network» no ecrã da placa. Alternativa: teclado no ecrã.
3. Redes conhecidas ficam guardadas; a placa liga-se sozinha à que
   estiver ao alcance.

## Verificar que ficou bem

- Toque no botão: inicia chamada de voz ao vivo (voz oficial, à vez;
  outro toque desliga; cai após 45 s de silêncio ou 15 min).
- Segurar o botão, falar, largar: nota de voz; resposta em legendas
  e lida em pt-PT pelo Google TTS (o texto sai para a Google; sem
  token/chave).
- OTA: com Wi-Fi, a placa consulta
  https://mafarricos.github.io/muse-charm-diy/ota.json (ao arrancar,
  após ~1 min, e diariamente) e instala sozinha uma versão diferente
  da compilada. Não é preciso fazer nada.

## Compilar localmente (alternativa ao flashador)

Requer ESP-IDF v6.0.3. Sem token por omissão (build publicável).

```sh
. /caminho/esp-idf/export.sh
bash scripts/apply-overlay.sh          # clona o SDK no pin + overlay
REALTIME=1 bash scripts/build-175c.sh  # TTS + realtime + portal + OTA
```

Opções: `GOOGLE_TTS=0`, `WIFI_PORTAL=0`, `CHARM_VERSION=x.y.z` (carimba
a versão que a OTA compara). Gravar: `bash scripts/build-175c.sh flash
/dev/ttyACM0` (ajustar a porta; Windows: COMx via esptool).

## Atualizar o SDK oficial

```sh
bash scripts/check-sdk.sh   # compara o pin com o HEAD oficial
```

Se houver novo: subir `SDK_PIN` em `scripts/apply-overlay.sh`,
reaplicar sobre clone limpo, compilar e só então fazer push (o CI
publica flashador + ota.json e as placas atualizam por OTA). A
novidade a vigiar é um provider TTS nativo no SDK (hoje: "the SDK
ships none" em muse_tts.h); quando existir, o overlay Google pode
sair. Não sigas o HEAD sem testar: o SDK muda várias vezes ao dia.

## Reset para oferecer / mudar de dono

1. Settings > Reset pairing (ou segurar o botão 5 s): apaga o
   emparelhamento e volta ao estado de setup.
2. Revogar o token em gadgets.muse.ai/settings/sdk-tokens — sem isto
   o token antigo continua válido na conta de quem o gerou.
3. Para limpeza total (token na NVS, redes Wi-Fi guardadas, avatar
   personalizado): regravar pelo flashador web com «apagar flash»
   assinalado. Fica como nova, sem token; quem recebe gera o seu e
   segue os passos do token + emparelhamento.

## Regras que não se quebram

- Nunca commitar token do SDK, passwords Wi-Fi nem dados pessoais.
  Builds publicadas são sempre sem token.
- Não copies o SDK para este repo; é overlay/receita.
- Scripts podem não ter bit executável no repo: corre com `bash`.
- Não declares «funciona» sem prova: compilação, gravação e teste na
  placa são estados diferentes.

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


## Extras / beta / partições

Ver README «Extras». Beta: opção nas Settings lê `ota-beta.json`;
publicar beta = binário + manifesto beta no Pages, nunca substituir
o estável sem decisão. Migração de partições 32 MB: uma gravação USB
única pelo flashador (instala a tabela nova), apps/ficheiros
perdem-se, emparelhamento fica se não apagar flash. Workflow
`sdk-watch.yml` avisa de SDK novo por issue; nunca publica estável.

# Checklist — quando a placa chegar (estimativa: 1–13 jan 2027)

Placa: Waveshare ESP32-S3-Touch-AMOLED-1.75C **com bateria**
(Worldchips, AliExpress, 60,33€ no total). Objetivo: validar o gadget
oficial primeiro, depois a voz via Google TTS, e só então gravar.

## 1. Receção

- [ ] Fotografar caixa/placa e confirmar a variante: 1.75**C** (32 MB
      flash, caixa CNC), bateria e cordão incluídos.
- [ ] Instalar a bateria (tampa traseira sai; ficha MX1.25, confirmar
      polaridade antes de ligar) e carregar por USB-C.
- [ ] Ligar e ver o firmware de fábrica arrancar (ecrã, touch, botões).

## 2. Firmware oficial primeiro (sem TTS)

- [ ] Gravar pelo **web flasher** do SDK (perfil Waveshare S3 1.75C) —
      valida placa, token e emparelhamento sem compilar nada.
- [ ] Emparelhar na app Muse (Developer mode > Allow community
      devices) numa rede de confiança; Wi-Fi 2,4 GHz.
- [ ] Push-to-talk em PT-PT: transcrição certa? Latência? Legendas?
- [ ] Avatar, touch, volume (arrastar no avatar), bateria/estado.

## 3. Versão com voz (este repo)

- [ ] Instalar ESP-IDF **v6.0.3** e ativar (`. ~/esp/esp-idf-v6/export.sh`).
- [ ] Token fora do repo: `~/.config/muse-gadgets/sdkconfig.sdk_token`
      (0600) — ver `secrets.example`. Nunca em vídeo/prints.
- [ ] `scripts/apply-overlay.sh` (clona o SDK + overlay + patch).
- [ ] `scripts/build-175c.sh` — compila? Guardar o log da primeira
      build (é material honesto para o vídeo).
- [ ] `scripts/build-175c.sh flash /dev/ttyACM0` e ver no log:
      `google_tts: Google TTS provider registered (lang pt-PT)`.
- [ ] Pergunta curta ("que horas são?") → responde **por voz**?
      Medir o tempo entre largar o botão e a primeira palavra.
- [ ] Resposta longa (pedir um parágrafo) → chunking sem cortes
      estranhos? Pausas entre pedaços?
- [ ] Números, datas, inglês misturado → pronúncia aceitável?
- [ ] Altifalante a 1 m, dual-mic com ruído de fundo (TV/ventoinha).
- [ ] Interromper a meio (nova pergunta / botão) → cala-se e não
      mistura áudios?
- [ ] Sem internet / Wi-Fi desligado → cai para legendas sem prender?
- [ ] Autonomia com bateria em uso real; aquecimento; OTA do SDK.
- [ ] Comparar `tl=pt-PT` vs `tl=pt-BR` (overlay) e escolher a voz.

## 4. Gravação

- [ ] Guião honesto: o que o Charm original faz (299 USD, só EUA) vs
      este DIY (~60€), incluindo o limite das legendas sem TTS e o
      aviso de privacidade do TTS da Google.
- [ ] Título com contraste de preço; Short do momento em que responde
      por voz; Short do "o que ele não faz".
- [ ] Não mostrar token, SSID/password nem dados pessoais no ecrã.

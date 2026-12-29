# Calibração AEC / barge-in (1.75C) — plano, sem promessas

Estado: AEC desligado por omissão (Definições > Som > «Interromper o
Muse (AEC)»). Ligado sem calibrar, o Muse ouve a própria voz pelo
altifalante e interrompe-se a si próprio. Não ligar por omissão sem
passar nos testes abaixo nesta placa.

## O que há para calibrar

1. **Delay de referência** (`CONFIG_MUSE_VOICE_AEC_REF_DELAY_CHUNKS`,
   hoje 2 chunks = 40 ms, valor medido noutra placa Waveshare 2.06).
   É o tempo entre escrever no altifalante e o eco chegar ao micro.
   Candidatos: 0–5 chunks (0–100 ms), passo de 20 ms.
2. **Ganho do micro** (Definições > Som). Ganho alto satura e o
   cancelador perde eficácia (no SenseCAP: 30 dB bom, 36 dB mau).
3. **Volume do altifalante**: eco mais forte = mais difícil cancelar.
   Calibrar no volume que se usa a sério, não no mínimo.

Hoje o delay é de compilação. Para calibrar sem recompilar por valor,
o passo seguinte é torná-lo preferência em NVS (0–5) lida ao arrancar
o AEC, com registo no log de Diagnóstico dos níveis raw/limpo em
dBFS durante a reprodução. Sem esses números, calibrar é adivinhar.

## Teste guiado (por combinação delay × ganho)

Com AEC ligado, em cada combinação:

1. Pedir uma resposta longa e ficar calado. Tem de acabar sem o
   Muse se interromper a si próprio. (Critério que falhou em
   2026-12-29 com delay 2.)
2. Falar por cima duas vezes na mesma chamada («para, diz outra
   coisa»). As duas interrupções têm de chegar e a resposta seguinte
   tocar inteira.
3. Repetir com volume alto e baixo, e a ~30 cm e ~1 m da placa.
4. Registar: delay, ganho, volume, auto-cortes (sim/não), interrupções
   conseguidas (0/1/2), níveis raw/limpo se o log os tiver.

Só a combinação que passar 1+2 de forma repetida pode ser candidata
a omissão — e mesmo assim, primeiro como opção ligada por quem
quiser testar. Se nenhuma passar, o barge-in fica desligado e a
chamada half-duplex é o comportamento normal: não é falha do
utilizador, é limite desta placa/altifalante/micro.

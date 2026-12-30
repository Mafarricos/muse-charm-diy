# Auditoria das apps canvas (2026-12-30)

Contexto: na placa (d385cd1) Globo de Neve, Flappy e Tetris sem imagem;
Pomodoro, dados, metrónomo e nível funcionam. As 8 que funcionam usam
objetos LVGL; as 21 problemáticas usam canvas `cv_*`. A correção do
host/canvas e do catálogo dinâmico está do lado do Neo; isto é só o
lado WASM.

## Listas (main fba00e2, por uso de `cv_*` no código)

Canvas (21): bola-magica, equilibrio, flappy, gyre, invaders,
jogo-2048, morse, passos, pong, radar-dragonball, respirar,
roda-decisoes, ruido, runner, sismografo, slot-machine, snake,
snow-globe, tabata, tamagotchi, tetris.

LVGL (8): cronometro, dados-moeda, lanterna, metronomo, nivel-bolha,
pomodoro, reflexos, simon.

## Achado principal: tamanho do buffer

20 das 21 pediam canvas de ecrã inteiro: `screen_min()` = 466, logo
466x466 RGB565 = 434312 bytes, acima do budget de 128 KiB observado
nesta placa (comentário já existente no tetris). Nenhuma verificava o
retorno de `ui_create`/`ui_set`/`cv_fill`: se a alocação falhasse,
desenhavam num canvas sem buffer — ecrã preto silencioso. O tetris já
pedia só 192x244 = 93696 bytes, ainda assim perto do budget.

## Correção WASM (`apps/common.h`, `make_canvas`)

- Buffer físico reduzido: divisor escolhido para o buffer caber em
  metade do budget (`INFO_MEM_BUDGET`, 128 KiB por omissão se
  desconhecido) e nunca acima de 260 px por lado. Com budget de
  128 KiB: ecrã inteiro passa a 156x156 = 48672 bytes (divisor 3);
  tetris passa a 96x122 = 23424 bytes (divisor 2). Com budget maior
  (host corrigido), divisor 2: 233x233 = 108578 bytes.
- O objeto é escalado para o tamanho lógico com
  `P_TRANSFORM_SCALE` (pivot no centro); se o transform falhar, o
  canvas fica pequeno mas visível.
- Wrappers `cv_*` dividem coordenadas, tamanhos, raios, larguras e
  fontes pelo mesmo divisor; `RADIUS_CIRCLE` é preservado, ângulos de
  arco não mudam, tamanhos <= 0 são rejeitados sem chamar o host,
  coordenadas negativas (clipping intencional, ex.: canos do flappy)
  são preservadas e escaladas.
- Retornos verificados: se `ui_create`, `ui_set(P_WIDTH/P_HEIGHT)` ou
  `cv_fill` falharem, o canvas é apagado e tenta-se um divisor maior
  (até 4). Se tudo falhar, label LVGL «Canvas unavailable» visível e
  wrappers no-op com handle inválido, em vez de ecrã preto.

## Coordenadas auditadas

Origem canto superior esquerdo, coordenadas lógicas de ecrã inteiro
na maioria; layouts usam frações de `S`, sem overflow int32 (valores
máximos ~466, produtos intermédios pequenos). Clipping no ecrã
redondo já era tratado por margens (quadrado inscrito) nos jogos de
tabuleiro. Sem `cv_pixels` nem `cv_rect_style` nas 21 apps, logo sem
stride/alinhamento próprio a auditar; o buffer é do host, RGB565.

## Por provar na placa real

Se o host aceita `P_TRANSFORM_SCALE` em canvas e com que qualidade
(escala 2x/3x pode pixelizar), se o budget real é 128 KiB, e se com
o host corrigido do Neo o divisor 2 chega. Texto pequeno pode ficar
relativamente maior (fonte mínima 14 px no buffer reduzido).

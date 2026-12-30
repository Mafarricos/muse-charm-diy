# Auditoria de acentos PT-PT (2026-12-30)

Contexto: na placa (b9c034d) o Simon mostra «Recomeçar» e «Nível 1» com
ç/í como quadrado. Correção host/catálogo/refresh está do lado do Neo;
isto é só o lado das apps, empilhado sobre o PR #3 (`fix/canvas-apps`).

## Causa: fonte do host, não encoding WASM

- As strings das apps estão certas em UTF-8: o PT-PT vive em
  `apps/i18n_table.h` (204 entradas, gerada) e `T()` em `apps/common.h`
  devolve a tradução; os literais EN em `app.c` são as chaves.
- Os dois caminhos de desenho usam a mesma fonte do host: labels LVGL
  (`ui_set_text` + `P_TEXT_FONT`) e canvas (`cv_text`), Montserrat
  `FONT_14/16/20/28` (`FONT_48` só dígitos e `:. - % °`). A API não
  oferece outra fonte nem cobertura Latin-1 a pedir.
- O SDK diz explicitamente: «Keep text to ASCII: the fonts may lack
  anything else (accented letters, curly quotes, emoji)». Quadrado é
  glifo em falta na fonte; byte UTF-8 partido daria `?`, não quadrado.

## Inventário

25 das 29 apps têm caracteres não-ASCII visíveis (EN ou PT):
« · » Á Â É Í á â ã ç é ê í ó õ ú — “ ” …
(68 das 204 entradas PT têm não-ASCII). Por app e caminho, correr
`python3 apps/test_acentos.py`. Sem não-ASCII visível: passos,
pomodoro, radar-dragonball, snow-globe. Afeta LVGL (simon, cronometro,
nivel-bolha, dados-moeda, lanterna, metronomo, reflexos) e canvas
(as restantes 18 afetadas) por igual, porque a fonte é a mesma.

Catálogo/manifestos são mostrados pelo host/launcher, não pelas apps, e
ficam em PT-PT correto para a correção do host. Nota para esse lado:
`apps/catalog.json` tem 9 nomes com dupla codificação («NÃ­vel»,
«CronÃ³metro», «MetrÃ³nomo», «PÃ¡ssaro», «EquilÃ­brio», «RuÃ­do»,
«Bola MÃ¡gica», «SismÃ³grafo», «Roda das DecisÃµes») enquanto as
descrições e o `catalog-manifest.json` estão certos («Nível»).

## Correção nas apps (último recurso, assinalado)

`ascii_fold()` em `apps/common.h`, aplicado por `T()` a EN e PT:
translitera UTF-8 para ASCII em runtime (á→a, ç→c, í→i, ã→a, õ→o,
«»→", ·→., —→-, …→..., €→EUR, ª→a, º→o), com anel de 8 buffers porque
há expressões com dois `T()`. O PT-PT correto fica intacto em
`i18n_table.h`; quando o host tiver fonte com Latin-1, basta `T()`
voltar a devolver a string tal qual. Dois literais diretos fora de
`T()` também corrigidos: morse `.  -  .  -` e radar ` . `.
Exemplos: «Recomeçar»→`Recomecar`, «Nível 1»→`Nivel 1`,
«Sequência»→`Sequencia`, «EQUILÍBRIO»→`EQUILIBRIO`.

## Prova

- `python3 apps/test_acentos.py`: inventário por app, simula o fold e
  falha se algo visível sair não-ASCII ou se aparecer literal direto
  não-ASCII fora de `T()`.
- `bash apps/build-all.sh`: 29/29 compilam/empacotam/verificam.
- `python3 apps/test_catalog.py`: catalog OK, 29 apps.
- `catalog-manifest.json` (version/sha256/bytes) e `apps/wasm-b64/`
  regenerados para as 29; sha do b64 confere com o manifesto.

## Por provar na placa / host

Se o host corrigido passar a ter Latin-1, testar a string de prova
«áàâãçéêíóôõú ÁÀÂÃÇÉÊÍÓÔÕÚ ºª €«»–—…·» num label e em `cv_text` e
retirar o fold. Até lá, confirmar na placa que Simon mostra
`Recomecar`/`Nivel 1` sem quadrados e que nenhuma app regrediu.

## Layout: area segura circular

Exemplo reportado: Bola 8, «abana ou toca» so se lia parte. No desenho
logico a string cabe (y=91% de 466, corda ~245 px, texto ~90 px a
FONT_14); o corte vem do buffer canvas escalado do PR #3: a fonte
minima do buffer e FONT_14, que a divisor 2/3 sai a 28/42 px logicos,
2-3x mais larga que o desenho, e corta nas bordas em todas as 21 apps
canvas. Correcao em `apps/common.h`, sem firmware:

- `safe_chord_width()` usa `ui_span(y, margem)` do host (corda do
  circulo a altura y); `make_label` limita a largura a corda, centra e
  faz wrap (apps LVGL).
- Com divisor > 1, `cv_text` desenha em pool de 24 labels LVGL por
  cima do canvas, no tamanho logico pedido, caixa limitada a corda
  segura, `ui_fit_text` reduz a fonte se preciso, opacidade do
  `cv_opa` respeitada, pool reutilizado a cada `cv_fill`. Com divisor
  1 (host com budget), volta ao `cv_text` direto.
- Bola 8: dicas sobem de 84/91% para 82/88% da altura.

Prova: `python3 apps/test_layout.py` estima largura (Montserrat) vs
corda em 92 strings com y/fonte conhecidos: pior racio 0,74
(equilibrio, «Nivelada? Toca para comecar»); nenhum passa 92% da corda.
Por provar na placa: labels overlay sobre canvas escalado (z-order,
touch a passar, opacidade) e se o host corrigido volta a divisor 1.

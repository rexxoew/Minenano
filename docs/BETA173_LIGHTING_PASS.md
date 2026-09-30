# BETA173 — Passe 1 de iluminação

Passe único de direção de arte sobre os **fatores fixos de orientação de face**.
Nada mais foi alterado: nem atlas, nem grass/dirt/stone/leaves, nem água, nem
fog, nem céu, nem DDA, nem LOD, nem resolução, nem UI.

Irmãos deste documento: [BETA173_VISUAL_AUDIT.md](BETA173_VISUAL_AUDIT.md) (a
auditoria), [BETA_1_7_3_ROADMAP.md](BETA_1_7_3_ROADMAP.md),
[BETA_1_7_3_BLOCKS.md](BETA_1_7_3_BLOCKS.md).

> Frase de aceitação:
> `BETA 1.7.3 LIGHTING PASS CONCLUÍDO — NENHUMA OUTRA ALTERAÇÃO VISUAL APLICADA.`

---

## 1. O que mudou

Uma tabela constante, `face_shade[3][3]` em `src/renderer/voxel_renderer.c`
(`shade_hit`). Ela é lida **depois** que o DDA já decidiu tudo — bloco, célula,
face e distância — e multiplica o valor por frame que já existia
(`sky->face_light[face_axis][face_step + 1]`).

| face | índice | antes | agora |
|---|---|---|---|
| topo | `[1][0]` | 1.00 | **1.00** (inalterado) |
| neutro (inalcançável) | `[1][1]` | 0.84 | **0.74** |
| fundo | `[1][2]` | 0.52 | **0.42** |
| leste/oeste | `[0][*]` | 0.68 | **0.58** |
| norte/sul | `[2][*]` | 0.84 | **0.74** |

Custo por pixel: **uma consulta de tabela e uma multiplicação** — exatamente as
duas que já existiam. Nenhuma operação nova (§4).

### Por que estes números

O topo foi deixado onde estava **de propósito**. O valor recebido de uma face de
topo ao meio-dia é `face_light[1][0] = 0.82 + 0.34 = 1.16`; mexer nele mexeria
na resposta ao sol, no zênite e no clamp de uma face clara — e o ambiente e a
resposta ao sol vivem em `sky.c`, que esta rodada não toca. Todo o ganho vem de
**baixar as duas famílias de laterais e o fundo em volta de um topo fixo**:

- laterais N/S: 0.84 → 0.74 (−12%)
- laterais L/O: 0.68 → 0.58 (−15%)
- fundo: 0.52 → 0.42 (−19%)

O fundo **não** foi levado ao 0.5-do-topo da época de propósito: com este
ambiente, 0.42 já coloca uma face inferior à meia-noite em ~5%, e 0.50 a
perderia de vez.

---

## 2. Medição — o que a mudança faz por face

`tests/lighting_report.c` (novo). Ele **não** precisou de instrumentação nova: o
mapa de aterrissagem que o renderer já publica carrega a face de entrada nos
bits 24..25 (eixo) e 26..27 (`face_step + 1`), colocados lá exatamente porque "a
face em que o raio entrou decide a iluminação". O relatório classifica cada
pixel e reporta a **luminância média recebida** por orientação.

Fog fixado fora (`set_ray_budget(240, 1000, 750)`) para que o blend não mascare
o que está sendo medido; HUD desligado. Água é bucket próprio: um pixel de água
é o **composto** de duas superfícies, então atribuí-lo à orientação da superfície
da água está errado.

Luminância média recebida (240×240):

| pose | TOPO | N/S | L/O | FUNDO | TOPO/FUNDO |
|---|---|---|---|---|---|
| forest-day | 199.55 → 199.55 | 90.44 → **79.72** (−11.9%) | 63.07 → **53.95** (−14.5%) | 30.73 → **24.89** (−19.0%) | 6.49 → **8.02** |
| mountain | 150.64 → 150.64 | 120.58 → **107.83** (−10.6%) | 72.23 → **61.79** (−14.5%) | — | — |
| beach | — | — | 87.31 → **74.49** (−14.7%) | — | — |
| grass-close | 153.98 → 153.98 | 66.54 → **58.61** (−11.9%) | 48.22 → **41.16** (−14.6%) | — | — |
| border | 152.38 → 152.38 | 84.50 → **75.42** (−10.7%) | 70.16 → **61.00** (−13.1%) | — | — |
| sunset | 75.71 → 75.71 | 87.28 → **78.20** (−10.4%) | 63.37 → **54.19** (−14.5%) | — | — |
| night | 93.11 → 93.11 | 59.06 → **52.54** (−11.0%) | 36.43 → **31.10** (−14.6%) | — | — |
| terrain-spawn | 128.00 → 128.00 | 99.62 → **89.09** (−10.6%) | 80.63 → **68.88** (−14.6%) | — | — |

Leitura: o topo é idêntico até a segunda casa em todas as poses (era o
requisito), as laterais caem 10–15%, o fundo cai 19%, e a razão topo/fundo vai de
6.49 para 8.02 no único pose onde há faces inferiores visíveis. O intervalo
leste-oeste contra norte-sul abre de 1.24× para 1.28×.

---

## 3. Gate visual — ANTES / DEPOIS / DIFF

Ambos os conjuntos foram capturados **pelo mesmo binário**, mudando só a flag
(`scripts/beta173_gate.sh <before|after> 240 <0|1>`; `render-preview.ps1
-FaceShade 0|1`). Isso importa: uma primeira tentativa capturou ANTES e DEPOIS de
builds diferentes e a cena `water` mudou de câmera entre eles, o que apareceu
como um `max_delta` de 127 que a mudança de iluminação não explica. Com um
binário só, a mesma cena dá `max_delta` 10 e o número passa a significar alguma
coisa.

16 cenas em `build/beta173/{before,after}/`, diffs em `build/beta173/diff/`:

| cena | pixels diferentes | % | Δ máx | Δ médio (frame) |
|---|---|---|---|---|
| 01-forest-day | 29133 | 50.6% | 17 | 1.93 |
| 02-mountain | 9486 | 16.5% | 13 | 0.64 |
| 03-beach-ocean | 48934 | 85.0% | 15 | 8.77 |
| 04-river-water | 6872 | 11.9% | 10 | 0.61 |
| 05-sunset | 9492 | 16.5% | 11 | 0.56 |
| 06-night | 9375 | 16.3% | 7 | 0.33 |
| 07-water-land-border | **0** | 0.0% | 0 | 0.00 |
| 08-grass-close | 10122 | 17.6% | 10 | 0.81 |
| 09-hud-health | 13212 | 22.9% | 10 | 1.18 |
| 10-inventory | 504 | 0.9% | 9 | 0.04 |
| 11-crafting | 504 | 0.9% | 9 | 0.04 |
| 12-sky-noon | **0** | 0.0% | 0 | 0.00 |
| 13-forest-far | 30569 | 53.1% | 20 | 3.73 |
| 14-mountain-far | 12166 | 21.1% | 16 | 1.59 |
| 15-beach-176 | 47255 | 82.0% | 15 | 8.46 |
| 16-mining-cracks | **0** | 0.0% | 0 | 0.00 |

**Cenas mais beneficiadas:** `14-mountain-far` (o terreno distante ganha
degraus e massas legíveis), `13-forest-far`, `01-forest-day`, `09-hud-health`,
`08-grass-close` (a face do degrau separa do topo da plataforma).

### Folha de contato (um PNG com tudo)

`scripts/beta173_sheet.py` compõe as 16 cenas em **uma imagem só**, cada uma com
ANTES | DEPOIS | DIFF e as estatísticas de diferença (pixels diferentes e delta
máximo) tiradas do JSON que o `ppm_diff.py` escreve ao lado. Os rótulos usam a
própria fonte bitmap do jogo (3×5, a tabela em `src/renderer/voxel_renderer.c`),
então a folha é legível nas mesmas letras que o aparelho desenha.

```bash
python scripts/beta173_sheet.py                      # 1520x2368, 2 cenas por linha
python scripts/beta173_sheet.py --cols 4             # 3032x1216, formato largo
python scripts/beta173_sheet.py --scale 3            # rótulos maiores
```

Saída: `build/beta173/beta173-lighting-pass1-sheet.png` (e a variante
`-sheet-wide.png`). Sem Pillow nesta máquina — o script é biblioteca padrão pura
e traz o próprio codificador PNG.

O tile de DIFF é o mapa de calor do `ppm_diff.py` (preto = sem mudança,
vermelho = pixel mudado) **recomposto sobre um cinza**: preto sobre um fundo
escuro é indistinguível de um tile que não carregou, e "não mudou" precisa ler
como um fato, não como uma ausência. A legenda na folha diz isso.

Três leituras que a folha torna imediatas: `12-SKY-NOON`, `16-MINING-CRACKS` e
`07-WATER-LAND-BORDER` são cinza chapado (nada mudou, e cada uma por um motivo
correto); `03-BEACH-OCEAN` e `15-BEACH-176` são vermelho quase inteiro, porque
são as cenas quebradas de §7.2; e `01`, `13`, `14` mostram o vermelho
concentrado no terreno e ausente no céu — que é exatamente a alegação do passe.

**Três cenas com 0 pixels diferentes, e cada uma por um motivo correto:**

- `12-sky-noon` — só céu. O céu nunca passa por `shade_hit`.
- `16-mining-cracks` — a plataforma é vista de cima; é tudo face de topo, cujo
  fator não mudou.
- `07-water-land-border` — água e céu. Não há face lateral opaca no quadro.

**Δ máximo ≤ 20 em todas as 16 cenas.** Nenhuma mudança de ordem que sugira
outro caminho ter sido tocado.

---

## 4. Validação — geometria, hit, UV, DDA

### 4.1 Diff por face, no mesmo processo

`tests/lighting_report.c ... diff` desenha cada pose **duas vezes no mesmo
processo**, uma com cada conjunto de fatores, e compara pixel a pixel:

```
forest-day     sky/haze moved 0 | water moved 106 | TOP 0 (max 0) | SIDE_Z 3543 (max 20) | SIDE_X 26937 (max 19) | BOTTOM 4664 (max 10)
mountain       sky/haze moved 0 | water moved  16 | TOP 0 (max 0) | SIDE_Z  184 (max 19) | SIDE_X 13615 (max 18) | BOTTOM 0 (max 0)
beach          sky/haze moved 0 | water moved   0 | TOP 0 (max 0) | SIDE_Z    0 (max 0) | SIDE_X 57600 (max 15) | BOTTOM 0 (max 0)
grass-close    sky/haze moved 0 | water moved   0 | TOP 0 (max 0) | SIDE_Z 10085 (max 15) | SIDE_X    37 (max 11) | BOTTOM 0 (max 0)
border         sky/haze moved 0 | water moved   0 | TOP 0 (max 0) | SIDE_Z   706 (max 20) | SIDE_X 10795 (max 20) | BOTTOM 0 (max 0)
water-sea      sky/haze moved 0 | water moved 5123 | TOP 0 (max 0) | SIDE_Z  1764 (max 20) | SIDE_X  1522 (max 20) | BOTTOM 0 (max 0)
sunset         sky/haze moved 0 | water moved  16 | TOP 0 (max 0) | SIDE_Z   184 (max 13) | SIDE_X 13615 (max 16) | BOTTOM 0 (max 0)
night          sky/haze moved 0 | water moved  16 | TOP 0 (max 0) | SIDE_Z   184 (max 10) | SIDE_X 13615 (max 10) | BOTTOM 0 (max 0)
terrain-spawn  sky/haze moved 0 | water moved   0 | TOP 0 (max 0) | SIDE_Z   970 (max 19) | SIDE_X 17802 (max 26) | BOTTOM 0 (max 0)
terrain-far    sky/haze moved 0 | water moved   0 | TOP 0 (max 0) | SIDE_Z   970 (max 19) | SIDE_X 17802 (max 26) | BOTTOM 0 (max 0)
```

O que isto prova:

- **`sky/haze moved 0` em toda pose.** O caminho do céu e o do haze são
  intocados. `MISS` nunca chama `shade_hit`; `HAZE` chama com
  `id == BLOCK_UNLOADED`, que sobrescreve `light` **depois** do fator.
- **`TOP moved 0` em toda pose.** O fator de topo é 1.00 nos dois conjuntos, então
  uma face de topo tem de ser byte-idêntica. Ela é — em todas as 10 poses.
- **A água se move só onde a superfície misturada atrás dela é uma lateral.** O
  pixel de água é `lerp(superfície, back, 96/256)`, e `back` é o resultado de um
  segundo cast que aterrissa numa face **diferente**. Uma primeira versão deste
  relatório contava esses pixels como TOP e os reportava como violação; a
  identidade deles (`block 8` = água, `src 4` = `LOD_SOURCE_WATER`, `dist 116`)
  mostrou que era o instrumento, não a mudança. Água agora é bucket próprio.
- **Nada de geometria, hit, UV ou DDA se move.** Isso não é medido diretamente:
  é consequência de `face_shade` ser lido depois de o DDA ter decidido tudo, e é
  o que os mapas `land`/`src` confirmam (§4.2).

### 4.2 O gate de sombreamento

`tests/shade_gate.c` ganhou uma asserção permanente no mesmo processo (antes a
mesma alegação exigia rodar dois builds):

```
lighting pass1: land/src/sky/haze identical on all 14 poses; frame moved on 11 of them
shade gate: determinism and provenance invariants hold
```

`land` = mapa de aterrissagem por pixel (bloco, distância, célula **e face**);
`src` = mapa de origem (MISS/LOD0/LOD1/HAZE/WATER). Os dois idênticos nas 14
poses é a alegação de geometria. `frame` move em 11 — as 3 restantes são as
poses só-céu.

O gate roda no tier rápido da suíte e agora leva ~4.1 s (14 poses desenhadas 4×
em vez de 2×).

---

## 5. Custo

### 5.1 Prova estrutural — `.text` byte-idêntico

`scripts/beta173_cost_proof.sh` compila o renderer **em modo de envio**
(sem `MINENANO_TESTING`, alvo `arm-linux-musleabihf`) duas vezes: uma com os
fatores do passe 1 e uma com os anteriores. As duas cópias diferem em **3
linhas** (as três linhas da tabela).

```
--- objeto de envio, fatores do passe 1 ---
  .text         68120 bytes  cce380d5f1428dd5a3b64608a7be3d3307c9783aa045fc8e653b85a12e3643d5
  .rodata         409 bytes  ae7be7787dc5d9c98a70dcb6c45e58768e38cdd4241c329a14990774e8839aea
--- objeto de envio, fatores anteriores ---
  .text         68120 bytes  cce380d5f1428dd5a3b64608a7be3d3307c9783aa045fc8e653b85a12e3643d5
  .rodata         409 bytes  cb4be01841e1cbab33cd20228b93a5cd70606bb5ba440e1d2ac02a4829ba89e1

PASS: .text is byte-identical — the change adds no instruction.
```

`.text` idêntico (68120 bytes, mesmo SHA-256) e só `.rodata` diferente — que é
onde a tabela mora. A mudança é, provadamente, **zero instrução adicional**.
O `scripts/elf_section_hash.py` (novo) é o instrumento: compara seções, não
arquivos, porque o dado que muda impediria uma comparação de arquivo inteiro.

### 5.2 Medição de tempo — intercalada

`tests/lod_benchmark.c` ganhou o braço 3 (`lighting pass1 cost`), que usa o A/B
intercalado do projeto (9 blocos alternados, mediana das diferenças por
repetição). Três execuções independentes, 240×240, orçamento fixado:

```
median +0.114 ms (+0.4% of 29.02 ms)   deltas -0.10 +0.30 -0.42 +0.06 +0.11 +0.27 +0.09 +0.21 +0.34
median -0.076 ms (-0.3% of 30.21 ms)   deltas -0.08 +0.34 +0.15 +1.14 -0.61 +1.32 -0.79 -0.68 -0.94
median +0.241 ms (+0.8% of 29.62 ms)   deltas +1.85 +0.67 -0.51 +0.24 +8.05 -0.04 -0.62 -1.99 +0.30
```

**A mediana troca de sinal entre execuções** (−0.076, +0.114, +0.241 ms) e a
dispersão por repetição chega a ±2 ms com um outlier de +8.05. Ou seja: a
diferença medida está abaixo da resolução do harness, o que é o resultado
esperado de §5.1.

Nota de honestidade: o braço 3 mede o **build de teste**, que carrega um
desvio (`face_shade_pass1_enabled ? nova : anterior`) que o build de envio não
tem. O de envio é, portanto, **≤** o que foi medido.

---

## 6. Testes

| verificação | resultado | evidência |
|---|---|---|
| suíte rápida (`tests\run.ps1`) | **passou** em 85,8 s na árvore final, rc=0 | `build/beta173/suite-final-ascii.txt` |
| build ARM (`build.ps1`) | `Built ARMv7 static executable` | `build/beta173/suite-and-build.txt` |
| `tests/shade_gate.c` | passa, com a asserção nova (§4.2) | `build/beta173/lighting/shade_gate.txt` |
| `tests/lighting_report.c` | passa; determinístico (duas execuções idênticas) | `build/beta173/lighting/report-*.txt`, `diff.txt` |
| `scripts/beta173_cost_proof.sh` | **PASSA** — `.text` byte-idêntico | `build/beta173/lighting/cost-proof.txt` |
| gate visual, 16 cenas ANTES/DEPOIS/DIFF | feito | `build/beta173/{before,after,diff}/` |
| sintaxe de `run.ps1` / `render-preview.ps1` | 0 erros de parse | `build/beta173/ps-syntax.txt` |

**A suíte rápida é o gate.** O tier `-Deep` não foi executado: ele é o tier
longo de geração de relatórios, e o `fast` foi feito para ser o portão de "esta
mudança quebrou alguma coisa". A **asserção** desta mudança vive no tier rápido
(`shade_gate`, §4.2), que é onde ela não pode apodrecer; o **relatório** por face
(`lighting_report`) é um instrumento de saída tabular e fica atrás de `-Deep`,
como os outros instrumentos de relatório do `run.ps1`. Ele foi executado à mão
para os números de §2 e §4.1, e o bloco `-Deep` que o chama passou por
verificação de sintaxe (`[Parser]::ParseFile` → 0 erros) e por execução manual
dos mesmos comandos.

**Nenhum número de desempenho do RG Nano é afirmado aqui.** O aparelho não foi
executado; tudo acima é sinal de regressão em host.

---

## 7. Descobertas que corrigem a auditoria

1. **A iluminação não era o problema que a auditoria supôs.** Medido, o
   contraste de face já era ~3.2:1 (topo : lateral L/O) na pose `forest-day`
   **antes** da mudança. O que achata os quadros do gate é o **fog**: em SHORT
   ele fecha em **9 blocos** (`render_dist_presets`), então quase todo o terreno
   já está na cor do horizonte e todo contraste de face foi apagado pelo blend.
   Este passe abre a separação em 11–19% medidos; **o restante é o passe de fog**,
   que a rodada não toca. A ordem de trabalho não muda — só a atribuição de causa.
2. **`03-beach-ocean` e `15-beach-176` são cenas de gate quebradas.** A câmera
   está dentro do terreno: 85% do quadro é uma única parede voltada a leste. A
   cena "postcard shoreline" de `preview_scenes.c` não está entregando o que
   promete. Não é regressão deste passe, mas enquanto não for corrigida essas
   duas cenas não podem servir de gate para nada.
3. **Não existe cena de caverna.** O objetivo "interiores mais escuros" é
   atendido indiretamente — `sky_light_scale` **multiplica** o fator em vez de
   substituí-lo, então baixar as laterais escurece a caverna na mesma proporção —
   mas não há como capturar isso. Continua pendente do gate.

---

## 8. O que NÃO foi tocado

`assets/minenano-atlas.ppm` e `scripts/generate_texture_atlas.py` (atlas, grass,
dirt, stone, leaves, water) · `src/renderer/sky.c` (céu, crepúsculo, noite,
nuvens, sol/lua/estrelas, fog) · `MAX_FOG` e `render_dist_presets` (fog,
render distance) · o DDA e `cast_impl` · `lod.c`/`lod2.c` · `voxel_renderer_set_size`
e a escada de resolução · todo o HUD, painéis, fonte, retículo e ícones.

Arquivos alterados nesta rodada:

| arquivo | mudança |
|---|---|
| `src/renderer/voxel_renderer.c` | tabela `face_shade` + desvio de teste |
| `src/renderer/voxel_renderer.h` | declaração do setter de teste |
| `tests/render_preview.c` | `argv[20]` = conjunto de fatores |
| `tests/render-preview.ps1` | `-FaceShade 0/1` |
| `tests/shade_gate.c` | asserção de iluminação no mesmo processo |
| `tests/lod_benchmark.c` | braço 3 do A/B intercalado |
| `tests/lighting_report.c` | **novo** — luminância por face + diff |
| `scripts/beta173_gate.sh` | **novo** — gate de 16 cenas |
| `scripts/beta173_cost_proof.sh` | **novo** — prova de `.text` |
| `scripts/elf_section_hash.py` | **novo** — hash por seção ELF |
| `scripts/beta173_sample.py` | **novo** — amostragem de pixels |
| `scripts/beta173_sheet.py` | **novo** — folha de contato em um PNG |
| `docs/BETA173_LIGHTING_PASS.md` | **novo** — este documento |

---

## 9. Próximo passo

O passe de **fog** (§7.1) é agora o que mais entrega, porque é o que está de fato
apagando o contraste de face nos quadros do gate — e o item de maior risco, já
que `MAX_FOG = 1.00` e textura = fog é o que torna a borda do cache invisível por
construção. Antes dele, vale corrigir a cena `beach` e criar a cena de caverna,
senão dois terços do gate continuam cegos.

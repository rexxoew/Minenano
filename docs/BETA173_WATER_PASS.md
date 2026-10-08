# BETA173 — passe da água (item 5.9)

Status: **adotado nos gates de host** (verificação no RG Nano pendente).
Passe único de direção de arte sobre `src/renderer/voxel_renderer.c`: o peso
do blend da superfície. Nada mais foi tocado — nem atlas (hash do M1
intacto), nem tile da água, nem fog, nem céu, nem DDA/LOD, nem UI.

Irmãos: [BETA173_VISUAL_AUDIT.md](BETA173_VISUAL_AUDIT.md) (item 5.9,
DIFFERENT, P0 — "blend de 37,5% lava a cor; nas capturas 04 e 07 a água é
quase da cor do céu; ação proposta: reduzir `WATER_BLEND` e/ou subir a
saturação da base") e [MILESTONE_M1.md](MILESTONE_M1.md) (as capturas de
antes abaixo são comparadas contra o conjunto congelado; só pixels de água
podem mover).

Referência medida (`build/refs/measure.py` sobre as fotos da wiki):
faixa de mar do Beta `BetaOcean.png` em **#162297** (22,34,151);
horizonte `#abcaff`. Estado anterior aqui: rio 04 em #4464b8 (68,100,184),
borda 07 em #77a0a7 (119,160,167) — cinza-esverdeado, quase céu.

## 1. O que mudou

Uma constante (`src/renderer/voxel_renderer.c:1570`):

- `WATER_BLEND` 96 (37,5%) → **64 (25%)**: a superfície mostra mais do azul
  do tile e menos do fundo (céu/areia/fundo do rio).

O tile (`water_pixel`, base (33,76,187) com crista a cada 7 linhas) e o overlay
`UNDERWATER 0x18407c` ficam como estão: com 25% de blend a base já lê azul
forte (#3b61c4 no rio 04), e mexer no tile invalidaria o hash do atlas do
M1 — outro passe, com A/B próprio.

**Custo: nenhum por construção** (uma constante de lerp; o caminho por pixel
é o mesmo).

## 2. Evidência visual — 21 cenas, antes/depois

`bash scripts/beta173_gate.sh before 240` no código de antes, o mesmo
comando `after 240` depois (cada lado compilado com o seu `voxel_renderer.c`,
nenhum outro arquivo mudou entre as capturas). Par em
`build/beta173/{before,after}`. Diferença pixel a pixel:

| cena | px alterados | % do frame | direção média |
|---|---:|---:|---|
| 01-forest-day | 0 | 0 | — |
| 02-mountain | 0 | 0 | — |
| 03-beach-ocean | 1.050 | 1,82 | +B (rebentação/linha d'água) |
| 04-river-water | 26.088 | 45,29 | −R −G +B (azul forte) |
| 05-sunset → 19-village-far | 0 | 0 | — (15 cenas intactas) |
| 07-water-land-border | 0 | 0 | — (só névoa pós-fog; fora do alcance do blend) |
| 12-sky-noon | 0 | 0 | — (contraprova) |
| 20-beach-far | 5.700 | 9,90 | −R −G +B (mar até o horizonte) |
| 21-beach-176 | 1.032 | 1,79 | +B |

Só pixels de água moveram; 17 cenas byte-idênticas, incluindo as duas
contraprovas sem terreno opaco (07, 12). Amostras depois: rio 04
#4464b8 → **#3b61c4** (59,97,196); borda 07 inalterada (névoa, não blend —
o acinzentado dela é cor de fog além de 24 blocos, item para um passe de
atmosfera, não para este).

## 3. Gates

| gate | resultado |
|---|---|
| `test_renderer` | 0 changed na faixa, água fora da equivalência por desenho — PASS |
| `shade_gate` | land/src/sky/haze idênticos nas 14 poses (só `frame` move) — PASS |
| `lod_post_fog_cap` | off-vs-on idênticos nas 12 cenas — PASS |
| `streaming_black_ab` (canário 400) | 0 black frames nos dois braços — PASS |
| `blend_ab` | blend de bioma, não toca neste caminho — inalterado |
| suíte fast | verde (ver CHANGELOG) |

## 4. Não-escopo deste passe (fica para os próximos)

- Tom do tile base / ritmo da crista (mexeria no hash do atlas do M1).
- Cinza da borda 07 além do fog (passe de atmosfera/fog, item 5.14).
- Água distante plana (LOD1 usa `block_color` sem blend — mesmo desenho de
  antes; consistência near/far é item próprio, não regressão: 17/18/19 com
  0 px).

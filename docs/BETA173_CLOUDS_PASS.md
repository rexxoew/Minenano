# BETA173 — passe de nuvens (item 5.16)

Status: **adotado nos gates de host** (verificação no RG Nano pendente — §5).
Passe único de direção de arte sobre `src/renderer/sky.c`: a silhueta e a
opacidade das nuvens. Nada mais foi tocado — nem atlas, nem fog, nem céu,
nem DDA/LOD, nem UI, nem `game.c`.

Irmãos: [BETA173_VISUAL_AUDIT.md](BETA173_VISUAL_AUDIT.md) (item 5.16,
DIFFERENT, P1 — "opacidade alta + bordas suavizadas faz a nuvem ler como
massa mole; ação proposta: endurecer a borda e reduzir a opacidade máxima
de dia; manter a deriva; risco baixo") e
[NIGHT_READABILITY_PASS.md](NIGHT_READABILITY_PASS.md) (o piso noturno que
este passe não pode mover).

## 1. O que mudou

As duas alavancas que a ação proposta nomeia, em `sky.c`:

1. **Opacidade máxima de dia:** `cloud_opacity = 0.32 + 0.58·daylight`
   (0,90 ao meio-dia) → `0.32 + 0.48·daylight` (**0,80** ao meio-dia,
   `src/renderer/sky.c:168`). O piso noturno permanece exatamente 0,32 — a
   curva noturna do passe de legibilidade não se move.
2. **Silhuetas duras:** as 8 máscaras 8×8 de `cloud_pixel`
   (`src/renderer/sky.c:235`) mudavam de largura **em todas as linhas** — o
   contorno marchava numa diagonal fina de 1 célula, que em células de
   4 blocos lê como mancha arredondada. O conjunto novo mantém cada largura
   por **duas linhas seguidas**, então o contorno dá 1 degrau a cada 2
   linhas: retângulos e escadas retas. Espelhamento/rotação por patch, o
   acaso por seed e a deriva (`day_phase`) continuam iguais.

Medida geométrica das 8 silhuetas (antes → depois):

| métrica | antes | depois |
|---|---:|---:|
| trocas de contorno entre linhas consecutivas | 50/56 (89%) | 28/56 (50%) |
| duração média do mesmo contorno | 1,10 linhas | 1,82 linhas |
| preenchimento (células acesas) | 52,0% | 55,1% |

**Custo: nenhum por construção.** O número de chamadas de `sample_cloud` e o
caminho por pixel não mudam; só mudam o peso de um `lerp` e uma tabela
estática. O sky path inteiro foi medido em 0,4–1,3 ms por cena
(`SKY_PIXEL_PROFILE.md`) e esta alteração não o torna mais caro — as duas
corridas do frame profile de mesma data (`FULL_FRAME_PROFILE` §11) cobrem
qualquer dúvida sobre o termo de render.

## 2. Evidência visual — 21 cenas, antes/depois

`bash scripts/beta173_gate.sh before 240` no código de antes, o mesmo
comando `after 240` depois da mudança (mesmo binário para os dois lados não
é possível aqui: a mudança É o binário — cada lado foi compilado com o seu
`sky.c`, e nenhum outro arquivo mudou entre as duas capturas). Par em
`build/beta173/{before,after}` (PPM + PNG). Diferença pixel a pixel:

| cena | px alterados | % do frame | Δ médio | máx | dR / dG / dB |
|---|---:|---:|---:|---:|---|
| 01-forest-day | 1.547 | 2,69 | 28,65 | 135 | +1,0 / +1,1 / +0,6 |
| 02-mountain | 2.362 | 4,10 | 23,64 | 117 | −5,8 / −3,2 / −1,1 |
| 03-beach-ocean | 2.057 | 3,57 | 27,77 | 144 | −7,0 / −4,5 / −1,9 |
| 04-river-water | 2.117 | 3,68 | 31,15 | 137 | −6,9 / −4,3 / −1,8 |
| 05-sunset | 2.047 | 3,55 | 4,98 | 31 | +0,4 / −0,0 / −0,3 |
| 06-night | 573 | 0,99 | 3,07 | 8 | +1,4 / +0,8 / +0,4 |
| 07-water-land-border | 3.987 | 6,92 | 31,02 | 152 | −3,8 / −2,2 / −0,9 |
| 08-grass-close | **0** | 0,00 | — | — | — |
| 09-hud-health | 2.412 | 4,19 | 26,30 | 134 | −8,5 / −5,3 / −2,1 |
| 10-inventory | 214 | 0,37 | 35,51 | 124 | −24,6 / −15,7 / −5,8 |
| 11-crafting | 214 | 0,37 | 35,51 | 124 | −24,6 / −15,7 / −5,8 |
| 12-sky-noon | **13.497** | **23,43** | 34,00 | 152 | −4,6 / −2,9 / −1,2 |
| 13-cave | **0** | 0,00 | — | — | — |
| 14-cave-torch | **0** | 0,00 | — | — | — |
| 15-village | 2.655 | 4,61 | 25,69 | 136 | −0,7 / −0,5 / −0,3 |
| 16-mining-cracks | **0** | 0,00 | — | — | — |
| 17-forest-far | 1.331 | 2,31 | 29,72 | 135 | +6,2 / +4,3 / +1,8 |
| 18-mountain-far | 2.362 | 4,10 | 23,64 | 117 | −5,8 / −3,2 / −1,1 |
| 19-village-far | 2.655 | 4,61 | 25,69 | 136 | −0,7 / −0,5 / −0,3 |
| 20-beach-far | 2.057 | 3,57 | 27,77 | 144 | −7,0 / −4,5 / −1,9 |
| 21-beach-176 | 2.184 | 3,79 | 28,03 | 144 | −7,3 / −4,7 / −1,9 |

Leitura, com os controles que a tabela oferece:

- **Sem céu = 0 px.** `08-grass-close`, `13-cave`, `14-cave-torch` e
  `16-mining-cracks` saem pixel-idênticos: só o caminho do céu mudou.
- **Meio-dia é onde a mudança mora.** `12-sky-noon` altera 23,43% do frame;
  cenas com céu de dia,2,3–6,9%.
- **A direção é a opacidade menor:** nas cenas de meio-dia o Δ médio é
  negativo (dR −3,8 a −8,5) — o véu de nuvem deixou de ser quase-branco e o
  céu azul atravessa mais; em cenas onde o novo padrão cobriu céu aberto o
  sinal inverte (`01`/`17`, dR positivo), que é a deriva de silhueta, não
  uma tendência global.
- **Noite e crepúsculo quase intocados:** `06-night`573 px (0,99%, Δ máx 8) —
  o passe de legibilidade noturna continua de pé; `05-sunset` Δ médio 4,98,
  máx 31.

## 3. Gates (host, mesma data)

| gate | resultado |
|---|---|
| `tests/test_sky.c` (build standalone + run) | `sky phase, lighting and night-star checks passed`, exit 0 — nuvens continuam visíveis no meio-dia, determinísticas e distintas por seed |
| suíte fast (`build/fast-run8.log`) | `suite (fast) passed in 160,8 s`, `WRAPPER EXIT=0`; **markers idênticos ao run7** (142 linhas,23 `passed`,20 `checks passed` — nada pulado); `streaming black gate: PASS`, `substep streaming gate: PASS`, shade gate PASS |
| `tests/sky_probe.c` (build standalone + run) | `all sky integrity checks passed`, exit 0 —103 views, `plate=0`, `unwritten=0`, `re-cast disagreements:0`; a regra pré-fix continua discriminando (41.001 px sob a regra antiga) |
| `git diff --check src/renderer/sky.c` | limpo |

## 4. Artefatos

- `src/renderer/sky.c` —2 hunks (opacidade `:168`, silhuetas `:235`).
- `build/beta173/before/` e `build/beta173/after/` —21 pares PPM+PNG.
- `build/fast-run8.log` — suíte fast verde com a mudança.
- Diferenças numéricas desta seção: script PPM (mesmo parser do gate).

## 5. Limitações declaradas

- **HOST apenas.** Nenhuma captura no RG Nano; a leitura de "mais perto da
  Beta" vale pela construção (silhuetas de retângulo/escada, opacidade 0,80
  de dia) e pelas métricas acima, não por um olho no aparelho.
- A suíte `-Deep` não foi reexecutada por este passe; o único gate deep que
  examina o céu é o `sky_probe`, executado standalone e verde (tabela §3).
  Os gates de imagem deep (LOD2, temporal) comparam braços A/B dentro da
  mesma corrida, com o mesmo céu nos dois braços.
- As classificações em `BETA173_VISUAL_AUDIT.md` (5.16 = DIFFERENT) ficam
  como evidência da data da auditoria, por convenção dos passes — este
  documento é o registro da correção.

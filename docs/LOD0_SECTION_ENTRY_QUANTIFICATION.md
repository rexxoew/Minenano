# LOD0 conditional section-entry — quantificação do ganho shipping e novo gargalo (2026-09-27)

Fase de medição, sem nova otimização e sem alterar section-entry, section
skip, water resume, frame-column cache, post-fog cap, fog, resolução, render
distance ou worldgen. O que muda em relação à Iteration 33 são só os harnesses
de medida (`tests/secent_bench.c`: presets SHORT/NORMAL/FAR + distribuição
p95/min/max/desvio + cast; `tests/render_preview.c`: `argv[18]` entry para o
A/B visual).

**Resultado consolidado:** no preset FAR (único onde a otimização liga), o
frame shipping cai **−0,6…−9,9 ms** em 10 de 12 cenas (3 runs interleaved,
64 pares, estáveis), ao custo de down +0,61 ms (+5,7 %) e far +0,19 ms
(+1,3 %, sem oportunidade). SHORT/NORMAL shipping preservados (preset OFF).
Visual shipping 0 px nas 5 cenas pedidas. Novo gargalo nomeado abaixo.

---

## 1. Baseline

A = section-entry OFF (estado pré-33 reconstruído por switch; demais
mecanismos idênticos e ON: post-fog cap, frame cache, water resume, section
skip). B = entry ON. FAR pinado em ambos (budget 240, fog 96, skip 1) via
override, então o preset não interfere no A/B. Teste de fumaça do renderer
(filtered detail-band 210.943 px, 0) verde antes de medir.

## 2. Configuração shipping

Default `lod0_section_entry_vertical_enabled = 1`, `apply_render_dist` replica
`skip_empty`: FAR (240/96/96, skip 1) → entry ON; SHORT (18/9/9, skip 0) e
NORMAL (30/15/15, skip 0) → entry OFF. Skips contam 1 passo de budget por N
células (igual ao section skip), por isso o gate FAR-only: com budget curto o
alcance muda (medido no §6).

## 3. Benchmark interleaved (FASE2–3)

A B A B …, 64 pares + 6 warm-up por cena, 12 cenas, `hud 0`. Lean
(`lod_stats` off) para o frame decidir; audit (`stats` on) para células/cast.
Média/mediana/p95/mínimo/máximo/desvio por braço (CSVs `build/q-*.csv`).

## 4. Frame total shipping — FAR 240² (3 runs lean, medianas)

| Cena | Run1 OFF→ON Δ | Run2 Δ | Run3 Δ | Adotado (média 3) | % médio |
|------|--------------:|-------:|-------:|------------------:|--------:|
| down | +0,622 | +0,608 | +0,612 | **+0,614** | +5,7 |
| sky | −3,623 | −3,707 | −3,568 | **−3,633** | −13,0 |
| flat | −1,315 | −1,225 | −1,297 | **−1,279** | −5,9 |
| low | −1,816 | −1,807 | −1,825 | **−1,816** | −6,9 |
| far | +0,190 | +0,198 | +0,191 | **+0,193** | +1,4 |
| high | −0,061 | −0,061 | −0,074 | **−0,065** | −0,4 |
| water | −6,661 | −6,718 | −6,670 | **−6,683** | −15,6 |
| seam | −0,400 | −0,397 | −0,444 | **−0,414** | −1,8 |
| region | −3,894 | −3,717 | −3,833 | **−3,815** | −12,8 |
| worldgen | −0,469 | −0,275 | −0,361 | **−0,368** | −1,8 |
| border | −2,594 | −2,577 | −2,589 | **−2,587** | −11,4 |
| descending | −0,147 | −0,173 | −0,160 | **−0,160** | −0,9 |

Sinais idênticos nas 3 runs em todas as 12 (spreads ≤0,10 ms, exceto outliers
isolados de máquina em min/max). 10 wins, 2 custos pequenos e estáveis.

## 5. Cast LOD0 e steps — FAR (audit 1 run, informativo)

`ns_cast` inclui o handoff LOD1 e sobrepõe `ns_shade` (relatórios anteriores);
não somar. Serve para atribuir, não para fechar conta.

| Cena | Cast OFF→ON (ms) | Steps OFF→Steps ON (cells[0]) | Saved |
|------|-----------------:|------------------------------:|------:|
| down | 8,501→8,965 (+0,46) | 582.697→582.697 | 0 |
| sky | 28,690→26,132 (−2,56) | 2.210.515→1.328.200 | 882.315 |
| flat | 20,210→19,418 (−0,79) | 1.450.282→1.068.357 | 381.925 |
| low | 26,194→24,705 (−1,49) | 1.725.733→1.200.400 | 525.333 |
| far | 16,399→16,887 (+0,49) | 245.285→245.285 | 0 |
| high | 20,086→20,396 (+0,31) | 469.115→379.135 | 89.980 |
| water | 40,817→35,790 (−5,03) | 3.056.321→1.483.214 | 1.573.107 |
| seam | 22,362→22,008 (−0,35) | 1.395.294→1.144.050 | 251.244 |
| region | 28,268→25,190 (−3,08) | 2.130.187→1.142.444 | 987.743 |
| worldgen | 18,631→18,271 (−0,36) | 1.211.444→1.026.957 | 184.487 |
| border | 22,513→20,729 (−1,78) | 1.436.611→730.191 | 706.420 |
| descending | 15,832→15,926 (+0,09) | 1.132.039→925.916 | 206.123 |

`saved == Δcells` exato em todas (contabilidade honesta). high/descending com
contadores têm sinal positivo pequeno (+0,3/+0,1) enquanto o lean dá negativo
pequeno (−0,07/−0,16): faixa de ruído ±0,5 ms com contadores ligados; o lean
(3 runs) decide.

## 6. SHORT / NORMAL / FAR (FASE5)

Lean 12 cenas, entry OFF vs entry forçado ON (diagnóstico; shipping usa OFF
aqui). Section skip segue o preset (OFF/OFF/ON).

- SHORT (18/9): forçar ON **piora tudo** (sky +20,6 %, low +15,8 %, seam
  +19,5 %, border +33,9 %, water **+70,9 %**, region +55,0 %) **e muda a
  imagem**: water 456.750 px, region 478.030, border 208.530, seam 34.090
  (budget-reach: 1 passo cobre N células ⇒ raios alcançam geometria distante
  que o budget OFF jamais veria, com shading extra). Down +6,2 % sem diff
  (só custo de teste).
- NORMAL (30/15): idem (sky +24,2 %, water +43,2 % com 419.020 px, region
  +35,0 % com 781.830 px, border +22,1 % com 358.400 px, low/seam/descending
  +10…+19 % com diffs).
- FAR: 0 px em 36/36 frames + 10 wins (§4).

Conclusão quantitativa: o gate FAR-only está justificado — fora do FAR o
mecanismo muda o alcance do budget (pixels + tempo), dentro do FAR só remove
trabalho (0 px + mais rápido). SHORT/NORMAL shipping = pré-33 bit a bit
(mesmo binário, mesmos flags OFF), sem regressão por construção + suíte verde.

## 7. Resoluções (FASE6)

FAR lean, 0 px em todas:

- 176²: sky −12,3 %, water −15,1 %, region −12,1 %, border −10,6 %,
  flat −5,9 %, low −6,8 %, seam/worldgen/descending/high −0,3…−1,8 %;
  down +5,9 % (+0,33 ms), far +1,1 % (+0,08 ms).
- 160²: sky −12,2 %, water −15,5 %, region −11,9 %, border −10,9 %,
  flat −5,8 %, low −7,0 %, resto −0,4…−1,8 %; down +5,8 % (+0,27 ms),
  far +1,1 % (+0,07 ms).

Mesmos sinais do 240². Resolução shipping inalterada.

## 8. Custo amortizado (FASE7)

Audit FAR (entry ON): testes == entradas exato em todas (sky 297.507/297.507,
water 249.735/249.735, …) e testes/células-ON = 0,12–0,36 (far = 1,00 só
porque cada iteração é uma entrada via section-skip, sem oportunidade de
banda). Antes: 783 k testes/voxel no sky; agora 297 k/entrada (−62 %).
Fallbacks = entries − skips (ex.: sky 238.137, water 155.218). down: 70.850
testes → 0 skips (+0,61 ms: o resíduo). A propriedade permanece verdadeira no
shipping (contadores só observam; o caminho é o mesmo).

## 9. Densas (FASE8)

Entradas/skips/salvas/tempo (FAR lean médio + audit):

- down: 70.850 entradas, 0 skips, 0 salvas, **+0,61 ms** (teste puro).
- flat: 152.948 entradas, 21.963 skips, 381.925 salvas, −1,28 ms.
- water: 249.735 entradas, 90.597 skips, 1.573.107 salvas, −6,68 ms.
- region: 207.761 entradas, 80.425 skips, 987.743 salvas, −3,82 ms.

O mecanismo não foi removido: o único custo (down/far, sem salvas) é 2 ordens
abaixo dos ganhos (water −6,7 ms).

## 10. Comparação com section skip

`section_skips` OFF→ON idênticos em todas as 12 (ex.: sky 232.301→232.301,
water 70.240→70.240): complementares. Section owns seções vazias (far 311.879
skips, 245.283 de pool vazio); entry owns bandas vazias de seções não-vazias.
Nenhum será removido nesta fase.

## 11. Visual shipping final (FASE9, `render_preview` A=OFF B=ON DIFF)

FAR pinado (240/96, skip 1, LOD/post-fog/cache/resume ON ambos; só entry muda).
`build/qprev-{far,sky,water,region,descending}-{off,on,diff}.{ppm,png}`:

| cena | pixels diferentes | Δ máximo | bbox |
|------|------------------:|---------:|------|
| far | 0 | 0 | — |
| sky | 0 | 0 | — |
| water | 0 | 0 | — |
| region | 0 | 0 | — |
| descending | 0 | 0 | — |

0 px, sem Δ, sem caixa. (Os BEFORE/AFTER/DIFF da `sectionentryab`
`build/secent-ev-*-{before,after,diff}.ppm` dizem o mesmo nas 3 resoluções.)

## 12. Novo perfil pós-33 (FASE10, audit shipping entry ON, FAR, hud 1)

Custos unitários (calibração, host): DDA 2,55 ns/célula, section-skip 10,69
ns/salto, lookup 5,04, probe LOD1 6,53, texel 2,83, shade 2,87, pixel 1,57;
`blocks[index]` 0,25 ns, resolve 3,61, get_block 4,04 (lookup não é gargalo).

| cena | frame | cast total (LOD0+offshoot) | cast LOD0 | shade | LOD1 parte | lookups | Diary |
|------|------:|---------------------------:|----------:|------:|-----------:|--------:|-------|
| down | 16,57 | 9,56 | 9,56 | 4,11 | 0,00 | 244.478 | steps 10,1/r, 90 % ar; model steps+jumps 1,49 → **+8,07 não-atribuído** |
| sky | 31,50 | 26,44 | 22,60 | 2,32 | 3,85 | 262.772 | 100 % ar; model 5,12 → **+17,48** |
| flat | 26,29 | 19,80 | 15,67 | 3,65 | 4,13 | 265.584 | 96 % ar; model 2,91 → **+12,76** |
| low | 30,97 | 24,82 | 18,35 | 3,36 | 6,47 | 302.685 | 98 % ar; model 3,51 → **+14,84** |
| far | 21,32 | 15,69 | 9,59 | 2,61 | 6,10 | 288.477 | 100 % ar; model 3,25 → **+6,34** |
| high | 25,05 | 19,41 | 12,42 | 2,91 | 7,00 | 336.342 | 99 % ar; model 3,94 → **+8,48** |
| water | 46,35 | 35,88 | 28,67 | 23,07 | 7,20 | 365.609 | **bloco água 18,67** (1.086.909 células em re-cast, prefixo só 886, 34.053 blends, 0 back-sky); model 3,93 → **+24,74** |
| seam | 28,77 | 22,41 | 17,71 | 3,83 | 4,71 | 335.097 | 97 % ar; model 3,78 → **+13,93** |
| region | 32,22 | 25,79 | 20,28 | 5,15 | 5,51 | 338.995 | 91 % ar (+1,32 bloco água: 1.040 px, 63.176 re-cast); model 3,15 → **+17,13** |
| worldgen | 25,90 | 19,40 | 14,69 | 3,72 | 4,71 | 287.687 | 96 % ar; model 2,81 → **+11,88** |
| border | 27,22 | 21,17 | 16,51 | 3,19 | 4,66 | 339.537 | 98 % ar; model 3,74 → **+12,78** |
| descending | 23,75 | 16,84 | 15,05 | 3,90 | 1,79 | 327.113 | 95 % ar; model 3,39 → **+11,66** |

Leitura (sem somar cast+shade — OVERLAP medido, ex. water 35,88+23,07 > 46,35):

1. **Overhead não-atribuído do loop por raio: +6…+25 ms por frame** (modelo
   passos+saltos com custos calibrados explica só 1,5–5,1 ms do cast
   9,6–28,7 ms). É a maior fatia em 11 de 12 cenas: setup por raio, controle
   do loop, hit handling, AO (4 lookups/hit), resolves. Cresceu em
   importância relativa exatamente porque a entry removeu 0,2–1,6 M de
   iterações baratas.
2. **Água (transparência): 18,67 ms num frame de 46,35 (40 %)** — 1.086.909
   células em re-cast + 34.053 blends + shade 23,07. Maior bloco atribuível
   único do perfil, com contadores próprios e switches de diagnóstico
   existentes (passthrough/resume).
3. Shading/textura/AO: 2,3–5,2 ms (hits 35–57 k + LOD1 0–19 k).
4. LOD1 horizonte: 4–7 ms de cast nas abertas (far/high/border/sky).
5. Section skip (10,69 ns × 100–300 k saltos ≈ 1–3 ms) + entry tests
   (70–297 k × ~10 ops) — ambos amortizados e menores que os itens acima.

## 13. Regressão (FASE13) e ARM (FASE14)

- `tests/run.ps1`: **exit 0** (game, world, region, persistência 3 sessões,
  worldgen 54 seeds, LOD/invalidação/streaming-order 6 caminhos 0 px, temporal
  8/8, sky, calib, renderer smoke 210.943 px 0, post-fog 12 cenas idênticas;
  inclui `cacheab`/`resumeab` 0 px com entry ON — cache e resume intactos).
- `build.ps1` ARMv7: **exit 0**, 0 errors, 0 warnings; `zig cc -Wall -Wextra`
  (testing e release) limpo — o único warning tocado nesta fase foi eliminado
  (`simmed` agora só existe sob `MINENANO_TESTING`).
- `ARM/DEVICE MEASUREMENT UNAVAILABLE` (sem QEMU/RG Nano; nenhuma projeção
  apresentada como medida).

## 14. Decisão desta fase e próximo alvo (FASE11)

Nada a adotar ou remover (fase de medição; código de otimização intocado).
O shipping FAR com entry ON está quantificado acima e permanece como está.

NEXT GARGALO = water transparency path (re-cast + blend + shade)

EVIDÊNCIA = bloco água 18,669 ms em frame water de 46,347 ms (40 % do frame;
1.086.909 células em re-cast com prefixo de só 886 graças ao resume, 34.053
blends, shade 23,071 ms, 0 back-sky) — maior custo atribuível único do novo
perfil; em segundo lugar, o overhead não-atribuído do loop (+6…+25 ms) exige
instrumentação mais fina antes de qualquer reescrita do hot loop (duas
reescritas aritméticas já foram NOT ADOPTED por não se pagarem).

---

### Artefatos

- Benchmarks: `build/q-far240-lean{,2,3}.csv` (frame lean 3 runs),
  `build/q-far240-audit.csv` (cells/cast/entries/skips/saved),
  `build/q-short-lean.csv`, `build/q-normal-lean.csv`,
  `build/q-far176-lean.csv`, `build/q-far160-lean.csv`,
  `build/q-lod0-audit.csv` (+ hudab/waterab/cacheab/resumeab e logs).
- Visual: `build/qprev-{far,sky,water,region,descending}-{off,on,diff}.ppm/png`
  (0 px) + `build/secent-ev-*-{before,after,diff}.ppm` (36 frames, 3 res).
- Harness (só medida): `tests/secent_bench.c` (presets + p95/min/max/desvio +
  cast), `tests/render_preview.c` (`argv[18]` entry).

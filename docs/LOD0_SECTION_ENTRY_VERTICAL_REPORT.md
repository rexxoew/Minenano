# LOD0 conditional section-entry vertical occupancy — hipótese, prova, implementação e decisão: **ADOPTED** (2026-09-27)

Fase única: usar o metadado vertical já existente (`section_min/max[8]`,
Iteration 32) **uma vez na entrada de cada seção 16³**, nunca por voxel.
Nenhuma outra otimização. LOD1 post-fog cap, frame-column cache e water resume
intocados.

**Decisão: ADOPTED (FAR only, via preset).** 0 px em 36 frames (12 cenas ×
240²/176²/160²) + 112 raios sintéticos; `tests ≈ entries << cells` (sky 297 k
testes vs 1.328 k células ON, antes 783 k testes/voxel); remove 0,18–1,57 M
células/frame; lean shipping-equivalente (64 pares, 3 runs) vence em **10 de 12**
(sky −16 %, water −20 %, region −18 %, border −15 %, flat −9 %, low −10 %,
seam/high/worldgen/descending −1…−5 %) com apenas down +2,2 % (+0,25 ms) e far
+1,4 % (+0,20 ms, sem oportunidade: pool 2). Suite + ARM verdes.

---

## 1. Baseline

FAR 240/96, section skip ON (Iteration 31–32). Auditoria pré-fase = OFF desta
fase (section ON, entry OFF), 1 run com contadores:

| cena | células OFF | entries OFF→ON |
|------|------------:|---------------:|
| down | 582.697 | 70.850 testes, 0 skips |
| sky | 2.210.515 | 297.507 testes |
| flat | 1.450.282 | 152.948 |
| low | 1.725.733 | 186.308 |
| far | 245.285 | 245.285 (tudo via section skip) |
| high | 469.115 | 295.164 |
| water | 3.056.321 | 249.735 |
| seam | 1.395.294 | 211.511 |
| region | 2.130.187 | 207.761 |
| worldgen | 1.211.444 | 140.991 |
| border | 1.436.611 | 262.916 |
| descending | 1.132.039 | 196.708 |

Frame lean OFF (3-run medians, §9): down 11,44, sky 30,58, flat 23,79, low
28,48, far 14,06, high 17,57, water 47,88, seam 24,76, region 33,07, worldgen
21,59, border 24,22, descending 18,90 ms (estação mais lenta que a da Iteração
32; deltas % cancelam a deriva por serem interleaved).

## 2. Hipótese

Iteração 32 provou: "vertical funciona, mas consultar/simular por voxel custa
+0,40…+1,16 ms em 6 cenas" (teste em 0,5–1,2 M voxels/frame + simulação).
Hipótese desta fase: a seção tem altura fixa (16); na entrada, o intervalo de Y
da trajetória dentro da seção (`Y(t_enter)→Y(t_exit)`) decide tudo — sem
interseção com `[min,max]` ⇒ toda a passagem é ar para qualquer X/Z ⇒ 1 salto;
com interseção ⇒ DDA normal com **zero** verificações verticais até a próxima
seção. Custo amortizado por ~10 células/seção em vez de por voxel.

## 3. Metadado

Reuso integral da Iteração 32, sem mudança de formato: `section_min/max[8]`
(local 0..15), derivado no load junto ao `section_empty`, expand conservativo
no place, nunca encolhe, não persistido, exposto em `WorldColumnView`
(`src/game/world.h:54-66,114-122`). Nenhum byte novo, nenhum custo novo de
streaming. Prova de conservação inalterada ("acima do max / abaixo do min é
vazio para qualquer X/Z").

## 4. Matemática

`t_enter_section` = `travelled` atual (entrada na 1ª célula da seção);
`t_exit_section` = min das saídas por face (via `tx/ty/tz + (n−1)*ddd`, sem
divisões, cópias — o vivo é preservado); `Y(t) = py + ry·t` (2 mults).
Sem interseção de `[Y_enter,Y_exit]` com `[gmin, gmax+1)` ⇒ seguro pular;
com interseção (inclui entrada na banda) ⇒ fallback. Condição necessária
para min/max (não suficiente para afirmar bloco) — nunca o contrário.
Casos sem nenhum float além do sinal: `ry==0`, acima+subindo, abaixo+descendo
(Y monótona para longe). Casos toward (acima+descendo, abaixo+subindo):
`Y_exit` por mults + margem 1e-4 (cobre ~2e-06 de arredondamento); margem
violada ⇒ fallback conservativo (performance, nunca correção).

## 5. Implementação (uma só)

`src/renderer/voxel_renderer.c` (`cast_impl`):

- Flag `lod0_section_entry_vertical_enabled` (fora do guard; default **1**,
  preset-gated FAR-only em `apply_render_dist`, mesma regra do section skip —
  SHORT/NORMAL preservam alcance de budget e evitam custo em budget curto;
  setter test-only).
- Estado por raio: `ent_valid` (0 = acabou de entrar / iniciou / resume /
  pós-jump; 1 = dentro com decisão fallback). Topo do loop: 1 branch
  `if (!ent_valid)` (predominantemente falso). Invalidação: passo-Y que cruza
  fronteira 16 (`(y&15)==0/15`, só em passos Y), troca de chunk (reusa
  `new_chunk`, custo zero), qualquer jump (section-skip e entry-sim, 1 assign
  em eventos raros). **Zero** `y>>4`/loads/compares de seção por voxel em
  fallback.
- Teste de entrada (só quando `!ent_valid`): loads `empty/min/max` (3 B, por
  entrada); vazio ⇒ fallback (section skip é dono); entrada na banda ⇒
  fallback; away/level ⇒ skip; toward ⇒ `t_exit` por mults + `Y_exit`, margem
  1e-4, skip ou fallback. **Zero divisões, zero floor, zero resolve.**
- Execução do skip: simulação DDA bit-exata (mesmas ops/tie-break do passo
  simples, só cheques de caixa — sem loads, sem banda, banda já provada),
  `jumped=1`, `ent_valid=0`; contorno externo (bounds/chunk/index rebuild
  inteiro, handoff) reutilizado sem duplicação. Fallback: `ent_valid=1`, DDA
  normal.
- Protótipo per-voxel anterior (`lod0_vertical_skip_enabled`, default 0, mais
  divisão morta `else if (0 && …)`) intocado e desligado — não reaberto.

## 6. Testes sintéticos (FASE7)

14 direções × 8 cenas (acima-descendo/subindo, abaixo-subindo/descendo, level,
tangência max/min ±0,001, quase-vertical ±, vertical ±, diagonal neg, grazing
x/z) = 112 raios via `debug_cast` OFF vs ON: **0 falhas** (hit, material,
distância ±1e-3, face, célula). Cobrem itens 1–16 da fase (acima/abaixo,
exato max/min, tangência, quase-paralelo, crescente/decrescente, boundary,
dentro da faixa, vazia, 1 camada, cave/árvore via worldgen real, água).

## 7. Ray equivalence (FASE8)

Os 112 sintéticos registram primeiro hit + material + distância + face + seção:
idênticos (só células mudam). `rays` idênticos OFF→ON por cena (water
91653→91653). Nenhum hit diferente: PARAR não acionado.

## 8. Image diff (FASE6 gate)

`tests/section_entry_ab.c` (`sectionentryab`): A = section ON + entry OFF,
B = section ON + entry ON. Mesmas seed/pose/yaw/pitch/day/fog/dist/LOD/res/
skip/cap/cache/resume. 64 pares? Não — 1 par OFF/ON por cena com contadores
para células (determinístico) + lean separado para frame; pixels comparados
byte a byte, `hud 0`.

| suite | cenas | px |
|-------|------:|--:|
| 240² | 12 | **0** |
| 176² | 12 | **0** |
| 160² | 12 | **0** |

36 frames, 0 px. `section_skips` idênticos OFF→ON em todas (sky 232301→232301):
complementar, entry nunca rouba skip vazio. Evidência
`build/secent-ev-{far,high,sky,descending,water}-240-{before,after,diff}.ppm`
(diffs pretos).

## 9. Benchmark (FASE10 lean, A B A B …, 64 pares + 6 warm-up)

`tests/secent_bench.c` (`argv[5]` stats 0 = lean shipping-equivalente).
Média das 3 runs 240² (spreads ≤0,10 ms):

| Cena | Frame OFF | Frame ON | Delta | % | Steps OFF | Steps ON | Entries | Skips |
|------|----------:|---------:|------:|--:|----------:|---------:|--------:|------:|
| down | 11,444 | 11,700 | **+0,256** | +2,2 | 582.697 | 582.697 | 70.850 | 0 |
| sky | 30,561 | 25,648 | −4,910 | −16,1 | 2.210.515 | 1.328.200 | 297.507 | 56.424 |
| flat | 24,941 | 22,771 | −2,164 | −8,7 | 1.450.282 | 1.068.357 | 152.948 | 21.963 |
| low | 28,503 | 25,545 | −2,959 | −10,4 | 1.725.733 | 1.200.400 | 186.308 | 25.962 |
| far | 14,009 | 14,209 | **+0,201** | +1,4 | 245.285 | 245.285 | 245.285 | 0 |
| high | 17,578 | 17,396 | −0,178 | −1,0 | 469.115 | 379.135 | 295.164 | 9.572 |
| water | 47,864 | 38,031 | −9,861 | −20,6 | 3.056.321 | 1.483.214 | 249.735 | 90.597 |
| seam | 24,733 | 23,574 | −1,159 | −4,7 | 1.395.294 | 1.144.050 | 211.511 | 27.608 |
| region | 33,104 | 27,176 | −5,917 | −17,9 | 2.130.187 | 1.142.444 | 207.761 | 80.425 |
| worldgen | 21,645 | 20,809 | −0,830 | −3,8 | 1.211.444 | 1.026.957 | 140.991 | 9.652 |
| border | 24,254 | 20,578 | −3,675 | −15,2 | 1.436.611 | 730.191 | 262.916 | 46.782 |
| descending | 19,123 | 18,439 | −0,651 | −3,4 | 1.132.039 | 925.916 | 196.708 | 22.248 |

(Steps = `cells[0]` audit 1-run; Entries/Skips idem; `saved == Δcells` em todas,
ex.: sky 882.315.) 176²/160² repetem os sinais (sky −15,7/−15,5 %, water
−20,2/−20,4 %, down +2,3/+2,6 %, far +0,3/+1,7 %).

## 10. Custo por seção (FASE9/13)

Contadores novos (append): `section_entries`, `entry_fallbacks`,
`entry_cells_saved`; `vertical_pool` = testes de entrada, `vertical_skips` =
skips (protótipo voxel morto deixa `vertical_hits` = 0).

| cena | tests | entries | tests/cellsON | skips | saved | cells/skip |
|------|------:|--------:|:-------------:|------:|------:|-----------:|
| sky | 297.507 | 297.507 | 0,22 | 56.424 | 882.315 | 15,6 |
| water | 249.735 | 249.735 | 0,17 | 90.597 | 1.573.107 | 17,4 |
| region | 207.761 | 207.761 | 0,18 | 80.425 | 987.743 | 12,3 |
| border | 262.916 | 262.916 | 0,36 | 46.782 | 706.420 | 15,1 |
| down | 70.850 | 70.850 | 0,12 | 0 | 0 | — |
| far | 245.285 | 245.285 | 1,00 | 0 | 0 | — |

`tests == entries` em todas (igualdade exata) e `tests << cells` (0,12–0,36,
far = 1,00 só porque cada iteração é uma entrada via section-skip — sem
oportunidade, pool 2 de banda). Falha conceitual (`tests ≈ cells0`) não
ocorreu: antes eram 783 k testes/voxel no sky, agora 297 k/entrada (−62 %).
Custo por entrada: 3 loads + 2–20 ops (in-band só 2 compares; toward +3
mults); por skip: +simulação só-bounds (~10 passos × 11 ops). Down paga 70.850
testes (~10 ops) por 0 economia = +0,25 ms; far paga 245 k testes de 1 load
(seções vazias, dono é o section skip) = +0,20 ms. Ambos amortizados pelos
−3…−10 ms das 10 vencedoras.

## 11. Células economizadas / por cena / vs section skip (FASE11–12)

- Economizadas (audit): sky 882 k, water 1.573 k, region 988 k, border 706 k,
  low 525 k, flat 382 k, seam 251 k, descending 206 k, worldgen 184 k, high
  90 k; down/far 0. `saved == Δcells` exato (contabilidade honesta).
- Abertas (far/high/sky/border/descending): 4 wins + far neutro (legítimo:
  311.879 section skips, entries de banda = 2 — nada a fazer). Densas
  (down/flat/water/region/low): 4 wins + down +2,2 % (única perda; 3× menor que
  os +12 % do protótipo voxel e que os +0,71 ms do section skip em down,
  aceita pelo mesmo precedente de custo-por-ganho).
- A = section atual, B = section + entry: `section_skips` idênticos em todas
  (complementares); entry permite ao section trabalhar igual (não menos);
  remover qualquer um perderia far (section) ou sky/water (entry). C isolado
  não rodado em grade (desnecessário: B prova complementaridade e a decisão
  repousa no custo denso, não em redundância).

## 12. ARM/QEMU

`ARM/DEVICE MEASUREMENT UNAVAILABLE` (sem QEMU/RG Nano). `build.ps1` ARMv7
exit 0, 0 warnings. Nenhum FPS alegado; sem `PROJECTION`.

## 13. Decisão: **ADOPTED (FAR-only)**

| critério §17 | resultado |
|--------------|-----------|
| 0 px | ✅ 36 frames + 112 raios |
| hits idênticos | ✅ |
| custo amortizado | ✅ tests==entries << cells |
| ganho real | ✅ −0,6…−9,9 ms, 10/12, 3 runs estáveis |
| consistência abertas | ✅ 4 wins + far neutro explicado |
| densas sem regressão significativa | ✅ só down +0,25 ms (+2,2 %); flat/water/region/low vencem |
| redução real | ✅ 0,18–1,57 M, saved==Δ |
| suite/build verdes | ✅ (abaixo) |

Shipping: default ON + `apply_render_dist` replica `skip_empty` (FAR ON,
SHORT/NORMAL OFF — preserva alcance de budget e evita custo em budget curto).
Sem `MINENANO_TESTING` a checagem dobra para o teste de entrada (1 branch
bem-previsto/voxel + máscara só em passos Y).

## 14. Regressão (FASE16)

- `tests/run.ps1`: **exit 0** (game, world, region, persistência 3 sessões,
  worldgen 54 seeds, LOD/invalidação/streaming-order 6 caminhos 0 px, temporal
  8/8, sky, calib, renderer smoke 210.943 px 0, post-fog 12 cenas idênticas).
- `build.ps1`: **exit 0**, 0 errors, 0 warnings.
- `zig cc -Wall -Wextra` (testing e release) dos arquivos tocados: 0 warnings.

## 15. Arquivos

| arquivo | mudança |
|---------|---------|
| `src/renderer/voxel_renderer.c` | flag entry default 1 + preset FAR-only; `ent_valid` + teste de intervalo sem divisões + simulação só-bounds bit-exata; invalidação em passo-Y/chunk/jumps; contadores |
| `src/renderer/voxel_renderer.h` | setter + `section_entries/entry_fallbacks/entry_cells_saved` (append) |
| `tests/section_entry_ab.c` | `sectionentryab` (112 sintéticos + 12 cenas + BEFORE/AFTER/DIFF) |
| `tests/secent_bench.c` | A/B 64 pares, `argv[5]` stats audit/lean |
| `docs/LOD0_SECTION_ENTRY_VERTICAL_REPORT.md` | este relatório |
| `docs/CHANGELOG.md` | Iteration 33 |

Artefatos: `build/secent-benchlean-240{,-2,-3}.csv`, `build/secent-benchlean-{176,160}.csv`,
`build/secent-ev-{far,high,sky,descending,water}-240-{before,after,diff}.ppm`
(diffs pretos). Protótipo voxel anterior permanece default 0 (morto).

## 16. Próximo gargalo

1. `skip_pool == cells0`: o section skip ainda testa por voxel (1 load/iteração;
   down paga +0,71 ms com 0 saltos). Candidato da Iteração 31, intacto:
   occupancy condicional só na troca de seção/coluna.
2. `far` neutro para entry (pool 2): correto — seções vazias são do section
   skip; entry só entra nas não-vazias.
3. `down` +0,25 ms: 70.850 testes de entrada (todas fallback in-band) sem
   nenhum skip. Baratear fallback in-band (flag "seção totalmente ocupada"
   `min==0&&max==15` ⇒ 0 comparações de banda?) pouparia ~1/3 do resíduo.

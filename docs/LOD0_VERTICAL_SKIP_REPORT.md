# LOD0 vertical empty-space skip — auditoria, prova, implementação e decisão: **NOT ADOPTED** (2026-09-26)

Fase única: reduzir o número de células de AR percorridas pelo CAST LOD0 primário
usando informação estrutural da seção. Uma otimização por fase, gate de 0 px,
A/B interleaved, regressão e decisão. Nada de LOD1, POST-FOG CAP, frame-column
cache, water resume, névoa, render distance, resolução, worldgen ou input foi
tocado (além do metadado novo, conservativo, derivado no load).

**Decisão: NOT ADOPTED.** O mecanismo é **0 px em 36 comparações de frame**
(12 cenas × 240²/176²/160², 64 pares cada, mais 72 raios sintéticos e 200 seções
de metadados) e remove **0,13–1,79 M células/frame** onde há céu sobre terreno
(sky −57 %, water −59 %, region −61 %, border −64 %), mas o frame
shipping-equivalente (contadores off, 3 execuções, 64 pares interleaved) ganha
em 5 cenas e **perde em 6, de forma estável nas 3 execuções**: down **+1,16 ms
(+12 %)**, flat +0,77, worldgen +1,11, seam +0,67, low +0,40, descending +0,41 —
contra sky −1,53, water −3,51, region −2,22, border −1,67, high −0,23. O overhead
do teste por iteração + simulação supera a economia nas cenas moderadas/densas.
Fica no código com default `0` só para o A/B ser reproduzível (§15), precedente
do índice incremental (NOT ADOPTED) e do probe cache LOD1.

---

## 1. Problema

O cast LOD0 primário é 95–100 % células de AR em cenas abertas ( sky 2,21 M,
water 1,92 M no primário, region 2,01 M, border 1,42 M — `docs/LOD0_PRIMARY_CAST_REPORT.md`
§5). O section occupancy skip remove AR de seções **inteiramente** vazias
(far −15,9 ms, high −18,1, border −10,0, sky −8,4), mas não pode pular uma seção
que contém algum bloco: um raio atravessando Y alto de uma seção cujo terreno
está em Y baixo anda célula por célula pelo AR. `skip_pool == cells0` em todas
as cenas — todo iteração paga o teste. Este é o alvo: AR **dentro** de seção
não-vazia, acima do terreno.

## 2. Baseline

FAR (240 passos, 96 fog, skip on, 60 frames/cena, auditoria pré-fase):

| cena | mediana | cast | células LOD0 |
|------|--------:|-----:|-------------:|
| down | 14,44 | 7,33 | 582.697 |
| sky | 31,47 | 26,06 | 2.210.515 |
| flat | 25,25 | 18,60 | 1.450.282 |
| low | 30,11 | 23,93 | 1.725.733 |
| far | 20,81 | 15,35 | 245.285 |
| high | 24,37 | 18,44 | 469.115 |
| water | 47,21 | 36,60 | 3.056.321 |
| seam | 26,65 | 19,80 | 1.395.294 |
| region | 32,63 | 25,97 | 2.130.187 |
| worldgen | 24,27 | 17,59 | 1.211.444 |
| border | 27,67 | 21,43 | 1.436.611 |
| descending | 21,59 | 14,66 | 1.132.039 |

Microbench (host): `world_resolve_column` 3,7 ns, `world_get_block` 3,8 ns,
`blocks[index]` 0,25 ns — não perseguir lookup. `miss_budget = 0` nas 12 (FAR:
geometria decide, não orçamento).

## 3. Metadado escolhido: A = min/max Y (adotado para o protótipo; shipping OFF)

FASE1 — a seção conhece seus blocos em `WorldChunkColumn.blocks` (8×4096 B +
8×4096 meta), `section_empty[8]` derivado no load/generate por
`update_section_empty` (scan 4096, 1× por seção, não por frame), invalidado
(conservativo, nunca re-derivado) em `world_set_block` não-ar, nunca persistido
(re-derivado no load via `region_store`), zerado em `world_set_seed` /
`world_request_window`, exposto via `WorldColumnView`. Sem atualização parcial:
streaming é atômico por seção (`active_section`).

FASE2 — comparado:

- A) `section_min[8]` + `section_max[8]` (Y local 0..15 do menor/maior não-ar;
  vazio = don't-care 0/15 = "totalmente ocupado" para um esquecimento custar
  velocidade, nunca correção; pré-load 0/15; 16 B/coluna, 400 B total).
- B) máscara de 16 bits por seção (1 bit por camada Y; mesmos 16 B/coluna).

Escolhido **A**, porque camadas inteiramente vazias com ocupadas acima **e**
abaixo na mesma seção são raras no gerador (tronco conecta solo à copa; torre
tem postes por camada; casas têm paredes/telhado; cavernas têm pedra ao redor —
a camada segue ocupada). O caso comum é banda inferior ocupada + banda superior
vazia (altura), onde A e B são equivalentes (topo vazio). A expande em O(1) no
place (`min=min`, `max=max`), nunca encolhe no remove (superset = seguro:
"acima do max / abaixo do min é vazio" permanece verdade), mesmo scan 4096 do
`section_empty` (sem custo extra mensurável no load). B só venceria em gaps
interiores vazios, que não aparecem na auditoria.

## 4. Prova de segurança

`max`/`min` são extremos globais sobre **todo X/Z** da seção 16³ (scan total,
expand conservativo). Logo:

- `y > global_max` ⇒ nenhuma célula `(x',y',z')` com `y' > max` nesta seção
  contém bloco, para **qualquer** `x'/z'`;
- `y < global_min` ⇒ idem abaixo.

O raio é 3D, então o alvo é `min(section_exit_t, y_plane_t)`:

- em nível/subindo acima do max, ou em nível/descendo abaixo do min: todo o
  resto da seção é vazio ⇒ saída da seção;
- descendo acima do max: plano `y=gmax+1` (entrada na célula max) vs saída;
- subindo abaixo do min: plano `y=gmin` vs saída.

Estado DDA preservado (célula, x/y/z, tx/ty/tz, travelled, face de entrada,
iterations, coluna resolvida, índice): só a quantidade de passos muda, nunca a
trajetória. Implementação **bit-exata por simulação** (§5): sem divisão, sem
floor, sem tie guard — o loop interno executa as **mesmas** operações e o
**mesmo** tie-break do passo simples (`tx<ty&&tx<tz / ty<tz / else`), só sem
loads/hit tests, até a primeira célula que precisa de inspeção (y na banda ou
fora da caixa 16³). Intermediárias são AR provado. O `travelled/tx/ty/tz`
final é o acumulado exato de N passos, não uma divisão — 0 px por construção.
Bounds/chunk/índice do contorno externo rodam inalterados (índice rebuild
inteiro, exato).

O protótipo por **divisão** (exit/plane via `(face−p)/r` + floor + rebuild por
divisão, com tie guard 1e-4) foi implementado primeiro, removeu as mesmas
células, mas introduziu **1 px estável em water (48,104)**: `d` 22,3714316 vs
22,3674297 (1 ulp), `hitpos` no limite do texel (`frac` 0,43744 vs fronteira
7/16 = 0,4375, a 6e-05), texel 6→7 (`2a5ecc` → `3266d4`, +8), blend +4
(`6592ce` → `6996d2`). Mesma classe raiz do 1 px pré-existente do section skip
(divisão vs acumulação em ângulo rasante, `descending` 1 px/par), mas em local
novo (texel, não corner) — divergência **nova**, não herdada. O protótipo por
divisão foi **desligado** (`else if (0 && …)`, morto, só registro) e a simulação
acima é o caminho testado. Sem a simulação, o gate de 0 px reprovaria.

## 5. Implementação (uma só)

- `src/game/world.h`: `section_min[8]`, `section_max[8]` + doc conservativa;
  `WorldColumnView` expõe os dois ponteiros.
- `src/game/world.c`: `update_section_empty` computa vazio+min/max no mesmo
  scan; `world_set_block` não-ar expande (`vazio→min=max=ly`, senão
  `min=min/max=max`); remoção nunca encolhe; pré-load e shift/seed = 0/0/15
  (totalmente ocupado); `world_resolve_column` expõe.
- `src/renderer/voxel_renderer.c`: `lod0_vertical_skip_enabled = 0` (fora do
  guard, constante 0 dobra o bloco no release) + setter test-only;
  `LodStats.vertical_skips/pool/hits` (append, CSV estável); cache por raio
  (`vcache_sec/blocks/empty/gmin/gmax`: loads só na entrada da seção, FASE9);
  simulação unificada (§4, `vsim`, só `simmed>1` conta como skip; `simmed==1`
  adota sem contar). Nenhum toque em section skip, LOD1, post-fog, cache,
  water resume, fog, resolução, worldgen.
- `src/renderer/voxel_renderer.h`: setter + 3 contadores.
- Harness: `tests/lod0_vertical_skip.c` (metadados + 72 raios + 12 cenas 0 px +
  evidência BEFORE/AFTER/DIFF), `tests/vskip_bench.c` (A/B 64 pares,
  `argv[5]` stats 1 = audit / 0 = lean shipping-equivalente).

## 6. Trajetória / hit equivalence

- Metadados: 200 seções da janela residente vs scan força-bruta (vazio, lo, hi):
  **0 falhas**; regra de edição expand+no-shrink OK.
- 72 raios sintéticos (vertical, quase-vertical, horizontal ±, diagonal 3D ±,
  grazing x/y/z, 6 cenas × 12 dirs) via `voxel_renderer_debug_cast`, OFF vs ON
  (bloco, face_axis/step, distância ±1e-3, célula): **0 falhas**.
- `rays` idênticos OFF vs ON em todas as cenas (ex.: water 91653→91653).

## 7. Image diff (gate absoluto)

A = section skip ON + vertical OFF; B = section ON + vertical ON. Mesma seed,
câmera, yaw/pitch, day phase, render distance (FAR 240/96), fog, LOD,
resolução, section skip. 64 pares por cena (1 par = OFF+ON), `hud 0`.

| suite | cenas | px_diff |
|-------|------:|--------:|
| 240² | 12 | **0** |
| 176² | 12 | **0** |
| 160² | 12 | **0** |

36 comparações de frame, 0 px. Contagens `section_skips` idênticas OFF→ON em
todas (ex.: sky 232301→232301) — vertical nunca rouba skip de seção (seção
vazia vai pelo `skipping`, não pelo vertical: complementares). Evidência em
`build/vskip-ev-{far,high,sky,descending,water}-240-{before,after,diff}.ppm`
(diffs pretos). Falha do protótipo por divisão preservada em
`build/vskip-water-240-{a,b}.ppm` (1 px, §4).

## 8. Benchmark interleaved (A B A B …, nunca AAAA BBBB)

Metodologia: 64 pares + 6 warm-up, medianas por braço, mesmo binário, cena por
cena. Frame de auditoria é inflado pelos contadores (+6,4 ms médio); a decisão
repousa no **lean** (contadores off). Tabelas lean = média das 3 execuções
240²; audit (contadores on) só para `cells/vskips`.

Lean 240² (shipping-equivalente, 3 runs estáveis, spread por cena ≤0,07 ms
exceto far ±0,03):

| Cena | Frame OFF | Frame ON | Delta | % |
|------|----------:|---------:|------:|--:|
| down | 9,458 | 10,622 | **+1,164** | +12,3 |
| sky | 23,304 | 21,782 | −1,522 | −6,5 |
| flat | 18,787 | 19,508 | **+0,722** | +3,8 |
| low | 22,787 | 23,192 | **+0,405** | +1,8 |
| far | 13,194 | 13,244 | +0,050 | +0,4 |
| high | 15,792 | 15,527 | −0,265 | −1,7 |
| water | 35,547 | 32,040 | −3,507 | −9,9 |
| seam | 19,860 | 20,499 | **+0,639** | +3,2 |
| region | 25,454 | 23,239 | −2,215 | −8,7 |
| worldgen | 17,788 | 18,922 | **+1,133** | +6,4 |
| border | 19,494 | 17,844 | −1,651 | −8,5 |
| descending | 15,842 | 16,257 | **+0,415** | +2,6 |

Audit 240² (1 run, cells + cast para atribuição):

| Cena | Cells OFF | Cells ON | Δcells | Vskips | Cast OFF→ON |
|------|----------:|---------:|-------:|-------:|------------:|
| down | 582.697 | 582.697 | +0 | 0 | 8,34→10,15 |
| sky | 2.210.515 | 945.124 | −1.265.391 | 96.365 | 28,84→26,84 |
| flat | 1.450.282 | 1.012.258 | −438.024 | 27.611 | 20,11→20,86 |
| low | 1.725.733 | 1.119.758 | −605.975 | 33.204 | 25,92→26,31 |
| far | 245.285 | 245.285 | +0 | 0 | 15,33→15,30 |
| high | 469.115 | 334.413 | −134.702 | 13.367 | 19,10→18,79 |
| water | 3.056.321 | 1.262.364 | −1.793.957 | 124.209 | 41,47→36,57 |
| seam | 1.395.294 | 1.030.289 | −365.005 | 68.150 | 21,63→22,48 |
| region | 2.130.187 | 830.596 | −1.299.591 | 119.021 | 28,14→25,05 |
| worldgen | 1.211.444 | 980.720 | −230.724 | 14.485 | 18,98→20,39 |
| border | 1.436.611 | 519.293 | −917.318 | 69.684 | 23,65→21,28 |
| descending | 1.132.039 | 749.040 | −382.999 | 46.061 | 15,81→16,43 |

Leitura: remove passos em 10 de 12 (até −61 %), mas o frame só vence em 5.
Flat/low/seam/worldgen/descending **removem 230–606 k células e mesmo assim
perdem** 0,4–1,1 ms — o overhead (teste por iteração + simulação) supera a
economia. Down (0 skips) paga +1,16 ms de teste puro.

## 9. Custo do novo teste (FASE9, obrigatório)

`vertical_pool` = iterações onde o teste rodou (não-skipping, tabela resolvida);
`vertical_hits` = y fora da banda (oportunidades); `vertical_skips` = saltos
`simmed>1` (economia real). 240² audit, 1 run:

- sky: pool 783.008, hits 103.587, skips 96.365 (13,1 células/skip);
- water: pool 1.185.935, hits 128.357, skips 124.209 (14,4/skip);
- region: pool 773.427, hits 124.748, skips 119.021;
- border: pool 326.350, hits 72.745, skips 69.684;
- down: pool 525.097, hits 57.600, skips **0** (só `simmed==1`, sem economia);
- far: pool **2**, hits 2, skips 0 (tudo em seção vazia, via section skip).

Cache por entrada (§5) tira os loads do caminho quente (só na troca de seção/
coluna); resta por iteração: `sec/col` (2) + banda (2) compares em registrador
+ simulação nos hits. Em densas (down: 525 k pools, 57,6 k sims de 1 passo)
isso custa +12 % sem remover nada. Em moderadas (flat: 953 k pools) custa mais
do que os 438 k loads/hit-tests economizados.

## 10. Cenas densas (FASE10)

water/region/down/flat — skips precisam de custo ≈0 onde não disparam:

- down **+1,16 ms** (0 skips, 0 células): regressão de teste puro;
- flat +0,72, worldgen +1,13 (moderadas, com 230–438 k células removidas e
  mesmo assim mais lentas);
- water −3,51 / region −2,22 (densas que vencem, porque o AR acima da água/
  vale domina);
- far +0,05 (neutro, pool 2).

Esperado era "ganho nas abertas, ≈0 nas densas". Obtido: ganho em 5 (nem todas
abertas), perda em 6 (inclui abertas flat/low/seam/worldgen/descending).
**Requisito não atendido.**

## 11. Comparação com section skip (FASE11)

A = section atual; B = section + vertical (este relatório); C = vertical
isolado (diagnóstico, não rodado em grade — desnecessário para a decisão).

- `section_skips` OFF→ON **idênticos** em todas as 12 (sky 232301→232301,
  water 70240→70240, …): seção vazia vai pelo section skip, nunca pelo
  vertical. **Complementares**, nenhum torna o outro redundante.
- Section sozinho (skipab FAR): far −15,92, high −18,08, border −10,02,
  sky −8,38, descending −4,37, seam −4,05 — e custa down +0,71, water +2,13,
  region +0,80.
- Vertical sozinho economizaria também nas vazias (simulação até a saída),
  mas a 1 saltos de N passos simulados vs 1 divisão do section skip — mais
  lento onde o section já resolve (far pool 2 prova: nada a acrescentar).
- Retirar o section existente é proibido pelo escopo e pelos números: vertical
  não substitui seu benefício (far).

## 12. Precisão / 1 pixel (FASE12)

Divergência pré-existente do section skip (rasante, divisão vs acumulação,
`descending` ~1 px/par) intocada. A/Bs separados CURRENT vs CURRENT+VERTICAL
(§7): simulação = 0 px novos em 36 frames. Divisão = 1 px novo estável em water
(§4, texel 6→7, causa provada, PPMs preservados). Baseline divergente não foi
usada para esconder nada: o gate do vertical foi cobrado em 0 px contra baseline
limpa por cena.

## 13. Resoluções

0 px em 240²/176²/160² (36 frames). Lean (shipping-equivalente, 1 run cada):

- 176²: mesmos sinais que 240² (sky −0,70 −5,6 %, water −1,80 −9,4 %, region
  −1,08 −7,9 %, border −0,83 −7,9 %, high −0,13 −1,5 %; down +0,63 +12,3 %,
  flat +0,41, low +0,20, seam +0,35, worldgen +0,55, descending +0,20).
- 160²: idem (sky −0,57, water −1,49, region −0,87, border −0,72, high −0,10;
  down +0,52, flat +0,41, low +0,24, seam +0,33, worldgen +0,48, descending
  +0,21). Resolução shipping inalterada.

## 14. Regressão / ARM

- `tests/run.ps1`: **exit 0** (suite completa: game, world, region, persistência,
  worldgen, LOD, invalidação, streaming order 6 caminhos 0 px, temporal 8/8,
  sky, calib, renderer smoke 210.943 px 0, post-fog cap 12 cenas idênticas).
- `build.ps1` (ARMv7 `arm-linux-musleabihf`): **exit 0**, 0 errors, 0 warnings.
- `zig cc -Wall -Wextra` dos harnesses: 0 warnings próprios (1 warning
  pré-existente `test_world.c:18 chunk_z` não tocado).
- `ARM/DEVICE MEASUREMENT UNAVAILABLE` — sem QEMU/RG Nano nesta estação;
  nenhum FPS alegado; projeções marcadas `PROJECTION` (nenhuma produzida).

## 15. Decisão: **NOT ADOPTED**

| critério | resultado |
|----------|-----------|
| 0 px | ✅ 0 px em 12×3 resoluções + 72 raios + metadados |
| mesmos hits | ✅ trajetória idêntica (só passos mudam) |
| ganho mensurável | ⚠️ −3,5 ms water, −2,2 region, −1,5 sky, −1,7 border, −0,2 high — mas média 12 cenas **−0,39 ms** com 6 perdas |
| redução real de steps | ✅ até −1,79 M/frame (−61 %) |
| benefício consistente nas abertas | ❌ flat/low/seam/worldgen/descending perdem 0,4–1,1 ms estáveis em 3 runs |
| custo aceitável nas densas | ❌ down +1,16 ms (+12 %), flat +0,77, worldgen +1,11 |
| sem regressão | ✅ suite + ARM verdes; sem regressão visual (0 px) |
| complexidade | ⚠️ +16 B/coluna, 1 teste/iteração + simulação no laço mais quente para ganho líquido negativo em metade das cenas |

Regra de parada: benefício inconsistente + custo em densas ⇒ **NOT ADOPTED ⇒
PARAR.** Nenhuma segunda otimização iniciada. Código fica com default `0` +
switch de teste (simulação bit-exata é o caminho testado; protótipo por divisão
morto em `else if (0 && …)` como registro do 1 px), precedente do índice
incremental. No release sem `MINENANO_TESTING` o bloco dobra para nada.

## 16. Arquivos alterados / artefatos

| arquivo | mudança |
|---------|---------|
| `src/game/world.h` | `section_min/max[8]` + doc conservativa; `WorldColumnView` expõe |
| `src/game/world.c` | scan único vazio+min/max; expand sem shrink; init 0/0/15; resolve expõe |
| `src/renderer/voxel_renderer.h` | setter test-only + `vertical_{skips,pool,hits}` (append) |
| `src/renderer/voxel_renderer.c` | `lod0_vertical_skip_enabled = 0`, cache por entrada, simulação `vsim` bit-exata, protótipo por divisão morto documentado |
| `tests/lod0_vertical_skip.c` | `verticalskipab` (metadados + 72 raios + 12 cenas 0 px + BEFORE/AFTER/DIFF) |
| `tests/vskip_bench.c` | A/B 64 pares, `argv[5]` stats 1/0 (audit/lean) |
| `docs/LOD0_VERTICAL_SKIP_REPORT.md` | este relatório |
| `docs/CHANGELOG.md` | Iteration 32 |

Artefatos: `build/vskip-bench-240.csv` (audit), `build/vskip-benchlean-240{,-2,-3}.csv`,
`build/vskip-benchlean-{176,160}.csv`, `build/vskip-ev-{far,high,sky,descending,water}-240-{before,after,diff}.ppm`
(diffs pretos), `build/vskip-water-240-{a,b}.ppm` (1 px do protótipo por
divisão, texel 6→7). Baseline §2 em `docs/LOD0_PRIMARY_CAST_REPORT.md`.

## 17. Próximo gargalo comprovado

1. **Teste por iteração é o novo `skip_pool`.** `vertical_pool` 0,5–1,2 M/frame:
   4 compares/iteração em registrador (após cache) + simulação nos hits custa
   mais do que os loads/hit-tests economizados nas moderadas. Candidato menor e
   barato (da fase anterior, não implementado aqui): **teste de ocupação
   condicional** — só re-ler `section_empty` (e bounds verticais) quando
   `y>>4`/coluna mudarem. Remove o load por iteração sem tirar nenhum salto.
2. **Simulação vs divisão.** Divisão é ~3 divs/skip (barata para N grande) mas
   quebra 0 px no texel (1 ulp); simulação é 0 px mas N passos simulados.
   Híbrido futuro (fora desta fase): divisão + fallback re-walk só nos hits com
   UV a <1e-05 da borda do texel (raro, ~1 raio/frame) recuperaria a velocidade
   da divisão com 0 px — mas não curaria o teste por iteração (§1), que é o que
   decide as moderadas.
3. Onde ainda há iterações: `flat/low/seam/worldgen/descending` ainda andam
   0,75–1,7 M células com vertical ON ( Severino: 438–606 k removidas não
   bastaram). Todo salto futuro precisa provar custo de teste < economia nessas
   cenas, não só nas 5 vencedoras.

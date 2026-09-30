# COLUMN RANGE AIR SKIP — protótipo controlado: **A ADOPTED** (2026-09-29)

> ## ATUALIZAÇÃO 2026-09-29 (mesmo dia) — **adotado SÓ NO PRESET FAR**
>
> O título acima ("ADOPTED") está incompleto. O skip foi embarcado com
> `lod0_column_range_skip_enabled = 1` para **todos** os presets, e isso é uma
> regressão grande em SHORT e NORMAL. Medido agora, no host, A/B intercalado
> (mesma cena, mesma pose, 15 repetições, mediana, flags de shipping, 5 cenas):
>
> | preset (steps/fog) | colrange OFF | colrange ON | delta |
> |---|---:|---:|---:|
> | SHORT (18/9) | 14–16 ms | 24–38 ms | **+58% a +125%** |
> | NORMAL (30/15) | 18–25 ms | 25–38 ms | **+16% a +49%** |
> | FAR (240/96) | 16–27 ms | 15–25 ms | −0,1% a −11% |
>
> **Causa.** Uma célula pulada não é de graça: a simulação a percorre, um passo
> de DDA por célula, e continua percorrendo enquanto a célula está fora da
> faixa — inclusive muito além do fog, onde o pixel já é a cor do fog. No FAR
> (240 steps / 96 blocos de fog) essa troca compensa. Em SHORT e NORMAL o walk
> não pulado cobre poucas células antes de terminar, então a simulação é
> trabalho puro a mais. É exatamente o mesmo motivo pelo qual o *section skip*
> já era preset-gated (`render_dist_presets[].skip_empty`, FAR só).
>
> **Correção.** O ramo passou a exigir também `section_skip`
> (`src/renderer/voxel_renderer.c`), ou seja, roda só onde o preset o liga —
> FAR — e onde o *setter* de teste o liga. `tests/column_range_gate.c` mantém
> `voxel_renderer_set_section_skip(1)` no seu `shipping_config`, então o gate de
> 0 px e o A/B de custo continuam rodando exatamente como antes. Depois da
> correção: SHORT −1,2% a +0,1%, NORMAL −0,1% a +0,4%, FAR inalterado.
>
> O resto deste documento continua válido: a execução é bit-exata (0 px sobre
> as 13 cenas, confirmado de novo numa varredura de câmera cruzando fronteiras
> de chunk em passos de 0,25 bloco), e no FAR o ganho é real.

**Pergunta da fase:** podemos certificar por (x,z) `[min_y,max_y]` o vazio fora da
faixa e pular só sequência comprovadamente vazia por simulação stepwise
bit-exata, sem mudar a imagem?

**Resposta em uma linha:** sim — **0 px sobre 13 cenas (12 exigidas + forest),
234 raios sintéticos 0 falhas, nenhum hit perdido, 55,7% do walk removido
(61,1% bruto), skips p95 24 / p99 30 / max 38, overhead 12,8 KiB + 1,4 ms de
derivação, frame B mais rápido em 8/9 custos (-1% a -25%)**.

Toda afirmação abaixo é **MEDIDO** ou **NÃO ALCANÇADO**. Não há terceira categoria.

---

## 1. Problema

O censo F1 (`docs/LOD0_COLUMN_SKIP_REPORT.md` §11) mediu o residual após todos
os mecanismos embarcados (section skip, section-entry vertical, water resume,
FAR 240x240, seed `0x51ed2701`): **ar é 81,8% de toda a travessia LOD0
(7.024.987 de 8.590.379 células), 99,9% desse ar acima do topo da própria
coluna, 0 abaixo do min, 4.606 dentro da faixa**. A matemática plano-Y
`t=(plano-py)*ddy` foi provada **NÃO bit-exata** (95,5% float, 0,4% célula).
A única execução segura restante é **simulação stepwise idêntica ao single-cell
path**, sem divisão/floor.

## 2. World model (não repetido, só o novo)

- Existente: `section_empty[8]`, `section_min[8]`, `section_max[8]`
  (`src/game/world.h:36-80`), derivados em `world.c:340-366`, expand-never-shrink
  em `world.c:855-866`, expostos via `WorldColumnView` (`world.c:907-929`).
- **Novo (esta fase):** `col_min[256]`, `col_max[256]` em `WorldChunkColumn`
  (`world.h`), índice `i=(z&15)*16+(x&15)`, `[min_y,max_y]` global 0..127 por
  fatia 16x1x16. Ocupado = qualquer id != `WORLD_BLOCK_AIR` (água, folhas,
  plantas, árvores, estruturas contam — mesma regra do `section_empty`).
- Semântica: **fora = vazio certificado, dentro = DESCONHECIDO → DDA normal**.
  Nunca tratado como heightfield.
- Vazia: `min=255,max=0` (`min>max` = tudo certificado vazio). Init pré-load:
  `min=0,max=127` (tudo desconhecido = nenhum skip, seguro).
- Derivação: scan completo 32 KiB ao ficar READY (`derive_column_range`,
  `world.c`), + expandir em `world_set_block` (vazia→single, senão
  `min=min,max=max`), nunca encolher em remoção. Não persistido. Não toca
  LOD1/LOD2/streaming/worldgen/sky/shade/resolução.
- Memória: **512 B/coluna, 12,8 KiB para 25 colunas** (documentado no campo).
  Init/invalidação documentados no campo e em `world.c`.
- Exposição: `WorldColumnView.col_min/col_max` (`world.h`, `world.c`), resolve
  com re-resolve em troca de chunk (caminho existente do DDA).

## 3. Execução (skip flag-gated, default OFF)

- Flag `lod0_column_range_skip_enabled = 0` fora do guard (fold), setter
  test-only `voxel_renderer_set_column_range_skip` (`voxel_renderer.c/h`).
- Só avança por sequência comprovadamente vazia via **simulação stepwise
  idêntica ao single-cell path** (mesmos ops/tie-break `tx<ty&&tx<tz / ty<tz /
  else`, sem loads/hit-tests), parando na primeira célula que precisa inspeção:
  `y` dentro de `[min,max]` da `(x,z)` atual, troca de coluna (chunk change),
  saída de seção 16³, fim de mundo/UNLOADED (borda). **Nunca atravessa intervalo
  desconhecido. Nenhuma divisão/floor.**
- Adoção (só `simmed>1`): `jumped=1`, `ent_valid=0` + `OCC_REFRESH()` (como vsim
  em `:3731-3732`). `simmed==1` **não adota** (cai no single-cell, preserva
  `ent_valid`/OCC) — adotar 1-célula perturbava entry/occupancy e deu 908 px em
  `far` com 0 skips (ver §6, corrigido sem hack, por princípio).
- Guarda stale-view: se `(x>>4)!=chunk_x` (entry pousou em novo chunk, view ainda
  velha), não lê a banda — deixa o re-resolve do fim da iteração agir.
- Contadores `LodStats` (append, CSV estável): `colrange_skips/saved/pool/hits`,
  `colrange_len_hist[65]`, `colrange_len_total/max` (`voxel_renderer.h`).

## 4. Gate: A=atual B=skip (0 px exigido)

Config shipping FAR: `ray_budget(240,96,96)`, `section_skip=1`,
`lod1_section_skip=1`, `lod_enabled=1`, `hud=0`, `vertical=0`,
`section_entry=1`, `occ_cache=1`, 240x240. Harness
`tests/column_range_gate.c`: A vs B mesmo binário/seed/câmera/LOD/resolução.
Compara framebuffer, pixels divergentes, max channel delta, hit/miss, cells,
skips. **PASS 0 px.**

| Cena | px | maxd | cells A→B | skips | saved | pool | hits | avg/p95/p99/max | hitpx | ssk A→B | occ_stale |
|---|---:|---:|---:|---:|---:|---:|---:|---|---|---|---|
| down | 0 | 0 | 726303→155022 (-571281) | 70541 | 571281 | 97422 | 87331 | 9,10/14/15/15 | 56407= | 0= | 0 |
| sky | 0 | 0 | 499052→284036 (-215016) | 31050 | 365236 | 89909 | 33059 | 12,76/25/27/30 | 0= | 214808→201338 | 0 |
| flat | 0 | 0 | 1124739→225400 (-899339) | 113048 | 911621 | 142974 | 120566 | 9,06/24/27/32 | 31956= | 64732→62865 | 0 |
| low | 0 | 0 | 656198→222518 (-433680) | 66759 | 450682 | 120750 | 73611 | 7,75/18/25/34 | 22926= | 80148→77966 | 0 |
| far | 0 | 0 | 245285→245285 (+0) | 0 | 0 | 1153 | 0 | -/-/-/- | 0= | 249956= | 0 |
| high | 0 | 0 | 396838→300078 (-96760) | 6959 | 96760 | 16736 | 7723 | 14,90/32/35/36 | 2491= | 286291= | 0 |
| water | 0 | 0 | 1483214→1253866 (-229348) | 42110 | 312945 | 1185935 | 43200 | 8,43/21/26/30 | 62285= | 70240→61742 | 0 |
| seam | 0 | 0 | 725783→280207 (-445576) | 56816 | 445576 | 108154 | 66537 | 8,84/21/26/29 | 27016= | 151572= | 0 |
| region | 0 | 0 | 628847→271048 (-357799) | 54627 | 358010 | 121024 | 68564 | 7,55/25/33/37 | 25676= | 146029→145791 | 0 |
| worldgen | 0 | 0 | 632478→191612 (-440866) | 72879 | 440866 | 112078 | 79198 | 7,05/18/25/34 | 34893= | 50180= | 0 |
| border | 0 | 0 | 669750→287114 (-382636) | 46186 | 466112 | 96401 | 51146 | 11,09/26/30/31 | 14027= | 236877→227781 | 0 |
| descending | 0 | 0 | 802066→272960 (-529106) | 59637 | 529106 | 118213 | 69084 | 9,87/17/20/33 | 38386= | 108514= | 0 |
| forest | 0 | 0 | 911482→216414 (-695068) | 84881 | 853200 | 142268 | 93745 | 11,05/30/34/38 | 34862= | 67104→56571 | 0 |

- `miss_budget` 0=0 em todas (alcance idêntico, sem divergência de budget).
- `occ_stale` 0 em todas (com `occ_check=1` em B — refresh completo).
- Sintéticos: **234 raios, 0 falhas** (`debug_cast` OFF vs ON, 13 cenas × 18
  direções: horizontal/vertical/cima/baixo/negativas/grazing/tang/diag).
  Cenas cobrem céu(sky), plano(flat), montanha(high/far), cave/overhang/worldgen,
  árvore(forest), estrutura(worldgen), água(water), bordas chunk-seção
  (seam/region/border), mais horizontal/vertical/cima/baixo/negativas nos raios.
- Metadado: **6400 fatias (x,z) checadas por cena**, fora=vazio provado por
  brute-force, nenhum ocupado fora, sentinela vazia correta.
- `far` 0 skips é legítimo (raios já voam em seções vazias, 249k section skips;
  coluna não tem o que adicionar ali), não vacuidade (outras 12 pulam pesado).
- CSV: `build/column_range_ab.csv`. Evidência visual: `build/colrange-ev-*-before/
  after/diff.ppm` (far/high/sky/descending/water, diff todo preto = 0 px).

## 5. Eficácia: quanto dos 81,8% desaparece?

Total gate (13 cenas): cells **9.502.035→4.205.560 (-5.296.475, -55,74% diff)**,
skips **705.493**, saved **5.801.395 (61,05% bruto)**, len **avg 9,22 / p95 24 /
p99 30 / max 38** (`build/column_range_efficacy.csv`).

Sem `forest` (12 cenas do censo, total 8.590.553 ≈ censo 8.590.379 — reprodução):
cells **8.590.553→3.989.146 (-4.601.407, -53,57% diff)**. Ar do censo 7.024.987:
**diff/ar = 65,5%, saved/ar = 70,5%**. Ou seja, **~2/3 do ar some; ~1/2 do walk
total some** (ar era 81,8% do walk; sobra ~16-26% de ar residual + sólidos/água).

Resposta exigida: **dos 81,8% de walk que era ar, ~65-70% desaparece (≈53-61%
do walk total eliminado, conforme bruto vs líquido); o restante é água/sólido,
faixa interior (0,07%), `far` vazio (section skip já dono) e caudas de 1 célula
(não adotadas por princípio).**

## 6. Divergência inicial e correção (sem hack)

Primeira versão adotava `simmed==1` (como vsim) + sem guarda stale-view:
`flat` 61 px (maxd 1), `low` 476, `far` **908 px com 0 skips**, `high` 4128
(maxd 44, 3 hits perdidos), `region`/`border` idem. Causa: 1-célula forçava
`ent_valid=0`+`OCC_REFRESH` todo toque, perturbando entry/occupancy sem remover
trabalho. Correção por princípio (não tolerância): só `simmed>1` adota; 1-célula
cai no single-cell (DDA idêntico, estado preservado) + guarda chunk-mismatch.
Após: **0 px em tudo, `far` 0/0, `high`/`region` hitpx iguais**. Nenhuma
aproximação, nenhuma divisão/floor, nenhum tie guard.

## 7. Custo: metadado + A/B intercalado host (não sequencial), mediana/p95/p99/max, múltiplas seeds

- Metadado: scan 25 colunas **≈1,39-1,48 ms** (pior caso re-scan puro, vs frame
  17-25 ms). Derivação real 1× por coluna READY (não por frame). Memória 12,8 KiB.
- A/B intercalado (20 reps por cena, ordem AB/BA alternada, `now_ns` QPC):
  `build/column_range_cost.csv`.

| seed | cena | A med/p95/p99/max (ms) | B med/p95/p99/max (ms) | dmed |
|---|---|---|---|
| 0x51ed2701 | flat | 22,68/23,57/25,34/25,34 | 19,82/20,97/21,01/21,01 | **-12,64%** |
|  | high | 17,34/18,58/19,79/19,79 | 17,10/17,52/17,71/17,71 | -1,39% |
|  | sky | 18,11/25,39/25,50/25,50 | 18,27/22,00/29,52/29,52 | +0,87% (ruído) |
| 0x12345678 | flat | 27,28/30,63/31,72/31,72 | 24,89/27,15/28,37/28,37 | -8,78% |
|  | high | 16,68/20,94/21,64/21,64 | 16,45/22,00/22,05/22,05 | -1,33% |
|  | sky | 26,95/29,37/29,63/29,63 | 24,62/26,93/27,21/27,21 | -8,66% |
| 0xdeadbeef | flat | 25,06/29,84/32,03/32,03 | 21,08/24,00/27,58/27,58 | -15,90% |
|  | high | 18,18/21,94/25,17/25,17 | 17,70/19,69/21,46/21,46 | -2,63% |
|  | sky | 25,04/29,97/33,42/33,42 | 18,96/23,26/27,21/27,21 | -24,31% |

Overhead não anula: B nunca perde além de ruído (+0,87% em 1/9, resto -1% a
-25%). Ganho maior onde o walk é denso (flat), menor onde section skip já domina
(far/high/sky). Reprodutível em 3 seeds.

## 8. Teste edit: render→break→render→place→render

Cena `flat`, fatia `368,368` banda `[0,88]` (exemplo; gate escolhe residente):
baseline A vs B **0 px**; break topo `y=88` → A vs B **0 px**; place `y=91`
(acima, fora do antigo) → expande para `[0,91]`, A vs B **0 px**. Exaustivo:
**nenhum ocupado fora de `[min,max]` após cada edit, senão FAIL**. Remoção nunca
encolhe (superset seguro).

Decaimento never-shrink (probe `tests/colrange_decay_probe.c`, fatia `400,400`
`[0,78]` w79 exato): após 1 remove stale `[0,78]` w79 vs verdadeiro `[0,77]`
(**decay 1**); após limpar 128 células stale `[0,78]` w79 vs verdadeiro vazio
(**decay 79, 100% inútil mas seguro**). Mesma ordem do F2 section (98,9 vs 0 em
2000 ciclos). v1 registra, não corrige; se edição matar o benefício, é STOP
futuro — não observado em cenas estáticas.

## 9. Regressão

| Verificação | Resultado |
|---|---|
| `test_worldgen` (determinístico) | exit 0 |
| `test_world` | exit 0 |
| `test_lod`, `test_lod_complete`, `test_lod_transition` | exit 0 |
| `test_renderer` (detail-band 197k px) | exit 0, 0 changed |
| `section_entry_ab` (gate adotado, 12 cenas) | exit 0, todas identical |
| `occ_cache_gate` (492 draws) | exit 0, 0 stale |
| `test_lod_post_fog_cap` | exit 0, todas identical |
| `build.ps1` ARMv7 shipping (sem `MINENANO_TESTING`) | exit 0 |
| Geração determinística | inalterada (só leitura + expand em edit) |

Suíte completa `tests/run.ps1` não rodada (duração); cobertura direcionada acima
são todos os binários que compilam `world.c`/`voxel_renderer.c`.

## 10. Decisão — **A ADOPTED**

Critério exigido (0 px + nenhum hit perdido + ganho mensurável + overhead não
anula + reprodutível): **todos atendidos**. Nenhum STOP disparou no final
(divergência inicial corrigida por princípio, sem aproximação, custo<ganho,
705k skips, decay registrado mas não mata estático, exceções tratadas por
parada).

## Arquivos

**Tocados (protótipo, shipping inalterado quando OFF):**
- `src/game/world.h` — `col_min[256]/col_max[256]` + `WorldColumnView.col_min/max`
  (+512 B/col, 12,8 KiB/25col, memória/init/invalidação documentados).
- `src/game/world.c` — `derive_column_range()` (full scan ao READY),
  init `0/127` em `set_seed`/`request_window` (2 sítios), expand em
  `world_set_block`, exposição em `world_resolve_column`.
- `src/renderer/voxel_renderer.h` — setter `set_column_range_skip` +
  `LodStats.colrange_* / hist[65]`.
- `src/renderer/voxel_renderer.c` — flag default OFF + skip stepwise bit-exato
  (stale-guard, só `simmed>1`, `ent_valid=0`+`OCC_REFRESH`).

**Criados (harnesses/manuais):**
- `tests/column_range_gate.c` — gate 0 px (13 cenas + 234 sintéticos + metadado +
  edit + custo intercalado multi-seed). Build manual como `section_entry_ab`.
- `tests/colrange_decay_probe.c` — probe de decaimento never-shrink.
- `build/column_range_ab.csv`, `build/column_range_efficacy.csv`,
  `build/column_range_cost.csv`, `build/colrange-ev-*-before/after/diff.ppm`.

**NÃO tocados:** LOD1/LOD2/streaming/worldgen/sky/shade/resolução, formato MNR2,
mecanismos existentes, geração determinística.

## 11. Próximo

Se ADOPTED for embarcado (ligar em FAR como entry): medir no aparelho (RG Nano)
antes de reivindicar ms; revalidar `run.ps1` completo antes de release; decidir
se `far` (0 skips) mantém o teste ligado (custo 1153 testes/frame ~ irrisório)
ou se desliga por cena; encolhimento com checagem fica para fase futura se o
decay em mundo editado matar o ganho.

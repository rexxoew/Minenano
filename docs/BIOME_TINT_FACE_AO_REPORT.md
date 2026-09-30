# FASE tint/AO — reutilização da coluna já resolvida

**Data:** 2026-09-29
**Status:** **ADOTADO.** Gate de 0 px em 13 cenas, aritmética de contadores
fechada com resíduo zero, suíte e build ARM verdes.

**Resposta em uma linha.** `face_ao` e `biome_tint` refaziam uma resolução de
coluna que `shade_hit` já tinha em mãos; os dois passaram a ler a view
resolvida sob a guarda `(x >> 4) == view.chunk_x` que os acessadores vizinhos
já usavam, o que remove **1 resolução por pixel residente + 1 leitura de bioma
por leitura de bioma** exatamente — medido, não estimado: o contador
`world_lookups` cai de −0,5 a −4,6 por pixel residente e o resíduo entre a
queda medida e os dois contadores de reuso é **0 em todas as 13 cenas**.

---

## 1. Reconnaissance

### 1.1 Onde o hit resolve a coluna

`shade_hit` (`src/renderer/voxel_renderer.c`), uma vez por pixel, logo depois
de aplicar a tabela `face_shade`:

```c
WorldColumnView hit_view;
if (game->world) LOD_STAT_WORLD_LOOKUP();
LOD_STAT_RAY(sh_resolves);
const int resident =
    game->world != NULL &&
    world_resolve_column(game->world, hit_bx >> 4, hit_bz >> 4, &hit_view) ==
        WORLD_ACCESS_OK;
```

`hit_view` fica vivo até o fim da função. `resident` diz se ele é válido.

### 1.2 O que essa view carrega

`WorldColumnView` (`src/game/world.h`) expõe, entre outros:
`chunk_x`, `chunk_z`, `blocks`, `meta`, **`biome`** (`[z*16+x]`), `light`.
Ou seja: **a máscara de bioma já está na view.**

### 1.3 Onde a coluna era resolvida de novo

| # | função | linha (antes) | o que refazia |
|---|---|---|---|
| 1 | `face_ao` | 2265-2270 | `world_resolve_column(px >> 4, pz >> 4, &view)` para a célula **adjacente à face**, e passava **essa** view para os quatro `ao_probe` |
| 2 | `biome_tint` | 4554-4557 | `world_get_biome(world, bx, bz, &biome)` para o **próprio pixel** |
| 3 | `biome_tint` | 4570-4576 | `world_get_biome(...)` para os **quatro vizinhos a ±2 blocos** |

O acessador vizinho `face_light_level` (4610) **já** recebia a view e a reusava
sob `(px >> 4) == view->chunk_x && (pz >> 4) == view->chunk_z`. Era o único dos
três que já fazia isso — o padrão existia, só não tinha sido estendido.

### 1.4 Equivalência semântica dos dados

`world_get_biome` e `world_resolve_column` (`src/game/world.c`) fazem **as
mesmas checagens** — bounds, `slot_for`, `column->state == READY`,
`column->chunk_x/z` iguais — e `world_get_biome` termina em
`column->biome[(z & 15) * WORLD_CHUNK_SIZE + (x & 15)]`. A view aponta para
**esse mesmo array** e o índice é o mesmo. Portanto, **sob a guarda de mesmo
chunk, a leitura direta é o mesmo byte** — e a guarda é exatamente o caso em que
a resolução teria sucesso.

`face_ao` é o caso análogo: a célula adjacente à face está a ±1 bloco do hit,
logo compartilha a coluna do hit **exceto** quando cruza a borda do chunk — e
nesse caso a guarda falha e o caminho antigo roda inteiro.

**Não foi criada nenhuma fonte de verdade nova.** Nenhum dado foi derivado de
novo; só foi lido o que já estava resolvido.

---

## 2. Implementação

Três mudanças, todas dentro do renderer:

1. **`face_ao`** passa a receber `const WorldColumnView *hit_view, int resident`
   e, quando a célula adjacente cai na coluna do hit, usa a view do hit
   (`have_view = 1, unloaded = 0`); senão resolve como antes.
2. **`biome_read`** (novo, estático): uma leitura de bioma que devolve 0 **sem
   escrever** em `out` quando não reusa e o acessador recusa — o que preserva
   intacta a regra de fallback do chamador (vizinho cai para o bioma do centro;
   centro cai para `BIOME_PLAINS`).
3. **`biome_tint`** passa a receber a view + `resident` e usa `biome_read` no
   centro e nos quatro vizinhos.

Nada mais foi tocado: DDA, hit detection, worldgen, iluminação global, water
resume, LOD e sky estão byte-idênticos.

**Switch de gate.** `column_reuse_enabled` (fora do guard de teste, então o
build shipping lê uma constante dobrada) + `voxel_renderer_set_column_reuse`
(test-only), no mesmo padrão de `occ_cache`, `frame_cache` e `water_resume`.
Ligado por padrão.

**Atribuição.** Dois contadores novos em `LodStats` (anexados ao fim, como
manda a regra): `colreuse_ao` e `colreuse_biome`, incrementados onde o reuso
**dispara**. Eles existem para que a queda de `world_lookups` seja **atribuída**
em vez de assumida.

---

## 3. Segurança semântica

O resultado de `biome_tint` e `face_ao` é o mesmo por construção:

- **material, hit, normal, UV, geometria, água, haze:** intocados — as duas
  funções só leem dados de coluna; nenhuma delas escolhe bloco, face ou
  distância.
- **`face_ao`:** a view do hit e a view da célula adjacente são a **mesma
  coluna** sempre que a guarda passa (mesmo `(chunk_x, chunk_z)`), então
  `have_view`/`unloaded` e os quatro `ao_probe` leem os mesmos bytes.
- **`biome_tint`:** mesma máscara, mesmo índice, mesma guarda; o fallback
  "vizinho fora do chunk → resolve pelo acessador; se ele recusar, fica o bioma
  do centro" é preservado porque `biome_read` não escreve em `out` no fracasso.

Não há tolerância: a exigência é **0 px**.

---

## 4. Gate visual — 13 cenas, FAR, 240×240, HUD off

`tests/tint_ao_gate.c`. A = reuso desligado (o caminho antigo), B = ligado.
Cada arm renderiza e captura frame, landing map e source map.

| cena | px_diff | max_channel_delta | land_diff | src_diff | resident_px | lookups OFF | lookups ON | Δ lookups |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| grass | **0** | **0** | **0** | **0** | 57.600 | 549.092 | 284.408 | −264.684 |
| water | **0** | **0** | **0** | **0** | 34.701 | 423.014 | 265.507 | −157.507 |
| sky | **0** | **0** | **0** | **0** | 0 | 262.772 | 262.772 | 0 |
| high | **0** | **0** | **0** | **0** | 5.885 | 385.073 | 353.240 | −31.833 |
| far | **0** | **0** | **0** | **0** | 0 | 299.584 | 299.584 | 0 |
| flat | **0** | **0** | **0** | **0** | 35.955 | 344.387 | 242.110 | −102.277 |
| beach | **0** | **0** | **0** | **0** | 57.600 | 288.000 | 230.400 | −57.600 |
| forest | **0** | **0** | **0** | **0** | 46.693 | 410.022 | 217.179 | −192.843 |
| overlook | **0** | **0** | **0** | **0** | 37.480 | 393.154 | 255.789 | −137.365 |
| low | **0** | **0** | **0** | **0** | 30.510 | 399.460 | 289.585 | −109.875 |
| seam | **0** | **0** | **0** | **0** | 36.152 | 474.374 | 299.917 | −174.457 |
| region | **0** | **0** | **0** | **0** | 35.388 | 480.424 | 333.173 | −147.251 |
| border | **0** | **0** | **0** | **0** | 18.173 | 417.153 | 336.319 | −80.834 |

**Resultado: 0 px divergentes, delta máximo de canal 0, landing map idêntico,
source map idêntico nas 13 cenas.**

### 4.1 A atribuição fecha com resíduo zero

O gate imprime também `colreuse_ao`, `colreuse_biome` e
`residual = Δlookups − (colreuse_ao + colreuse_biome)`:

| cena | colreuse_ao | colreuse_biome | **residual** |
|---|---:|---:|---:|
| grass | 57.600 | 207.084 | **0** |
| water | 34.698 | 122.809 | **0** |
| sky | 0 | 0 | **0** |
| high | 5.862 | 25.971 | **0** |
| far | 0 | 0 | **0** |
| flat | 34.122 | 68.155 | **0** |
| beach | 57.600 | 0 | **0** |
| forest | 46.552 | 146.291 | **0** |
| overlook | 37.158 | 100.207 | **0** |
| low | 25.742 | 84.133 | **0** |
| seam | 35.932 | 138.525 | **0** |
| region | 32.744 | 114.507 | **0** |
| border | 17.891 | 62.943 | **0** |

O resíduo zero em todas as cenas é o que transforma "o contador caiu" em "o
contador caiu **por esta causa e por nenhuma outra**".

Duas leituras que os números forçam:

- **`beach` tem `colreuse_biome = 0`.** Não é um defeito: o `beach` não tem
  pixel de grama/folha, então `biome_tint` retorna antes de chamar
  `biome_read`. A queda de −57.600 é só o `face_ao`, exatamente 1 por pixel
  residente. Foi este número que, na primeira rodada, pareceu não fechar.
- **`sky` e `far` têm `resident_px = 0`.** Não há nada para reusar, e as duas
  ficam em 0 lookups de diferença — o que é a assinatura correta de uma mudança
  que só age onde há pixel residente. As deltas de tempo dessas duas
  (+0,05% / +0,00%) são ruído em torno de zero, não ganho.

### 4.2 Diff visual

`build/tint_ao_ab.png` — grass, painéis A | B | |A−B| amplificado ×16. O painel
direito é **preto sólido**. Verificado por contagem, não por olho:

```text
grass  diff: 240x240 max_channel=0 nonzero_px=0
forest diff: 240x240 max_channel=0 nonzero_px=0
```

PPMs: `build/tint_ao_{grass,forest}_{A,B,diff}.ppm`.

---

## 5. Benchmark — A/B intercalado

Mesma pose, mesmo mundo, mesmas flags; A e B alternam a cada repetição
(11 repetições, mediana por cena). Host, FAR, 240×240, LOD on.

| cena | A mean | B mean | Δ mean | A med | B med | **Δ med** | Δ p95 | Δ p99 | Δ max |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| grass | 13,623 | 12,730 | −6,55% | 13,555 | 12,683 | **−6,43%** | −6,58% | −6,58% | −6,50% |
| beach | 9,182 | 8,896 | −3,12% | 9,184 | 8,887 | **−3,23%** | −3,00% | −3,00% | −3,05% |
| seam | 23,420 | 22,837 | −2,49% | 23,374 | 22,715 | **−2,82%** | −2,38% | −2,38% | −0,56% |
| forest | 18,445 | 17,906 | −2,92% | 18,443 | 17,938 | **−2,74%** | −2,70% | −2,70% | −2,69% |
| overlook | 18,925 | 18,506 | −2,22% | 18,930 | 18,472 | **−2,42%** | −1,86% | −1,86% | −1,74% |
| region | 24,971 | 24,482 | −1,96% | 24,943 | 24,485 | **−1,84%** | −2,14% | −2,14% | −1,99% |
| low | 23,656 | 23,237 | −1,77% | 23,611 | 23,239 | **−1,58%** | −1,52% | −1,52% | −2,65% |
| water | 28,267 | 27,337 | −3,29% | 27,727 | 27,315 | **−1,49%** | −6,85% | −6,85% | −6,35% |
| flat | 25,184 | 24,820 | −1,45% | 25,177 | 24,817 | **−1,43%** | −1,38% | −1,38% | −1,96% |
| border | 25,846 | 25,634 | −0,82% | 25,819 | 25,603 | **−0,84%** | −0,09% | −0,09% | −0,21% |
| high | 19,882 | 19,769 | −0,57% | 19,830 | 19,698 | **−0,67%** | −1,53% | −1,53% | +0,01% |
| sky | 24,623 | 24,500 | −0,50% | 24,504 | 24,515 | **+0,05%** | −0,20% | −0,20% | −5,04% |
| far | 16,083 | 16,095 | +0,08% | 16,094 | 16,094 | **+0,00%** | +0,42% | +0,42% | +0,16% |

(ms, 11 repetições intercaladas por cena. p95/p99/max são percentis das
distribuições de A e de B, comparados; `Δ max` compara os dois máximos, e por
isso é o mais ruidoso dos três — em `sky` ele é −5,04% com a mediana em +0,05%,
que é exatamente o que um par de caudas de latência faz quando não há efeito.)

- **11 de 13 cenas mais rápidas**; as duas que não são têm `resident_px = 0`.
- Mediana das deltas por cena: **−1,58%**. Pior cena (mais negativa): **−6,43%**
  (`grass`).
- A ordem das deltas acompanha a ordem de `Δ lookups / pixel`: grass
  (−4,60/px) no topo, `high` (−5,41/px mas só 5.885 px residentes de 57.600)
  embaixo. **O ganho é proporcional à fração da tela que é pixel residente
  tintado** — que é o que a mudança remove.

### 5.1 Onde o tempo saiu: split de regiões

Timers de detalhe (1 pixel em 64, acumulação ×64), host, FAR 240. Valores ×64
**superestimam** (o caminho amostrado paga o ramo e o relógio extra), então
leia-se a variação, não o absoluto.

| cena | arm | draw | shade | ao ×64 | tint ×64 | tex ×64 | core ×64 |
|---|---|---:|---:|---:|---:|---:|---:|
| grass | A | 20,385 | 7,265 | 3,693 | 2,707 | 2,099 | 1,766 |
| grass | B | 19,347 | **6,506** | **3,302** | **2,195** | 2,022 | 1,862 |
| overlook | A | 29,396 | 6,772 | 2,688 | 1,542 | 1,402 | 1,101 |
| overlook | B | 28,775 | **6,215** | 2,726 | **1,114** | 1,446 | 1,274 |
| forest | A | 27,079 | 6,718 | 2,899 | 1,997 | 1,850 | 1,382 |
| forest | B | 26,418 | **6,051** | 2,746 | **1,658** | 1,754 | 1,446 |

Na cena `grass` o shade cai 7,265 → 6,506 ms (−10,4%), com a região de AO
3,693 → 3,302 e a de tint 2,707 → 2,195. **O que sai é a resolução; as quatro
sondas de AO e a matemática do tint continuam** — por isso a queda é de ~10-18%
nessas duas regiões, e não o total delas.

### 5.2 Quanto dos ~12% realmente desaparece

A auditoria mediu AO + tint ≈ 12% do draw numa cena de grama (overlook, host
240 FAR). Dessa fatia, o que era **resolução duplicada** é o que a mudança
remove:

- **medido pelo contador:** `world_lookups` cai −4,60 por pixel residente na
  cena `grass`, e a −1,00 onde só o `face_ao` age (`beach`). Em cenas de grama,
  ~48% de todas as leituras de mundo do frame.
- **medido pelo relógio:** −1,58% mediano entre 13 cenas, −6,43% na cena de
  grama, −0,67% a +0,05% onde quase não há pixel residente.

Ou seja: dos ~12% que a região AO+tint custa, **a parcela removível era a
resolução duplicada, e ela valia 0,6%–6,4% do frame conforme a cena** — não os
12% inteiros. O resto (4 sondas de AO por pixel, 5 avaliações de tint,
comparações de vizinhança) continua e não era o alvo.

---

## 6. Regressão

| item | resultado |
|---|---|
| `tests/run.ps1` (portão rápido) | **74,8 s, zero falhas** |
| gate de LOD equivalence (dentro da suíte) | 200.495 pixels, 0 alterados |
| haze probe / outside-window probe | inalterados |
| build ARM (`build.ps1`) | **OK** |
| `tests/tint_ao_gate.c` (novo, não registrado na suíte) | GATE PASSED |

O gate novo não foi adicionado ao `run.ps1`: ele roda ~1 min e é um instrumento
de fase, no mesmo estado dos outros (`dda_reprofile`, `colrange_decay_probe`).
Registrá-lo é uma decisão separada.

---

## 7. Stop rule — avaliação

| critério de rejeição | veredito |
|---|---|
| gate visual não é 0 px | **passa** — 0 px, delta 0, land 0, src 0 em 13 cenas |
| exige mudança grande no renderer | **passa** — 3 funções, ~60 linhas, nenhuma assinatura pública alterada |
| ganho dentro do ruído | **passa** — 11/13 cenas mais rápidas; a queda de `world_lookups` é determinística e o resíduo é 0, o que não é um argumento de relógio |
| complica significativamente o hot path | **passa** — o caminho quente ganha um teste de inteiros e perde uma chamada de função com bounds+slot+state check |

**Não rejeitado. Adotado.**

---

## 8. O que NÃO foi feito

Nada além do escopo. DDA, hit detection, worldgen, iluminação global, water
resume, LOD e sky estão intocados. Nenhum outro skip foi criado.

---

## 9. Artefatos

| arquivo | conteúdo |
|---|---|
| `build/tint_ao_gate.csv` | por cena: px_diff, max_channel_delta, land_diff, src_diff, resident_px, tint_eval, lookups OFF/ON, resolves OFF/ON |
| `build/tint_ao_cost.csv` | por cena × arm × repetição, ms (a matéria-prima da tabela §5) |
| `build/tint_ao_ab.png` | grass: A \| B \| \|A−B\| ×16 (painel direito preto) |
| `build/tint_ao_{grass,forest}_{A,B,diff}.ppm` | os PPMs do A/B e do diff |
| `tests/tint_ao_gate.c` | o gate + o A/B de custo |
| `docs/BIOME_TINT_FACE_AO_REPORT.md` | este documento |

### Reprodução

```bash
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -Iinclude -Isrc/game -Isrc/renderer -Itests tests/tint_ao_gate.c \
  tests/preview_scenes.c \
  src/game/{shapes,game,save,world,region_store,worldgen,lod,lod2}.c \
  src/renderer/{sky,voxel_renderer}.c -lm -o build/tests/tint_ao_gate.exe
./build/tests/tint_ao_gate.exe assets/minenano-atlas.ppm 11
```

---

**BIOME_TINT/FACE_AO: GATE CONCLUÍDO — NENHUMA OUTRA OTIMIZAÇÃO APLICADA.**

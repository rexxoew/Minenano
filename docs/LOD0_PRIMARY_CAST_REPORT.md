# Cast LOD0 primário — auditoria, custo real e uma otimização: **NOT ADOPTED** (2026-09-25)

Fase: investigar e, se possível, reduzir o custo do **cast LOD0 primário**.
Uma otimização por fase, com gate de 0 px, A/B interleaved, regressão e decisão.
Nada de LOD1, post-fog cap, frame-column cache, water resume, névoa, render
distance, resolução, worldgen ou input foi tocado.

**Decisão: NOT ADOPTED.** O mecanismo escolhido (índice incremental no DDA)
é **bit-exato** — 0 px em 12 cenas × 3 resoluções × contadores on/off — mas o
ganho **não é mensurável** no frame shipping-equivalente: média **−0,118 ms**
em 240² (0,4 % do frame) com spread por cena de até **1,75 ms** entre execuções
idênticas e inversão de sinal em 4 das 12 cenas. Fica no código com default
`0` só para o A/B ser reproduzível (§15).

---

## 1. Status base

O cast LOD0 primário é o walk DDA que cada pixel dispara a partir da câmera
até achar um bloco sólido, sair da janela detalhada (handoff LOD1), estourar o
orçamento de passos ou sair do mundo. Otimizações já encerradas nesta cadeia:

| item | estado |
|------|--------|
| LOD1 post-fog cap | ADOPTED (`lod1_post_fog_cap_enabled = 1`) |
| Frame-column cache | ADOPTED (`frame_col_cache_enabled = 1`) |
| Water re-cast continuation | ADOPTED (`water_resume_enabled = 1`) |
| **Cast LOD0 primário** | **esta fase** |

Instrumentação disponível antes de decidir (build de teste,
`-DMINENANO_TESTING`): `ray_steps_hist[65]`, `ray_steps_max`, `skip_pool`,
`skip_empty_pool`, `lod0_cells_air/water/solid`, `section_skips(_lod1)`,
`world_lookups`, `lod0_hits`, `miss_init/world/budget/lod1`, relógios por
estágio (`ns_cast`, `ns_cast_lod1`, `ns_shade`) e as sete calibrações
`VOXEL_CALIB_*`. Harness: `tests/lod0_audit.c` (modos `audit`, `hudab`,
`waterab`, `cacheab`, `resumeab`, `skipab`, `statsab`, `indexab`,
`indexlean`), 64 pares interleaved por cena, 12 cenas, 240²/176²/160².

Baseline registrada no início da fase (auditoria pré-instrumentação,
`build/lod0-audit.csv`, 60 frames/cena):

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

---

## 2. Decomposição do cast: custo real, não inclusivo

O relatório da água já registrou o alerta: `ns_cast` (valor de teste) e
`ns_shade` são **NÃO-ADITIVOS** — `ns_cast` inclui o handoff LOD1 e todo
`shade_hit()`/céu roda dentro do laço de pixels; somar `cast + shade` conta o
mesmo trabalho duas vezes. Este relatório **não soma** nenhum estágio.

O que existe de medível e somável ao frame:

- **Calibrações de estágio** (host, `voxel_renderer_calibrate_*`, fora do
  cronômetro do frame):

  | estágio | ns/unidade |
  |---------|-----------:|
  | DDA STEP | 2,60 |
  | SECTION SKIP (por salto) | 10,66 |
  | WORLD LOOKUP | 5,04 |
  | LOD PROBE | 6,50 |
  | CAST RAY | 193,2 |
  | SHADE PIXEL | 2,91 |
  | TEXTURE | 2,88 |
  | PIXEL FILL | 1,60 |
  | FRAME (LOD off / on) | 16,31 ms / 16,75 ms |

- **Custo da própria instrumentação** (`statsab`, contadores on − off, 0 px,
  12 cenas): down +4,95 | sky +5,95 | flat +5,05 | low +5,71 | far +8,25 |
  high +8,59 | water +8,83 | seam +5,86 | region +5,16 | worldgen +5,46 |
  border +6,92 | descending +6,21 ms — **média +6,4 ms por frame** (≈+24 %).
  Consequência metodológica: **todo frame de auditoria é inflado**; o frame
  shipping-equivalente é o braço com contadores **desligados** (`indexlean`).

- **Anatomia da iteração** (o que o laço faz por célula, caminho sem hit e sem
  salto): teste de ocupação `section_empty[y>>4]` (1 load + branch), teste de
  material (`id != AIR`, `block_is_water` só se sólido), comparação `tx/ty/tz`,
  atualização de `travelled/célula/t*`, checagem de limites (6 compares), teste
  de troca de chunk (2 shifts + 2 compares) e **rebuild absoluto do índice**
  (`(y&15)*256 + (z&15)*16 + (x&15) + (y>>4)*4096`, ~9 ops inteiros).

O `ns_cast` medido (linha de base, 60 frames/cena) cobre **51 %** do frame em
`down` (7,33 de 14,44 ms) até **83 %** em `sky` (26,06 de 31,47 ms), passando
por 74–80 % nas demais cenas — mas é um número **inclusivo**: `shade_hit()`,
céu e handoff LOD1 rodam dentro dele. Serve para localizar onde o tempo está,
nunca para somar com `ns_shade`. O que dá para separar com segurança é (a) as
calibrações de estágio, (b) o trabalho por célula (§4/§5) e (c) o custo da
instrumentação (acima).

---

## 3. Número de rays

| cena | rays/frame | lod0_hits | lookups | re-cast cells |
|------|-----------:|----------:|--------:|--------------:|
| down | 57.600 | 57.600 | 244.478 | 0 |
| sky | 57.600 | 0 | 262.772 | 0 |
| flat | 57.600 | 41.966 | 265.584 | 0 |
| low | 57.600 | 26.547 | 302.685 | 0 |
| far | 57.600 | 0 | 288.477 | 0 |
| high | 57.600 | 2.648 | 336.342 | 0 |
| water | 91.653 | 62.285 | 365.609 | 1.100.465 |
| seam | 57.600 | 36.547 | 335.097 | 0 |
| region | 58.640 | 35.065 | 338.995 | 81.253 |
| worldgen | 57.600 | 38.491 | 287.687 | 0 |
| border | 57.600 | 17.703 | 339.537 | 0 |
| descending | 57.600 | 47.283 | 327.113 | 0 |

57.600 = 240² pixels primários. A cena `water` soma os rays do re-cast
(91.653) e `region` os das partículas; `lookups` (~5 por ray) é o custo de
resolver a coluna a cada troca de chunk. A contagem de rays é **idêntica nos
dois braços** do A/B em todas as cenas (ex.: water 91.653 → 91.653, sky
57.600 → 57.600) — o walk é o mesmo, só a bookkeeping do índice muda.

---

## 4. DDA steps

Histograma por ray (`ray_steps_hist`, exclusivo do primário, re-cast fora),
auditoria FAR:

| cena | média | p50 | p90 | p99 | máx |
|------|------:|----:|----:|----:|----:|
| down | 10,1 | 11 | 15 | 18 | 19 |
| sky | 38,4 | 37 | 53 | 64 | 72 |
| flat | 25,2 | 11 | 64 | 64 | 86 |
| low | 30,0 | 32 | 57 | 64 | 84 |
| far | 4,3 | 4 | 6 | 7 | 7 |
| high | 8,1 | 5 | 19 | 49 | 58 |
| water | 33,3 | 15 | 64 | 64 | 92 |
| seam | 24,2 | 25 | 36 | 42 | 51 |
| region | 36,3 | 32 | 58 | 64 | 91 |
| worldgen | 21,0 | 9 | 50 | 64 | 84 |
| border | 24,9 | 16 | 59 | 64 | 84 |
| descending | 19,7 | 19 | 24 | 36 | 39 |

- `miss_budget = 0` em **todas** as 12 cenas no orçamento FAR (240 passos): no
  FAR o orçamento **não** decide nada — a geometria decide.
- Sob os presets de produção o orçamento decide sim: em SHORT (18 passos) a
  cena `sky` gasta **exatamente** 57.600 × 18 = 1.036.800 células (p99 = 18 =
  orçamento) e `far`/`high`/`border`/`descending` idem (1.036.800 células), com
  p50 = p99 = 18. NORMAL (30) tem o mesmo padrão onde o céu domina.
- Trabalho total: 0,25 M → 3,06 M células/frame no FAR. O modelo de passo puro
  (2,60 ns/célula) explica **1,5–8,0 ms** de um cast de 9–33 ms; o resto é a
  *bookkeeping* por iteração (§2), o handoff e a construção do hit. Com os
  contadores desligados o custo por célula fica em **~3,4 ns** (down: 582.697
  células, frame de 10,2 ms com cast ≈ 8,0 ms).

---

## 5. Custo por cena (medido)

Presets do produto, auditoria com contadores (por isso o frame é inflado; a
coluna útil aqui é o cast e a contagem de células):

| cena | FAR cast / células | NORMAL cast / células | SHORT cast / células |
|------|-------------------:|----------------------:|---------------------:|
| down | 8,98 / 582.697 | 7,89 / 582.697 | 7,73 / 582.503 |
| sky | 24,61 / 2.210.515 | 15,12 / 1.728.000 | 10,42 / 1.036.800 |
| flat | 15,69 / 1.450.282 | 9,50 / 882.196 | 7,83 / 673.033 |
| low | 18,21 / 1.725.733 | 11,82 / 1.227.845 | 8,97 / 822.485 |
| far | 9,40 / 245.285 | 15,24 / 1.724.528 | 10,37 / 1.036.800 |
| high | 11,85 / 469.115 | 14,97 / 1.728.000 | 10,02 / 1.036.800 |
| water | 32,59 / 3.056.321 | 18,68 / 1.692.452 | 12,94 / 1.066.846 |
| seam | 16,41 / 1.395.294 | 14,97 / 1.626.930 | 10,21 / 1.036.800 |
| region | 21,82 / 2.130.187 | 14,55 / 1.575.736 | 10,31 / 1.036.028 |
| worldgen | 13,79 / 1.211.444 | 9,94 / 929.268 | 7,93 / 664.794 |
| border | 17,71 / 1.436.611 | 14,59 / 1.728.000 | 9,79 / 1.036.800 |
| descending | 14,02 / 1.132.039 | 14,86 / 1.667.307 | 9,74 / 1.036.800 |

Composição material do primário (contadores, denominador só primário):

| cena | ar | água | sólido |
|------|---:|-----:|-------:|
| water | 1.922.016 (98,3 %) | 33.840 (1,7 %) | 0 |
| sky | 2.210.515 (100 %) | 0 | 0 |
| region | 2.013.173 (98,1 %) | 0 | 38.761 |
| low | 1.700.100 (98,5 %) | 0 | 24.817 |
| flat | 1.408.105 (97,1 %) | 0 | 42.177 |
| border | 1.419.495 (98,8 %) | 0 | 17.116 |
| descending | 1.084.605 (95,8 %) | 0 | 47.434 |

O walk primário é **95–100 % células de ar**. Onde o skip de seção dispara,
o ar já sai (far/high/border/sky); onde não há seção all-air, o ar **é andado
célula a célula**.

---

## 6. Hipótese (única)

A evidência aponta para **contagem de iterações + controle de fluxo por
iteração**, não para o custo do lookup de bloco (microbench host:
`world_resolve_column` 3,66 ns, `world_get_block` ~4,0 ns, `blocks[index]`
0,25 ns — o lookup já não é o gargalo). Dentro do laço, o único item que é
*puro trabalho de bookkeeping* e que é reconstruído do zero a **cada** iteração
é o índice absoluto do bloco (~9 ops inteiros), porque o salto de seção muda
as três coordenadas de uma vez.

**Hipótese:** remover esse rebuild do caminho quente de passo simples
(uma célula, um eixo, dentro da mesma coluna de chunk) reduz o custo por
célula **sem tocar no walk** — a mudança é bit-exata por construção: o layout
dentro da seção anda ±1 (x), ±16 (z) e ±256 (y), e o ±256 vale também na
travessia de seção (`(y>>4)*4096 + (y&15)*256` avança 256 no limite 15→16).
Salto (três eixos de uma vez) e re-resolve de chunk (novo ponteiro base)
mantêm o rebuild absoluto, então o índice no topo de cada iteração é sempre o
índice da célula corrente — nada mais no cast o observa.

---

## 7. Otimização (uma só)

Uma mudança, em `src/renderer/voxel_renderer.c` (laço de `cast_impl`):

- `int rebuild = jumped;` antes do passo; o passo simples incrementa
  `index` por `entered_axis` (x: ±1, y: ±256, z: ±16) quando o switch está
  ligado; o re-resolve de chunk seta `rebuild = 1`; o rebuild absoluto passa a
  rodar só em `rebuild || !switch`.
- Nada mais mudou: ordem de passos, aritmética float, testes de hit, landing
  de água, handoff LOD1, orçamento herdado do re-cast — tudo intacto.
- Chave de teste `voxel_renderer_set_index_incremental(0/1)`
  (`static int index_incremental_enabled`), no padrão do projeto; **default
  `0`** depois da decisão (§14) e o compilador a elimina no build shipping
  (§13).

Não foi implementada nenhuma segunda mudança: nem skip vertical, nem
`world_get_block`, nem remoção de branch do skip de seção.

---

## 8. Image diff

Gate exigido: 0 px. Medido (A = índice incremental ON, B = rebuild, mesmo
binário, 64 pares por cena):

| suíte | cenas | px_diff |
|-------|------:|--------:|
| `indexab` (contadores on, 240²) | 12 | **0** |
| `indexlean` (shipping-equivalente, 240²) × 3 execuções | 36 | **0** |
| `indexlean` 176² | 12 | **0** |
| `indexlean` 160² | 12 | **0** |

Total: **72 comparações de frame**, 64 pares cada (4.608 pares A/B), 0 px.

Contagens idênticas entre braços: `cells0` célula a célula em todas as cenas
(ex.: water 3.056.321/3.056.321, sky 2.210.515/2.210.515), `skips_lod0`
idênticos, `rays` idênticos. Framebuffer dumps do `water` em
`build/lod0-index-ab-a-h1w0.ppm` / `…-b-h1w0.ppm`.

Achado extra da fase (Fase 5, `skipab`): o **skip de seção** — já adotado e
não tocado aqui — **não** é byte-idêntico em ângulos rasantes. Em `descending`
os dois braços somam **70 comparações de pixel diferentes** ao longo dos 64
pares (~1 px por par; o último par difere **1 px** em (233,52), delta 31;
`build/lod0-skip-fail-diff.ppm`). Causa: o salto calcula o t da face por
**divisão** (`(face − p)/r`), enquanto o caminho plano **acumula** `+= ddx`;
em ângulo rasante os dois diferem por ulps e a célula de entrada escolhida no
corner pode mudar. É propriedade pré-existente do skip (não veio desta fase),
está registrada no cabeçalho do harness e é o motivo pelo qual o gate do
`skipab` continua estrito (a suíte não o roda). Já a mudança desta fase é
bit-exata porque **não recalcula nenhum t**: só o índice inteiro.

---

## 9. Benchmark interleaved

Metodologia: `AB_PAIRS = 64` + 6 de warm-up, os dois braços **alternados dentro
do mesmo processo** (A B A B …), mediana por braço, mesmo binário, cena por
cena, `render_previews`/mundos recolorados do mesmo jeito nos dois braços.
Nunca AAAA/BBBB.

Ruído, quantificado (3 execuções independentes de `indexlean` em 240²,
contadores off — o número shipping-equivalente):

| cena | A (ON) | B (OFF) | delta | spread do delta (3 exec.) |
|------|-------:|--------:|------:|--------------------------:|
| down | 10,717 | 10,633 | **+0,084** | [−0,025 , +0,138] |
| sky | 28,739 | 28,956 | −0,217 | [−0,270 , −0,113] |
| flat | 22,431 | 22,473 | −0,042 | [−0,131 , +0,119] |
| low | 26,889 | 27,101 | −0,212 | [−0,284 , −0,072] |
| far | 13,475 | 13,485 | −0,009 | [−0,028 , +0,010] |
| high | 16,910 | 16,933 | −0,023 | [−0,029 , −0,020] |
| water | 44,443 | 44,367 | **+0,076** | [−0,197 , +0,598] |
| seam | 23,137 | 23,108 | **+0,030** | [−0,095 , +0,267] |
| region | 30,747 | 30,698 | **+0,049** | [−0,176 , +0,488] |
| worldgen | 20,561 | 20,736 | −0,176 | [−0,200 , −0,145] |
| border | 25,461 | 26,210 | −0,749 | [−1,866 , −0,113] |
| descending | 17,996 | 18,219 | −0,223 | [−0,229 , −0,216] |

Leitura: média global **−0,118 ms** (0,4 % de um frame de ~30 ms), 29 de 36
comparações negativas — mas **4 cenas trocam de sinal** entre execuções
(down, flat, water, seam/region) e o spread por cena chega a **1,75 ms**
(border, onde uma execução inteira ficou ~10 ms mais lenta em ambos os braços:
`B ∈ [22,1 ; 32,8]`). Nas duas execuções com contadores **ligados** o mesmo
A/B dá **sinais opostos**: a primeira tem as 12 cenas positivas (+0,03…+1,69)
e a segunda tem 10 de 12 negativas (−0,37…+0,05). Conclusão estatística: o
efeito (≲0,2 ms) é **menor que o piso de ruído da medição** (~0,2–0,8 ms por
cena no FAR; ~0,5 ms de deriva entre execuções).

O relógio **cast-only** (interleaved, com contadores) sugere uma pequena
vantagem do candidato em 10 de 12 cenas (0,02–0,48 ms de 8–41 ms de cast;
ex.: sky 28,03 vs 28,45; region 27,67 vs 28,15), consistente com a varredura de
resolução (§11) — mas o frame, que é o que decide, não a reproduz.

---

## 10. Resultado por cena (tabela obrigatória)

Frame = mediana de 64 pares, média das **3 execuções** shipping-equivalentes em
240²; Cast = mediana do relógio `ns_cast` no A/B interleaved com contadores
(único lugar onde esse relógio existe); Steps = iterações DDA do primário
(`cells0`), idênticas por construção — o walk é o mesmo, só a bookkeeping do
índice muda.

| Cena | Frame Antes | Frame Depois | Delta | Cast Antes | Cast Depois | Steps Antes | Steps Depois | Px Diff |
|------|------------:|-------------:|------:|-----------:|------------:|------------:|-------------:|--------:|
| down | 10,633 | 10,717 | **+0,084** | 8,02 | 8,04 | 582.697 | 582.697 | 0 |
| sky | 28,956 | 28,739 | −0,217 | 28,45 | 28,03 | 2.210.515 | 2.210.515 | 0 |
| flat | 22,473 | 22,431 | −0,042 | 20,09 | 19,74 | 1.450.282 | 1.450.282 | 0 |
| low | 27,101 | 26,889 | −0,212 | 26,28 | 25,90 | 1.725.733 | 1.725.733 | 0 |
| far | 13,485 | 13,475 | −0,009 | 15,53 | 15,61 | 245.285 | 245.285 | 0 |
| high | 16,933 | 16,910 | −0,023 | 19,04 | 18,96 | 469.115 | 469.115 | 0 |
| water | 44,367 | 44,443 | **+0,076** | 41,35 | 41,25 | 3.056.321 | 3.056.321 | 0 |
| seam | 23,108 | 23,137 | **+0,030** | 21,24 | 21,10 | 1.395.294 | 1.395.294 | 0 |
| region | 30,698 | 30,747 | **+0,049** | 28,15 | 27,67 | 2.130.187 | 2.130.187 | 0 |
| worldgen | 20,736 | 20,561 | −0,176 | 18,98 | 18,60 | 1.211.444 | 1.211.444 | 0 |
| border | 26,210 | 25,461 | −0,749¹ | 22,91 | 22,64 | 1.436.611 | 1.436.611 | 0 |
| descending | 18,219 | 17,996 | −0,223 | 16,06 | 15,93 | 1.132.039 | 1.132.039 | 0 |

¹ dominado por **uma** execução com deriva de ~10 ms em ambos os braços
(`border` B ∈ [22,1 ; 32,8]); sem ela o delta fica em ≈ −0,19 ms. Em `water` o
`cells0` inclui **1.100.465** células do re-cast (water resume, adotado); em
`region`, 81.253.

Sinais mistos + spread comparável ao efeito ⇒ **ganho não comprovado**.

---

## 11. Resultado por resolução

Mesmo A/B, contadores desligados, 12 cenas (a resolução é instrumento de
medição; a resolução shipping não muda):

| cena | 176² A/B | delta | 160² A/B | delta |
|------|---------:|------:|---------:|------:|
| down | 5,760 / 5,678 | **+0,082** | 4,787 / 4,726 | **+0,060** |
| sky | 15,323 / 15,464 | −0,141 | 12,709 / 12,841 | −0,133 |
| flat | 11,880 / 11,971 | −0,090 | 9,853 / 9,932 | −0,079 |
| low | 14,353 / 14,505 | −0,151 | 11,911 / 12,006 | −0,095 |
| far | 7,126 / 7,125 | +0,001 | 5,906 / 5,910 | −0,004 |
| high | 9,215 / 9,283 | −0,068 | 7,393 / 7,406 | −0,013 |
| water | 23,641 / 23,788 | −0,147 | 19,554 / 19,611 | −0,057 |
| seam | 12,273 / 12,351 | −0,078 | 10,227 / 10,271 | −0,044 |
| region | 16,397 / 16,463 | −0,066 | 14,301 / 14,243 | **+0,058** |
| worldgen | 10,933 / 11,056 | −0,122 | 9,275 / 9,391 | −0,116 |
| border | 12,327 / 12,546 | −0,219 | 10,528 / 10,629 | −0,101 |
| descending | 9,625 / 9,795 | −0,170 | 8,214 / 8,309 | −0,094 |

Nas resoluções menores o candidato aparece levemente à frente (|delta| ≲ 0,22 ms,
até −1,8 %), o que é compatível com um efeito real de ~0,1–0,2 ms que **não
sobrevive** ao ruído do FAR (§9) — e `down` continua positivo. Nenhum sinal de
regressão de imagem em nenhuma resolução.

---

## 12. ARM / QEMU

`ARM/DEVICE MEASUREMENT UNAVAILABLE` — não há QEMU nem RG Nano acessível
nesta estação; nenhum FPS de device é alegado. Qualquer número ARM seria
`PROJECTION` e não foi produzido. O que existe é o build ARMv7
(`build.ps1`, exit 0, 0 warnings) provando que a mudança compila limpa para
`arm-linux-musleabihf` e que o switch é eliminado do binário de produção
(§13).

---

## 13. Testes / regressão

- `tests/run.ps1`: **exit 0**, log limpo (`build/lod0-index-suite.log`; 0
  ocorrências de error/warning/fail). Checks de persistência, worldgen,
  floating, streaming, LOD, post-fog cap, water resume, céu, input e o
  cenário de input passaram.
- `tests/lod0-audit.ps1 -Out lod0-audit-post.csv` (harness da fase: `audit` +
  `hudab` + `waterab` + `cacheab` + `resumeab`, compilando o `lod0_audit.c`
  alterado): **exit 0**, 0 ocorrências de fail/error/warning, com os gates de
  1 px do cache e do resume intactos (`build/lod0-index-ps1.log`).
- `build.ps1` (ARM release): **exit 0**, 0 errors, 0 warnings
  (`build/lod0-index-build.log`).
- `zig cc -Wall -Wextra` release de `voxel_renderer.c`: 0 warnings.
- Nenhum assert enfraquecido; `cacheab`/`resumeab` continuam com gate de 1 px.
- **Garantia de shipping intacto:** com o default `0`, o setter nem existe no
  build sem `MINENANO_TESTING` e o asm release não contém **nenhuma**
  referência de código ao símbolo (só a string de debug, `.asciz
  "index_incremental_enabled"`): `rebuild || !index_incremental_enabled` dobra
  para o rebuild incondicional e o incremento é código morto — o caminho de
  produção é o mesmo de antes da fase.

---

## 14. Decisão: **NOT ADOPTED**

| critério (Fase 16) | resultado |
|--------------------|-----------|
| 0 px | ✅ 0 px em 12 cenas × 240²/176²/160² × contadores on/off (72 comparações de frame) |
| ganho mensurável | ❌ média −0,118 ms em 240² (0,4 %); efeito ≲ piso de ruído |
| ganho consistente | ❌ sinais opostos entre execuções idênticas (contadores on: +0,5 médio vs −0,19 médio); 4 cenas trocam de sinal |
| sem regressão relevante | ✅ nenhuma regressão de imagem; `down`, `water`, `seam` e `region` ficaram *mais lentos* nas médias |
| complexidade aceitável | ⚠️ aceitável em código (2 flags), mas uma branch a mais no laço mais quente do renderer para ~0,1 ms não se paga |

Regra de parada aplicada: ganho dentro do ruído ⇒ **NOT ADOPTED ⇒ PARAR**.
Nenhuma segunda otimização foi iniciada. O código fica com default `0` +
switch de teste, precedente do probe cache LOD1 (NOT ADOPTED, default OFF,
mantido para reprodutibilidade).

Se uma fase futura quiser reabrir isso, o caminho é metodológico: contabilizar
**pares** (não medianas de braço) e usar N muito maior, porque o efeito
plausível (~0,1–0,2 ms) é da ordem da deriva térmica da estação.

---

## 15. Arquivos alterados

| arquivo | mudança |
|---------|---------|
| `src/renderer/voxel_renderer.c` | laço de `cast_impl`: `rebuild` explícito, incremento de índice no passo simples, rebuild absoluto só em jump/re-resolve; `static int index_incremental_enabled = 0` + setter (guardado por `MINENANO_TESTING`), com o veredito no comentário |
| `src/renderer/voxel_renderer.h` | declaração de `voxel_renderer_set_index_incremental` (bloco de teste), com o veredito |
| `tests/lod0_audit.c` | modos `indexab` (contadores on) e `indexlean` (shipping-equivalente, colunas de cast no CSV do A/B, 0 px gate); sentinela `all` na posição de cena para rodar preset com budget em `argv[9..11]`; comentários corrigidos (skip **não** é byte-idêntico em rasante; `skipab` fora do gate da suíte) |
| `docs/LOD0_PRIMARY_CAST_REPORT.md` | este relatório |
| `docs/CHANGELOG.md` | Iteration 31 |

Artefatos: `build/lod0-indexab-far.csv` (+`.log`), `build/lod0-indexlean-far{,2,3}.csv`,
`build/lod0-indexlean-{176,160}.csv`, `build/lod0-audit-{normal,short}.csv`,
`build/lod0-skipab-far.csv`, `build/lod0-skip-fail-{a,b,diff}.ppm`,
`build/lod0-index-ab-{a,b}-h1w0.ppm`, `build/vr_release.s`,
`build/lod0-index-{suite,build,ps1}.log`, `build/lod0-audit-post.csv`.
A baseline de §1 continua em `build/lod0-audit.csv` (o harness da fase foi
rodado com `-Out lod0-audit-post.csv` justamente para não sobrescrevê-la).

---

## 16. Próximo gargalo comprovado

O que esta fase **provou** (com medição, não opinião):

1. **A bookkeeping aritmética por iteração não é o gargalo.** O rebuild
   absoluto do índice custa menos que a branch extra necessária para
   removê-lo; a alternativa ficou dentro do ruído (ou atrás) em 60
   comparações de frame.
2. **O único mecanismo com ganho comprovado é remover iterações** — o skip de
   seção (`skipab`, FAR, 64 pares, 0 px): far **−15,92 ms (−74,4 %)**,
   high **−18,08 ms (−72,4 %)**, border **−10,02 ms (−35,3 %)**, sky
   **−8,38 ms (−25,9 %)**, descending −4,37, seam −4,05, low −1,04,
   worldgen −0,23; e ele **custa** onde não pode disparar: down **+0,71 ms**
   (células idênticas, 0 saltos!), water **+2,13 ms**, region +0,80, flat
   +0,26. `skip_pool = cells0` em todas as 12 cenas: **toda** iteração paga o
   teste de ocupação, e em `down` isso custa 1,2 ns/célula sem salvar nada.
3. **Onde ainda há iterações para remover:** o walk primário é 95–100 % ar, e
   o skip só remove ar de **seções inteiramente** vazias. Ar dentro de seção
   não-vazia (o miolo de `sky`, `high`, `border`, `region` — `sky` tem 2,21 M
   células de ar e só 162 k saltos) continua andado célula a célula.

Próximo candidato natural (para uma fase própria, **não** implementado aqui):
um skip estrutural de ar **acima do terreno** (altura máxima por coluna/seção,
com o salto limitado pelo cruzamento com a face da seção) — o que removeria os
milhões de células de ar que hoje são andadas uma a uma nos céus de
`sky/high/border`. Com a ressalva medida nesta fase: **todo** salto cujo t é
recalculado por divisão (em vez de acumulado) pode trocar a célula de entrada
em ângulo rasante (§8, 1 px/par em `descending`) — o gate de 0 px exige provar
o contrário ou aceitar e documentar a divergência. Um segundo candidato, menor
e barato: **tornar o teste de ocupação condicional** (só re-testar a seção
quando `y>>4` ou a coluna mudarem), removendo o load por iteração sem tirar
nenhum salto.

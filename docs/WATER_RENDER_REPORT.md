# Água / transparência — continuidade do re-cast: auditoria, medição e decisão (2026-09-25)

Responde, de forma objetiva: **o re-cast da água pode custar menos sem mudar um
único pixel?** Uma única otimização foi escolhida, implementada e medida. O
POST-FOG CAP do LOD1 e o frame-column cache **não** foram reabertos.

Alvo: Anbernic RG Nano (Allwinner V3s, Cortex-A7 ~1.2 GHz, 64 MB, 240×240,
software rendering). **Nada aqui foi medido em hardware físico nem em QEMU
válido** — o host é o único instrumento desta execução (ver §12).

---

## 1. Status base

- Congelados e inalterados: `lod1_post_fog_cap_enabled = 1` (ADOPTED),
  `frame_col_cache_enabled = 1` (ADOPTED). Nenhuma linha desses caminhos foi
  tocada.
- `ns_shade` é **NON-ADDITIVE** em relação a `ns_cast`: o re-cast da água roda
  dentro da região de shade, então o mesmo trabalho aparece nos dois relógios.
  `cast + shade` **não** é uma soma válida (o audit imprime `OVERLAP` quando
  isso acontece).
- Baseline da água medido **nesta execução**, com o código antes da
  otimização, na cena `water`, 64 pares interleaved, água ON vs passthrough:
  **+10,341 ms (+21,2 %)** e **+10,330 ms (+21,1 %)** em dois runs
  independentes. É este o número usado; o 18,79 ms histórico continua
  descartado por sobreposição de instrumentação.
- A instrumentação da fase anterior já existia (`water_pixels`,
  `water_recast_cells`, `water_recast_prefix_cells`, `water_recast_skips`,
  `water_back_sky`, `ns_water_recast`) e foi estendida nesta fase
  (`water_recast_empty_cells`, `water_back_near`, `water_back_deep`) — tudo
  sob `MINENANO_TESTING`.

## 2. Fluxo atual da água

Localização exata dos dez pontos pedidos:

| # | Item | Onde |
|---|---|---|
| 1 | Detecção de água no cast | `block_is_water(id)` no teste de solidez de `cast_impl` |
| 2 | Classificação do hit | `solid = (id != BLOCK_AIR)`; `pass_water` decide se água é atravessável |
| 3 | Região de shade | `PROF_ENTER_SHADE()` … `shade_hit()` do pixel |
| 4 | Re-cast | bloco `if (block_is_water(id))` dentro da região de shade |
| 5 | `cast()` | wrapper de tempo sobre `cast_impl` |
| 6 | Transparência | `WATER_BLEND = 96` (peso 0..256) |
| 7 | Composição da cor | `lerp_rgb(color, back, WATER_BLEND)` — multiplica e `>> 8` |
| 8 | Refract/reflection | **não existem**; não há segunda amostra além do back surface |
| 9 | Segundo traversal | exatamente **um** `cast()` adicional por pixel de água (sem recursão) |
| 10 | Lookups duplicados | existiam: o prefixo re-resolvia chunk e re-lia células já lidas |

```text
PRIMARY CAST  (origem = câmera, pass_water = 0)
      ↓
HIT ÁGUA  (célula cW, t de entrada, face de entrada, index, coluna)
      ↓
SHADE DA ÁGUA (shade_hit do bloco de água)
      ↓
SEGUNDO CAST (pass_water = 1; atravessa água até o primeiro sólido)
      ↓
SHADE DO BACK HIT  (ou amostra do céu, se não há nada atrás)
      ↓
COR FINAL = lerp_rgb(cor_da_água, back, 96)
```

## 3. Auditoria do re-cast

**As dez perguntas obrigatórias, respondidas pelo código e pelo contador:**

1. **Precisa atravessar o mundo inteiro?** Não. Para no primeiro bloco sólido
   depois da superfície.
2. **Precisa encontrar apenas o próximo bloco sólido?** Sim — é exatamente o
   *back surface* que o blend usa.
3. **Precisa continuar através de água?** Sim, e é obrigatório: com
   `pass_water = 1` a água não é sólida, então poços profundos mostram o fundo
   em vez da primeira parede de água.
4. **Pode usar o resultado do cast original?** Sim para o **prefixo** — todas
   as células antes da superfície já foram caminhadas pelo cast primário. Era
   o desperdício medido: **339.452 células/frame (23,8 % do re-cast)**.
5. **Parte da informação já está disponível?** Sim: o estado DDA vivo no
   momento do hit — célula, `tx/ty/tz` das próximas travessias, `travelled`,
   face de entrada, `index`, a `WorldColumnView` resolvida e o número de
   iterações gastas.
6. **A mesma origem?** Sim: o re-cast usa literalmente o mesmo `(rx, ry, rz)`
   da câmera.
7. **Direção diferente?** Não.
8. **Cálculo duplicado de ray setup?** Sim: `floor` da câmera, `ddx/ddy/ddz`,
   `tx/ty/tz` e o `world_resolve_column` inicial eram refeitos.
9. **Lookup duplicado?** Sim, medido: **38.132 `world_lookups`/frame** a mais
   no caminho antigo (403.741 → 365.609).
10. **Casos em que o segundo cast pode ser evitado?** Quando não há superfície
    atrás o segundo cast ainda é necessário (é ele que descobre isso); nesta
    cena `water_back_sky = 0`. O que pode ser evitado é o **prefixo**, e foi o
    que esta fase fez.

**`water_recast_skips = 0` — investigado e explicado.** O contador novo
`water_recast_empty_cells` (iterações do re-cast cuja célula está em seção
marcada como all-air, o pool que o occupancy skip lê) devolve **0** nos dois
estados. Ou seja: nenhuma célula do re-cast estava em posição de sofrer skip.
Zero skips sobre pool zero é um fato da cena, **não** um buraco de
instrumentação.

**Classificação de cenário (a cena `water` é o único cenário com água no
set):** dos 34.053 pixels de água por frame, medida célula a célula atrás da
superfície:

| Classe | Pixels | Fração |
|---|---:|---:|
| sólido imediatamente atrás (≤2 células) | 213 | 0,6 % |
| raso (3–15 células) | 540 | 1,6 % |
| profundo (≥16 células) | 33.300 | 97,8 % |
| sem superfície atrás (céu) | 0 | 0 % |

Logo o custo está **no traversal de água profunda** (~32 células por pixel de
água), não no shading nem em água rasa. A cena do set cobre A (sólido atrás),
B/C (raso/profundo) e H (grande superfície); D/E/F/G (costa, água distante,
múltiplos blocos) não têm cena dedicada — a única água distante possível aqui é
a que o nível distante resolve, e ela aparece no contador de fallback (§6).

## 4. Baseline controlada

Cena determinística `water` (`tests/preview_scenes.c`): seed `0x51ed2701`,
day phase 0,35, câmera em `(best_x+0.5, SEA_LEVEL+0.78, best_z+0.5)`, yaw 0,00,
pitch −0,15, caches recentrados. 240×240. POST-FOG CAP ON, frame-column cache
ON, section skip conforme o preset.

- **A = água ON**, **B = passthrough do cast primário** (`waterab`),
  interleaved real **A B A B …**, 6 pares de warmup descartados + **64 pares
  medidos**.
- Resultado: **A +10,341 ms, B +38,398 ms de frame; delta +10,341 ms (+21,2 %)**.
  Segundo run: **+10,330 ms (+21,1 %)**.
- Contadores do estado ON (single-state): 91.653 rays (57.600 pixels + 34.053
  re-casts), 3.381.331 células LOD0, 34.053 water pixels, 1.425.475 células de
  re-cast, 339.452 de prefixo, 0 skips, 0 back-sky.

## 5. Hipótese

O re-cast re-caminha o raio **do zero**, incluindo as células anteriores à
superfície que o cast primário acabou de caminhar. O prefixo medido é
339.452 células/frame (23,8 % do trabalho do re-cast, 9,6 % de todas as
células LOD0 do frame). Se o segundo walk **continuar** do estado em que o
primeiro parou, essas células desaparecem e a imagem tem de permanecer
idêntica — porque as células seguintes e os valores de `t` são exatamente os
que o walk original produziria.

Alternativa rejeitada antes de implementar: reconstruir o estado a partir da
célula e da distância de entrada (`tx/ty/tz` recalculados). É matematicamente
equivalente, mas não é *bit*-equivalente numa travessia que raspa quina de
célula, e não carrega o orçamento de iterações (§7). O estado vivo é mais
barato **e** a igualdade passa a ser estrutural.

## 6. Otimização (uma só)

`CastLanding` passa a registrar, no hit de qualquer bloco **não-opaco
relevante**, o estado vivo do walk; o bloco de água o usa para **continuar** o
raio em vez de reiniciá-lo:

- `cast_impl` ganha duas entradas: `resume == NULL` (ray novo, caminho
  intacto) e `resume != NULL` (continuação — adota célula, `tx/ty/tz`,
  `travelled`, face, `index` e a coluna resolvida, sem refazer `floor`, divisões
  nem `world_resolve_column`).
- **Orçamento herdado:** a continuação roda
  `ray_max_steps − landing.steps_used` iterações. É o que impede a otimização
  de virar mudança de imagem (§7).
- O registro só é feito quando o hit é água (`block_is_water`), porque só o
  re-cast lê o landing; um hit opaco não paga os doze stores.
- **Fallback preservado:** um hit de água que veio do nível distante
  (`landing.distant`) não tem célula detalhada para continuar — esses pixels
  mantêm o walk a partir da câmera, byte a byte como antes. Medido: **14.442
  células de prefixo** remanescentes (4,2 % do prefixo original) são
  exatamente esse fallback.
- O caminho antigo continua acessível por um switch de teste
  (`voxel_renderer_set_water_resume`, default ON), o que permite A/B no mesmo
  binário, no mesmo par de frames e com o mesmo gate de pixels.

## 7. Image diff

Gate absoluto: qualquer pixel diferente reprova. Três métodos independentes:

| Método | Configuração | Comparações | px diff |
|---|---|---|---:|
| `resumeab` in-process (A/B no mesmo binário, gate por par) | 240², 176², 160² | 3 | **0** |
| `resumeab` in-process, 12 cenas | 240² | 12 | **0** |
| `render_preview` BEFORE/AFTER/DIFF | SHORT, NORMAL, FAR | 3 | **0** |

Evidência visual (cena `water`, mesma câmera, só o switch muda):

```text
BEFORE (resume OFF): build/water-rd0-off.png | build/water-rd1-off.png | build/water-rd2-off.png
AFTER  (resume ON) : build/water-rd0-on.png  | build/water-rd1-on.png  | build/water-rd2-on.png
DIFF               : build/water-rd0-diff.png | build/water-rd1-diff.png | build/water-rd2-diff.png
PPMs               : build/water-rd{0,1,2}-{off,on,diff}.ppm
JSON               : build/water-rd{0,1,2}-diff.json
```

(`0/1/2` = SHORT/NORMAL/FAR; todos com `pixels_diff 0`, `max_delta 0`.)

**Achado desta fase — o orçamento de passos.** A primeira implementação deu ao
re-cast um orçamento **novo**. Sob os presets curtos, o orçamento — e não a
geometria — decide o que existe atrás da água, e o resultado foi uma imagem
diferente:

| Preset | px diff, orçamento novo | px diff, orçamento herdado |
|---|---:|---:|
| SHORT (18 passos, fog 9) | 1.992 | **0** |
| NORMAL (30 passos, fog 15) | 6.255 | **0** |
| FAR (240 passos, fog 96) | 0 | **0** |

A correção (herdar `ray_max_steps − steps_used`) mantém a continuação como
**remoção pura de trabalho** em todas as configurações. O efeito colateral
observado nos presets curtos — água profunda mostrando céu em vez de fundo
porque o prefixo consumia o orçamento — fica quantificado aqui e **não** foi
adotado: é uma mudança de imagem, e esta fase só aceita 0 px.

Além do gate de pixels, a classificação por pixel é idêntica nos dois estados
(213 raso-imediato / 540 raso / 33.300 profundo / 0 céu), e os contadores do
nível distante são **bit a bit iguais** (`lod1_rays` 29.368, `cells_lod1`
795.464, `cap_stops` 643) — a continuação não toca o LOD1.

## 8. Benchmark interleaved

`resumeab`: **A = continuação ON (shipping)**, **B = caminho antigo**,
interleaved **A B A B …**, 6 warmup + **64 pares medidos** por configuração,
cena `water`:

| Configuração | mediana A (ms) | mediana B (ms) | delta | % | px diff |
|---|---:|---:|---:|---:|---:|
| SHORT 240² (18/9/0) | 20,835 | 22,623 | **−1,788** | −8,6 % | 0 |
| NORMAL 240² (30/15/0) | 26,947 | 29,033 | **−2,086** | −7,7 % | 0 |
| FAR 240² (240/96/1) | 47,304 | 50,049 | **−2,745** | −5,8 % | 0 |
| FAR 240², run 2 | 47,121 | 49,954 | −2,833 | −6,0 % | 0 |
| FAR 240², run 3 | 47,133 | 50,024 | −2,893 | −6,1 % | 0 |
| FAR 240², run 4 (12 cenas) | 47,332 | 50,149 | −2,817 | −6,0 % | 0 |

O sinal é consistente em 4 runs; a dispersão entre runs (−2,75 a −2,89 ms) é de
~5 %. **Ruído medido:** em uma bateria sob carga a máquina ficou ~30 % mais
lenta em absoluto (water 62,3 ms contra 47,3 ms) e o delta subiu para −4,99 ms
(−8,0 %) — o delta escala com o custo por célula do host, então a grandeza
invariante é o **trabalho removido** (§11) e a faixa honesta do ganho absoluto
no host é **2,7–5,0 ms/frame** na cena `water`, percentualmente **−5,8 % a
−8,6 %**.

## 9. Resultado por cena

12 cenas, FAR, 64 pares, mesmo binário:

| Cena | Antes (B, ms) | Depois (A, ms) | Delta ms | Delta % | px diff | cells0 A/B |
|---|---:|---:|---:|---:|---:|---|
| down | 14,449 | 14,461 | +0,012 | +0,1 % | 0 | iguais |
| sky | 31,548 | 31,536 | −0,012 | −0,0 % | 0 | iguais |
| flat | 25,243 | 25,267 | +0,024 | +0,1 % | 0 | iguais |
| low | 30,376 | 30,376 | −0,000 | −0,0 % | 0 | iguais |
| far | 20,930 | 20,939 | +0,009 | +0,0 % | 0 | iguais |
| high | 24,538 | 24,553 | +0,015 | +0,1 % | 0 | iguais |
| **water** | **50,149** | **47,332** | **−2,817** | **−6,0 %** | 0 | −325.010 |
| seam | 26,641 | 26,645 | +0,005 | +0,0 % | 0 | iguais |
| region | 32,876 | 32,779 | −0,097 | −0,3 % | 0 | iguais |
| worldgen | 24,287 | 24,354 | +0,067 | +0,3 % | 0 | iguais |
| border | 27,679 | 27,680 | +0,001 | +0,0 % | 0 | iguais |
| descending | 21,689 | 21,723 | +0,034 | +0,2 % | 0 | iguais |

Leitura: apenas a cena com água se move. Nas demais o |delta| ≤ 0,097 ms é
ruído **e** os contadores de trabalho são idênticos célula a célula — a
continuação não é alcançada (nenhum pixel de água) e não há regressão
plausível. Nenhuma linha de HUD, persistência, worldgen, streaming ou LOD1 foi
alterada.

## 10. Resultado por resolução

`resumeab` (FAR), cena `water`, 64 pares:

| Resolução | rays A/B | cells0 A/B | delta ms | % | px diff |
|---|---:|---:|---:|---:|---:|
| 240² | 91.653 / 91.653 | 3.056.321 / 3.381.331 | **−2,817** | −6,0 % | 0 |
| 176² | 49.345 / 49.345 | 1.640.847 / 1.822.303 | **−1,600** | −6,3 % | 0 |
| 160² | 40.733 / 40.733 | 1.358.260 / 1.502.894 | **−1,242** | −5,9 % | 0 |

O ganho escala com o número de raios que atingem água, como esperado de um
trabalho por pixel de água. A resolução é instrumento de análise; o produto
continua em 240×240.

## 11. Custo real da água

Duas medições independentes, `waterab` (água ON vs passthrough), 64 pares:

| Resolução | Antes (código original) | Depois (continuação) | Variação |
|---|---:|---:|---:|
| 240² | +10,341 ms (+21,2 %) | **+7,475 ms (+15,8 %)** | **−2,87 ms (−28 %)** |
| 176² | — | +3,991 ms (+15,7 %) | — |
| 160² | — | +3,322 ms (+15,8 %) | — |

O segundo run do estado antes (+10,330 ms) confirma o baseline. Ou seja: a água
nesta cena custa ~7,5 ms depois da otimização, **~2,9 ms a menos** que antes.

**Decomposição ON vs OFF (single-state, mesmo binário, FAR):**

| Contador | resume OFF (antes) | resume ON (shipping) | Δ |
|---|---:|---:|---:|
| mediana do frame | 50,050 ms | 47,029 ms | −3,021 ms |
| p95 | 52,670 ms | 47,962 ms | −4,708 ms |
| `ns_cast` | 39,400 ms | 36,315 ms | −3,085 ms |
| `ns_shade` (não aditivo) | 22,327 ms | 19,359 ms | −2,968 ms |
| `ns_cast_lod1` | 7,458 ms | 7,419 ms | −0,039 ms |
| bloco de água (relógio de teste) | 17,768 ms | 14,835 ms | **−2,933 ms** |
| células LOD0 | 3.381.331 | 3.056.321 | **−325.010 (−9,6 %)** |
| células do re-cast | 1.425.475 | 1.100.465 | **−325.010 (−22,8 %)** |
| prefixo do re-cast | 339.452 | 14.442 | **−325.010 (−95,7 %)** |
| `world_lookups` | 403.741 | 365.609 | −38.132 (−9,4 %) |
| células LOD1 / lod1_rays | 795.464 / 29.368 | 795.464 / 29.368 | 0 |
| cap stops | 643 | 643 | 0 |
| pixels de água | 34.053 | 34.053 | 0 |
| profundidade (raso-imediato/raso/profundo/céu) | 213/540/33.300/0 | 213/540/33.300/0 | 0 |

**Quanto trabalho desapareceu:** 325.010 células LOD0 por frame na cena de
240², 38.132 lookups, e exatamente a mesma perda no prefixo do re-cast — ou
seja, nenhum trabalho novo foi criado, só o prefixo deixou de ser caminhado.
**Quanto tempo de CPU desapareceu:** ~2,9 ms por frame nessa cena no host, dos
quais ~2,93 ms aparecem no bloco de água do relógio de teste.

## 12. ARM / QEMU

`ARM/DEVICE MEASUREMENT UNAVAILABLE` — não há dispositivo físico nem QEMU
válido nesta execução. Nenhum número de FPS do Nano é afirmado.

`PROJECTION` (explícita, não medida): o trabalho removido é de **325.010
iterações de DDA por frame** na cena `water`. Se o custo por iteração no
Cortex-A7 for da mesma ordem que o do host (~2,5–4 ns/célula no perfil
registrado em `docs/PERFORMANCE.md`, MODELO calibrado, não medição), a
projeção é da ordem de **1–2,5 ms/frame** nessa cena no aparelho — a confirmar
com `benchmark-device.md` antes de qualquer decisão de produto.

## 13. Testes

- `tests/run.ps1`: **exit 0**. Inclui o cenário de input (312 pressões,
  máximo 1 colocação por frame, 0 gatilhos duplos) e as verificações de LOD1,
  post-fog cap e equivalência visual.
- `tests/lod0-audit.ps1`: **exit 0** com o modo novo na lista (audit + hudab +
  waterab + cacheab + **resumeab**); o `resumeab` reprova o run em 1 px
  diferente, então a execução do harness é o gate, não um relatório.
- `build.ps1` (ARM release, sem `MINENANO_TESTING`): **exit 0, 0 warnings,
  0 errors** → `build/armv7/minenano`.
- Caminho release também compilado isoladamente
  (`zig cc … -c src/renderer/voxel_renderer.c`, sem a macro de teste): limpo.
  A `static water_resume_enabled` fica **fora** do `#ifdef MINENANO_TESTING`
  (só o setter fica dentro), pelo mesmo motivo documentado na Iteration 28.
- Nenhum assert removido, nenhum teste enfraquecido, nenhum gate afrouxado.

## 14. Decisão: **ADOPTED**

Critérios:

1. **Imagem correta** — 0 px em 12 cenas (240²), em 3 resoluções, e nos 3
   presets de render distance; classificação por pixel idêntica; contadores do
   LOD1 bit a bit iguais.
2. **Preferencialmente 0 px** — 0 px, e a igualdade é *estrutural*: o walk é
   continuado, não reconstruído, e o orçamento de passos é herdado.
3. **Ganho interleaved real** — −1,79 ms (SHORT), −2,09 ms (NORMAL),
   −2,75 a −2,89 ms (FAR), 64 pares por medição, no mesmo binário.
4. **Ganho consistente** — 4 runs independentes no FAR, todos negativos; só a
   cena com água se move; as demais ficam em ruído com contadores idênticos.
5. **Sem regressão importante** — `tests/run.ps1` e `build.ps1` exit 0;
   nenhuma alteração fora do caminho de água.

Fica **fora** do escopo adotado: qualquer mudança no que aparece atrás da água
sob orçamento curto (§7), a remoção do fallback do nível distante (14.442
células de prefixo) e qualquer segunda otimização.

## 15. Arquivos alterados

- `src/renderer/voxel_renderer.c` — `CastLanding` (estado vivo do walk),
  registro no hit de água, `cast_impl` com as duas entradas e orçamento
  herdado, `cast_resume`, uso no bloco de água, contadores de teste
  (`water_recast_empty_cells`, `water_back_near`, `water_back_deep`,
  `water_recast_prefix_run`), switch `water_resume_enabled` (static fora do
  guard; setter dentro).
- `src/renderer/voxel_renderer.h` — contadores novos em `LodStats` e
  `voxel_renderer_set_water_resume`.
- `tests/lod0_audit.c` — `AB_PAIRS` 40 → **64**, filtro de cena (último argv),
  arm single-state do resume, orçamento por argv (steps/fog/skip) para
  reproduzir os presets, modo **`resumeab`** com gate de pixels que reprova o
  run, colunas novas no CSV.
- `tests/render_preview.c` e `tests/render-preview.ps1` — `-WaterResume`
  (argv[17]) para capturar BEFORE/AFTER/DIFF do produto.
- `tests/lod0-audit.ps1` — modo `resumeab` acrescentado à lista padrão de
  configurações, com comentário explicando que ele é gate.
- `docs/WATER_RENDER_REPORT.md` (este arquivo) e `docs/CHANGELOG.md`
  (Iteration 30).

Artefatos de medição em `build/` (não versionados): `water-final3-*`,
`water-audit-{on,off}-240.csv`, `water-rd{0,1,2}-{off,on,diff}.{ppm,png}`,
`water-rd{0,1,2}-diff.json`, `water-final3-resumeab-all-240.csv`.

## 16. Próximo gargalo comprovado

- A cena `water` **depois** da otimização ainda gasta ~7,5 ms de água, e o
  re-cast continua caminhando **1.100.465 células** (14,8 ms no relógio de
  teste, sobreposição com cast/shade). 97,8 % dos pixels de água são profundos,
  então esse custo é o **traversal através da coluna de água até o fundo** —
  reduzi-lo exige mudar o que é mostrado atrás da água, não apenas o caminho.
- O maior item restante do frame, porém, não é água: com 240²/FAR o `ns_cast`
  primário é **36,3 ms** contra 14,8 ms do bloco de água. Ou seja, o próximo
  alvo continua sendo **custo de iteração de célula do LOD0** (o DDA do cast
  primário), que é onde está a maior fatia do tempo de CPU.
- Fica registrado, sem adoção, o achado do orçamento (§7): sob SHORT/NORMAL a
  água profunda mostra céu em vez de fundo porque o orçamento acaba antes do
  fundo. Com a continuação, o mesmo orçamento cobre mais trabalho real, e
  herdar o orçamento foi a escolha conservadora. Quantificado: 1.992 px (SHORT)
  e 6.255 px (NORMAL) mudariam se o orçamento fosse novo. É uma decisão de
  qualidade visual, para uma fase própria, com medição própria.

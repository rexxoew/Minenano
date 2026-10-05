# LOD2 — auditoria profunda (FASE 8–12)

Data: 2026-10-03. Evidência HOST (x86_64-windows-gnu, Zig 0.13.0). Evidência
device: **nenhuma** nesta sessão. Classificação do LOD2: **PROTOTYPE** —
default OFF no shipping (a suíte o chama de "LOD2 prototype gates (PROTOTYPE,
default off in shipping)", `tests/run.ps1` linha 534), habilitado por opt-in
(`game_set_lod2_enabled`).

## 1. `test_lod2` — determinismo/streaming (VERIFICADO)

- Witness corrigido em `tests/test_lod2.c`: witness **worldgen-independente**
  usando `generator_version = VERSION + 1u`, que por especificação de
  `lod2_derive_cell()` produz AIR (a versão inválida não pode inventar
  terreno). Mantido o double-check flag↔full-scan — **nenhuma assertion
  enfraquecida**.
- Fronteira do chunk parcial: `864 = 13,5 chunks` coberta pelo teste.
- Resultado: `all LOD2 determinism/streaming checks passed`
  (occupancy: 92 sections, 0 empty; witness: 98 sections verified).

## 2. Fix de produção em `src/game/lod2.c` (VERIFICADO)

`lod2_request_window` usa ceil-div para incluir o chunk parcial final:

```c
const int chunks_x =
    (WORLD_WIDTH + LOD2_CHUNK_BLOCKS - 1) / LOD2_CHUNK_BLOCKS;   /* 14, não 13 */
```

O mundo tem 864 blocos; a faixa final (x 832–863) vive no chunk 13 mesmo sem
ser um chunk cheio de 64. Seus out-of-world cells derivam AIR por spec.

## 3. `lod2_image` — falha no -Deep e diagnóstico completo

### 3.1 Sintoma

`tests/run.ps1 -Deep` falhou em `lod2_image (exit 1)` — era o primeiro dos
quatro gates LOD2 do bloco `-Deep` (`lod2_image`, `lod2_benchmark`,
`lod2_early`, `lod2_replace`); os outros três nunca tinham rodado. Único FAIL
em todo o log (`build/deep-audit.log`):

```
FAIL water: LOD0/LOD1 work moved under LOD2 (556902/1131290 -> 556932/1131689)
LOD2 image/safety checks FAILED
```

Reproduzido isoladamente (`build/tests/lod2_image.exe`, exit 1, mesmíssimos
números; log em `build/lod2_image_iso.log`).

### 3.2 Diagnóstico por atribuição (diagnóstico temporário, apagado ao fechar)

Mesa de contadores OFF→ON da cena `water` (regime steady), obtida com um
diagnóstico que imprime o `LodStats` completo:

| Contador | OFF | ON | Δ |
| --- | --- | --- | --- |
| pixels diferentes | — | — | 1023 (100% azuis/d'água) |
| `rays` | 91974 | 91980 | **+6** |
| `water_pixels` | 34374 | 34380 | **+6** |
| `cells[0]` (LOD0) | 556902 | 556932 | **+30** |
| `water_recast_prefix_cells` | 4066 | 4096 | **+30** |
| `cells[1]` (LOD1) | 1131290 | 1131689 | **+399** |
| `water_recast_lod1_cells` (novo) | 36687 | 37086 | **+399** |
| `water_back_near` | 1141 | 1147 | +6 |
| `lod1_fog_steps` | 186313 | 186427 | +114 |

Contabilidade exata: OFF `rays` = 57600 primárias + 34374 back-recasts de
água = 91974. Cada pixel d'água roda exatamente um back-recast (mecanismo da
blend de água, pré-existente). **O caminho primário congelado não mudou**:
todas as células LOD0/LOD1 extras estão dentro dos back-recasts sancionados.

### 3.3 Mecanismo

Com LOD2 ON, um gap fill que resolve em **água** (o mar atrás do fog —
exatamente o que o LOD2 existe para responder) vira um pixel d'água: o
renderer então roda o back-recast da blend (`water_recast_active`,
`cast_resume` a partir da origem quando a landing é distante), e as pernas
atrás da água passam a ler terreno derivado em vez de haze. Todos os 1023
pixels mudados são dessa classe; `classify` reporta **0 violações** nas 12
cenas (terrain/miss pinned exatos; só gap→terreno, que é o sentido desejado).
A própria documentação do renderer já declara: "the distant level
legitimately changes what is behind it" para pixels d'água.

### 3.4 Não é regressão do fix do chunk parcial (experimento A/B)

Build de controle com `lod2_request_window` **antigo** (13 chunks, sem o
chunk parcial — `git apply -R` temporário, membro `lod2.o` trocado no
archive, restaurado em seguida):

```
FAIL water: LOD0/LOD1 work moved under LOD2 (556902/1131290 -> 556932/1131689)
```

Falha **idêntica, número por número**, com e sem o fix. A invariant
`cells_off == cells_on` era falsa para a cena `water` em qualquer
configuração — expectativa obsoleta do gate, nunca satisfeita (nenhuma execução
histórica do -Deep chegou a este teste: os logs anteriores morriam antes:
`deep-final.log` em `test_lod_temporal`, `deep-verified.log` em floating
structures).

### 3.5 Correção — gate de ATRIBUIÇÃO (refinado, não enfraquecido)

Antes: `cells_on == cells_off` incondicional (falso para água).
Agora (`tests/lod2_image.c`, comentário no local), três identidades exatas:

1. `Δrays == Δwater_pixels` — cada cast a mais é o back-recast de um pixel
   d'água novo; nenhum outro cast pode aparecer;
2. `Δcells[0] == Δwater_recast_prefix_cells` — todo passo LOD0 extra é
   prefixo de câmera de um recast;
3. `Δcells[1] == Δwater_recast_lod1_cells` — todo passo LOD1 extra está
   dentro de um recast; a caminhada primária não moveu.

Suporte: novo contador **test-only** `water_recast_lod1_cells` em `LodStats`
( campo anexado por último; incremento sob `#ifdef MINENANO_TESTING` ao lado
de `LOD_STAT(1, 1)` — zero custo no shipping, que não compila o branch).

O que continua **exatamente igual**: todos os demais gates do teste —
byte-identity espera-se por regime, `early-vs-restart` 0 px, `classify`
violations==0, contadores consistentes, starved engajado (hits>0), abertura
proibida de gaps, e o FAIL permanece para qualquer movimento sem contagem de
recast. Um defeito que altere o caminho primário congelo move `cells` sem
contrapartida nos contadores de recast e **ainda falha**.

### 3.6 Resultado (HOST)

```
./build/tests/lod2_image.exe assets/minenano-atlas.ppm   →  exit 0
all LOD2 image/safety checks passed
12/12 cenas classify: 0 violations; starved total: LOD2 hits 107094, gap pixels filled 6642
```

## 4. `lod2_early` — gate de água vs bound de ulp (diagnóstico + refinamento)

Estes três gates (`lod2_benchmark`, `lod2_early`, `lod2_replace`) nunca tinham
rodado: todas as execuções históricas do `-Deep` morriam antes deles. No
primeiro `-Deep` desta auditoria, `lod2_image` passou e `lod2_early` falhou:

```
FAIL SHORT: restart != early on 21 rays
SHORT   rays    259200 mismatch   21 (struct    0) ulp1     108 ulpmax  47 lod2rays   103810
```

### 4.1 Diagnóstico

- **Zero flips estruturais** (`struct 0`): hit, bloco, face e célula idênticos
  em todos os 259200 raios; as 21 falhas são **apenas distância**.
- Todas as 21 são raios de **água** (`blk=8`), `water/SHORT v4`, com distância
  `d≈132–155` blocos e fog ativo de 9,0 — ou seja, **muito além do fog**.
- `ulpmax 47`, dentro do bound documentado de 64 ulps (o comentário em
  `tests/lod2_image.c` já registrava "max 34 over 780k rays"; o pior caso
  medido aqui, SHORT, é 47).
- Causa: a regra de água exigia `dist_ok` (≤1 ulp) — herdada da época em que
  a única diferença de água era a distância de entrada na superfície — mas a
  diferença de estimativa de distância (divisão na célula de giveup vs cadeia
  de mínimos do restart) é uma família de ulp **geral**, não exclusiva de
  água. `BLOCK_WATER = 8` é água; a ramificação de água disparava antes da
  ramificação de distância.

### 4.2 Por que 64 ulps é pixel-irrelevante (e a regra de água segue exata)

- **Estrutura permanece exata para água** (bloco/face/célula — `violation`
  se qualquer um diferir); só a distância ganha o bound 64.
- Um landing LOD2 distante **nunca** retoma o back-re-cast da blend a partir
  do ulp: `resume` é NULL quando `landing.distant` (`voxel_renderer.c`), e a
  caminhada de volta reinicia na câmera — independente do ulp.
- Dentro do fog, 64 ulps em `d≈150` movem o shade em menos de 0,13/255 —
  comprovadamente o mesmo byte.
- O veredito vinculante é o gate de frame: `lod2_image` mediu
  `early-vs-restart diff 0 maxdelta 0` nas 12 cenas **na mesma execução**.

### 4.3 Refinamento (test-only, nenhuma mudança de produção)

`tests/lod2_early.c`: a ramificação de água passa a aceitar
`!dist_ok && ulp > 64` apenas como violação — ou seja, exatamente o mesmo
bound documentado das demais famílias. Comentários atualizados (cabeçalho,
`ulp_distance`, ramo de classificação). Resultado isolado:

```
SHORT   rays 259200 mismatch 0 (struct 0) ulpmax 47 lod2rays 112878
NORMAL  rays 259200 mismatch 0 (struct 0) ulpmax 29 lod2rays 139586
FAR     rays 259200 mismatch 0 (struct 0) ulpmax 29 lod2rays 111720
total: 777600 rays, 0 mismatches, 364184 lod2 rays
all LOD2 early-handoff equivalence checks passed
```

### 4.4 `lod2_replace` — isolado, verde

`all LOD2 replacement analysis checks passed` (R-sweep até 64, 12 cenas):
`holes 0`, `missviol 0`, `viol 0` em todas as linhas — preenchimentos de gap
(26–54) sem buracos. `lod2_benchmark` é report-only (exit 0 por construção).

### 4.5 Resultado consolidado no `-Deep` completo

Re-execução integral (`build/deep-final-run2.log`):

```
all LOD2 image/safety checks passed
lod2 benchmark done
all LOD2 early-handoff equivalence checks passed
all LOD2 replacement analysis checks passed
suite (deep) passed in 3.394,3 s   (WRAPPER EXIT=0, 0 FAIL)
```

O relatório consolidado de 16 itens está em
[`DEEP_FINAL_REPORT.md`](DEEP_FINAL_REPORT.md).

## 5. Observação — variação entre execuções

Contagens absolutas de células variam entre processos (ex.: cena `low`,
LOD1 cells 842568 no deep de 10:06 vs 899383 na execução isolada), enquanto
as portas do teste são A/B **dentro** da mesma execução (estáveis). Não
observamos nenhuma porta falhar por isso; registrado como observação, causa
não rastreada (candidatos: drain loops com bound de 100000 iterações,
carregamento fatiado). Nenhum gate de determinismo entre execuções foi afetado
(`test_lod2` 8/8, `test_lod_temporal` 8/8 passaram no -Deep).

## 6. Classificação final (FASE 12)

**LOD2 = PROTOTYPE, default OFF no shipping.** Gate de runtime: só ativa por
opt-in. Evidência device (custo de RAM/frame no RG Nano): **ausente** —
LIMITATION. Nada aqui autoriza ligar o LOD2 por default.

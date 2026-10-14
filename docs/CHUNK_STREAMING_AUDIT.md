# Auditoria da transição de chunks — causa do limbo, contrato e Beta 1.7.3

Missão de consolidação P0 + pós-correção P1. Estado verificado na árvore de
trabalho (commit-base `d22f90f`, sem commits nesta missão), fast + deep
verdes após cada correção, ARM + OPK verificados.
Aparelho RG Nano: **NOT VERIFIED** (nenhuma medição de hardware; só host).

## 1. Resumo executivo

**COMPROVADA POR TESTE.** Caminhar para um chunk com destino não-pronto já
era seguro: o gate em `game_update_movement` (`src/game/game.c`, flag
`loading_window`) segura o jogador na borda até o chunk pousar — sem
travessia para o desconhecido, sem queda artificial, sem dano. Cinco
direções + diagonal + caindo + precipício + espera indefinida passam.

O limbo com dano vinha de **dois furos laterais no mesmo contrato**,
ambos reproduzidos antes da correção e fechados depois:

1. **Barco rápido estourava na borda** (`vehicle_ride_step`, barco): sem
   gate, o casco lia o chunk não-pronto como bedrock fantasma e, acima de
   4 b/s, **shatter** — perda do veículo por uma parede que nunca existiu.
   Reproduzido: `SHATTER f=1 ... dst_ready=0` pré-correção; `test_boat_hold`
   falha sem a guarda e passa com ela.
2. **Sufocamento fantasma** (`game_hazard_tick`): olho sobre chunk
   não-pronto lia bedrock via `game_block` e drenava 1 hp / 0,5 s.
   Reproduzido: dano em `f=29` (primeira batida) com a janela esvaziada;
   `test_suffocation_unknown` falha sem a guarda e passa com ela. O controle
   positivo (`test_suffocation_real`: pedra residente no olho machuca)
   prova que a guarda não virou invencibilidade.

Terceiro endurecimento, sem mudança observável nos testes (contrato mais
forte, mesmo comportamento): o gate a pé checava **1 chunk à frente**;
agora checa a **pegada 2×2 atual + 2×2 de destino** (cantos ±`PLAYER_RADIUS`
nos dois pontos), de modo que um passo diagonal nunca arraste um canto para
o desconhecido. A ordem de serviço nearest-first do agendador já servia os
vizinhos antes do canto oposto, mas o contrato agora não depende disso.

Nenhuma correção desliga dano, fixa Y, teleporta, aumenta intervalos,
simplifica o renderer ou mantém chunks residentes: o streaming continua
1 seção 16³ por passo, janela 5×5, sem threads.

## 2. Contrato de prontidão do chunk

Estados reais em `src/game/world.h` (`WORLD_CHUNK_EMPTY/LOADING/READY` +
`dirty` + `sections_ready` + `stream_stage`; nomes da arquitetura, semântica
abaixo). Mapeamento para o vocabulário da missão: `EMPTY` = UNLOADED +
REQUESTED (slot sem coordenadas), `LOADING` = GENERATING (0–7 seções),
`READY` = DATA + COLLISION + RENDER prontos **na mesma publicação**
(`world_stream_advance_active`: `state = READY` só após a 8ª seção, com
`derive_biome` + `derive_column_range`); `FAILED` = `world->error` pegajoso
(visível via `WORLD_STEP_ERROR`, recuperável por `world_clear_error`).

| Estado | física | entidades | simulação | render | save | despejo |
|---|---|---|---|---|---|---|
| `EMPTY` (fora da janela ou sem coords) | **não** (lê UNLOADED) | não entram | não | não (haze) | n/a | n/a |
| `LOADING` (0–7 seções) | **não** (lê UNLOADED) | não entram | não | não (haze) | não | não |
| `READY` (8 seções) | sim | sim | sim | sim | sim (flush marca `dirty`) | sim (só limpo) |
| erro pegajoso | **não** (coluna nunca publica) | não | não | haze + toast `LOAD_FAILED` | não | não |

Regra de ouro (documentada em `world.h`, aplicada em `game.c`): **UNLOADED
nunca é ar**. Mundo retorna `WORLD_ACCESS_UNLOADED`; jogo lê bedrock
fantasma (parede que bloqueia em vez de deixar cair); mobs lêem
"bloqueia movimento" (`mob_world_solid`/`game_mob_box_free`); LOD lê haze.
**Desconhecido não é sólido para dano**: sufocamento exige
`WORLD_ACCESS_OK` + sólido (`game_hazard_tick`).

Guarda do jogador (`game_update_movement` + `vehicle_ride_step`): enquanto
qualquer célula da pegada de destino não estiver `READY`, segura — sem
avançar, sem estourar casco, retomando quando pousar. Falha definitiva de
geração = espera segura atrás do banner `LOADING` + toast (sem dano, sem
enterro; §9 lista o residual).

## 3. Arquivos e funções

- `src/game/game.c:game_update_movement` — gate da pegada (a pé).
- `src/game/game.c:vehicle_ride_step` — guarda do casco (carrinho + barco).
- `src/game/game.c:game_hazard_tick` — sufocamento só residente.
- `src/game/game.c:game_block` — UNLOADED/OUTSIDE → bedrock fantasma.
- `src/game/game.c:game_load_progress` / `src/main.c` (loop, 1 unidade/frame
  + até 2 de catch-up andando) — dreno; física congela com `!world_ready`.
- `src/game/game.c:survival_tick` — queda `ceilf(fall - 3)` (igual à era).
- `src/game/world.c:world_stream_step` — 1 seção por passo; publica READY
  de uma vez; `world_chunk_is_ready`, `world_debug_column_state`.
- `tests/test_chunk_crossing.c` — 17 verificações do contrato.

## 4. Comparação MineNano × Beta 1.7.3 × SwedenMC

Levantamento do Agente B contra `mc_b1.7.3_release` (código localizado),
SwedenMC (código localizado) e `b1.7.3Wiki` (documentação). `N.V.` = sem
evidência suficiente (não afirmar).

| Sistema | Beta 1.7.3 (ref) | SwedenMC | MineNano | Decisão |
|---|---|---|---|---|
| Chunk loading | SP: `ChunkProviderLoadOrGenerate.getOrCreateChunk` sempre carrega/gera; MP: `emptyChunk` se `!isLoading`; população exige vizinhos +x/+z; entidade só entra se chunk carregado (`World.addEntity`) | `ChunkProvider.c:cp_provideChunk` (mesma lógica + `emptyChunk`); cliente: `blankChunk`; anomalia: `chunkExists` sempre-true | Janela 5×5, 1 seção/passo, publica READY de uma vez; entidade/mobs barrados no não-pronto | **Divergência deliberada** (alvo sem rede; janela fixa cabe na RAM) |
| Chunk readiness | Sem flag único: random-tick 19×19, entidades ±32 blocos (`entityJoinedWorld`), scheduled ticks vizinhança 8, spawn 17×17 | `World_checkChunksExist` / `World_doChunksNearChunkExist` (mesmos raios) | `READY` único (8/8 seções) para física+entidades+render | **Divergência deliberada** (um flag simples ≥ todos os raios da era para a janela 5×5) |
| World collision | Coluna ausente = **0 caixas = AR** (`getCollidingBoundingBoxes` gateada por `isLoaded`); `getTypeId` força load em SP | `World_getCollidingBoundingBoxes` pula coluna se `!blockExists`; `getBlockId` NULL→0 | Ausente = **bedrock fantasma** (parede) | **Divergência deliberada** (ar-fantasma deixaria cair no vazio; parede segura + gate segura na borda). Risco da era eliminado, não reproduzido |
| Player movement | `Entity.move` eixo Y→X→Z via `AxisAlignedBB`, `onGround=(d6!=d1&&d6<0)`; gravidade em `EntityLiving` (0.08/0.98) | `default_moveEntity` idêntico (Y→X→Z, step, sneak) | Integração direta por input + `clear_player_at`/`player_support_surface` (ponto de 0,22 de raio, step 1,05) | **Equivalente prático** (sem AABB varrida; sem túnel no `dt` limitado). Sem reescrita |
| Fall damage | Acumula `fallDistance`, dano `ceil(f-3)` ao pousar; escada/água zeram | `def_fall_living`: `ceil(var1-3.0f)` idêntico | `ceilf(fall - 3)` idêntico, `FALL_DAMAGE_THRESHOLD 3.0f` | **Fidelidade** (VERIFICADA NO CÓDIGO dos 3 lados) |
| Void | `y<-64`: base morre, living 4/tick | idêntico (`posY<-64` → kill/4) | **Sem void**: `ground_surface_at` tem piso 1,0; mundo finito | **Divergência deliberada** (sem y<-64 alcançável; sem morte por transição) |
| Entity update | Pula `onUpdate` se área ±32 incompleta (borda vira "lazy"); scheduled tick sem vizinhança é **descartado** | `World_updateEntityWithOptionalForce` (mesmo gate) | Física congela com `!world_ready`; na borda o gate segura o corpo em vez de pular o update | **Melhoria QoL** (era congela entidade; Nano segura jogador visível atrás de `LOADING`) |
| Mob collision | AABB varrida por eixo | AABB idêntico | Caixa varrida via `mob_box_free` + `clear_player_at` (pós-auditoria) | **Equivalente** |
| Terrain gen | Chunk 16×16×128, `TerrainPopulated` com vizinhos | `CHUNK_SIZE 16/128/16`, `isTerrainPopulated` | Colunas 16×16×128, seed+versão, determinístico | **Equivalente** para o contrato |
| Item drops | `EntityItem`, pickup por colisão | idem | `ItemEntity` + magnet + pool fixo | **Equivalente** |
| Inventory | 36 slots + cursor (`InventoryPlayer.h`) | idem | 36 `InvSlot` + hotbar por índice (pós-auditoria) | **Equivalente** |
| Persistence | NBT + rede (inaplicável) | sem save no cliente | MNR2 + CRC + two-slot por região | **Superior p/ o alvo** |
| Render/occlusion | GPU (inaplicável) | bgfx/GL (inaplicável) | Raycaster software + LOD1/LOD2 + oclusão por raios | **Adaptação ao hardware** |

Nada copiado: sem classes, funções, assets, texturas, sons ou nomes do
Beta/SwedenMC no MineNano (licença do SwedenMC sem redistribuição; Java
reconstruído só como referência de análise). Bugs catalogados da era sobre
"cair no void em chunk não carregado" ou "dano ao entrar em chunk novo":
**N.V.** nas fontes — não afirmados.

## 5. Testes executados

`tests/test_chunk_crossing.c` (fast, mundo real + loop real, save
privado): +x/−x/+z/−z, diagonal no canto de 4 chunks, no chão, caindo,
precipício (espera sem dano artificial + queda real de 6 com `hp 20→17`
legítimo), destino não-pronto, falha de geração (fixture que falha:
`ERROR` pegajoso, nunca pronto, nunca ar), ida-e-volta, persistência da
edição após despejo+retorno, borda exata pronta, negativas/borda do mapa,
sufocamento-desconhecido, sufocamento-real (controle positivo), barco e
carrinho (espera + retomada). **17/17 passam.**

Prova antes/depois (reversões temporárias, binários `_noguard`): sem a
guarda do barco → `boat: shatter na borda nao-pronta`; sem a guarda do
sufocamento → `suffocation: dano com olho no desconhecido (f=29)` + dano
nos holds de barco/carrinho. Com as guardas: tudo verde.

Regressão: fast inteiro (299 s) + deep inteiro (593 s) verdes, incluindo o
novo teste; ARMv7 (`build.ps1`, Zig 0.13.0) compila; OPK reconstruído e
verificado (`verify-opk.ps1`: ARM ELF + conteúdos; sha256 em
`dist/SHA256SUMS.txt`).

## 6. Métricas de streaming (host; aparelho NOT VERIFIED)

Bench `world_stream_step` com worldgen real (host, 1 unidade = 1 seção):

- Shift de 1 coluna: 90 passos (80 seções + 10 designações), ~15,8 ms total,
  média 0,18 ms/seção, pior 0,56 ms; destino (28,27) pronto após **9 passos**.
- Recarga cheia 5×5: 225 passos (200 + 25), ~50,4 ms, média 0,22 ms,
  pior 6,7 ms (primeira geração, cache frio); destino pronto após 36.
- Loop vivo: 1 unidade/frame + até 2 de catch-up andando → destino de borda
  pousa em ~3–10 frames; olhar 1,6 blocos ≈ 18–22 frames de caminhada:
  margem confortável. Holds observados a 1 unidade/frame: 18–45 (eixos),
  81 (diagonal, canto oposto por último), 36 (recarga cheia).
- A pausa residual é a espera segura documentada (banner `LOADING`),
  ~0,33 s em campo aberto no host (consistente com `LIMITATIONS.md` §20).
  Números de frame/RAM do RG Nano: **NOT VERIFIED** — sem aparelho, sem
  invenção (`tests/device_hardening.c` continua sendo o gate de hardware).

## 7. Situação de RAM e hardware

Janela 5×5: 25 colunas × 64 KiB (blocos+meta) ≈ 1,56 MiB + luz opcional
800 KiB; sem malloc por passo (scratch estático). RSS de processo no
aparelho: NOT VERIFIED. Falhas de alocação só no `world_create`
(falha = sem mundo, nunca meio-mundo).

## 8. Riscos que permanecem

1. Falha definitiva: ver §10 (recuperação implementada e testada; sem
   auto-tentativa infinita por desenho).
2. Pausa residual de streaming no aparelho não medida (sem RG Nano; ver §11).
3. LOD distante resolve cavernas/água/folhagem por célula dominante
   (documentado; sem impacto físico — LOD nunca alimenta colisão).
4. `ChunkProviderClient_chunkExists`-style: n/a (anomalia só do SwedenMC).
5. Árvore com ~65 modificados + 15 não rastreados sobre `d22f90f`: revisar o
   diff final antes de qualquer commit (esta missão não commita).

## 9. Aceitação P0 (streaming)

- [x] Causa raiz documentada (§1). **COMPROVADA POR TESTE.**
- [x] Regressão reproduzida antes da correção (§1, §5). **COMPROVADA.**
- [x] Travessias ±X/±Z + diagonal validadas. **COMPROVADA.**
- [x] Sem queda no limbo; sem dano artificial. **COMPROVADA.**
- [x] Colisão/render nunca publicados em estado incoerente (§2).
      **VERIFICADA NO CÓDIGO.**
- [x] Falha de geração segura (espera + toast, nunca ar). **COMPROVADA.**
- [x] Pausa residual medida (host) e documentada (§6). **Host: medida.**
- [x] Hardware (frame/RAM/dano no aparelho): **NOT VERIFIED.**

## 10. Pós-correção P1 — pausas por fase e falha definitiva

### 10.1 Anatomia da pausa (host medido, aparelho NOT VERIFIED)

Bench por estágio com worldgen v9 real (`world_stream_step` classificado
por designação/seção/publicação + `relight_column` + `lod_stream_step`):

| Estágio | n (shift 1 col) | média (host) | pior (host) | do quê |
|---|---|---|---|---|
| designação de coluna | 10 | 0,0003 ms | 0,0005 ms | varredura O(25), sem I/O |
| seção (gerar + scan 4 KiB) | 70 | 0,26 ms | 0,45 ms | **geração pura 0,25 ms (96%)** |
| publicação (8ª seção + `derive_biome` + `derive_column_range` 32 KiB) | 10 | 0,18 ms | 0,21 ms | derivação ~0,08 ms |
| relight fase 2 (luz ligada, que é o padrão) | 89/janela | 0,08 ms | 0,11 ms | sky pass + BFS, nunca antes de loads |
| slice LOD distante | — | 5,9 ms | 16,9 ms | **nunca em frame com movimento** (gate) nem acima do orçamento |

Conclusões **medidas**, sem presumir causa:

- O custo por frame andando é ~0,26 ms (host) por unidade, até 3 unidades
  com catch-up: a pausa de 18–81 frames é **vazão** (passos ÷ 3/frame),
  não um soluço de um frame. Fila, colisão, iluminação, alocação e
  publicação redundante foram investigadas e **eliminadas como gargalo**:
  fila única posicional (sem duplicação por construção), colisão publicada
  junto com os dados (sem estágio visual bloqueando), relights em fase 2
  após loads, zero malloc por passo, publicação atômica por coluna.
- A única unidade cara (slice LOD, ~6 ms host) já está fora do caminho
  crítico em movimento e do orçamento. Aumentar unidades/frame trocaria
  p95 por holds e exige número do aparelho — **nenhuma mudança
  arquitetural foi feita** (scheduler, threads e janela maior seguem
  fora; recomendação do relator: congelar o streaming).
- Margem do olhar: destino de borda pronto em ~9 passos (shift) / 36
  (recarga) contra olhar de 1,6 blocos ≈ 18–22 frames andando.

### 10.2 Falha definitiva: erro explícito + recuperação sem teleporte

Desenho implementado (`src/game/world.{h,c}`, `game.c`, `save.c`):

- **Causa registrada**: `WorldStreamError` (OK / GENERATE / STORAGE_READ /
  STORAGE_WRITE) via `world_stream_error()`; `world_failed_count()`
  distingue **carregando** (0) de **falho definitivo** (>0). Timeout nunca
  é prova de falha: só coluna estacionada conta.
- **Geração** (determinística por seed/versão/coords) estaciona de imediato;
  **leitura/escrita** têm `WORLD_FAIL_ATTEMPTS` (3) tentativas limitadas nos
  mesmos buffers — transiente sara sem nenhum evento ERROR.
- **Isolamento**: coluna estacionada é pulada pelo picker (`column_phase`,
  legado e `has_pending_load`); as sadias continuam; a janela completa com
  buracos (`READY` com `failed>0`); ERROR sai **só no passo do
  estacionamento** (evento, sem spam); o HUD trava `LOAD FAILED` uma vez por
  conclusão (`stream_fail_notified`), distinto do `LOADING`.
- **Recuperação sem teleporte**: (a) retries automáticos limitados;
  (b) `world_clear_error()` (recomeça do parcial); (c) despejo-e-retorno
  (slot reciclado recomeça limpo; o latch aposenta com a última coluna
  estacionada). O jogador pode se afastar andando (demais direções prontas)
  — sem teleporte arbitrário, sem espera infinita girando: tentativas são
  limitadas e nada tenta sozinho para sempre.
- **Mundo preservado**: estacionada com dirty mantém a edição em RAM (save
  falha honestamente sem descartar); registro corrompido nunca é servido
  (UNLOADED, nunca ar); regeneração após remover o arquivo volta a READY.
- Drenos (`game_init`, portal, `flush_dirty_columns`) continuam após
  eventos ERROR e param só em READY — boot degradado é jogável (buracos
  segurados pelo gate).

Prova: `tests/test_stream_recovery.c` — transiente sara (0 ERRORs),
persistente isola (1 ERROR, `failed==1`, causa READ), gerador morto
estaciona 25 com 25 ERRORs e dreno que termina, escrita falha→clear→flush
limpo, despejo-retorno recupera com latch aposentado, e end-to-end com
`r.0.1.mnr` corrompido de verdade (2 estacionadas, hold sem dano, saída
andando para leste, toast `LOAD FAILED`, delete+clear+dreno volta a andar
para oeste). **6/6 passam.** Regressão P0 intacta (`test_chunk_crossing`,
`test_world` fail_write: verdes sem enfraquecer).

### 10.3 Beta 1.7.3: revisão só dos contratos (P1)

Reverificados contra o código atual, sem reabrir nada: ordem de update
(survival→movimento→gravidade→mobs; mobs após o jogador é deliberado e
documentado), geração determinística, colisão (ausente = parede; pegada
2×2 só endurece a mesma regra), dano (`ceil(fall-3)`; sufocamento agora
só residente — divergência documentada §4). Decisão §4 **preservada**: nada
do comportamento inseguro do original foi importado.

## 11. Validação no RG Nano — procedimento (resultados NOT VERIFIED)

Sem aparelho neste workspace; nada abaixo foi executado:

1. Copiar `dist/minenano.opk` (sha em `dist/SHA256SUMS.txt`) para o aparelho.
2. Harness: `scripts/build-device-hardening.sh` + runbook em
   `docs/POST_AUDIT_HARDENING.md` (média/p95/pior frame, FPS, RSS).
3. Em jogo, com `PERF OVERLAY` (fps, ms, RSS, stalls, pico de I/O): andar
   +X e voltar, ±Z, diagonal no canto, queda legítima cruzando a borda,
   relevo/caverna/precipício, barco e carrinho cruzando, revisita. Anotar
   por travessia: pausa em ms, p95/pior frame, pose/velocidade, dano (zero
   esperado), RAM antes/durante/depois, lacunas visuais ou físicas.
4. Não converter frames do host em desempenho do aparelho.

## 12. Aceitação P1

- [x] Sem dano artificial na travessia (P0 mantido). **COMPROVADA.**
- [x] Pausas medidas por fase no host; sem causa presumida; sem mudança
      arquitetural sem número do aparelho. **MEDIDA (host).**
- [x] Custo da transição documentado (§10.1). **DOCUMENTADO.**
- [x] Falha definitiva recuperável (retry limitado, clear, despejo-retorno,
      saída andando, save honesto). **COMPROVADA (6/6).**
- [x] Regressão fast + deep verdes. **COMPROVADA.**
- [x] ARM + OPK verificados do código validado. **COMPROVADA.**
- [x] Hardware não verificável: explícito (§11). **NOT VERIFIED.**

## 13. Fase de instrumentação — slide direcional, prefetch e achados do corpus

### 13.1 Slide que destruía o lado −x/−z (causa raiz, COMPROVADA POR TESTE)

O `traverse_bench` segurou no frame 0 com a janela cheia (`ready=25`): o
shift para oeste destruía **todas** as 25 colunas (`count=0`) em vez de
manter 20 — e com uma coluna dirty, o dirty sumia junto (perda silenciosa
de edição). Causa: o loop ascendente de reciclagem só é correto quando a
origem aumenta (conteúdo deslocado cai em slots altos ainda não
processados); quando diminui, o reset do alvo atinge uma coluna mantida
que um alvo posterior ainda precisa — cascata que zera a janela. Leste/sul
passavam; oeste/norte/diagonal mista, não. Nenhum teste cobria shifts
incrementais para trás (só leste e cantos distantes).

Correção mínima (`slide_assign_slot`/`slide_sweep`/`slide_pass`,
`world_request_window` decompõe diagonal em dois slides de um eixo):
shifts de 1 coluna em **todas** as direções, edições mantidas.
`shift_probe`: oeste 20 mantidas + dirty intacto (era 0 + dirty perdido).
Regressão em `test_world.c` (20/20/20/16 + dirty-oeste). Prova negativa:
o bench falhava no frame 0 antes, passa depois.

### 13.2 Prefetch centrado no jogador (experimento controlado, MANTIDO)

Hipótese: o centro com viés de movimento (`lead` 1,9 + strafe sem yaw)
dava saltos multicoluna e expulsava a cauda do corpo; o gate da pegada
esperava a coluna expulsa para sempre — hold permanente com janela cheia
(`walk_diag`: 183 holds com `ready=25`, cauda 18 cm além da borda).
Evidência: per-frame CSV (holds 817–999, `pending` ≤ 1, destino pronto em
~9 passos, jogador parado na fronteira exata).
Mudança mínima: centro = chunk do jogador (gatilho e 3×3 interno
inalterados; destino segue dentro da janela e na ordem nearest-first).
A/B pelo comparador: `walk_diag` 183→0 holds, `req→pronto` 8 = 8,
segurança OK em 16 cenários, resto dentro do piso anti-jitter.
Critério atendido (positivo, reproduzível, sem regressão importante):
**mantido**. Streaming segue congelado no resto (sem threads, sem janela
maior, sem orçamento novo).

### 13.3 Achados laterais do corpus (registrados, sem mistura)

- **Save recusava load com drop morto abaixo do high-water**
  (`item_count`): `combined` falhou `game_load` no bench. Correção só no
  save (compacta vivos primeiro, cauda zerada, layout fixo); loader
  intacto; regressão em `test_persistence.c` (sessões D/E) com prova
  negativa (sem compactar, o load falha). Furnaces/chests/dispensers usam
  swap-remove ou só crescem: sem o padrão.
- **Queda longa → morte → respawn íntegro**: sondas fora do corpus
  (1200 frames além do deck) mostraram "teleportes" que eram
  morte-respawn + `find_spawn_near` + prefetch — todos pelos caminhos
  documentados. Travado por `test_fall_death_respawn` em
  `test_survival_pass.c` (pose válida, janela acompanha, sem cunha).
- **Diagonal do bench media +X puro** (strafe cancelava o Z a 45°):
  corrigido para `INPUT_FORWARD` + cenário `walk_strafe` dedicado.
- Pausas classificadas por evidência: `QUEUE_THROUGHPUT` (cantos
  diagonais, resolvido em 13.2), `SAFETY_GATE` (holds corretos e breves),
  `RELIGHT` (fase 2, 308 passos em pressure sem bloquear loads),
  `LOD` (fora dos frames com movimento, por construção + medição),
  `STORAGE` (flush 77,8 ms no save do cenário `storage`),
  `RENDER` (~10 ms p95 no host). Nenhum `UNKNOWN` restante no corpus.

---

## 14. Bateria autônoma (MineNano Auto Debug Version) — o que ela fixa

A build de diagnóstico (`-DMINENANO_AUTO_DEBUG`, OPK separado
`dist/minenano-autodebug.opk`) roda a mesma pilha de streaming do jogo real
sem tocar em nenhuma linha do streaming: ela só *dirige* o jogo pela API
pública e *mede* o que ele já faz. O que isso agrega ao corpus:

- **Cobertura contínua dos contratos desta auditoria em uma única execução.**
  Os 13 cenários (`PREFLIGHT` → `BOOT_BASELINE` → `WORLD_GENERATION` →
  `TRAVERSAL_DIRECTIONS` (6 pernas: leste/oeste/sul/norte + 2 diagonais) →
  `ZIGZAG_STOP_RESUME` → `REVISIT_MEMORY` → `STREAM_PRESSURE` →
  `ENTITIES_ITEMS` → `INVENTORY_CRAFT` → `STORAGE_FAULTS` → `COMBINED_LOAD` →
  `SOAK_X3` → `FINALIZE`) percorrem o mundo pelo caminho normal do jogo, com
  gate de colisão, prefetch e save ativos, e escrevem por cenário
  `mean/p95` de frame, médias de `sim`/`stream`/`render`, holds do gate,
  idade máxima da fila, colunas estacionadas e erros — tudo em
  `scenarios.csv` + `frames.csv`.
- **Provas que valem para esta auditoria:**
  - travessias nas 4 direções cardinais + 2 diagonais pelo autopiloto real
    (não pelo banco de travessia), com o gate segurando em regiões
    incompletas;
  - `STREAM_PRESSURE`: janela sob geração pressionada, `MAX QUEUE AGE`
    observado (8 passos na rodada do host), estacionadas contadas;
  - `REVISIT_MEMORY`: retorno a regiões anteriores com contagem de
    `world_resident_bytes` por cenário (nunca somada a RSS);
  - `STORAGE_FAULTS`: recuperação de falma de escrita/leitura pelo caminho
    documentado (parking com causa presa, sem retry infinito);
  - `COMBINED_LOAD`: save → unload → reload com drops vivos preservados
    (o manifesto compactado da §13.3) e `SOAK_X3` para crescimento de
    memória ao longo de 3 voltas.
- **Resultado do host (rodada registrada em `docs/PERF_BASELINE.md`):** 13/13
  cenários em estado terminal dentro do orçamento de frames, 0 holds, 0
  colunas estacionadas, 0 erros inesperados, nenhuma pausa `UNKNOWN`.
- **O que ela não substitui:** os testes de unidade por contrato
  (`test_stream_slides`, `test_stream_recovery`, `test_persistence`,
  `test_prefetch_priority`, `test_window77`, `test_fall_death_respawn`) seguem
  sendo a prova negativa — cada um falharia na implementação anterior. A
  bateria autônoma é a prova de *integração e de campo*: ela mostra que esses
  contratos continuam verdadeiros quando o jogo roda inteiro, no host, sem
  ninguém tocando nos botões. No RG Nano, ainda: NOT VERIFIED.

# Auditoria final de base — SwedenMC vs MineNano

> Fase de auditoria e consolidação: nenhuma feature grande. Nenhum código,
> asset, som, nome ou arte do SwedenMC foi copiado para este relatório ou
> para o jogo — o SwedenMC é referência de organização, não fonte.

## 0. Correção de premissa (leitura obrigatória)

O enunciado da fase diz "o swedenmc localizado na pasta `build`". Isso está
errado e precisa ficar registrado: **`build/` contém apenas `armv7/`,
`opk/`, `tests/` e `verify-opk/`** (verificado por listagem e busca
recursiva; zero ocorrências de `*sweden*`). Não existe SwedenMC local.

O que foi feito em vez disso: estudo remoto somente-leitura do repositório
público `KazuOfficial/swedenmc` (cliente C do Beta 1.7.3) via API do
GitHub — árvore de arquivos + 10 headers (`Entity.h`, `EntityLiving.h`,
`EntityMob.h`, `EntityItem.h`, `EntityPlayer.h`, `EntityPlayerSP.h`,
`InventoryPlayer.h`, `ItemStack.h`, `World.h`, `CraftingManager.h`,
`RenderLiving.h`, `SoundManager.h`, `Minecraft.h`). A comparação abaixo é
portanto assimétrica por construção: o lado MineNano é auditado linha a
linha no código real; o lado SwedenMC é auditado em estrutura e contratos
(o que cada módulo representa, que estado guarda, como atualiza), nunca em
implementação copiada.

## 1. Entidades

**SwedenMC** — `src/Entity.h`: `struct EntityVtable` com ~45 ponteiros
(`entityInit`, `onUpdate`, `onEntityUpdate`, `moveEntity`, `getBoundingBox`,
`attackEntityFrom`, `writeEntityToNBT`/`readEntityFromNBT`, ...);
`struct Entity` com ~90 campos (`pos/motion`, `boundingBox`, `width/height`,
`onGround/isCollided*`, `isDead`, `ticksExisted`, `rand`, `dataWatcher`,
e flags de tipo planas `isPig/isCow/isZombie/...` em vez de enum).
Hierarquia por extensão de struct + vtable: `EntityLiving.h` (soma
`health`, `hurtTime/maxHurtTime`, `deathTime`, `attackTime`,
`equipment[5]`, `currentTarget`, `numTicksToChaseTarget`, mais
`knockBack`/`damageEntity`/`onDeath`/`onLivingUpdate`/`dropFewItems`/
`canDespawn`/`canEntityBeSeen`/`faceEntity` no vtable),
`EntityMob.h` (estende `EntityCreature`, soma `attackStrength` +
`attackEntity`), `EntityItem.h` (`Entity base` + `ItemStack item` por valor
+ `age` + `delayBeforeCanPickup` + `health`).

**MineNano** — `src/game/mobs.h`: `struct Mob` com 13 campos
(`x/y/z` pés, `vy`, `yaw`, `health`, `width/height`, `state_timer`,
`attack_cooldown`, `kind/alive/on_ground/ai_state/target_visible`);
`MobPool` (`mobs[24]` + `MobSpawner` + `rng`); sem herança, sem vtable, sem
heap. Comportamento em `mobs_update`/`mob_update_one`/`mobs_player_attack`
(`src/game/mobs.c`).

**Veredito: deliberadamente diferente, equivalente no escopo.**
O SwedenMC é superior em completude (NBT, DataWatcher, 4 níveis de
herança, knockback, timers de hurt/death). Nada disso cabe num handheld
sem heap por evento; o que o escopo exige — estado + volume + IA + morte +
loot — existe e é testado (`tests/test_mobs.c`).
**Débitos conscientes:** sem FLEE, sem knockback, sem `hurtTime/deathTime`
visuais, sem pathfinding (`World_getPathToEntity` não tem equivalente;
o chase é steering + LOS).

## 2. Física

**SwedenMC** — `Entity.moveEntity` (vtable, `Entity.c`): gravidade,
atrito, `moveFlying`, `fall(distance)` + `updateFallState`, `stepHeight`,
água/lava/teias via `handleWaterMovement`/`handleMaterialAcceleration`.

**MineNano** — `mob_apply_gravity` + `mob_try_step` (`mobs.c:150-230`):
gravidade 20, terminal 40, snap no topo da célula, step-up 1.0, `on_ground`
por suporte (não por "encostou caindo"). Jogador usa o mesmo idioma em
`clear_player_at` (`game.c:1504`).

**Veredito: equivalente para o alvo.** Números e disciplina (dt limitado,
sem tunelamento) correspondem.
**Débito:** sem fluidos/teias/ladder no mob; sem `stepHeight` parcial.

## 3. Colisão

**SwedenMC** — `src/AxisAlignedBB.h` (`calculateX/Y/ZOffset`: varredura por
eixo contra a lista de `World_getCollidingBoundingBoxes`), mais
`World_checkIfAABBIsClear`, `Entity_pushOutOfBlocks`,
`Entity_isEntityInsideOpaqueBlock`.

**MineNano** — jogador: `clear_player_at` varre cantos + altura contra
`shape_boxes` por forma parcial: **equivalente**. Mob: `mob_box_free`
testa a caixa destino inteira (1 teste/frame; passo ≤0.22 < meia-largura
mínima 0.3, logo sem tunelamento por construção).

**Veredito: jogador equivalente; mob equivalente-com-ressalva.**
A ressalva era real: o SwedenMC desliza ao longo da parede (resolve por
eixo); o MineNano parava o mob inteiro no frame do impacto.
**Débitos (pequenos, conscientes):** slide por eixo no mob; formas parciais
lidas como cubo cheio no teste do mob (o jogador já é exato).
**Os dois foram fechados no hardening pós-auditoria** — a resolução por eixo
está em `mob_move_horizontal` (`src/game/mobs.c:266`) e a clearance exata em
`game_mob_box_free` (`src/game/game.c:1328`), com os casos de degrau, laje,
escada, cerca, canto, corredor e teto baixo em `tests/test_mob_shapes.c` e a
prova ponta-a-ponta em `tests/test_game.c`. O registro completo é
[POST_AUDIT_HARDENING.md](POST_AUDIT_HARDENING.md).

## 4. Itens e drops

**SwedenMC** — `src/ItemStack.h`: valor `{stackSize, animationsToGo,
itemID, itemDamage}` + `splitStack`/`isStackable`/`getMaxStackSize` +
construtores heap (`ItemStack_new/free`); `Entity_dropItem`/
`dropItemWithOffset`/`entityDropItem`; `EntityPlayer_dropPlayerItem`/
`dropCurrentItem`.

**MineNano** — `ItemEntity` (`game.h`: pos/vel/idade/delay/kind/id/count)
em pool fixo de 64; física com pop determinístico, gravidade, atrito,
magnet (atraente, pós-correção), delay, blink, expiração; pickup via
`item_try_store` → pool de slots.

**Veredito: estrutura equivalente, disciplina superior.**
O ciclo mundo→drop→pickup→inventário existe e é testado; pool fixo elimina
o malloc-por-drop da referência.
**Débitos:** sem `itemDamage`/durabilidade em drops, sem subtipos; zumbi
sem drop (sem pena no catálogo — lacuna de vocabulário, não de estrutura).

## 5. Inventário

**SwedenMC** — `src/InventoryPlayer.h`: `ItemStack *mainInventory[36]`
(heap por stack, NULL = vazio) + `armorInventory[4]` + `currentItem` +
`itemStack` (cursor) + `addItemStackToInventory`/`decrStackSize`/
`getFirstEmptyStack` + NBT por slot; `EntityPlayer.inventory` embutido +
`Container inventorySlots/craftingInventory`.

**MineNano** — `InvSlot{kind,id,count}[36]` por valor (sem heap, sem NULL
pendurado) + `game_inv_*` (merge-first, split automático, overflow com
leftover, `inv_room` read-only) + hotbar por índice + catálogo separado
(`MINENANO_BLOCK_LIST`, `MINENANO_CRAFT_RECIPES`, somente leitura).

**Veredito: equivalente no núcleo auditado, deliberadamente menor no resto.**
Merge/split/overflow/pickup/drop/consume/hotbar/save/load existem e têm
teste (`test_inventory_slots.c`, `test_craft_recipe.c` conservação nas 54
receitas). CATALOG != INVENTORY é garantido por construção (catálogo é
`tabela const`, inventário é `slots` mutável).
**Débitos conscientes:** sem cursor/arrastar (sem mouse no aparelho), sem
armor, sem gesto de split na UI (split acontece no merge-first; documentado
em `INVENTORY_CRAFT_UI.md`).

## 6. Crafting

**SwedenMC** — `src/CraftingManager.h`: singleton, `addRecipe`/
`addShapelessRecipe`/`findMatchingRecipe` sobre a grade `InventoryCrafting`
(3x3 preenchida pelo jogador).

**MineNano** — tabela `MINENANO_CRAFT_RECIPES` + derivação
categoria/grupo/variante; grade é figura (`pattern` só desenha);
`game_can_craft_recipe`/`game_craft_recipe` leem `ingredients[]`;
resultado-ícone-nome-quantidade-custo-disponibilidade em todo output
(sprites + glyphs provisionais data-driven, sem exceção).

**Veredito: superior para o alvo, deliberadamente diferente por diretriz.**
Sem descoberta, sem tutorial, tudo consultável — exigência mantida e
testada (conservação exata, browser por categoria).

## 7. Tick/atualização

**SwedenMC** — `World_tick` → `World_updateEntityList` →
`World_updateEntity` → `onUpdate/onEntityUpdate/onLivingUpdate` por
entidade, mais `World_TickUpdates` (blocos agendados) e TileEntities;
`Minecraft_runTick/runGameLoop` + `Timer` separam tick de frame.

**MineNano** — `game_update` em substeps fixos (`main.c`: perde frames,
nunca física); mobs/fornalha/farming tickam dentro do update; dirty
tracking (`mark_persistent_change`) no lugar de fila genérica.

**Veredito: estrutura equivalente, cobertura parcial.**
**Débito:** sem fila genérica de updates agendados por bloco (fornalha e
farming têm ticks próprios; redstone-like exigiria a fila — fora do
escopo atual).

## 8. Render de entidades

**SwedenMC** — `src/RenderLiving.h`: vtable por tipo sobre `ModelBase`
(esquelético/caixas), `doRenderLiving`, `rotateCorpse`,
`renderEquippedItems`, passes (`shouldRenderPass`, hurt/death tint),
labels; GPU (bgfx/GLFW).

**MineNano** — `draw_mobs` (`voxel_renderer.c:6091`): billboard
corpo+cabeça em cores chapadas, tamanhos do volume da entidade, 2 raios
de oclusão (pés + cabeça), só dentro do fog.

**Veredito: deliberadamente diferente por hardware (inaplicável copiar).**
A regra dos 5 casos está no código e será coberta por teste nesta fase
(§6 da diretriz: atrás da parede, parcial, caverna, abaixo/acima do
terreno, sobreposição).
**Débitos conscientes:** sem flash de hurt, sem rotação de morte, sem
ordenação anterior→posterior entre mobs sobrepostos (pintor por índice;
avaliar nesta fase).

## 9. Áudio

**SwedenMC** — `src/SoundManager.h`: OpenAL (device/context), 256
sources, 3 pools (sons/streaming/música), `playSound(name,x,y,z,vol,pitch)`
posicional, `setListener`, cache de buffers, música.

**MineNano** — `audio.c`: mono 8-bit 8 kHz, 6 buffers estáticos (~4 KiB
.bss), `/dev/dsp` best-effort, **SOUND OFF por padrão** (toggle nos menus,
settings v6), eventos centralizados e NULL-safe.

**Veredito: capacidade inferior por restrição de plataforma; decisão
correta.** OpenAL/música/streaming não existem no Nano; beeper
procedural como solução final foi explicitamente recusado.
**Débito declarado:** sem samples reais — SEM SOM até prova de qualidade
(CC0/auto-geradas, medida de custo antes).

## 10. Memória e pools

**SwedenMC** — heap por construção: `ItemStack_new/free`, listas
`Entity**`/`TileEntity**` dinâmicas com cap (`World.h`:
`loadedEntityList/numEntities/entityCap`, ...), NBT em heap, tabela de
chunks 1024.

**MineNano** — pools fixos em todo o caminho quente (`MobPool[24]`,
`ItemEntity[64]`, `FurnaceEntity[16]`, `InvSlot[36]`, partículas);
janela de mundo 5x5 limitada; zero malloc por evento de gameplay.

**Veredito: superior para o alvo.** Manter; qualquer estrutura nova
nesta fase deve nascer em pool fixo.

## 11. Input

**SwedenMC** — `src/EntityPlayerSP.h`: back-pointer `mc`, `MovementInput`,
`PlayerController`, `handleKeyPress`/`updatePlayerMoveState`,
`MouseFilter`; fila de eventos de mouse/teclado em `Minecraft.h`.

**MineNano** — bits `INPUT_*` + `input_map`/`input_events` (evdev),
`navigation_repeat`, chords com modificador (`L+A` drop, `L+setas`
hotbar), sem mouse por não existir no aparelho; suíte de cenários de
input (`test_input_*`, `test_controls_integration`).

**Veredito: equivalente em estrutura, superior em teste para o aparelho.**

## 12. Separação lógica/apresentação

**SwedenMC** — `Minecraft.h` separa (`theWorld`/`renderGlobal`/
`entityRenderer`/`ingameGUI`/`currentScreen`/`sndManager`), **mas**
`EntityPlayer` tem `displayGUIChest/Furnace/Dispenser/Workbench` (a
entidade conhece a UI) e `EntityPlayerSP` guarda `mc` (back-pointer para
o programa).

**MineNano** — `game.c` simula, `voxel_renderer.c` só lê `const Game*`,
input e áudio em módulos próprios, sem back-pointers.
**Veredito: superior neste ponto específico.**
**Débito:** `game.c` concentra demais (~4500 linhas); o precedente
mobs/farming/audio mostra o caminho — continuar extraindo, sem pressa.

## 13. Simplificações auditadas (mascaram arquitetura incorreta?)

| Simplificação | Veredito |
|---|---|
| Mob lê forma parcial como cubo cheio | OK documentado (comportamento correto: sobe na laje); jogador é exato |
| Sem slide por eixo no mob | Ressalva real, pequena; follow-up |
| Sem mob-vs-mob | Follow-up (push/aplicar dano em área só jogador↔mob) |
| Sem FLEE/knockback/pathfinding | Consciente, fora do escopo desta fase |
| Zumbi sem drop | Lacuna de vocabulário (sem pena), não de estrutura |
| Sem split gestual na UI | Deliberado (sem cursor); split pool-level testado |
| Pickup total-ou-nada | **Fechado**: parcial com shrink, conservação conferida (`tests/test_game.c:1512`) |
| Hotbar criativa cunha 1 unidade no pool | Edge aceitável; pool cheio recusa em vez de expulsar |
| `game.c` com 4500 linhas | Dívida de extração, não de arquitetura |
| Billboards sem sort entre mobs | **Fechado**: painter por profundidade, por índice invertido e pixel de sobreposição (`tests/test_mob_render.c`) |

## 14. Conclusão da auditoria

A base está estruturalmente adequada para as próximas fases. Os itens que
faltavam quando esta seção foi escrita (ícones canônicos; pickup parcial +
testes §9; testes de render §6; medição §10; regressão §11) foram todos
fechados — o registro de cada um, com o teste e o número que o sustenta,
está no §15 abaixo. Nenhum sistema precisa ser reescrito; os débitos
restantes são follow-ups pequenos e nomeados, não bombas arquiteturais.

A comparação que faltava está feita acima, arquivo por arquivo e função por
função.

## 15. Fechamento da fase (§11): evidência, medição e veredito

O §11 lista oito artefatos de conclusão. Onde cada um está, e o que o
sustenta:

| # | Critério (§11) | Evidência |
|---|---|---|
| 1 | relatório SwedenMC vs MineNano | §§1–12 deste documento, sistema a sistema, arquivo/função |
| 2 | diferenças justificadas | §13 (tabela de simplificações) + o "Veredito" de cada § |
| 3 | problemas encontrados | §3 de [IMPLEMENTATION_AUDIT.md](IMPLEMENTATION_AUDIT.md) + §13 daqui |
| 4 | correções necessárias | §4 de [IMPLEMENTATION_AUDIT.md](IMPLEMENTATION_AUDIT.md) (P0/P1) + §5 (andamento) |
| 5 | testes cobrindo os novos sistemas | §15.1 e §15.2 abaixo (caso → arquivo:linha) |
| 6 | playtest visual | `tests/playtest_session.c` (5 cenários, capturas PPM) + `tests/test_mob_render.c` (julgamento por pixel); **sem playtest humano no aparelho nesta máquina** |
| 7 | medição de performance | [SYSTEM_COST_REPORT.md](SYSTEM_COST_REPORT.md) (`tests/mob_cost.c`, tier `-Audit`) |
| 8 | sem regressão em renderer/LOD | `run.ps1` **189,8 s** e `run.ps1 -Deep` **465,4 s**, ambos exit 0 |

### 15.1 Casos de regressão pedidos no §9 → onde cada um mora

| Caso (§9) | Teste |
|---|---|
| overflow do inventário | `tests/test_inventory_slots.c:136` (pool cheio recusa e não toca nada) e `:154` (cheio de stacks 64) |
| split de stack | `tests/test_inventory_slots.c:54` e `:70` (MAX preenche, MAX+1 divide; 300 = 99+99+99+3) |
| drop parcial | `tests/test_game.c:1562` (L+A solta 1 de um stack, pane continua aberta) e o caminho de excedente da fornalha |
| pickup parcial | `tests/test_game.c:1512` (3 de 10 entram, entidade encolhe para 7, total conservado; completa quando abre espaço) |
| mob bloqueado por parede | `tests/test_mobs.c:179` (a caixa nunca encosta em x==5; sem aquisição, sem dano) |
| mob no chão | `tests/test_mobs.c:253` (pousa em y==1, vy==0, on_ground) |
| mob em queda | mesmo caso (começa em y=6 com on_ground=0 e assenta) |
| LOS bloqueada | `tests/test_mobs.c:179` (observador com parede: WANDER/IDLE, nunca CHASE/ATTACK) |
| mob atrás de bloco | `tests/test_mobs.c:179` (parede) + `tests/test_game.c` (golpe atrás de 1 bloco de terra não atinge) |
| morte e remoção | `tests/test_mobs.c:205` (hit tira vida, HURT; kill remove do pool e reporta loot) |
| save/load com inventário cheio | `tests/test_persistence.c:356` + `:423` (36/36 ocupados, `memcmp` dos 36 slots e da hotbar) |
| save/load com stacks parciais | mesmo caso (dirt 99+1, sticks 64+6, singles parciais) |

### 15.2 Render de mob (§6) — `tests/test_mob_render.c`

Cinco casos e a sobreposição, julgados por pixel no frame real, não por
inspeção: cada caso desenha a mesma cena com e sem o mob e conta as cores
chapadas do billboard, de modo que o que o mundo/HUD pintou naquelas cores
se subtrai sozinho. Os casos escondidos ainda afirmam os dois raios que o
renderer usa (pés e cabeça, com a tolerância de 0,3 bloco dele):

* **acima do terreno, céu aberto** — dois raios livres, corpo e cabeça visíveis;
* **em caverna (bolsão com teto)** — ar entre a câmera e o corpo, visível;
* **parcialmente oculto** — o raio dos pés termina no degrau, o da cabeça passa
  por cima: a premissa é afirmada e o corpo aparece (um renderer de um raio só
  esconderia aqui — o falso-negativo que a regra de dois raios corrige);
* **atrás de parede cheia** — os dois raios bloqueados, zero pixels do mob;
* **abaixo do terreno (sepultado)** — idem, zero pixels;
* **dois mobs sobrepostos** — o mais perto ganha o pixel compartilhado, o de
  trás continua visível onde o da frente não cobre, e o frame inteiro é
  idêntico com os mobs em índices invertidos no pool (ordem é profundidade,
  nunca ordem do pool).

### 15.3 Ícone canônico de craft (§4)

`voxel_renderer_tool_icon_has_ink` (hook de build de teste) expõe a regra que
já existia no desenho: sprite do atlas onde há um, glyph provisório
data-driven caso contrário (shears, enxada). `tests/test_renderer.c` varre o
vocabulário inteiro e todas as receitas de ferramenta contra ele — **6 kinds,
21 receitas**, todas com tinta. Não existe caminho "só texto" para nenhum
craftável, e um kind futuro sem ícone falha o gate.

### 15.4 Medição (§10)

[SYSTEM_COST_REPORT.md](SYSTEM_COST_REPORT.md) registra a tabela completa e o
método. Cabeçalhos, no host de trabalho (não é o Nano):

* 24 mobs (teto do pool) em `game_update` com LOS real: **+3 µs/call**
  (~0,14 µs/mob), 0,03 % de um frame de ~14 ms;
* 64 drops vivos: **+1 µs/call** na simulação, **+0,11–0,17 ms** de frame
  (0,5–1,2 %) pelos billboards;
* 24 mobs no frame: **+0,03–0,13 ms** (ao menos 48 raios contra 57 600);
* painel de inventário aberto: **+0,05–0,14 ms** (≈1 %);
* `inv_add` com o pool cheio (varredura dos 36 slots): **~49 ns**;
* evento de áudio com SOUND OFF (o padrão de envio): **~1 ns**.

Nenhum cap de mob/drop deve ser inventado a partir desta tabela: o retrato no
aparelho pode mudar tudo; o que a medição sustenta é que nenhum dos novos
sistemas está numa ordem de grandeza que obrigue reescrita.

### 15.5 Regressão (§11)

Os dois tiers fecharam verdes na mesma árvore: o gate rápido (`run.ps1`,
189,8 s) com renderer smoke, prune gate, post-fog cap, inventário, hotbar,
receitas, mobs, áudio, craft browser, persistência e o novo teste de render de
mob; e o `-Deep` (465,4 s, 17 gates paralelos) com `test_lod2`
(226,3 s), `test_worldgen_integrity` (114,3 s), `lod1_reach_census` (143,7 s),
`test_lod2_save`, `test_streaming_order`, o A/B de preto transiente,
`test_lod_complete`/`test_lod_transition`/`test_lod_temporal`, `sky_probe` e
o playtest roteirizado (19,2 s). Nenhum gate de renderer/LOD regrediu.

### 15.6 Débitos que continuam abertos (nomeados, sem bomba escondida)

Sem FLEE, sem knockback e sem pathfinding no mob; **o slide por eixo e a
leitura de formas parciais pelo mob foram fechados** (ver a correção do §3 e
[POST_AUDIT_HARDENING.md](POST_AUDIT_HARDENING.md)); sem mob-vs-mob; zumbi sem
drop (pena não existe no catálogo); sem split gestual na UI (sem cursor no
aparelho); `game.c` ainda concentra a lógica; áudio segue **SEM SOM** até
existir amostra de qualidade comprovada; e estas duas lacunas de medição ficam
registradas: não houve medição no aparelho nem playtest humano no Nano durante
esta fase (host e harness apenas). A medição no aparelho continua **pendente**
após o hardening: o harness existe (`tests/device_hardening.c` +
`scripts/build-device-hardening.sh`), mas o aparelho não esteve disponível, e
o gate só fecha com a folha de registro preenchida em hardware.

### 15.7 Veredito (§12)

A pergunta da fase era se a implementação está *estruturalmente adequada para
servir de base às próximas fases*, não se "funciona". A resposta, com a
evidência acima: **sim**. Os quatro pontos críticos estão corrigidos na
estrutura e não na aparência — inventário é pool de slots (catálogo separado,
por construção), mob é entidade (volume + estado + colisão + gravidade + LOS +
ataque + morte + loot + render, com o renderer lendo o mesmo volume que
colide), persistência valida o que carrega, e a cadeia mundo→drop→pickup→
inventário é parcial e conservativa. Os custos novos são de microssegundos ou
de ~1 % de frame. Nenhum sistema precisa ser reescrito; o que resta é a lista
nomeada do §15.6, que cabe nas fases seguintes sem bloquear feature nova.

## 16. Re-audit pós-fases (2026-10-08): ferramentas nos slots + mobs 3D

> Mesma regra da fase original: referência remota somente-leitura
> (`KazuOfficial/swedenmc`, headers `InventoryPlayer.h`/`ItemStack.h`
> reconferidos nesta data — `mainInventory[36]` + `armorInventory[4]` +
> `currentItem` + cursor; `ItemStack{stackSize, animationsToGo, itemID,
> itemDamage}` + `damageItem`/`canHarvestBlock`/`getStrVsBlock`), estrutura
> e contratos apenas. Nenhum código, asset, som ou nome copiado para o jogo
> ou para este relatório.

Três vereditos das §§4, 5 e 8 mudaram de figura desde a auditoria. O que
mudou no nosso código (`src/game/game.h`, `src/game/game.c`,
`src/game/save.c`, `src/renderer/mob_model.c`,
`src/renderer/voxel_renderer.c`):

- `InvSlot{kind, id, count, durability}`: ferramenta é stack comum
  (`RECIPE_TOOL`, limite 1, desgaste por slot), sem inventário paralelo.
- `game_sync_hand()`: a mão (`tool_kind` + `selected_block`) é **derivada**
  do atalho focado — o equivalente estrutural do `currentItem` da
  referência, sem campo "equipado" armazenado.
- `ItemEntity.durability`: drop de gasta sai gasto, pickup não conserta.
- Craft de ferramenta estoca no pool (cópias coexistem, sem recusa por
  downgrade); o `READY`/`MISSING` continua por receita.
- Mobs: cuboides articulados (porco 11, ovelha 9, zumbi 8 caixas) com
  backface culling, painter local e sombreado por face; oclusão mundo↔mob
  inalterada (2 raios); teste de oclusão reescrito agnóstico a cor.
- Save MNR2 v5→v6 (durabilidade por slot; v5 recusa como toda mudança de
  layout anterior).

| # | Sistema | Veredito antigo | Agora | Veredito |
|---|---|---|---|---|
| 1 | Mão/held item | N/A (ferramenta em slot mágico) | `game_sync_hand()` deriva a mão do atalho focado, como `currentItem` deriva da hotbar | **DE ACORDO no núcleo** |
| 2 | Desgaste por item | "sem `itemDamage`" (§4) | `durability` por slot + por entidade, `TOOL BROKE` com toast | **DE ACORDO** (números Beta já eram os nossos: 60/132/251/1562/238) |
| 3 | Coexistência de ferramentas | recusa por downgrade (1 slot) | N cópias no pool, cada uma com seu desgaste | **DE ACORDO** |
| 4 | Drops gastos | não existiam | entidade carrega `durability`, pickup restaura exato | **DE ACORDO** |
| 5 | Render de mob | billboard 2 retângulos (§8, §15.2) | cubos articulados + walk LUT + flash HURT + painter por profundidade | **DE ACORDO em espírito** (caixas+limbos como `ModelBiped`/`ModelQuadruped`; sem texturas, sem labels) |
| 6 | Oclusão mob↔mundo | 2 raios, cores chapadas | 2 raios + deltas agnósticos a cor | **DE ACORDO, inalterado** |
| 7 | Colisão mob | ressalva fechada no hardening | inalterada | **DE ACORDO** |
| 8 | Crafting | browser vs grade (§6) | inalterado | **Deliberadamente diferente por diretriz** (não é simplificação, é divergência registrada) |
| 9 | Armadura | sem armor | sem armor | **Mais simples, deliberado** (`armorInventory[4]` fora do escopo Nano) |
| 10 | Cursor/arrastar | sem cursor | sem cursor (verbo R planta bind, inclusive em well vazio) | **Mais simples, deliberado** (sem mouse no aparelho) |
| 11 | NBT/save | formato próprio | MNR2 v6, valida e recusa | **Deliberadamente diferente** (sem heap, sem NBT) |
| 12 | Knockback/hurtTime/FLEE/pathfinding | débitos §15.6 | inalterados | **Mais simples, deliberado** (fora do escopo) |
| 13 | Texturas em mobs | N/A | faces chapadas com shade | **Mais simples, deliberado e medido** (~21 µs/mob no host; atlas minúsculo só se o aparelho pedir) |
| 14 | Comportamento de bloco |.Shape/física equivalentes | inalterados | **DE ACORDO** |

**Resposta direta à pergunta "está de acordo ou mais simples":** no núcleo
auditável (mão, desgaste, drops, coexistência, oclusão, colisão, conservação)
o código está **de acordo** com a referência — as três lacunas reais que a
auditoria original nomeou foram fechadas sem copiar nada. O que continua
"mais simples" é quase tudo **deliberado e nomeado**: sem armadura, sem
cursor/arrastar, sem NBT, sem knockback/pathfinding/FLEE, sem texturas nos
mobs, crafting em browser em vez de grade. Nenhum desses é atalho
acidental; cada um tem motivo de plataforma (sem heap, sem mouse, sem GPU)
ou de diretriz (browser result-oriented). A lista de simplificações do §13
continua válida, menos os itens 4 (drops com dano: **fechado**) e 10
(sort entre mobs: **superado por painter + cubos**).

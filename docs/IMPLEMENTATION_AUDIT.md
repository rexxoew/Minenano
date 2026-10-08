# Auditoria de implementação — MineNano atual vs SwedenMC vs Beta 1.7.3

> AUDITORIA, não implementação. Nenhum arquivo de código foi modificado para
> produzir este documento. Onde o relatório manda "reconstruir", isso é uma
> ação priorizada para depois da auditoria, não uma mudança aplicada.

## 0. Premissa corrigida: SwedenMC não está em `build/`

O diretório `build/` contém apenas `armv7/`, `opk/`, `tests/` e `verify-opk/`
(verificado por listagem e busca recursiva por `*sweden*`: zero ocorrências).
A comparação com o SwedenMC foi feita, portanto, contra o repositório público
(`KazuOfficial/swedenmc`, cliente C do Beta 1.7.3) lido remotamente **somente
para estudo de arquitetura** — árvore de arquivos via API do GitHub e os
headers `Entity.h`, `AxisAlignedBB.h`, `InventoryPlayer.h`, `ItemStack.h` e
`SoundManager.h`. Nada foi copiado: nenhum código, asset, som, nome ou arte
do SwedenMC entra no MineNano. As citações abaixo referem-se a esses headers.

Consequência direta: a comparação é assimétrica por construção. O lado
MineNano é auditado linha a linha contra o código real do repo; o lado
SwedenMC é auditado no nível de **estrutura e contratos** (o que cada módulo
representa e como se conectam), nunca no nível de implementação copiada.

## 1. Tabela principal

| Sistema | MineNano (arquivo:função) | SwedenMC (estrutura) | Qualidade MineNano | Problema | Ação |
|---|---|---|---|---|---|
| Entidade/mob | `src/game/mobs.{h,c}`: `Mob{x,y,z,vy,yaw,health,wander_timer,attack_cooldown,kind,alive,on_ground}`, pool fixo `MobPool[24]` | `src/Entity.h`: `Entity` com vtable (~40 métodos), pos/vel/rot, `boundingBox`, estados (onGround, isCollided*, isDead...), `EntityMob/Animal/Player` por herança de vtable | **baixa** | Sem `width/height`, sem enum de estado de IA, sem alvo, sem loot hook; `despawn` é `alive=0` imediato; spawner (`mob_spawn_attempt`, `mobs.c:73`) mora no mesmo módulo/caminho do update, não separado | reconstruir |
| Física/colisão de mob | `mob_try_step` (`mobs.c:127`, testa 1 coluna), `mob_apply_gravity` (`mobs.c:150`, snap vertical) | `AxisAlignedBB.h`: AABB + `calculateX/Y/ZOffset` (colisão varrida por eixo); `Entity.moveEntity` | **baixa** | Corpo é um ponto: checa só a coluna de destino (`feet`, `feet+1`), sem largura/altura; atravessa visualmente até ~1 bloco para dentro da parede antes da célula central virar sólida | reconstruir sobre o colisor do jogador |
| Colisão do jogador | `clear_player_at` (`game.c:1504`, varredura de cantos + altura + caixas por forma) | Mesmo padrão AABB do `Entity.moveEntity` | **boa** | Nada estrutural; é a referência a reutilizar | preservar |
| Render de mob | `draw_mobs` (`voxel_renderer.c:6073`): billboard corpo+cabeça em cores chapadas, 1 raio de oclusão até os pés (`:6123-6136`, tolerância 0.3) | Malha por entidade via bgfx/GL (inaplicável ao Nano) | **média-baixa** | O raio mira os **pés**: corpo para fora acima de muro baixo some inteiro (falso-negativo); meio-corpo dentro da parede ainda desenha (o centro passou); sem volume desenhado | reconstruir corpo+oclusão |
| IA de mob | `mob_update_one` (`mobs.c:174`): wander por timer, chase = distância ≤16 sem LOS, ataque = faixa horizontal + banda vertical + cooldown | `EntityMob`/`EntityLiving`: máquinas de estado (idle/wander/target/chase/attack/hurt/dead), pathfinding local | **baixa** | Sem estados, sem LOS (persegue através de parede), sem flee, sem hurt/death states | reconstruir |
| Drops no chão | `ItemEntity` + `item_entities_update` (`game.c:1020`), `draw_item_entities` (`voxel_renderer.c:6162`, mesmo padrão de oclusão) | `EntityItem` + pickup por colisão com jogador | **boa** | Nada estrutural; física (pop, gravidade, atrito, magnet, delay, blink) e desenho com oclusão existem | preservar |
| Inventário (modelo) | `inventory[BLOCK_COUNT]` + `material_inventory[ITEM_COUNT]` (`game.h:629-630`), `hotbar[9]`, `selected_block` — contadores por id, sem slots | `InventoryPlayer.h`: 36 slots + 4 armor + cursor, `ItemStack*` anuláveis (slot vazio existe) | **baixa** como inventário real | Sem struct de slot/stack: sem vazio/ocupado, split, merge, overflow por slot, throw-away; `hotbar` guarda ids, não referências | reconstruir |
| Inventário (integração) | pickup soma (`game.c:964`), craft subtrai (`:4049+`), comer consome (`:3687`), plantar consome (`:2851`) | mesma disciplina via `decrStackSize`/`addItemStackToInventory` | **boa** | Os contadores são autoritativos e consistentes entre os caminhos | preservar |
| Crafting (modelo) | Tabela `MINENANO_CRAFT_RECIPES` + derivação categoria/grupo (`game.c:3839+`), tudo visível desde o início | Comportamento Beta via classes por bloco (inaplicável 1:1) | **boa** | Data-driven, resultado-primeiro, sem descoberta — exatamente o alvo | preservar |
| Crafting (resultado) | Blocos/materiais: ícone+contagem (`voxel_renderer.c:2528-2535`); ferramentas: **só nome** (`:2536-2542`) | N/A (UI de referência: Xbox mostra ícone+nome+quantidade) | **parcial** | Tiles de ferramenta existem no atlas (pins 58/61/62/86/91) mas o resultado não os usa | melhorar (P1) |
| Áudio | `audio.c`: 5 buffers square-wave estáticos, `/dev/dsp` best-effort; `game_audio` centralizado (`game.c:1137`, NULL-safe p/ testes), `game_set_audio` em `main.c:323` | `SoundManager.h`: OpenAL, 256 sources, samples por arquivo + streaming/música (stack desktop, inaplicável) | **placeholder** | Síntese procedural desagradável; sem mixagem, volume, pitch, posicional | rebaixar p/ silent + preparar samples (P1) |
| Chunk/mundo/save | Janela 5×5, streaming incremental, `MNR2` com CRC, determinístico por seed | `Chunk/ChunkCache`, NBT, cliente de rede (inaplicável) | **boa/superior p/ o alvo** | Nada estrutural | preservar |

## 2. Onde cada lado é melhor (com citação)

**SwedenMC faz melhor:**
1. **Entidade completa** — `Entity.h`: `boundingBox` + `width/height` + `onGround/isCollided*/isDead` + vtable por tipo. MineNano tem 11 campos escalares sem volume (`mobs.h`).
2. **Colisão varrida** — `AxisAlignedBB_calculateX/Y/ZOffset`: o movimento resolve por eixo contra caixas, em vez de testar uma célula de destino. MineNano-jogador já faz o equivalente (`clear_player_at`); MineNano-mob não.
3. **Slots reais** — `InventoryPlayer.h`: `ItemStack *mainInventory[36]` (NULL = vazio) + `decrStackSize`/`addItemStackToInventory` com merge/overflow. MineNano tem contadores sem slot.
4. **Mapeamento evento→amostra** — `SoundManager_playSound(name,x,y,z,volume,pitch)`: o *conceito* (não o OpenAL) é o que falta ao MineNano.

**MineNano faz melhor (para o RG Nano):**
1. **Disciplina de memória fixa** — pools (`MobPool[24]`, `ItemEntity`, partículas) sem malloc por evento; SwedenMC usa `ItemStack_new/free` e `stb_ds` dinâmico.
2. **Determinismo + harness** — RNG com seed, `MINENANO_SEED` fixo no playtest, suíte que prova bytes idênticos; SwedenMC não tem esse harness no repo.
3. **Raycaster em software a 240×240** com LOD/distância/névoa calibrados por medição no aparelho; SwedenMC exige GPU (bgfx/GLFW).
4. **Persistência com CRC e two-slot** (`region_store.c`) em vez de NBT verboso.
5. **Higiene de build** — zero warnings com `-Wall -Wextra`, asserts de contrato (`_Static_assert` catálogo/save), testes por invariante.

**Adaptar (princípio, nunca código):**
1. Idioma "varredura por eixo" do `calculate*Offset` → mover o mob com `clear_player_at` por eixo (já existe e é testado).
2. Semântica de valor de `ItemStack` (`{id,count}` + split/merge/decr) sobre pool fixo — sem ponteiros, sem malloc.
3. Separação spawner/entidade: `MobSpawner → MobPool → Mob`, como `SoundManager.playSound` separa evento de mixagem.
4. Mapeamento evento→amostra curta (nome→bytes PCM), com silent default.

**Não copiar:** vtable OOP em C, NBT, stack OpenAL/bgfx/GLFW/stb, classes por bloco, texturas/sons/nomes/arte, thresholds numéricos do Java.

## 3. Achados precisos (o que é aparência vs estrutura)

- **Mob atravessando parede: CONFIRMADO como estrutural.** `mob_try_step` (`mobs.c:133-147`) testa `feet`/`feet+1` de **uma** coluna; um corpo de 0.6 de largura afunda visualmente na parede vizinha. O raio de oclusão (`voxel_renderer.c:6133-6136`) parte dos pés: muro baixo esconde o corpo inteiro que dele sobressai (falso-negativo), e meio-corpo embutido ainda desenha se o centro passou (falso-positivo).
- **Perseguição através da parede: CONFIRMADO.** `chasing` (`mobs.c:182-184`) é só `player_h2 <= 16²`, sem raio de visão.
- **Sem drops de mob: CONFIRMADO.** `mobs_player_attack` zera `alive`; nenhum loot hook. (Documentado como follow-up na integração; continua valendo.)
- **Inventário sem slots: CONFIRMADO.** `game.h:629-630` são contadores; não existe struct de slot/stack, cursor, split, merge ou throw-away.
- **Resultado de craft de ferramenta sem ícone: CONFIRMADO e barato de corrigir.** Tiles 58/61/62/86 já estão no atlas; `draw_inventory_craft` (`voxel_renderer.c:2536-2542`) desenha só o nome.
- **Áudio placeholder: CONFIRMADO.** 5 tons square-wave; integração (callback centralizado, NULL-safe) é boa e deve ser mantida — só o conteúdo sonoro muda.
- **Bons de verdade (não mexer):** física de drops + magnet + pickup, colisor do jogador, streaming/MNR2, browser de craft, determinismo da suíte, `slot_crc_of` pós-correção.

## 4. Ações (P0/P1), sem código neste turno

**P0 — inventário real:** struct `InvSlot{id,kind,count}` sobre pool fixo; hotbar referencia slots; pickup/consume/craft/plant/eat operam o pool; save/load; testes 0/1/MAX-1/MAX/MAX+1, merge/split/overflow, throw-away gerando entidade no mundo; catálogo continua aba separada só-leitura.
**P0 — entidade mob:** `width/height/depth` + `ai_state/target/cooldowns`; movimento varrido por eixo reutilizando `clear_player_at`; LOS por raio antes de `CHASE`; estados IDLE/WANDER(/FLEE)/CHASE/ATTACK/HURT/DEAD; spawner separado do pool; drops hook; testes de spawn/queda/chão/parede/contato/LOS/ataque/morte/despawn + os 5 casos de oclusão da diretriz.
**P1 — ícone do craft:** usar os tiles existentes no resultado de ferramenta (+quantidade), com teste.
**P1 — áudio:** rebaixar o beeper para silent-by-default mantendo `game_audio`/eventos; desenho de amostras PCM curtas (mono 11–22 kHz, poucos KB, licença CC0/auto-geradas) + medição de custo; sem OGG até prova de necessidade.

Critérios de aceite: os das seções 37–40 da diretriz, literalmente (inclusive "mob atrás de 1 bloco/parede/abaixo do terreno/em caverna/parcialmente oculto" com depth correto, e "silencioso é preferível a beep ruim").

## 5. Andamento (pós-auditoria)

- **P0 inventário — feito.** `InvSlot{kind,id,count}[36]` (`game.h`), helpers `inv_*` + `game_inv_*` (`game.c`), hotbar guarda índices (`HOTBAR_EMPTY` = sem vínculo), `selected_block` como cache de id, save MNR2 v5 (v4 recusado; slots validados; fornalha higienizada), throw-away `L+A` nas panes BLOCKS/ITEMS (vira entidade, toast `DROPPED`), excedente da fornalha cai no mundo em vez de sumir. Suítes: `test_inventory_slots` (novo), `test_craft_recipe`/`test_hotbar`/`test_game`/playtest reescritos para o pool, todos verdes.
- **Correção encontrada pela suíte no caminho:** o "magnet" dos drops repelía (`vx += dx*pull`) em vez de atrair; `test_game` (chão/drops) falhava no binário pré-mudança também. Corrigido para `-=` com comentário; verde.
- **P0 entidade mob — feito.** `Mob{width,height,ai_state,state_timer,target_visible}` (`mobs.h`), estados IDLE/WANDER/CHASE/ATTACK/HURT, movimento por caixa varrida (`mob_box_free`, sem tunelamento no `dt` limitado), `on_ground` por suporte, LOS por segmento (`game_mob_los`: só cubo cheio opaco bloqueia), spawner separado (`MobSpawner` + `mob_spawner_update`), loot via `MobDropFn` (porco→pork 1–2, ovelha→wool, zumbi→nada: sem pena no catálogo), oclusão do renderer em dois raios (pés + cabeça) com tamanhos do volume da entidade. `test_mobs` estendido (parede, LOS, drops, HURT, spawner solo); playtest 0 defeitos.
- **P1 ícone do craft — feito.** `draw_tool_icon` + `tool_icon_tile` (fonte única com `draw_held_tool`), resultado de ferramenta mostra sprite + nome com tier. Correção posterior: sem exceções — shears/enxada (atlas cheio, sem célula livre) ganharam glyphs provisionais data-driven (`tool_glyph_pixel`), então todo craftável desenha [ÍCONE] + nome. Verificado headless (pick 16px, shears 16px, hoe 18px de tinta).
- **UX inventário/craft — feito.** As panes deixaram de ser `BLOCKS / ITEMS / CRAFT`: agora são `INVENTORY` (o pool real de 36 slots, com a faixa da hotbar que guarda **índices**), `CATALOG` (só-leitura: todo bloco e material com `HAVE`) e `CRAFT` (result-oriented: `have/need` por ingrediente com ✓/✕ desenhados, `READY`/`MISSING`, botão `[CRAFT]`). Verbos por botão, sem drag: `A` mover/fundir/trocar, `L+A` descartar, `L+X` dividir ao meio, `R` equipar, `Y` usar/comer; o excedente do craft cai no chão em vez de sumir. Capturas 240×240 e a auditoria em [`INVENTORY_CRAFT_UI.md`](INVENTORY_CRAFT_UI.md).
- **P1 áudio — feito.** Driver silencioso por padrão (`init` não abre; `minenano_audio_set_enabled` idempotente), toggle SOUND nos dois menus + `world.dat` de settings v6 (pré-v6 carrega mudo), eventos/`game_audio` intactos, orçamento amostral documentado em `audio.h` (mono 8-bit 8 kHz, ~4 KiB .bss, sem OGG).

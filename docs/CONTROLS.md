# Controles — Minenano (Anbernic RG Nano)

Mapa de controles **rastreado no código-fonte**. Toda linha abaixo é verificável em:

| Fonte | O que define |
|---|---|
| `src/platform/rg_nano/input_map.c` / `.h` | Botão físico → ação do jogo (`INPUT_*`), modificador `L`, acorde Select |
| `src/platform/rg_nano/input_events.c` / `.h` | Agregação multi-dispositivo, edges, reconhecimento do acorde Select+ombro, `SYN_DROPPED` |
| `src/game/game.c` (`game_update`, `menu_update`, `navigation_repeat`) | Efeito de cada ação: pausa, inventário, fornalha, crafting, mineração, hotbar |
| `src/main.c` | Loop de frames, `INPUT_SAVE` / `INPUT_LOAD` / `INPUT_EXIT`, save em `SIGTERM` |
| `src/renderer/voxel_renderer.c` | Textos de HUD/dicas (`[L]`, `R MINE`, `A SELECT  B RESUME  Y INVERT Y`…) |
| `tests/test_input_map.c`, `tests/test_controls_integration.c` | Casos de teste do mapeamento e integração menu/inventário |

---

## 1. Diagrama físico do Anbernic RG Nano

```
                   +------------------------+
                   |  [ L ]          [ R ]  |  <- Gatilhos superiores
                   +------------------------+
                   |     +------------+     |
                   |     |  240 x 240 |     |  <- Tela IPS 1.54"
                   |     |   DISPLAY  |     |
                   |     +------------+     |
                   |                        |
     D-PAD         |          (X)           |  FACE BUTTONS (Nintendo)
      [U]           |      (Y)     (A)       |  X = topo, B = base
   [L]   [R]       |          (B)           |  Y = esquerda, A = direita
      [D]          |                        |
                   |  [SELECT]    [START]   |  <- Botões inferiores
                   +------------------------+
```

---

## 2. Layout Nintendo (confirmado no código — não é Xbox)

`input_map.c` amarra os botões de face por posição, não por letra de padrão Xbox:

| Botão físico | Código evdev | Face no mapeador | Ação normal |
|---|---|---|---|
| **X** (topo) | `RG_BTN_NORTH` / tecla `X` | `face_x` | Olhar para cima |
| **B** (base) | `RG_BTN_SOUTH` / tecla `B` | `face_b` | Olhar para baixo |
| **Y** (esquerda) | `RG_BTN_WEST` / tecla `Y` | `face_y` | Olhar para a esquerda |
| **A** (direita) | `RG_BTN_EAST` / tecla `A` | `face_a` | Olhar para a direita |

`tests/test_input_map.c` fixa isso: `A` sem modificador gera `INPUT_LOOK_RIGHT`
e, com o modificador (`M`/`L`) ativo, `A` gera `INPUT_JUMP`.

---

## 3. Filosofia

- **Polegar esquerdo:** D-pad = locomoção.
- **Polegar direito:** face X/B/Y/A = câmera (twin-stick virtual).
- **Indicador esquerdo:** `L` = **soltar coloca, acorde é modificador**. Soltar
  `L` coloca o bloco selecionado, sem acorde nenhum, **qualquer que seja a
  duração da pressão**; `L` só vira o modificador quando um botão parceiro
  (`A`/`B`/`X`/`Y` ou `←`/`→`) é **pressionado durante** a pressão de `L` — aí a
  face troca para pular/correr/colocar/inventário. O HUD mostra o indicador
  dourado **`[L]`** só enquanto o acorde está ativo.
- **Indicador direito:** `R` = minerar (ação primária, sempre ativa).
- **Select** = usar / interagir / craft contextual.
- **Start** = pausa.

Com o acorde ativo (`L` + parceiro), o strafe do D-pad esquerdo/direito é
**bloqueado** (para o hotbar não deslocar o jogador) e a câmera de face é
suspensa. Enquanto `L` está apenas pressionado, sem parceiro, o D-pad e os
botões de face continuam sendo locomoção/câmera.

### 3.1 Por que `L` deixou de ser só modificador

Com `L` puramente modificador, **toda** ação custava dois botões, e a colocação
— a ação mais frequente depois de minerar — exigia `L + X`. No RG Nano isso é
desconfortável: o polegar esquerdo sai do D-pad para segurar `L` e o direito
precisa acertar `X` ao mesmo tempo.

`L` agora distingue **colocar** de **modificador** pela presença de um
parceiro de acorde, não por tempo. Ver §5.2 e §5.2.1.

---

## 4. Tabela mestre — botão físico → ação

| Botão | Sem `L` (normal) | Com `L` + parceiro (modificador) |
|---|---|---|
| **`L`** (soltar) | **Colocar bloco** (`INPUT_PLACE`) — qualquer duração sem acorde | — |
| **`L` + parceiro** | — | O parceiro pressionado durante o `L` ativa o modificador; `[L]` no HUD |
| **D-pad Cima** | Andar para frente | Idem (frente continua ativo) |
| **D-pad Baixo** | Andar para trás | Idem |
| **D-pad Esquerda** | Strafe esquerda | **Slot anterior da hotbar** (toque; strafe desativado) |
| **D-pad Direita** | Strafe direita | **Próximo slot da hotbar** (toque; strafe desativado) |
| **X** | Olhar para cima (segurar) | **Colocar bloco** (segurar, com auto-repeat) |
| **B** | Olhar para baixo (segurar) | **Correr / sprint** (segurar) |
| **Y** | Olhar para a esquerda (segurar) | **Abrir inventário** (toque) |
| **A** | Olhar para a direita (segurar) | **Pular** (toque) |
| **R** (segurar) | **Minerar** o bloco mirado (progresso por dureza); com um corpo vivo ao alcance **e à vista**, é um **golpe** (§5.1) | Idem — `R` não é afetado por `L` |
| **Select** (toque) | **Usar / interagir / craft** (dispara **ao soltar**, ver §8) | Não utilizável: `Select + L` é acorde de firmware (§8) |
| **Start** | Menu de pausa (alterna; fecha inventário/fornalha/crafting se abertos) | Idem |
| **Select + L/R** | — | Acorde de volume/brilho do firmware — **todo input do jogo é anulado, inclusive a colocação ao soltar o `L`** |

Soltar `L` sem acorde coloca; `L + X` (com `X` pressionado durante o `L`)
também coloca. Cada pressão produz **uma** ação — nunca colocação *e* acorde
na mesma pressão (§5.2.1).

### Ações “desktop-only” no mesmo mapeador (não têm botão físico no console)

| Ação | Alternativa física no RG Nano | Tecla (dev) |
|---|---|---|
| Salvar rápido | **Não há botão físico acessível** — use `SAVE GAME` no menu Start | `F5` ou `BTN_MODE` |
| Carregar rápido | Não há botão físico | `F9` |
| Sair do jogo | Não há botão físico (o menu `QUIT` salva e sai) | `F10` |

> Descoberta rastreável: `RG_BTN_MODE` existe no mapeador
> (`input_map.c` → `INPUT_SAVE`), mas o RG Nano não expõe um botão MODE
> acessível em jogo (ver `docs/IMPROVEMENT_PLAN.md`, IMP-15). Todos os botões
> físicos do console (D-pad, A/B/X/Y, L, R, Select, Start) **têm** binding.

---

## 5. Ações detalhadas (mundo)

### 5.1 Mineração — segurar `R` (`game.c`, bloco “Progressive mining”)

- O raio de mira define o alvo; o retículo fica **dourado** com alvo e
  **branco** sem alvo; as rachaduras (10 estágios) sobrepõem a face alvo.
- Progresso por dureza do bloco: enquanto `INPUT_BREAK` fica ativo,
  `mining_progress` avança até quebrar. **Soltar `R` ou mudar de alvo zera o
  progresso.**
- Blocos instantâneos (dureza 0) usam auto-repeat de **0,18 s**
  (`BREAK_REPEAT`), para plantas não sumirem num toque só.
- Sem alvo, o progresso zera imediatamente.
- **No modo Criativo** qualquer bloco quebrável cai em um único toque,
  independente da ferramenta exigida (o portão de tier é ignorado) e sem
  gerar drops.
### 5.2 Colocação — **soltar `L`** ou `L + X` (`INPUT_PLACE`)

- **Soltar `L`:** solte `L` sem ter usado um parceiro de acorde. A colocação
  dispara **ao soltar**, **independentemente da duração** da pressão, e é uma
  só por mais que `L` seja martelado (ver §5.2.1). Nenhum acorde é necessário.
- **Segurar `L` + `X`:** com `X` pressionado **durante** a pressão de `L`.
  Cooldown de **0,22 s** (`PLACE_REPEAT`) entre colocações → efeito de
  auto-repeat enquanto mantido.
- Só coloca se: o bloco selecionado for colocável, houver estoque > 0, o alvo
  estiver livre/sólido aceitável, dentro dos limites do mundo e **não
  sobrepor o jogador**. Caso contrário, a ação é silenciosamente ignorada.
- **No modo Criativo** não é exigido estoque e nada é consumido: a colocação
  continua respeitando alvo, limites do mundo e sobreposição do jogador.

### 5.2.1 A máquina de estados de `L` (`input_events.c`)

```text
       L_IDLE
         │  L pressionado
         ▼
   L_PENDING_TAP ──── soltou sem parceiro ────► L_IDLE  + PLACE
         │
         │  parceiro PRESSIONADO durante o L ─► L_CHORD (modificador)
         ▼
   L_CHORD ── soltou L ──► L_IDLE
```

- **Parceiros de acorde:** `A`, `B`, `X`, `Y` e `←`/`→` — exatamente os botões
  que têm ação modificada. É a **borda de descida do parceiro durante a
  pressão de `L`** que decide o acorde.
- **Parceiro já segurado não conta.** Se `A`/`Y` (câmera) ou `←`/`→` (strafe)
  já estavam pressionados quando `L` desceu, isso foi uma decisão anterior ao
  `L`; soltar `L` continua **colocando** o bloco. Só um parceiro pressionado
  *depois* de `L` (ou no mesmo frame) vira acorde.
- **Sem limiar de tempo.** A decisão não depende de quanto tempo `L` ficou
  pressionado: um toque de ombro de 250 ms coloca. Um `L` segurado e solto sem
  parceiro também coloca, uma única vez.
- **Uma pressão, uma interpretação.** Ao virar `L_CHORD`, o estado só volta a
  `L_IDLE` quando `L` é solto, e o soltar não adiciona colocação. Nunca há
  colocação *e* acorde na mesma pressão.
- **Toque dentro de um único frame** (pressionar e soltar entre dois passos de
  simulação) é tratado como colocação: um acorde é impossível nessa janela,
  porque exigiria a borda de um parceiro no mesmo frame.
- **Sem polling caro:** a máquina só olha `down`/`pressed` do frame. Nenhum
  `sleep`.
- **Acorde de firmware:** `Select + L` marca `select_chorded` e o mapeador
  zera tudo; a colocação é avaliada contra esse estado **antes** de o mapeador
  limpá-lo, então ela não vaza por um acorde do sistema.
- **Perda de sincronia:** `SYN_DROPPED`, `resync` e desconexão de dispositivo
  reiniciam a máquina, porque as bordas que ela estava observando podem nunca
  ter existido.
- **Teclado (PC):** `M` é o apelido do ombro `L` e aciona a mesma máquina:
  toque-`M` coloca ao soltar, `M` + parceiro vira acorde; `P` coloca
  diretamente.

### 5.3 Pular — toque `L + A` (`INPUT_JUMP`)

- Só com `grounded` ou na água. Ritmo do Beta: impulso 8,6, gravidade 29 e
  arrasto de ar 0,4/s no chão (pico de ~1,26 bloco, 0,6 s no ar, queda de 10
  blocos em 0,9 s — os três números da era); na água 3,0 / 4,5 sem arrasto.
- **Criativo — voo:** dois toques de pulo em até 0,3 s ligam/desligam o voo.
  Voando, segurar `L + A` sobe e `L + cima/baixo` (sneak) desce a 6 blocos/s;
  andar voa a 7,0 (9,0 com `L + B`); descer até o chão pousa e encerra o voo.
  Trocar para SURVIVAL derruba o corpo.
- Como `A` é parceiro de acorde, pressionar `A` **durante** a pressão de `L`
  transforma a pressão em acorde — o pulo vale, e soltar `L` não coloca nada.

### 5.4 Correr — segurar `L + B` (`INPUT_SPRINT`)

- Velocidade 5,2 m/s contra 4,3 m/s andando (era); na água ambos recebem ×0,62.
  O sprint é divergência Nano (a era não tinha); o andar é o número da era.

### 5.4.1 Esgueirar-se — segurar `L + cima/baixo` (`INPUT_SNEAK`)

- Anda a 1,3 m/s e **recusa bordas**: parado no chão, o passo que perderia o
  apoio volta atrás. Pular continua valendo (e o ar desliga o freio).
  No desktop: `M + W/S`.

### 5.5 Câmera (sem `L`)

- Yaw 1,8 rad/s, pitch 1,2 rad/s × escala de sensibilidade
  (LOW 0,6 / NORMAL 1,0 / HIGH 1,55).
- Pitch limitado a ±1,30 rad (~75°). `INVERT X` / `INVERT Y` invertem os
  sinais (§7).

### 5.6 Hotbar — `L + ←/→` (no mundo)

- 9 slots **atribuíveis** que guardam pilhas do inventário — **blocos e
  ferramentas** (lista inicial: grama, terra, pedra, pedregulho, madeira,
  tábuas, folhas, areia, minério de carvão; salva em `world.dat`). Só o que
  tem estoque vincula; comida não tem atalho (usa-se do slot).
- **A mão segue o foco.** Atalho com bloco → segura o bloco (coloca e minera
  à mão); atalho com ferramenta → segura a ferramenta (trabalha, não coloca —
  colocar com picareta responde `NO BLOCK IN HAND`); atalho vazio ou com
  comida → mão vazia. A ferramenta não fica "equipada" em paralelo: ela mora
  no slot, com o desgaste próprio.
- O ciclo **pula slots vazios ou consumidos** (nos dois modos). Se a seleção
  atual vier do inventário e não estiver na hotbar, o último slot exibe
  temporariamente essa seleção.
- Para equipar na hotbar: inventário → pane **INVENTORY** → cursor até o
  slot (bloco **ou ferramenta**) → `R` (quick transfer: o atalho passa a
  **referenciar** aquele slot, então toda coleta, consumo, desgaste ou craft
  seguinte aparece na barra no mesmo frame). `R` sobre um slot vazio limpa o
  atalho focado (`HOTBAR CLEARED`).
- Para jogar um bloco no mundo: pane **INVENTORY** → `L+A` solta **1**
  unidade do slot apontado (se a marca está nesse mesmo slot, solta a pilha
  inteira); vira entidade coletável → `DROPPED`. `A` sozinho nunca joga: ele
  marca/move (§6.2).
- Teclado: `-` / `=`.

### 5.7 Usar / Interagir / Craft — toque `Select` (`INPUT_CRAFT`)

O evento dispara **ao soltar** o Select (sem acorde de firmware). Comportamento
contextual em `game.c`:

| Mirando em | Efeito |
|---|---|
| **Bancada** (`BLOCK_CRAFTING_TABLE`) | Abre o navegador de receitas 3×3 (§6.3) |
| **Fornalha** (apagada ou acesa, com registro no save) | Abre a interface da fornalha (§6.4); sem registro → mensagem `INVENTORY FULL` |
| **Repetidor** (apagado ou aceso) | Gira o atraso 1–4 lotes (era: clique-direito) |
| **Carrinho/barco mirado (até 3,5 blocos, com visão)** | Embarca; `Select` de novo ou pulo desembarca |
| **Nada relevante** | Abre o inventário na pane de receitas (CRAFT) para navegação — **não fabrica nada sozinho** |

Colocar (`L+X` / soltar `L`) com a mão no item também usa: arco dispara,
ovo/bola de neve arremessam, balde enche/derrama, pederneira acende,
carrinho assenta no trilho mirado, barco na água mirada, bolo mirado come
por fatia, tinta na mão tinge a lã mirada e tesoura numa ovelha mirada
tosquia (1-3 lãs; ovelha já tosquiada → `ALREADY SHEARED`).

---

## 6. Telas e menus

Segurar o D-pad em **qualquer** tela repete a navegação após **0,32 s** e
depois a cada **0,12 s** (`navigation_repeat`); toques movem uma posição.

### 6.0 Menu principal — aparece ao iniciar (`main_menu_update`)

O jogo abre nesta tela de título; **nada é gerado nem carregado antes da
escolha**, então abrir o jogo nunca toca um `minenano-save.dat` legado.

| Botão | Ação |
|---|---|
| **D-pad Cima/Baixo** | Move o cursor (com repeat) |
| **A** (ou `L+A` / `L+X`) | Ativa a linha |
| **B** | Dentro de SETTINGS ou SELECT WORLD, volta para a lista principal |

| Linha | O que faz |
|---|---|
| **CONTINUE** | Retoma o mundo jogado por último (mostra `SAVED`; sem mundo mostra `NO SAVE` e uma mensagem) |
| **SELECT WORLD** | Abre a lista de mundos (5 slots) |
| **SETTINGS** | Abre a página de configurações (BACK + os mesmos itens do menu de pausa) |
| **QUIT** | Sai do jogo |

**SELECT WORLD** — cada linha mostra o nome e a seed do mundo (`NEW` = criado
e ainda não salvo, `DAMAGED` = `world.dat` ilegível):

| Botão | Ação |
|---|---|
| **D-pad Cima/Baixo** | Escolhe o slot |
| **A** | Joga o mundo; num slot vazio abre **CREATE WORLD** |
| **Y** | Apaga o mundo (confirmação começa em CANCEL; **A** em DELETE confirma) |
| **B** | Volta para a tela inicial |

**CREATE WORLD** — linhas NAME, SEED, MODE, CREATE, CANCEL (o cursor começa em
CREATE, então **A** cria na hora):

| Linha | Ação |
|---|---|
| **NAME** | Esquerda/Direita trocam o nome sugerido; **A** abre o seletor de letras: Cima/Baixo trocam a letra, Esquerda/Direita movem o cursor, **A** ou **B** terminam |
| **SEED** | Mostra a seed; **A** (ou Esquerda/Direita) sorteia outra |
| **MODE** | **SURVIVAL** / **CREATIVE** para este mundo |
| **CREATE** / **CANCEL** | Cria e entra no mundo / volta para a lista |

### 6.1 Menu de pausa — `Start` (`menu_update`)

| Botão | Ação |
|---|---|
| **D-pad Cima/Baixo** | Move o cursor entre as opções (com repeat) |
| **A** | Ativa a opção / troca o valor / confirma (`PRESS A` em NEW WORLD e QUIT) |
| **B** | Retorna ao jogo; numa confirmação pendente, cancela a confirmação e mantém o menu |
| **Y** (sem `L`) | Atalho direto: inverte o eixo Y da câmera na hora (`INPUT_TOGGLE_INVERT`) |
| **L + A** ou **L + X** | Também confirmam (o menu aceita `INPUT_JUMP` / `INPUT_PLACE` como confirm) |
| **R / Z** | Ignorados — mineração não fecha nem interage com o menu |

| Opção | O que faz |
|---|---|
| **RESUME** | Fecha o menu e retoma |
| **SAVE GAME** | Grava o mundo (substituição atômica) → `SAVED` / `SAVE FAILED` — **é o jeito de salvar no console** |
| **LOAD GAME** | Carrega o último save → `LOADED` / `LOAD FAILED` |
| **NEW WORLD** | Gera mundo novo com outra seed (pede confirmação) |
| **INVERT Y** | Inverte o eixo vertical (ON/OFF) |
| **INVERT X** | Inverte o eixo horizontal (ON/OFF) |
| **SENSITIVITY** | LOW / NORMAL / HIGH |
| **RENDER SIZE** | AUTO / 240 / 200 / 176 / 160 / 144 (240 = nativo). AUTO desce a escada 240→144 conforme o tempo de frame medido; 144 existe porque mesmo 160×160 fica acima do orçamento de 30 FPS quando há trabalho extra de frame |
| **FPS LIMIT** | 30 / 60 / OFF (30 economiza bateria) |
| **RENDER DIST** | SHORT / NORMAL / FAR — controla orçamento de raio, névoa e distância de textura juntos. FAR é o preset que usa o horizonte LOD1 (96 blocos de névoa) |
| **LIGHTING** | ON/OFF — oclusão de céu + luz de tocha/lava propagada (OFF = sombreamento ambiente plano) |
| **SOUND** | ON/OFF — efeitos (quebra, passo, dano, craft, coleta, mobs). Sai de fábrica **ON** (mixer de 8 vozes; arquivos de config anteriores à v7 voltam ON) |
| **DIFFICULTY** | PEACEFUL / EASY / NORMAL / HARD (padrão NORMAL). PEACEFUL: sem hostis e +1 de vida por segundo; EASY: dano de mob `÷3+1`; HARD: `×1,5`. Queda, lava e afogamento nunca escalam |
| **GAME MODE** | Alterna **SURVIVAL** / **CREATIVE** no mundo atual (fica salvo) |
| **PERF OVERLAY** | ON/OFF — **só em tempo de execução**, nunca gravado. Mostra no painel `FPS <n> <ms>MS`, `RAM <n>K` (RSS do processo; `RAM --` quando a plataforma não sabe informar) e `STALL <n>`, que conta os frames em que o laço de passo fixo descartou trabalho por um frame ter estourado o orçamento de subpassos. É o instrumento de medição no aparelho: `tests/benchmark-device.md` §6 |
| **QUIT** | Salva e sai (pede confirmação) |

Rodapé do menu no HUD: `A SELECT  B RESUME  Y INVERT Y` (ou
`A CONFIRM  B CANCEL` durante confirmação).

### 6.2 Inventário — `L + Y` (ou tecla `E`)

Uma tela, três abas: **INVENTORY** (o estado real do jogador), **CATALOG**
(a biblioteca, somente leitura) e **CRAFT** (as receitas). `Select` cicla
entre elas (`INPUT_CRAFT`); `L+Y`/`E` e `B` fecham; `Start` fecha e pausa.

| Botão | Aba INVENTORY | Aba CATALOG | Aba CRAFT |
|---|---|---|---|
| **D-pad** | move o cursor nos 36 slots (grade 9×4) | anda no catálogo: ±8 (linha) / ±1 (entrada) | `↑/↓` item, `←/→` categoria |
| **L + ←/→** (ou `-`/`=`) | foca um dos 9 atalhos da hotbar (sem pular vazios) | foco da hotbar | variante da receita (WOOD/STONE/…) |
| **A** | **MOVE**: 1ª pressão **marca** a pilha (`SELECTED`); 2ª pressão no mesmo slot **desmarca**; 2ª pressão noutro slot **move** — vazio recebe a pilha inteira, mesma pilha **funde** até o limite, pilha diferente **troca** de lugar (`MOVED`) | `READ ONLY` — nada aqui altera o inventário | **fabrica** (`CRAFTED` / `NEED MATERIALS`) |
| **L + A** | **DROP**: solta **1** do slot apontado; se a marca está nesse slot, solta a pilha inteira → vira entidade coletável (`DROPPED`). Ferramenta sai inteira e **gasta** (pegar de volta não conserta) | `READ ONLY` | — |
| **L + X** | **SPLIT**: leva **metade** da pilha marcada para o slot apontado (`SPLIT`); sem marca → `SELECT A SLOT`; ferramenta recusa (`CANNOT MOVE` — não se divide o indivisível) | — | — |
| **R** | **QUICK TRANSFER / EQUIP**: aponta o atalho focado para o slot apontado (`EQUIPPED`) — bloco **ou ferramenta**; slot vazio limpa o atalho (`HOTBAR CLEARED`); comida recusa (`CANNOT MOVE` — usa-se do slot, nunca na mão) | `READ ONLY` | — |
| **Y** | **USE**: come a comida do slot apontado (`ATE` / `NOTHING TO EAT`) | — | — |

- A grade mostra **slots vazios e ocupados** com a quantidade da própria
  `InvSlot` (ferramenta mostra o ícone sem canto e o desgaste na linha de
  detalhe); o slot focado traz o nome em corpo 2 (`IRON PICKAXE` para
  ferramenta), `X<qtd>` em corpo 2 (ou `DUR <rest>/<max>`), `<qtd>/<limite>`
  (99 p/ bloco, 64 p/ material) e a linha `HAND …` com o que o atalho focado
  segura (`HAND WD PICK 60/60`, `HAND DIRT`, `HAND EMPTY`).
- A marca é um **sublinhado dourado** no slot de origem. Nada fica "segurado"
  fora do pool: fechar a tela ou salvar no meio de um movimento não perde
  item nenhum (`INV_SOURCE_NONE` ao fechar).
- Os 9 atalhos da hotbar são **referências** aos slots de cima, não cópias:
  consumir, craftar ou jogar fora o stack vinculado muda a barra no mesmo frame.
- **CATALOG** lista os 101 blocos (na ordem de colocação) + os 13 materiais,
  paginado 8×6, e **nunca** altera o inventário: `A`, `L+A`, `L+X` e `R` só
  respondem `READ ONLY`. `HAVE <n>` e o tipo (`BLOCK`/`ITEM`) são consulta.
- Rodapé por aba: `A MOVE L+A DROP L+X HALF R EQUIP Y USE` ·
  `BROWSE ONLY A READ ONLY SEL TAB B BACK` ·
  `LR CAT UD ITEM L+LR VAR A MAKE SEL TAB`.
- Uma recusa sempre diz por quê (linha reservada do painel): `SELECT A SLOT`,
  `CANNOT MOVE`, `NO BLOCKS LEFT`, `NO BLOCK IN HAND`, `TOOL BROKE`,
  `NOTHING TO EAT`, `READ ONLY`.

### 6.3 Navegador de receitas (bancada + `Select`)

| Botão | Ação |
|---|---|
| **D-pad Cima/Baixo** | Receita anterior / próxima |
| **A** | Fabrica 1 unidade (se materiais e capacidade permitirem) |
| **B** ou **Select** | Fecha |

- Preview 3×3, saída com quantidade, bloco `REQUIRED` com **`HAVE / NEED` por
  ingrediente e ✓/✕ desenhados**, selo `READY` / `MISSING` e o botão
  **`[CRAFT]`**, aceso só quando a receita dá para fabricar.
- É um fluxo **recipe-first**, não uma grade manual de slots.
- **Inventário cheio não destrói resultado**: o que não couber vira entidade
  coletável no chão. A recusa (`NEED MATERIALS`) só acontece quando não há
  material, ou quando nem o pool nem o mundo têm lugar — e nesse caso nada é
  consumido.
- Receitas atuais: 75 — do conjunto básico (forno, baú, tochas, escadas,
  cerca, alçapão, porta, ferramentas e armas nos quatro tiers) às armaduras de
  couro/ferro/diamante, aos dispositivos de redstone (alavanca, botões, placas,
  tocha de redstone, trilhos, repetidor, dispensador, trilho detector), à
  agricultura e à abóbora-lanterna — lista completa em
  [CRAFTING_RECIPES.md](CRAFTING_RECIPES.md).
- Rodapé no HUD: `LR CAT UD ITEM L+LR VAR A MAKE SEL TAB`.

### 6.4 Fornalha (fornalha + `Select`)

| Botão | Ação |
|---|---|
| **D-pad Cima/Baixo** | Navega os slots `INPUT` → `FUEL` → `OUTPUT` (ida e volta) |
| **A** | Transfere o conteúdo disponível entre a fornalha e o inventário; sem material → `NEED MATERIALS` |
| **B** | Fecha (**Select não fecha esta tela**) |

- Funde: ferro/ouro → lingotes; areia → vidro; pedregulho → pedra. 1 item a
  cada 200 ticks (10 s a 20 ticks/s).
- Combustível (ticks): carvão 1600 (80 s), tábuas/tronco 300 (15 s),
  gravetos 100 (5 s).
- A fornalha continua processando com inventário, fornalha ou crafting
  **abertos**; apenas a pausa (`Start`) congela o tick.
- Rodapé no HUD: `UP DOWN SELECT  A MOVE  B CLOSE`.

### 6.5 HUD no mundo (referência)

| Contexto | Texto |
|---|---|
| Sem `L` | `SEL USE/CRAFT` (esq.) · `R MINE  L PLACE  START` (dir.) |
| Com acorde ativo (`L` + parceiro) | Indicador dourado **`[L]`** · `A JUMP  B RUN  X PLACE  Y ITEMS` |
| Faixa inferior | **mão atual** (ferramenta com desgaste ou nome do bloco; mão vazia não mostra nada), **barra de vida**, nessa ordem de cima para baixo |
| Avisos (no mundo) | `LOADING`, `SAVED`, `SAVE FAILED`, `INVENTORY FULL`, `NEED MATERIALS`… em corpo grande, centralizados |
| Avisos (com painel aberto) | A mesma mensagem ocupa a **linha de dica do próprio painel** enquanto está viva — é a única faixa já reservada e livre de conteúdo num painel de 240 px |

**Barra de vida.** Dez corações de 7×6 px com 1 px de intervalo, centrados
acima da hotbar (`draw_heart`/`draw_health`, `src/renderer/voxel_renderer.c`):
cheio, meio (a metade esquerda do glifo) e vazio. Cada coração vale 2 dos 20
pontos de `game->health`. **Não existe barra de fome, stamina ou sede**: o campo
`food` ainda controla a regeneração, mas não é desenhado.

**Avisos de recusa com painel aberto.** Antes desta mudança o aviso era
desenhado só pelo HUD do mundo, que o painel cobre — então uma recusa levantada
de dentro do inventário, do craft ou da fornalha (fixar bloco sem estoque,
receita sem materiais, mover slot vazio) expirava sem nunca ser vista, e a ação
do jogador parecia não ter feito nada. A mensagem agora toma a linha de dica do
painel: a geometria do painel não muda e nenhum conteúdo é coberto.

Todo texto do HUD que fica sobre o mundo é desenhado sobre uma **barra escura**
de contraste; sem ela o texto em `scale 1` desaparecia contra grama, areia ou
neve. Os avisos de status e os rótulos da hotbar usam o **dobro do tamanho**
porque são a informação que o jogador precisa ler em movimento.

> **A fonte é 3×5, não 5×7.** `glyph_for`/`draw_text`
> (`src/renderer/voxel_renderer.c:1097-1152`) desenham um glifo de **3 px de
> largura por 5 px de altura** numa célula de avanço de **4 px** por caractere
> (`x += 4 * scale`); `text_width` (`:1154`) cobra o mesmo. Documentação e
> comentários que diziam "5×7" descreviam a célula como se fosse o glifo.
> Num painel de 240 px sobre uma tela de 1,54" isso dá **0,49 × 0,81 mm** em
> `scale 1` e **0,98 × 1,63 mm** em `scale 2` — o que explica a regra de
> desenhar a informação que se lê em movimento no dobro do tamanho.

---

## 7. Acessibilidade e opções (já implementadas)

| Recurso | Onde | Detalhe |
|---|---|---|
| **Inverter eixo Y** | Menu `INVERT Y` + atalho **`Y` no menu** | `settings.invert_pitch` |
| **Inverter eixo X** | Menu `INVERT X` | `settings.invert_x` |
| **Sensibilidade** | Menu `SENSITIVITY` | LOW 0,6× / NORMAL 1,0× / HIGH 1,55× |
| **Aceleração de câmera** | Sempre ativa | Toque curto gira a 0,45× (mira fina: ~1,5° por frame), segurar sobe suave até 1,45× em 0,45 s; inverter ou soltar recomeça a rampa |
| **Dificuldade** | Menu `DIFFICULTY` (pausa e configurações) | PEACEFUL tira os hostis e regenera vida — modo acessível para quem só quer construir |
| **Voo no Criativo** | Duplo toque de pulo | Sobe/desce com pulo/sneak, pousa ao tocar o chão |
| **Resolução interna** | Menu `RENDER SIZE` | AUTO (adaptativo) / 240 / 200 / 176 / 160 |
| **Limite de FPS** | Menu `FPS LIMIT` | 30 (bateria) / 60 / OFF |
| **Repeat de navegação** | Todos os menus | 0,32 s de espera + 0,12 s de intervalo segurando o D-pad |
| **Indicador `[L]`** | HUD | Mostra quando o modificador está ativo |
| **Fundo escuro no texto** | HUD no mundo | Dicas, avisos, ferramenta e nome do bloco ficam sobre barra escura — contraste garantido sobre qualquer terreno ou céu |
| **Corpo maior** | HUD e inventário | Avisos de status, ferramenta/bloco e o nome do bloco selecionado usam 2× o corpo padrão |
| **Marcador de seleção** | Menus e inventário | Item atual com fundo destacado + moldura dourada e `>` na lista |
| **Separador** | Inventário | Linha divisória entre a grade e o bloco selecionado |
| **Modo de jogo** | Menu inicial e de pausa | SURVIVAL (padrão) / CREATIVE, com aviso na tela ao trocar |

Todas as preferências são gravadas em `minenano.cfg` **no instante da
mudança** (`settings_changed` → `game_save_settings`) e sobrevivem a mundo
novo, desligamento inesperado e fim de bateria.

---

## 8. Preservação dos atalhos de firmware (`input_events.c`)

1. **Volume/brilho:** `Select + L` (diminui) e `Select + R` (aumenta).
   - O jogo detecta o acorde **Select (ou tecla `K`) + ombro
     (`L`/`R`/`M`/`N`)** e **zera `held` e `pressed`** enquanto o acorde
     durar, soltando tudo. Assim o daemon do sistema ajusta volume/brilho sem
     disparar ações no jogo.
   - O acorde é reconhecido **antes** do tap de craft: soltar o Select dentro
     de um acorde **não** abre crafting.
2. **Select solto sem acorde** → `INPUT_CRAFT` (usar/craft, §5.7).
3. **Sem grab exclusivo (`EVIOCGRAB`):** o menu/suspensão global do firmware
   permanece funcional.
4. **Encerramento por sinal (`SIGTERM`/`SIGINT`/`SIGQUIT`):** o jogo salva
   antes de sair (`main.c`). Saída normal (`QUIT`, `F10`) também salva no fim
   do loop. **Autosave a cada 90 s** enquanto joga.

---

## 9. Teclado (desenvolvimento em PC/Linux — `input_map.c`)

| Tecla | Função equivalente no RG Nano |
|---|---|
| **Setas** ou letras **U / D / L / R** | D-pad (mover, strafe, navegar menus) |
| **A / B / X / Y** (letras) | Botões de face (olhar; com `M` = ações `L+…`) |
| **Page Up / Page Down** | Olhar cima / baixo |
| **Home / End** | Olhar esquerda / direita |
| **Espaço** | Pular (`L+A`) |
| **Shift Esquerdo** | Correr (`L+B`) |
| **P** | Colocar bloco (também confirma no menu) |
| **Z** | Minerar (`R`, com repetição) |
| **E** | Inventário (`L+Y`) |
| **C** | Craft/usar (`Select`) |
| **K** | Selecionar como `Select` (libera crafting ao soltar; `K`+`M`/`N` = acorde firmware) |
| **M** | Ombro `L` (inclusive toque-`M` coloca ao soltar; `M`+parceiro = acorde) |
| **N** | Mineração como `R` |
| **- / =** | Hotbar anterior / próximo |
| **Esc** ou **S** | Menu de pausa (`Start`) |
| **Enter** | Confirmar no menu (`A`) |
| **Backspace** | Cancelar / voltar (`B`) |
| **F5** | Salvar rápido |
| **F9** | Carregar rápido |
| **F10** | Sair (sem confirmação de menu; salva no fim) |

---

## 10. Variáveis de ambiente (desenvolvimento)

| Variável | Efeito |
|---|---|
| `MINENANO_SAVE_DIR` | Força o diretório de `world.dat`, dos `r.<x>.<z>.mnr` e de `minenano.cfg` (útil para apontar o SD no aparelho). |

Sem ela, o jogo testa em ordem: diretório do executável, `$HOME`,
`$USERPROFILE`, `$XDG_DATA_HOME/minenano`, diretório atual e `/tmp`,
usando o primeiro que aceitar escrita.

---

## 11. Limitações conhecidas

- O mapeamento foi validado por suíte host (`test_input_map`,
  `test_input_events`, `test_controls_integration`); o **mapeamento físico no
  RG Nano ainda não foi testado no aparelho** (`DEVICE NOT TESTED` — ver
  [TESTING.md](TESTING.md) e [LIMITATIONS.md](LIMITATIONS.md)).
- Não há binding físico para salvar/carregar/sair rápido no console (§4);
  `SAVE GAME` / `LOAD GAME` / `QUIT` no menu Start cobrem o fluxo completo.
- Interações do Beta completo que ainda não existem (placas, redstone,
  combate etc.) — o comando “usar” hoje cobre bancada, fornalha e o
  navegador de receitas (sem autocraft).

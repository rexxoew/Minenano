# FEEL_OPPORTUNITIES — aproximando o Minenano da sensação de Minecraft

**Data:** 2026-10-19
**Escopo:** auditoria de "game feel" contra Minecraft Java Beta 1.7.3 (o alvo
declarado no `ROADMAP.md`), com ênfase no que um jogador *sente* nos primeiros
minutos e nas primeiras noites — não em completar a lista de blocos.
**Natureza:** documento novo, diagnóstico. Não substitui
`LIMITATIONS.md`, `IMPROVEMENT_PLAN.md` nem `BETA_1_7_3_ROADMAP.md`; ele
responde uma pergunta diferente: *"o que separa este jogo de parecer
Minecraft?"*

**Estado (2026-10-20):** a **Frente 1** está implementada — F-01 (9 tábuas),
F-03 (knockback do jogador), F-06 (dicas de 60 s) e a parte de F-02 que cobre
comer/beber/baú/porta. As linhas resolvidas abaixo levam a marca **feito**; o
resto do texto descreve a árvore de 2026-10-19 e segue valendo.

---

## 0. Como este relatório foi produzido

| Fonte | O que foi usado |
|---|---|
| Código | 105.894 linhas em `src/`, `tests/`, `tools/`; leitura dirigida de `game.c`, `voxel_renderer.c`, `mobs.c`, `audio.[ch]`, `save.c`, `main.c` |
| Suíte host | `tests/run.ps1` (fast): **57/57 testes passam, 83,1 s, exit 0** — o build atual está verde |
| Suíte Deep | `tests/run.ps1 -Deep`: **76/76 testes, 179,0 s, exit 0** — inclui playtest, worldgen, LOD, persistência e a bateria de diagnóstico |
| Medições de aparelho | `docs/NANO_PERFORMANCE_PROFILE.md` §2 (duas sessões reais no RG Nano) |
| Referência externa | três pesquisas: game feel do Beta 1.7.3, especificação técnica do Beta, e portes de voxel para hardware de 240×240 / CPU-only (fontes na §8) |
| Restrições do repo | `docs/DEVICE_UX_GATE.md` congela layout de inventário/crafting/renderer até o veredito no aparelho |

**Regra de leitura:** nenhum número de host é usado como se fosse de aparelho.
Onde só existe medição de host, o texto diz isso.

---

## 1. O que já está no lugar (e não deve ser re-litigado)

A impressão que o `README.md` passa é confirmada pelo código: o esqueleto de
Minecraft existe e é mais profundo do que a média dos clones.

- **Loop completo de sobrevivência:** 97 IDs de bloco, 105 receitas, 12 tipos de
  mob, baú, armadura com 4 slots, balde, arco, cama/respawn, drops, fome
  *ausente de propósito* e regeneração desligada no Survival (correto para o
  Beta: `game.c:3455`).
- **Feedback de mineração:** progresso por dureza, 10 estágios de rachadura no
  atlas, partículas a cada intervalo, som de material a cada 4 partículas
  (`game.c:9540-9560`), outline do bloco mirado
  (`voxel_renderer.c:7595`), view-model com swing (`game.c:8208`).
- **HUD do Beta:** 10 corações de 7×6 px, armadura em pips, bolhas de ar,
  hotbar de 9 slots com contagem, nome do item com timer de 2,5 s
  (`voxel_renderer.c:2186-2402`).
- **Atmosfera:** ciclo de 20 min (`DAY_CYCLE_SECONDS 1200`, `game.c:584`), céu
  com sol/lua quadrados, estrelas, nuvens, chuva/trovoada, luz 0–15 com
  skylight/blocklight separados (`world.h:231`), fogo, lava, fluidos.
- **Mundo:** 864×864×128 finito, cavernas, minérios por profundidade, 4 biomas,
  árvores, vila, torre, masmorras com spawner e baú, Nether.

Duas passadas de *feel* já aconteceram e estão no `CHANGELOG.md`, com testes
próprios: `tests/test_feel_pass.c` cobre o ritmo de pulo/queda do Beta, a rampa
de aceleração da câmera, as quatro dificuldades e o voo do Criativo;
`tests/test_mining_feel.c` cobre a mineração por dureza; e o lote "Sensação
Beta" (2026-10-09) adicionou dig-tick a cada quatro lascas, splash nas bordas
da água, recuo de 0,45 bloco no mob atingido, ambiente de chuva/trovão/mob e o
HUD de ar/armadura. Nada disso precisa ser refeito — e este documento não
conta esses itens como lacuna.

Conclusão: **não falta "o jogo"**. Falta o que transforma sistemas corretos em
sensação: **fluidez, som, horizonte, primeiros 60 segundos e resposta tátil.**

---

## 2. As sete alavancas, ordenadas por impacto na sensação

### A. Fluidez de quadro no aparelho — **P0**

**Diagnóstico.** É a maior alavanca isolada. Medição real no RG Nano:

| Configuração | Frame | FPS |
|---|---:|---:|
| LOD distante OFF | 57,82 ms | **17,3** |
| LOD distante ON | 89,30 ms | **11,2** |

(`docs/NANO_PERFORMANCE_PROFILE.md` §2.1; orçamento de 30 FPS = 33,3 ms.)

Um jogo de câmera em primeira pessoa a 11–17 FPS não "parece Minecraft" por
mais fiel que seja o conteúdo: o olhar não acompanha a intenção. A câmera tem
aceleração (1,8 rad/s × até 1,45 = ~150°/s, `game.c:7984-8011`), o que a 17 FPS
significa **8,6° por quadro** — visivelmente aos saltos.

O `AUTO` já existe e é bem construído (`adapt_resolution.h`): escada
240/200/176/160/144/120, alvo de 32 ms, histerese de 17 ms, 30 quadros de
média. No aparelho ele deve descer até 144–120, trocando nitidez por fluidez.
O `FPS LIMIT` default é **30** (`save.c:1309-1364`), coerente com bateria, mas
não com "sensação de Minecraft", que assume 60.

**Oportunidades, em ordem de retorno:**

1. **Medir a escada inteira no aparelho**, uma vez, com o instrumento que já
   existe (`calib.c` + harness). A decisão "que rung entrega 30 FPS estáveis?"
   não precisa de opinião.
2. **Adotar um piso mais baixo no `AUTO` do aparelho** se 144 não fechar 30 FPS.
   As rungs 96/88/80 já existem em `adapt_resolution.h` como experimento
   (default OFF) — 80 é escala inteira 3× para o painel de 240, o que preserva
   pixels quadrados. A adoção é uma decisão de produto com A/B visual.
3. **Cortar custo por pixel, não por conteúdo.** No aparelho, `SHADE PIXEL`
   custa 88,6 ns e `TEXTURE` 60,7 ns por texel; a 240×240 isso é a maior parte
   do trabalho por pixel. Um LUT de shading por (light, face, fog band) e o
   *post-fog cap* (já ligado) são os caminhos de menor risco.
4. **Tornar o preset FAR acessível.** O LOD1 custa +31,5 ms (+54%) no aparelho.
   Um preset intermediário (~48–64 blocos de fog com LOD1) provavelmente entrega
   o *horizonte* — que é o que dá a sensação de mundo grande — sem o preço cheio
   do FAR de 96 blocos. Ver alavanca D.

**Como verificar:** frame time no aparelho por rung; A/B de captura 240×240 para
provar que a rung mais baixa não destruiu a leitura de blocos; nenhum teste de
host substitui isso.

---

### B. Som e atmosfera — **P0/P1** (melhor retorno por hora de trabalho)

**Diagnóstico.** O driver de áudio é competente (mixer de 8 vozes, 16 kHz mono,
~120 KiB de bakes em `.bss` (soma dos buffers de `audio.c` a 16 kHz), sem
heap nem thread — `audio.h`), mas **todo o vocabulário
sonoro é sintetizado**: tons harmônicos e ruído filtrado. Eram 30 eventos;
são **34** (o lote da Frente 1 anexou quatro verbos, `MINENANO_SOUND_EAT`,
`DRINK`, `CHEST` e `DOOR`, sem mover nenhum id anterior):

```
BREAK PLACE STEP HURT CRAFT PICKUP
BREAK_{STONE,WOOD,SAND,GRASS} STEP_{STONE,WOOD,SAND,GRASS}
EXPLODE SHOOT MOB_HURT SPLASH PORTAL FUSE
PIG COW SHEEP CHICKEN ZOMBIE SKELETON SPIDER GHAST PIGMAN SLIME
EAT DRINK CHEST DOOR
```

Isso cobre o essencial, e a voz por espécie é um acerto. O que falta é
justamente o que faz Minecraft *soar* Minecraft:

1. **Cobertura de ações.** Vários verbos distintos reutilizam o mesmo
   `MINENANO_SOUND_PLACE`: abrir/fechar baú, porta, tosquia, comer, beber leite,
   colocar veículo, flint & steel (call sites em `game.c:5842, 5859, 7649-7704,
   8639-8747, 9623-9689`). Comer é **silencioso** (`game.c:6977-6990` só
   notifica). O jogador não tem confirmação auditiva de que a ação pegou.
   **Feito (parcial):** comer, beber (inclusive leite), abrir/fechar baú e porta
   agora têm vozes próprias, baú e porta posicionais. Tosquia, dormir e
   veículo continuam em `PLACE`.
2. **Ambiente.** Existem timers de chuva/trovão/mob distante
   (`game.c:4267-4269`), mas não há **cama de ambiente**: vento de dia, grilos e
   vento noturno, goteira de caverna, loop de chuva. O silêncio entre eventos é
   o que mais delata um clone.
3. **Música.** Não existe nenhuma. O `LIMITATIONS.md` registra "startup menu
   has no animated background or music". Para o Beta, a música esparsa é parte
   da identidade emocional (e a ausência dela é uma escolha de licença — teria
   de ser original).
4. **Timbre.** Mesmo com cobertura perfeita, tons sintéticos leem como "beeps".
   Um pacote pequeno de amostras CC0/gravadas a 16 kHz mono (break/place/step/
   hurt/eat/chest/door + 2 loops de ambiente) usa **o mesmo mixer e o mesmo
   orçamento de CPU** — muda só o asset. O OPK tem 368–377 KB; há folga.

**O que Minecraft faz que importa aqui:** o som é o principal canal de
*confirmação* e de *ameaça*. Passos por material dizem onde você está; um
zumbi distante diz que a noite chegou antes de você vê-lo.

**Propostas de menor custo, nesta ordem:**

- Adicionar eventos dedicados: `EAT`, `DRINK`, `CHEST`, `DOOR`, `SHEAR`,
  `SLEEP`, `BOW_DRAW` (o disparo já existe). Todos entram no fim do enum, como
  o próprio header manda, sem mover IDs salvos.
- Uma cama de ambiente de 2–3 loops (dia/noite/caverna) com crossfade e volume
  baixo, desligável no menu `SOUND`.
- Música: 2–3 loops lentos, disparados por fase do dia e menu, com volume
  separado. Se não houver trilha original, uma progressão procedural de 3
  acordes em senoide já muda a percepção — mas o ideal é composição original.

**Como verificar:** `tests/test_audio.c` já valida fills e mistura; adicionar
asserções de duração/nível para os novos eventos; no aparelho, verificar que 8
vozes não engasgam com ambiente + passo + mob ao mesmo tempo.

---

### C. Os primeiros 60 segundos — **P0/P1**

**Diagnóstico.** O onboarding hoje é o mesmo do Beta (nada é explicado), mas o
Beta contava com um teclado e um mouse. Aqui há 7 botões e um modificador `L`.

1. **O kit inicial é uma tábua curta.** `game.c:4444-4445` entregava **20 terra
   + 8 tábuas**. **Feito:** hoje entrega **9**. Mesa de trabalho custa 4
   tábuas; picareta de madeira custa
   3 tábuas + 2 gravetos, e gravetos custam 2 tábuas → **9 tábuas**. Faltam
   exatamente 1. O `ROADMAP.md` já registra isso ("one plank short"); é o
   tutorial involuntário do jogo: cortar uma árvore antes de qualquer craft.
2. **Spawn sem enquadramento.** `find_spawn` aceita **grama ou areia** acima do
   nível do mar (`game.c:4037-4073`), então um mundo pode abrir numa praia.
   Não há enquadramento de câmera, nem "plano" de abertura.
3. **Nenhuma dica contextual.** `Select` abre o craft, `L` é modificador,
   `L+A` pula. Nada na tela diz isso na primeira sessão; o HUD mostra `[L]`
   quando pressionado, tarde demais.
4. **Tela de título estática**, sem música nem movimento
   (`LIMITATIONS.md`), enquanto o carregamento tem progresso real.

**Propostas:**

- **9 tábuas** (ou 2 toras) no kit inicial. É uma linha, muda o primeiro minuto
  de "procurar árvore" para "craftar e minerar".
- **Viés de spawn para grama** com árvore a ≤ 16 blocos (consulta ao worldgen,
  sem custo de frame), mantendo a busca em anel como fallback. **Feito:** a
  busca em anel agora tem três respostas, nesta ordem — ao lado de um tronco
  (2..5 blocos, grama primeiro, areia depois), a grama mais próxima, e o
  antigo "grama ou areia"; o rastreio de tronco para em 32 anéis
  (`SPAWN_SCAN_RINGS`) e o mundo que só oferece praia mantém a resposta da
  era. Censo e contrato em `tests/test_spawn_bias.c`.
- **Dica de 3 linhas por 60 s**, na barra inferior, que desaparece ao primeiro
  uso de cada verbo (`R: MINERAR`, `L: COLOCAR`, `SELECT: CRAFT`). Não é menu,
  não bloqueia input, não muda layout congelado. **Feito:** uma dica por vez,
  na barra de toast já existente, em quatro verbos (`HOLD R: MINE`,
  `TAP L: PLACE`, `SELECT: CRAFT`, `L+A: JUMP`), o primeiro a 3 s e depois um
  a cada 15 s, cada uma pulada se o verbo já foi usado, e a turnê se aposenta
  aos 60 s. Captura do texto mais longo (o que decide se a barra cabe):
  `docs/images/feel-front1/hint-toast.png`.
- Tela de título: um fundo com nuvens/terreno gerado em movimento lento + loop
  de música. Custa quase nada (o renderer já sabe desenhar céu).

**Como verificar:** `tests/playtest_session.c` (o teste de "primeira hora" já
existe) passa a medir "tempo até a primeira picareta" e "tempo até o primeiro
bloco de pedra"; capturas 240×240 antes/depois.

---

### D. Horizonte e escala do mundo — **P1**

**Diagnóstico.** Os presets reais (`voxel_renderer.c:791-826`) são:

| Preset | Fog | Passos | LOD |
|---|---:|---:|---:|
| TINY | 6 | 12 | 6 |
| SHORT | 12 | 22 | 12 |
| **NORMAL (default)** | **28** | 34 | 28 |
| FAR | 96 | 160 | LOD1 a partir de 38 (células 2×2×2 até ~224) |

Minecraft Beta em render distance "Normal" mostra ~128 blocos. Aqui o default
mostra **28**. Isso não é um bug: é o orçamento. Mas o efeito na sensação é
grande — o mundo lê como um diorama fechado, sem silhueta distante, sem
montanha para orientar, sem "vou até ali".

O FAR resolve o horizonte (96 + LOD1), mas custa 11,2 FPS no aparelho — não é
jogável hoje.

**Propostas:**

- **Preset MEDIUM (~48–64 blocos de fog, LOD1 ligado, passos ~70–90).** É o
  ponto intermediário que falta entre "diorama" e "11 FPS". Medir no aparelho
  antes de promover a default.
- **Silhueta barata:** manter o LOD1 (células 2×2×2 derivadas da seed, 224×224)
  como *skyline* mesmo quando o passe detalhado do LOD1 está off — ele já existe
  e é barato; o problema é o custo do LOD1, não do LOD2 (4×4×4).
- **Marcos verticais no worldgen** (montanhas, penhascos, torres) dentro do raio
  de 96 blocos, para o horizonte ter o que mostrar. O `LIMITATIONS.md` já
  diagnostica que o platô do `relief` silhueta como uma parede reta.
- **Mundo sem fim** é a aposta arquitetural grande (ver §5).

**Como verificar:** custo de frame no aparelho por preset; A/B de captura do
mesmo ponto com 28 / 48 / 96 de fog.

---

### E. Resposta de combate, colocação e câmera — **P1/P2**

**Diagnóstico — o que está certo:** mobs atingidos recuam 0,45 bloco e pulam
(`mobs.c:1841-1848`, do lote "Sensação Beta"), há flash vermelho, morte de mob
com puff, flechas com pool fixo, creeper com fuse. **O que falta:**

1. **O jogador não sofre knockback.** `game_damage` (`game.c:2013-2098`) reduz
   vida, pisca a tela e toca `HURT`, mas não empurra o corpo. Em Minecraft, o
   knockback é metade da sensação de combate: o golpe *move* você. Não havia
   impulso externo no movimento. **Feito:** `game_damage_from_mob_at` empurra
   ~0,5 bloco na direção oposta à fonte (contato, flecha, blast de ghast), com
   hop quando no chão e colisão por eixo.
2. **Não há preview de colocação.** O alvo é contornado
   (`voxel_renderer.c:7595`), mas o *destino* do bloco que você vai colocar não
   é mostrado. Em uma tela de 240 px, errar a face custa caro.
3. **FOV fixo em ~68°** (`focal = half_w / 0.68`, `voxel_renderer.c:7685`,
   `8023`, `8403`). Minecraft tem slider (70 default). Em 240×240, FOV é uma
   decisão de conforto e de leitura; deveria ser opção, não constante.
4. **Sprint sem feedback visual.** O port adicionou sprint (`L+B`) como
   stand-in do double-tap — mas o Beta 1.7.3 não tinha sprint, e o jogo não dá
   nenhum sinal visual de que está correndo. Se o verbo fica, ele precisa de
   FOV +3° e/ou bob mais rápido.

**Propostas:**

- Impulso de knockback no jogador ao levar dano (0,3–0,4 bloco na direção
  oposta à fonte + pequeno `vy`), com teste unitário de deslocamento — é a
  mudança de combate de maior impacto por linha.
- Ghost/outline do bloco de destino (1 célula, cor distinta do outline de
  mineração) reaproveitando o path de outline existente.
- `FOV` no menu: 60/70/80/90 (entra em `minenano.cfg`, sem migração de save).
- Sprint: kick de FOV e/ou som de passo mais rápido.

**Como verificar:** testes de física para o impulso (o repo já tem suíte de
colisão); capturas do ghost em 240×240; A/B de FOV na mesma cena.

---

### F. Ritmo da noite e pressão de sobrevivência — **P1**

**Diagnóstico.** O que está fiel: dia de 20 min, sem fome, sem regen no
Survival, morte instantânea com drops no corpo (sem tela de morte — correto
para o Beta 1.7.3), cama que recusa dormir com monstro a 8 blocos.

O que pode estar enfraquecendo a "primeira noite":

- **`MOB_LIMIT 24`** (`mobs.h:12`) é o pool **total**, incluindo passivos. O
  Beta mantinha até ~70 hostis em 128 blocos. Com 28 blocos de fog e 24 corpos,
  a noite pode ficar rarefeita — e é a densidade de ameaça que cria o medo.
  (O lote "Sensação Beta" já deu voz ao mob mais próximo a cada 7 s; o que se
  mede aqui é *quantos corpos* existem, não se eles se anunciam.)
- **Sem cama de áudio noturna** (vento/grilos/zumbi distante) — já coberto em B.
- **`food` existe (`MAX_PLAYER_FOOD 20`) mas nunca drena**, corretamente para o
  Beta; é um campo vestigial que não deve virar fome por acidente.

**Proposta:** um censo de mobs por fase do dia (host count dentro de 32/64/128
blocos) e, se a noite estiver vazia, **um pool separado de hostis** ou um piso
noturno de spawn, mantendo o teto de custo. Medir antes: o pool de 24 pode ser
suficiente com fog de 28.

**Como verificar:** `tests/test_mobs.c` e o censo; playtest noturno com contagem
por captura.

---

### G. Fidelidade de conteúdo — **P2** (não é o que trava a sensação)

Itens concretos encontrados, todos pequenos e verificáveis:

| Item | Minenano | Beta 1.7.3 | Evidência |
|---|---:|---:|---|
| Baú | 18 slots | 27 | `game.h:973` |
| Durabilidade madeira | 60 | 59 | `game.h:411` |
| Durabilidade pedra | 132 | 131 | `game.h:412` |
| Durabilidade ferro | 251 | 250 | `game.h:413` |
| Durabilidade diamante | 1562 | 1561 | `game.h:414` |
| Durabilidade ouro | 33 | 32 | `game.h:415` |
| Tesoura | 238 | 238 | `game.h:417` (confere) |

O padrão +1 nas cinco tiers (e não na tesoura) sugere uma convenção de
"contagem inclui o primeiro uso", não um erro — mas é exatamente o tipo de
desvio que uma tabela de conformidade automatizada pegaria. Vale confirmar a
semântica (`durabilidade` = usos restantes ou usos totais) antes de "corrigir".

**Entregue (F-14):** `tests/test_beta_compliance.c` trava as duas metades de
cada linha — o valor Beta do estudo e o valor Minenano registrado — e qualquer
deriva falha **nos dois sentidos**: uma deviação nova quebra, e uma
"correção" silenciosa também (a linha precisa ser promovida a OK na tabela),
que é exatamente a revisão que o ledger força. As durabilidades +1 e o baú
18/27 aparecem como `DEVIATION (locked)`; raio e comida máxima ficam como
`TRACK` porque o estudo não registrou referência Beta (§6: validar no
cliente, não no wiki moderno).

Outros desvios já documentados e aceitos: browser de receita em vez de grid 3×3,
hotbar por referência ao pool de 36, água sem ordenação/refração.

---

## 3. Matriz priorizada

Impacto = quanto aproxima da sensação de Minecraft por unidade de esforço.
"Congelado?" considera o `DEVICE_UX_GATE.md` (layout de inventário/crafting/
renderer bloqueado até o teste no aparelho).

| ID | Alavanca | Ação | Impacto | Custo | Risco | Congelado? | Verificação |
|---|---|---|---|---|---|---|---|
| F-01 | C | Kit inicial 8 → 9 tábuas — **feito** | **Alto** | 1 linha | Nenhum | Não | playtest "tempo até 1ª picareta" |
| F-02 | B | Eventos `EAT/DRINK/CHEST/DOOR` — **feito**; falta `SHEAR/SLEEP` | **Alto** | Baixo | Baixo (enum append) | Não | test_audio + aparelho |
| F-03 | E | Knockback do jogador ao levar dano — **feito** | **Alto** | Baixo | Médio (física) | Não | testes de colisão/impulso |
| F-04 | A | Medir e fixar a rung do `AUTO` no aparelho | **Alto** | Baixo | Nenhum | Não | frame time no aparelho |
| F-05 | B | Camas de ambiente (dia/noite/caverna/chuva) | **Alto** | Médio | Baixo | Não | mistura de 8 vozes |
| F-06 | C | Dicas contextuais de 60 s — **feito** | Médio | Baixo | Baixo | Não (overlay) | capturas + playtest |
| F-07 | E | Opção de FOV (60/70/80/90) | Médio | Baixo | Baixo | Não (cfg) | A/B de captura |
| F-08 | D | Preset MEDIUM (~48–64 de fog + LOD1) | **Alto** | Médio | Médio | Renderer (gate) | frame no aparelho |
| F-09 | E | Ghost de colocação | Médio | Médio | Baixo | Renderer (gate) | captura 240×240 |
| F-10 | B | Música (2–3 loops) | **Alto** | Médio/Alto | Licença | Não | mix + volume |
| F-11 | C | Spawn com viés para grama/árvore — **feito** | Médio | Baixo | Baixo | Não | censo de spawn |
| F-12 | F | Censo e ajuste da densidade noturna | Médio | Médio | Médio | Não | censo + playtest |
| F-13 | A | LUT de shading / corte de custo por pixel | **Alto** | Alto | Alto | Renderer | A/B host + aparelho |
| F-14 | G | Tabela de conformidade Beta automatizada — **feito** | Baixo | Médio | Nenhum | Não | teste novo |
| F-15 | D | Mundo sem fim (coordenadas de região assinadas) | **Muito alto** | Muito alto | Alto | Não | marcos próprios |

---

## 4. Sequência sugerida (três frentes)

**Frente 1 — "parece vivo" (1–2 dias, risco baixo) — ENTREGUE (2026-10-20)**
F-01, F-02, F-03, F-06, F-11. Nenhum toca layout congelado; todos têm teste de
host. É a maior mudança percebida por linha alterada.

O lote cobriu F-01, F-03, F-06, F-11 e metade de F-02. Onde está no código:

| Item | Implementação | Teste de host |
|---|---|---|
| F-01 | `game_new_world`: `BLOCK_PLANKS` 8 → 9 | `test_feel_pass`, `playtest_session` (`first_run`, `craft`) |
| F-02 | quatro ids anexados em `game.h` + fills em `audio.c`; call sites em `game_inv_use`, `game_drink`, `chest_open_target`/`chest_close`, `game_update` (porta) | `test_audio` (contagem, ids, durações, bake) |
| F-03 | `game_damage_from_mob_at` + `knockback_x/z` aplicados em `game_update_movement` | `test_feel_pass` (deslocamento, colisão, dano ambiental sem impulso) |
| F-06 | `game_update_hints` na barra de toast, `hint_bits` por verbo | `test_feel_pass` (ordem, skip por verbo, janela de 60 s); captura 240×240 em [hint-toast.png](images/feel-front1/hint-toast.png) |
| F-11 | `find_spawn` com três respostas (tronco, grama, grama-ou-areia) e `SPAWN_SCAN_RINGS`; a janela de streaming segue a pose assentada (`settle_pose_after_window`) | `test_spawn_bias` (três cenários construídos + censo de contrato sobre 4 seeds geradas) |
| F-14 (depois do lote) | `tests/test_beta_compliance.c`: ledger de 14 linhas com deriva travada nas duas direções, mais duas linhas medidas no jogo real (`food` nunca drena em 4000 ticks; seis zumbis mortos pelo swing de despacho dropam só penas) | `test_beta_compliance` (tier fast; registrado em `run.ps1` e no espelho Linux `run.sh`, que também recebeu o `test_spawn_bias` que faltava) |

Decisões que o lote tomou e que valem revisão no aparelho: o knockback vive
no jogo (não no renderer), então não toca o gate; as dicas usam a barra de
toast existente, sem elemento novo de HUD; a fonte do impulso é o corpo
hostil mais próximo (`mobs_nearest_hostile`), porque `mobs_update` devolve o
dano como um total sem autor; e o viés de spawn é uma varredura limitada a 32
anéis, então um mundo sem árvore nem grama nesse raio mantém a resposta antiga
(areia) em vez de pagar uma varredura do mapa inteiro.

**Frente 2 — "parece grande e soa como um mundo" (1–2 semanas)**
F-04, F-05, F-07, F-08, F-10. Aqui entra a única decisão que exige aparelho:
qual rung do `AUTO` entrega 30 FPS estáveis, e se o MEDIUM cabe no orçamento.

**Frente 3 — apostas estruturais**
F-13 (custo por pixel) e F-15 (mundo sem fim). F-15 é o que mais aproximaria da
fantasia original, mas o custo é de arquitetura: o worldgen já é determinístico
por seed e os region files já são por coordenada; o que assume o mundo finito
são os limites (`WORLD_WIDTH/DEPTH`), o cache 5×5 e a busca de spawn. É um
projeto próprio, não uma task.

---

## 5. O que **não** fazer (anacronismos que quebram o alvo)

A pesquisa de referência confirma o corte de versão. Não adicione:

- **Fome** e barra de comida (Beta 1.8+). O `food` vestigial não deve drenar.
- **Barra de XP / orbes / encantamento** (Beta 1.8+).
- **Sprint como mecânica base** (Beta 1.8+). O `L+B` atual é um stand-in
  declarado do port; se ficar, que seja opção, não regra silenciosa.
- **Carne crua de vaca/galinha, carneiro, carne podre de zumbi** (Beta 1.8+).
  O zumbi do Beta 1.7.3 dropa **penas**.
- **Tela de morte com "You Died!"** (Beta 1.8+). O respawn instantâneo atual
  está fiel.
- **F3 moderno** — o `PERF OVERLAY` já cumpre o papel.

---

## 6. Limitações deste estudo

- **Não houve acesso ao aparelho.** Todos os números de frame vêm de
  `NANO_PERFORMANCE_PROFILE.md` (duas sessões reais, 2026-09-25), não de uma
  medição nova. As propostas de performance precisam de re-medição no hardware.
- **A pesquisa externa teve fontes bloqueadas.** Várias páginas do wiki
  (breaking, lighting, mob spawning, durability) retornaram 403; os valores
  históricos foram marcados como não verificados na referência. A tabela de
  conformidade (F-14) deve ser validada contra o cliente Beta 1.7.3, não contra
  o wiki moderno.
- **A suíte Deep estava em execução** quando a análise começou; fechou verde e
  o resultado está na §7.
- **Arquivos congelados.** `game.c`, `voxel_renderer.c` e o layout de
  inventário/crafting estão sob o `DEVICE_UX_GATE.md`. As propostas F-08 e F-09
  tocam o renderer e exigem re-auditoria host + atualização do gate.

---

## 7. Resultado da suíte no momento da auditoria

- **Fast:** 57/57 testes, 83,1 s, `EXIT=0`.
- **Deep:** 76/76 testes, 179,0 s, `EXIT=0` (playtest, worldgen, LOD,
  persistência e `test_autodebug_render` com 88 checagens).

Os logs completos estão em `build/agent/test-fast.log` e
`build/agent/test-deep.log`. O build auditado é o `HEAD` `d54c223` com a árvore
limpa.

---

## 8. Fontes externas consultadas

Game feel do Beta 1.7.3 e primeiros minutos:

- <https://minecraft101.net/g/first-night.html>
- <https://minecraft101.net/g/user-interface.html>
- <https://minecraft.fandom.com/wiki/Daylight_cycle>
- <https://minecraft-archive.fandom.com/wiki/Spawn>
- <https://manpaint.neocities.org/journal/minecraft-beta>
- <https://0fps.net/2012/01/14/an-analysis-of-minecraft-like-engines/>

Especificação técnica do Beta (números e corte de versão):

- <https://minecraft.wiki/w/Java_Edition_Beta_1.7.3>
- <https://minecraft.fandom.com/wiki/Java_Edition_Beta_1.8>
- <https://minecraft.fandom.com/wiki/Breaking>
- <https://www.mcpk.wiki/wiki/Vertical_Movement_Formulas>
- <https://minecraft.fandom.com/wiki/Player>
- <https://minecraft-archive.fandom.com/wiki/Armor>
- <https://wiki.retromc.org/B1.7.3_entity_list>
- <https://minecraft.fandom.com/wiki/Inventory>

Portes de voxel para hardware pequeno:

- <https://gbatemp.net/review/anbernic-rg-nano.2292/>
- <https://docs.luanti.org/for-engine-devs/nmpr/>
- <https://github.com/fogleman/Craft>
- <https://github.com/ClassiCube/ClassiCube>
- <https://www.classicube.net/download/wii>
- <https://www.vintagestory.at/sysrequirements/>
- <https://zeux.io/2017/03/27/voxel-terrain-storage/>
- <https://0fps.net/2018/02/21/voxel-lighting/>
- <https://0fps.net/2018/03/03/a-level-of-detail-method-for-blocky-voxels/>
- <https://thenumb.at/Voxel-Meshing-in-Exile/>

# Hardening pós-auditoria — movimento de mob, formas parciais e gate de medição

> Fase de correção de débitos, sem feature nova. A auditoria SwedenMC vs
> MineNano está encerrada; este documento registra o que foi corrigido, qual
> teste sustenta cada correção, e o que falta para o gate fechar. Nada de
> FLEE, knockback, pathfinding, mob-vs-mob, espécies novas, agricultura,
> sobrevivência ou áudio procedural foi adicionado.

## 0. Ponto de partida (para o registro não mentir)

Quando esta passagem começou, a árvore de trabalho **já** tinha o movimento por
eixo e a clearance por caixas de forma em `src/game/mobs.[ch]` (módulo
recriado depois do commit que o removeu, ainda não commitado), e o texto da
auditoria ainda listava os dois como débito aberto. O que faltava era
cobertura: nenhum teste exercitava deslize, laje, escada, cerca, canto,
corredor ou teto baixo, e nada provava que o callback do jogo
(`game_mob_box_free`) lia a geometria como o módulo prometia. Esta passagem
adiciona essa cobertura, o instrumento de aparelho e a correção do registro —
não reescreve o comportamento que já estava lá.

## 1. Movimento do mob — resolução por eixo (FEITO)

O débito do §3 da auditoria era: *um mob bloqueado na diagonal parava inteiro
no frame do impacto*.

O movimento agora resolve cada eixo separadamente, na ordem X → Z, cada um
com a sua própria tentativa de subida:

```text
movimento desejado (dx, dz)
      ↓
tenta X  →  bloqueou?  →  tenta um degrau (lift de 0.125/0.25/0.5/0.75/1.0)
      ↓
tenta Z  →  bloqueou?  →  tenta um degrau
      ↓
moved = 1 se QUALQUER eixo andou (um deslize conta como movimento)
```

- `mob_move_horizontal` (`src/game/mobs.c:266`) é o resolvedor por eixo.
- `mob_try_axis` (`:233`) move a caixa inteira; `mob_try_step_up` (`:244`)
  sobe no máximo uma vez por frame, então uma caminhada diagonal não escala
  dois blocos num passo.
- `MOB_STEP_LIFTS` (`:227`) tenta o degrau mais baixo primeiro, o que é o que
  faz uma laje custar meio bloco em vez de um.
- Um corpo que **só deslizou** não foi bloqueado: o `WANDER` não sorteia
  direção nova nesse caso (só quando nenhum eixo andou).

**Evidência.** `tests/test_mob_shapes.c`:

| caso | cena | o que afirma |
|---|---|---|
| parede + diagonal | parede em `x == 5` (4 de altura), corpo em rota 45° | a caixa nunca entra na parede e **z anda > 3 blocos**: deslizou |
| parede viva | `tests/test_game.c:1637` — parede real no mundo, porco com rumo travado | o corpo pressiona a parede (`x - hw > 11,4`) e anda > 1,5 em z |

## 2. Formas parciais na colisão do mob (FEITO)

O débito era: *a caixa do mob lia forma parcial como cubo cheio*.

O módulo aceita um teste de clearance exato
(`MobBoxFn`/`MobTerrain.box_free`, `src/game/mobs.h:82-91`), e o jogo liga o
teste ao mundo vivo em `game_mob_box_free` (`src/game/game.c:1328`), com a
mesma regra do jogador:

- só células **sólidas** entram na conta — a tocha continua atravessável
  porque não tem flag de sólido;
- cubo cheio bloqueia a célula inteira; forma parcial bloqueia **as caixas
  que `src/game/shapes.c` devolve**;
- célula não carregada ou fora do mundo bloqueia (mob nunca entra em chunk
  que não existe);
- o span vertical encolhe 0,02 (o mesmo ajuste do jogador) para um corpo
  apoiado exatamente numa superfície ler limpo, e o pouso é resolvido por
  bisseção (`mob_landing_feet`, `src/game/mobs.c:296`) em vez de snap na
  célula.
- O spawner usa o mesmo teste (`src/game/mobs.c:193`), então um corpo não
  nasce dentro de geometria.

**Evidência.** `tests/test_mob_shapes.c` (mundo sintético com a tabela real de
shapes; `mobs.c + shapes.c`, sem mundo/save/renderer):

| caso | cena | o que afirma |
|---|---|---|
| degrau | bloco cheio em `x >= 5` | sobe 1,0 e continua andando |
| laje inferior | `BLOCK_SLAB` meta 0 | sobe **0,5** e anda em cima dela — não 1,0 |
| laje superior | mesmo id, meta `0x8` | sobe **1,0**: o metadado move a geometria e o corpo obedece |
| escada | `WOOD_STAIRS` virada para +X | dois meios-degraus: 1,5 na laje de baixo, 2,0 no degrau |
| canto | paredes em `x == 8` e `z == 9` | nunca entra em nenhum dos dois planos e chega no canto |
| corredor estreito | vão de 1,0 entre `z == 4` e `z == 6` | zumbi (0,6) e porco (0,9) atravessam o corredor |
| teto baixo | teto em `y == 3` sobre o degrau | subida que não cabe é **recusada**; sem o teto, o mesmo degrau é subido |
| vão de 1 célula | teto em `y == 2` num corredor | corpo de 1,9 é barrado fora da entrada e nunca é comprimido no teto |
| cerca | poste + duas barras | cai por cima do poste, **atravessa** o canto aberto da célula |
| tocha | `SHAPE_KIND_TORCH` (não-sólida) | não sustenta nada: o corpo cai até o chão |

**Evidência ponta-a-ponta (wiring vivo).** `tests/test_game.c:1589` solta um
porco sobre uma laje, um bloco de pedra e uma tocha e exige o repouso em
`y+0.5`, `y+1` e no chão, respectivamente; `:1637` é o deslize na parede real.

**Uma nuance registrada, sem maquiagem.** O teste barato do spawner exige que
a célula acima dos pés seja passável; isso já rejeita a *célula* de uma forma
parcial antes de o teste de caixa entrar. O teste de caixa do spawner
continua valendo para a altura do corpo (o vão de 1 célula do caso acima), e
é isso que o teste afirma — não "forma parcial muda o spawn".

## 3. Medição no aparelho (PENDENTE — harness pronto)

O gate pede uma medição no RG Nano: RAM, frame time, pior frame, FPS, 8/16/24
mobs, drops simultâneos, inventário aberto e tempo de spawn. **O aparelho não
esteve disponível nesta passagem; nada aqui foi medido no Nano.** O que existe
é o instrumento e o procedimento:

- harness: `tests/device_hardening.c`;
- build ARM estático (mesmo ABI do binário que embarca):
  `bash scripts/build-device-hardening.sh` →
  `build/tests/device_hardening_arm` (ELF32 ARM, estático, sem `PT_INTERP`);
- o harness mede, por configuração: frame médio, **p95**, **pior frame**,
  FPS, RSS no início e no fim, e a contagem viva de mobs/drops ao final — sete
  braços: `idle`, `inventário aberto`, `64 drops`, `8/16/24 mobs`,
  `24 mobs + 64 drops`. Mede também o tempo até o primeiro spawn (frames,
  segundos simulados, ms de parede) e o tempo de "world ready" antes do
  primeiro frame.

### 3.1 Runbook no aparelho

```sh
# 1. copie para o aparelho, junto do atlas que o jogo embarca
#    build/tests/device_hardening_arm
#    assets/minenano-atlas.ppm
# 2. no shell do aparelho
chmod +x device_hardening_arm
export MINENANO_SAVE_DIR=/tmp/minenano-hardening
mkdir -p "$MINENANO_SAVE_DIR"
# 3. 120 quadros por braço na resolução real (240), e uma vez em 160
./device_hardening_arm minenano-atlas.ppm 120 240 | tee hardening-240.txt
./device_hardening_arm minenano-atlas.ppm 120 160 | tee hardening-160.txt
```

A primeira linha deve dizer `present source: real /dev/fb0 (...)`. Se disser
`falling back to the simulated present`, o `/dev/fb0` não abriu e o número
**não** é de aparelho; registre assim mesmo. `RAM` só aparece em Linux
(`/proc/self/statm`); em qualquer outra plataforma sai `0` e deve ser anotado
como "indisponível", nunca como zero.

### 3.2 Folha de registro

```text
firmware / OS:                 ______________________
data:                          ______________________
render size:                   ______________________
fps limit:                     ______________________
world ready (ms):              ______________________
primeiro spawn (frames / s):   ______________________

braço                    mean ms   p95 ms   pior ms   FPS    RSS inicio   RSS fim   mobs   drops
idle                     ________  _______  ________  _____  __________   ________  ____   _____
inventario aberto        ________  _______  ________  _____  __________   ________  ____   _____
64 drops                 ________  _______  ________  _____  __________   ________  ____   _____
8 mobs                   ________  _______  ________  _____  __________   ________  ____   _____
16 mobs                  ________  _______  ________  _____  __________   ________  ____   _____
24 mobs                  ________  _______  ________  _____  __________   ________  ____   _____
24 mobs + 64 drops       ________  _______  ________  _____  __________   ________  ____   _____
```

### 3.3 Baseline de host (NÃO é medição de aparelho)

O harness também roda no host (present simulado), o que serve para comparar
ordens de grandeza e para provar que o instrumento funciona. Windows 11,
zig 0.13.0, `-O2`, 240x240, 60 quadros por braço, presente simulado:

```text
world ready: 1348.2 ms (before arena staging)

arm                  | mobs | drops |  inv |  mean ms |   p95 ms |   worst |     FPS
idle                 |    0 |     0 |    0 |    15.56 |    15.81 |   16.49 |    64.3
inventory open       |    0 |     0 |    1 |    18.04 |    25.46 |   26.33 |    55.4
64 drops             |    0 |    64 |    0 |    19.36 |    26.62 |   28.14 |    51.7
8 mobs               |    8 |     0 |    0 |    20.65 |    26.51 |   27.41 |    48.4
16 mobs              |   16 |     0 |    0 |    21.08 |    25.99 |   27.18 |    47.4
24 mobs              |   24 |     0 |    0 |    22.62 |    27.54 |   28.50 |    44.2
24 mobs + 64 drops   |   24 |    64 |    0 |    22.18 |    26.84 |   30.25 |    45.1
first mob spawn: 81 frames, 4.1 s simulated, 0.1 ms wall (alive 1)
```

Leitura: os braços com mobs ficam **dentro da variação** do `idle` (o custo de
simulação é microssegundos, como o `SYSTEM_COST_REPORT.md` já dizia) e o que
pesa é o presente simulado + o desenho, comuns a todos os braços. Nada disso
autoriza cap de mob/drop: só o aparelho autoriza, e ele ainda não falou.

### 3.4 Travessias no aparelho (roteiro de streaming)

Com o jogo (`dist/minenano.opk`) e o overlay ligado (START → `PERF OVERLAY`),
andar cada perna abaixo e anotar por travessia: pausa do banner `LOADING`
em segundos (cronômetro), `P95`, `LD pendentes`, `RAM`, `STALL` e dano
(esperado: zero). Se aparecer `F` com causa (`RD`/`WR`/`GEN`) na linha `LD`,
é falha definitiva estacionada — anotar e seguir o roteiro de recuperação
(afastar-se andando, voltar; sem teleporte).

```text
perna                          pausa LOADING   P95    LD máx   RAM     dano
+X e volta                        ______s   ______  ______  ______  ______
+Z e volta                        ______s   ______  ______  ______  ______
-Z e volta                        ______s   ______  ______  ______  ______
diagonal no canto                 ______s   ______  ______  ______  ______
strafe lateral                    ______s   ______  ______  ______  ______
queda legítima cruzando borda     ______s   ______  ______  ______  ______
relevo / caverna / precipício     ______s   ______  ______  ______  ______
barco cruzando                    ______s   ______  ______  ______  ______
carrinho cruzando                 ______s   ______  ______  ______  ______
revisita (chunk já visitado)      ______s   ______  ______  ______  ______
```

Números de referência do host para o mesmo corpus (NÃO são metas do
aparelho): `docs/PERF_BASELINE.md` — holds zero em todos os eixos após a
centralização no jogador, `req→pronto` pior 8 passos, sim p95 centésimos
de ms, render p95 ~10 ms no host.

## 4. Áudio (SEM MUDANÇA)

`SOUND OFF` continua o padrão (`game->settings.sound = 0`,
`src/game/save.c:984`; o toggle dos menus é a única forma de ligar qualquer
coisa). Nenhum beeper procedural foi reintroduzido — os buffers sintetizados
que já existiam seguem atrás do toggle, desligados por padrão. O próximo
experimento de áudio, se houver, é com **samples reais, curtos, baratos e de
licença adequada**; se a qualidade não for claramente melhor, `SEM SOM`
continua sendo a resposta.

## 5. Crafting / inventário (SEM MUDANÇA)

Nenhuma linha de arquitetura de crafting ou inventário foi tocada. A lista de
UX segue a mesma (ícone canônico em todo craftável, inventário real como aba
principal, catálogo como aba separada, stacks, seleção, quick transfer,
integração com a hotbar) — é o próximo passo, não desta fase.

## 6. Gate — estado

| critério | estado | evidência |
|---|---|---|
| testes verdes | **PASS** | `tests/run.ps1` (fast) exit 0 em **253,4 s**; `tests/run.ps1 -Deep` exit 0 em **591,7 s**, com os 17 testes paralelos todos `[ok]` (§6.1) |
| sem regressão | **PASS** | os dois tiers acima, na mesma árvore, sem gate vermelho |
| movimento de mob corrigido | **PASS** | §1 (módulo + wiring vivo) |
| formas relevantes corrigidas | **PASS** | §2 (10 casos, com a tabela de shapes real) |
| medição no hardware alvo registrada | **PENDENTE** | §3: harness construído e cross-compilado, aparelho não disponível |

**Conclusão honesta:** a fase de correção está fechada; o gate **não** está,
porque a única linha que falta é a medição no aparelho. Nenhum cap de mob ou
drop foi inventado a partir do host, e nenhuma feature nova foi aberta. Quando
a folha da §3.2 voltar preenchida, o gate fecha e a próxima feature grande
pode começar.

### 6.1 Registro dos tiers

| tier | comando | resultado |
|---|---|---|
| fast | `pwsh -NoProfile -ExecutionPolicy Bypass -File tests/run.ps1` | exit 0, `suite (fast) passed in 253,4 s` |
| deep | `pwsh -NoProfile -ExecutionPolicy Bypass -File tests/run.ps1 -Deep` | exit 0, `suite (deep) passed in 591,7 s`, `[deep] 17 test(s) finished in 307,8s`, todos `[ok]` |

Nesta árvore, o tier deep incluiu o `test_game` alterado (**112,2 s**, `[ok]`)
com os dois casos novos de colisão de mob, e os gates vizinhos
(`test_lod2` 295,1 s, `lod1_reach_census` 176,5 s,
`test_worldgen_integrity` 148,4 s, `playtest_session` 18,8 s) fecharam sem
regressão.

O `-Audit` (instrumentos de relatório) não foi rodado inteiro nesta passagem:
a ligação do harness novo contra o arquivo `libminenano_testing.a` foi
verificada à mão, com o mesmo comando do tier, e a execução de host acima é a
mesma que o tier faria.

O log completo de cada tier fica em `build/tests/gate-quick.log` e
`build/tests/gate-deep.log` na árvore que rodou a fase.

## 7. O que mudou, em uma lista

1. `tests/test_mob_shapes.c` — **novo**: 10 casos de movimento × geometria
   parcial contra a tabela real de shapes;
2. `tests/test_game.c` — colisão de mob ponta-a-ponta (laje/pedra/tocha) e
   deslize numa parede do mundo vivo;
3. `tests/device_hardening.c` + `scripts/build-device-hardening.sh` —
   **novos**: o instrumento de aparelho da §3;
4. `tests/run.ps1` / `tests/run.sh` — o teste novo entra no tier rápido; o
   harness de aparelho entra no tier `-Audit` como smoke de host (um
   instrumento que só cross-compila apodrece);
5. `tests/run.sh` — a linha de link do `test_game` não incluía `shapes.c`
   (`undefined symbol: shape_boxes` no alvo Linux); corrigido enquanto o
   teste novo era ligado;
6. `docs/LIMITATIONS.md` e `docs/SWEDENMC_AUDIT.md` — débitos fechados e a
   lacuna de medição declarada.

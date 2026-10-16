# Passe de mecânicas: fidelidade ao Beta 1.7.3

Este passe aproxima quatro mecânicas já implementadas do comportamento da era
e documenta a quinta (o baú de 27 slots), que ficou de fora de propósito. Vem
do item "Mecânicas presentes, mas abaixo da era" de `docs/UI_VISUAL_PASS.md`.
Não toca o gerador (`src/game/worldgen.c`) nem a versão de geração.

Teste novo: `tests/test_mechanics_pass.c` (suíte rápida). Bench de fogo:
`tests/fire_budget_bench.c` (relatório, rodado com `-Audit`).

## 1. Pistão em cadeia

**Antes:** o braço empurrava um bloco. Pistão sem bloco na frente só estendia.

**Depois** (`src/game/game.c`, `game_piston_power_update`):

* Até **12 blocos** em linha andam uma casa juntos; a cabeça ocupa a casa
  liberada. Um 13º bloco na linha, ou um bloco imóvel em qualquer ponto da
  linha, recusa a extensão inteira (o braço não sai, nada se move).
* Imóveis: bedrock, obsidiana, baú, fornalha (acesa ou não), dispensador,
  spawner, cabeça de pistão, bloco em movimento, baú trancado, cama, portas
  de madeira e de ferro. Um corpo de pistão **recolhido** pode fazer parte da
  cadeia; um estendido não (é ancorado pelo braço).
* Pistão grudento (sticky): ao recolher, puxa **um** bloco (o que estiver logo
  após a cabeça) de volta para a casa da cabeça. O resto da linha fica.

**Limite de 12:** é a regra da era (o `PISTON_PUSH_LIMIT` no código). Os
números exatos do Beta vêm da memória da implementação e não foram conferidos
em fonte nesta sessão; ver "Limites deste passe".

**Testes:** `test_piston_chain` — 12 empurrados, 13 recusados, cada imóvel
recusa, pistão recolhido na cadeia, sticky puxa um bloco.

## 2. Fogo

**Antes:** seis colunas aleatórias por lote numa janela 25x25; cada coluna
varrida de cima a baixo. Cada fogo era visitado em média uma vez a cada
~100 lotes (~10 s), então incêndio em floresta era lento e as regras
(idade, queima, propagação) quase nunca rodavam.

**Depois** (`src/game/world_sim.c`):

* **Registro de fogos vivos** (até 256). Cada fogo é visitado em rodízio:
  no máximo **12 visitas por lote**, então o custo por lote é limitado.
  Fogos que o registro não conhece (vindos de um save) são achados por duas
  colunas sorteadas por lote. Entradas obsoletas saem sozinhas na visita.
* **Cadência:** um fogo age a cada **20 lotes** (~2 s a 30 fps com um lote a
  cada três frames; a era age a cada 30–40 ticks, 1,5–2 s). Com mais de 12
  fogos, o período de visita passa a ser `ceil(n/12)` lotes e a chance de
  agir por visita é `período/20`, limitada a 1.
* **Taxas de queima por material** (`fire_rates`): cada material tem
  "encorajamento" (quanto alimenta o fogo vizinho) e "captura" (quão fácil
  pega). Madeira 5/5, tronco incluído; tábuas, cercas, escadas, portas de
  madeira, placas, alçapão, escada de mão e teia 5/20; folhas 30/60;
  lã 30/60; estante 30/20; TNT 15/100; grama alta, planta morta, muda,
  plantação 60/100. Materiais que não queimam ficam fora.
* **Por fogo, por ação:** apaga com água vizinha ou com chuva a céu aberto
  (exceto sobre netherrack); envelhece; sem nada para comer morre na hora se
  o chão não é sólido, ou depois da idade 3; com idade máxima sobre chão não
  inflamável morre 1 vez em 4; tenta acender os seis vizinhos (rolagens de
  300 nos lados, 250 em cima e embaixo) e espalha na caixa 3x6x3 em volta,
  com mais chance quanto mais alto. Fogo em netherrack nunca apaga.
* **TNT** tocado pelo fogo é aceso (fusível de 4 s), não consumido.
* Lava, isqueiro e raio registram o fogo que criam no registro.

**Orçamento** (`tests/fire_budget_bench.c`, uma rodada por configuração,
600 lotes cada, microssegundos por lote de `world_sim_tick` inteiro, que
inclui grama, plantas, fluidos e circuito):

| fogos vivos | antes (HEAD) | depois |
|---:|---:|---:|
| 0   | 31,7 | 40,0 |
| 1   | 30,0 | 56,7 |
| 12  | 28,3 | 53,3 |
| 64  | 30,0 | 55,0 |
| 256 | 28,3 | 81,7 |

Leitura: o piso (~30 µs) é o resto do lote. O fogo custa ~15 µs com um
fogo e ~50 µs com 256, e o custo cresce mas segue limitado pelas 12 visitas.
O salto de 0 para 1 fogo (~16 µs) e o piso de 40 µs no bench novo vêm do
registro e da descoberta de duas colunas; o bench é uma rodada só, com
variação de poucos µs entre rodadas. O cenário é fogo sobre netherrack (não
se espalha, pior caso de visitas) em janela sem outros pontos quentes.

**Testes:** `test_fire` — uma parede de lã vira fogo e some (cresce e come a
parede), fogo sem comida na pedra morre, fogo em netherrack persiste, TNT
tocado acende, água apaga.

## 3. Cama obstruída

**Regra:** dormir de noite exige as **duas casas acima da cama** livres de
sólido. Com uma casa sólida em cima, o toast é **BED OBSTRUCTED**, o relógio
não anda, a vida não sobe e a cama ainda define o spawn (igual à recusa por
monstro). De dia a regra não se aplica: a cama só define o spawn. Plantas
(não sólidas) não obstruem.

Ordem das checagens em `use_bed`: obstruída primeiro, depois monstros perto,
depois dormir.

**Teste:** `test_bed_obstructed`. A cama fica a duas casas do jogador para o
raio de mira passar por baixo do teto e atingir o topo da cama (com o jogador
ao lado, o teto recebe o clique).

## 4. Dano por esmagamento (decisão deste passe)

**Antes:** areia ou cascalho caindo sobre a cabeça do jogador ou de um mob
passavam pelo corpo e viravam bloco no lugar, sufocando.

**Depois** (`falling_crush`, `src/game/game.c`): quando o piso do bloco em
queda cruza a cabeça (1,80 m) de um jogador ou de um mob, o bloco causa
**ceil(blocos caídos)** meio-coração, entre 1 e **10** (`FALL_CRUSH_MAX`), e se
transforma no item no pé da vítima. Criativo não toma dano. Sem alvo, o bloco
pousa como antes.

**Sobre a era:** não consegui confirmar nesta sessão, em fonte, o dano que o
Beta 1.7.3 aplica a blocos caindo. A regra acima é uma **escolha do MineNano**,
não um comportamento verificado do Beta. A nota anterior do código afirmava
que o Beta não dá dano; essa afirmação não estava confirmada e foi removida.

**Testes:** `test_crush` — dano de pouca queda vs. muita queda, bloco vira item
(não funde no corpo), criativo sem dano, porco atingido.

## 5. Baú de 27 slots: não feito

Motivo, de forma objetiva:

* **Formato de save.** O bloco de baús é gravado como memória bruta
  (`read_bytes`/`write_bytes` de `sizeof(game->chests)`, `src/game/save.c`).
  Aumentar `CHEST_SLOT_COUNT` muda o tamanho do registro de baú e desloca
  todos os campos gravados depois dele (armadura, cama, dispensadores). Isso
  quebra a leitura de **todo save existente**, não só dos baús.
* **Correção exige seção nova.** Seria preciso um formato versionado para o
  tail, lendo os registros antigos de 18 slots e ampliando-os. Isso é um
  passe próprio, com teste de migração de um save real antigo, e não cabe
  neste passe com segurança.
* **Painel.** O painel já usa 9 colunas; 27 cabe em 3 linhas. O duplo, com
  54, pede 6 linhas e o painel de 240x240 teria de apertar o inventário do
  jogador abaixo. Não há como verificar isso no aparelho (o RG Nano segue NOT
  VERIFIED para este painel).

Por isso o baú fica com 18 slots, e a discrepância continua registrada em
`docs/LIMITATIONS.md`.

## Constantes da era usadas sem verificação em fonte

Os valores de queima por material, as rolagens de propagação (300/250), a
idade máxima do fogo (15, morte com idade acima de 3), a regra de 1 em 4 e
o limite de 12 do pistão vêm da memória da implementação do Beta, não de uma
fonte consultada nesta sessão. Se forem conferidos depois, os valores vivem
em `fire_rates`, `fire_burn_one` e `PISTON_PUSH_LIMIT`.

## Verificação

* `tests/run.ps1` (rápida): passa, 56 execuções.
* `tests/run.ps1 -Deep`: passa, 75 execuções.
* `tests/run.ps1 -Audit` inclui `fire_budget_bench` (relatório, não gateia).
* Aparelho RG Nano: NOT VERIFIED para estas mudanças.

## Limites deste passe

* Números do pistão e do fogo vêm da memória da era, sem conferência em fonte.
* Dano por esmagamento é uma regra do MineNano, não do Beta.
* O bench de fogo é de host, um cenário e uma rodada por configuração.
* Baú de 27 slots: não feito (motivos acima).

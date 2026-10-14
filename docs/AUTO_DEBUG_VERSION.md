# MineNano Auto Debug Version — build autônoma de diagnóstico

Build **separada**, instalada como OPK próprio (`dist/minenano-autodebug.opk`,
entrada `MineNano Auto Debug Version` no launcher). Ela não é o jogo com um
overlay de debug: é um executável de diagnóstico que, ao ser iniciado, roda um
fluxo fechado — verifica o ambiente, cria um mundo isolado, executa a bateria,
coleta métricas, tira screenshots, escreve o relatório e **termina sozinha**,
sem exigir nenhuma tecla.

Estado desta versão: bateria completa no host (fast/deep), build ARM e OPK
verificados. **Nada de hardware foi medido** — ver §11.

---

## 1. Os dois mecanismos

O requisito central é ter dois mecanismos independentes, e o código reflete
essa separação em dois arquivos de responsabilidade:

| Mecanismo | Onde | O que faz |
|---|---|---|
| **Autopiloto de testes** | `src/game/autodebug.c` (máquina de estados, `ad_tick`) | Produz palavras de input (`held`/`pressed`) e chama `game_update` + `game_load_progress` — o caminho real de um jogador, não uma simulação paralela |
| **Coletor de evidências** | `src/game/autodebug.c` (escritores incrementais, `ad_write_png`) | Métricas, CSVs, relatórios, manifesto e PNGs na pasta persistente da execução |

O autopiloto **nunca** escreve a posição do jogador, nunca marca uma seção como
pronta, nunca desativa o gate de colisão e nunca chama uma função "de teste" do
jogo. A única escrita no mundo fora do caminho de input é a fixture
registrada (`ad_fixture_edit`), que vai para `events.csv` com coordenadas — um
leitor consegue separar uma fixture deliberada de um salto inexplicado.

Isso é o que torna a bateria útil: movimento, colisão, streaming, mineração,
inventário e persistência que ela exercita são os mesmos do jogo.

### 1.1 Como o input é produzido

`ad_tick(ad, game, held, pressed, do_update)` faz, por frame:

1. `game_update(game, held, pressed, 1/60)` — quando `do_update`;
2. `game_load_progress(game)` **e** o mesmo catch-up de 2 seções extra que
   `src/main.c` usa enquanto o jogador está andando;
3. `ad_observe(...)` com o tempo medido de simulação e de streaming.

`held`/`pressed` são os mesmos bits que `rg_nano_input_map` produz
(`INPUT_FORWARD`, `INPUT_INVENTORY`, `INPUT_MENU_CONFIRM`, `INPUT_CRAFT`, ...).
A mira é obtida com `INPUT_LOOK_LEFT`/`INPUT_LOOK_RIGHT` num laço fechado
(`ad_steer`), nunca escrevendo `game->yaw`.

### 1.2 O que o autopiloto mede

O intervalo de frame é medido **na entrada de `autodebug_frame`** (delta entre
frames consecutivos), não o passo nominal: a versão anterior publicava
`dt × 1e6` e imprimia 16,67 ms para todo frame de toda execução. Junto com ele
o engine acumula, separadamente e por frame:

* `sim` = tempo dentro de `game_update`;
* `stream` = tempo dentro de `game_load_progress`;
* `render` = tempo dentro de `voxel_renderer_draw` + faixa de diagnóstico.

Os percentis (p50/p90/p95/p99/max) são calculados sobre um anel de 1024
intervalos medidos, com `qsort` no fim do cenário — exatos enquanto o cenário
couber no anel, e todos os orçamentos caem nele.

---

## 2. Isolamento: a build nunca toca os saves normais

Dois mecanismos, os dois verificados por teste automatizado:

1. **Sandbox antes da primeira resolução de diretório.**
   `autodebug_prepare()` roda antes de qualquer chamada que resolva o diretório
   de save (`game_save_dir()` é lazy e memoriza a primeira resposta). Ele
   descobre uma base persistente e escreve a variável `MINENANO_SAVE_DIR` para
   `<base>/MINENANO_AUTO_DEBUG/runs/<run_id>/world`, de modo que o manifesto
   (`world.dat`) e os `r.<x>.<z>.mnr` nascem dentro do sandbox. As *settings*
   também: a execução começa em defaults, o que é o comportamento desejado para
   reprodutibilidade.

2. **Guarda de caminho, reavaliada a cada passo destrutivo.** `ad_guard_dir()`
   exige as **duas** condições: o caminho contém o namespace
   `MINENANO_AUTO_DEBUG`/ **e** está sob o diretório da execução atual. Só o
   prefixo aceitaria uma execução irmã; só o marcador aceitaria o sandbox de
   outra pessoa. Se a prova falhar, o cenário aborta e o relatório registra o
   motivo — nada é escrito.

**Descoberta da base** (primeiro candidato que passa por criação + escrita de
teste + piso de espaço livre de 8 MiB + criação do namespace):

| Ordem | Linux (aparelho) | Windows/outros |
|---|---|---|
| 1 | `$MINENANO_AUTO_DEBUG_DIR` | `$MINENANO_AUTO_DEBUG_DIR` |
| 2 | `/media/sdcard`, `/mnt/sdcard`, `/media/mmcblk0p1`, `/mnt/mmcblk0p1`, `/media/sdcard0`, `/media/sdcard1` | `$USERPROFILE` |
| 3 | `$HOME` | diretório de trabalho atual |
| 4 | diretório de trabalho atual | — |

Destinos de sistema (`/tmp`, `/dev`, `/proc`, `/sys`, `/run`, `/usr`, `/var/tmp`)
são recusados: os artefatos têm de sobreviver ao processo. **Qual desses
diretórios existe e é gravável em cada firmware do RG Nano é `NOT VERIFIED`** —
sem aparelho, isso não foi comprovado (§11).

A verificação automatizada disso é o `tests/test_autodebug.c`: ele **planta um
"save normal" de isca** (um `world.dat` e um `r.0.0.mnr` com conteúdo conhecido),
aponta `MINENANO_SAVE_DIR` para ele, roda a bateria inteira e, no fim, exige que
os dois arquivos continuem **byte a byte idênticos** e que o diretório de save
que o jogo resolveu esteja dentro do sandbox.

### 2.1 Escapatória para quem abriu a entrada errada

`MINENANO_AUTO_DEBUG_OFF=1` faz a build de diagnóstico se comportar como um
início normal em vez de rodar a bateria. Sem a variável (o padrão no aparelho) a
bateria sempre roda, que é o que o lançamento pelo launcher deve fazer.

---

## 3. Máquina de estados e tabela de cenários

Treze cenários, cada um dono de um estado (alguns compartilham), com
orçamento em **frames** (não em segundos: um frame avança o streaming por um
número limitado de seções, então o custo de um deslocamento de janela é
comparável no host e no aparelho). O contador do orçamento é incrementado na
fronteira do frame (`state_watchdog`), não dentro de `ad_tick` — um estado que
espera o mundo devolver o quadro sem tickar, e um orçamento contado só em ticks
deixaria esse estado girar para sempre (foi exatamente o que aconteceu com o
cenário 09 até essa correção).

| # | Cenário | Estado | Orçamento | O que exercita |
|---|---|---|---:|---|
| 00 | `PREFLIGHT` | `AD_PREFLIGHT` | 8 | Ambiente, resolução, RSS inicial, prova de isolamento |
| 01 | `BOOT_BASELINE` | `AD_BOOT_BASELINE` | 9000 | `game_new_world` → primeira janela READY; startup; 60 frames estáveis |
| 02 | `WORLD_GENERATION` | `AD_WORLD_GENERATION` | 9000 | Deslocamento de janela para longe e medição de geração |
| 03 | `TRAVERSAL_DIRECTIONS` | `AD_TRAVERSAL_TESTS` | 6000 | Seis pernas: 4 cardeais + 2 diagonais, com captura por perna |
| 04 | `ZIGZAG_STOP_RESUME` | `AD_TRAVERSAL_TESTS` | 6000 | Andar, parar, retomar, cruzar fronteira, inverter 180° |
| 05 | `REVISIT_MEMORY` | `AD_REVISIT_TESTS` | 1800 | Três voltas de ida-e-volta, marcador intacto, bytes residentes e RSS |
| 06 | `STREAM_PRESSURE` | `AD_STREAM_PRESSURE` | 4000 | Demanda contínua de streaming com iluminação ligada |
| 07 | `ENTITIES_ITEMS` | `AD_ENTITY_TESTS` | 900 | Drops vivos pelo caminho real (`game_spawn_item`), save/load com o pool |
| 08 | `INVENTORY_CRAFT` | `AD_INVENTORY_TESTS` | 600 | Verbos de painel por botões; mineração real; pool intacto após save/load |
| 09 | `STORAGE_FAULTS` | `AD_STORAGE_TESTS` | 9000 | Round trip real + 4 provas de falha (ver §5) |
| 10 | `COMBINED_LOAD` | `AD_COMBINED_LOAD` | 2500 | Geração + travessia + entidades + itens + iluminação + persistência ao mesmo tempo |
| 11 | `SOAK_X3` | `AD_SOAK_TESTS` | 7200 | Três voltas iguais com edição e save por volta; detecção de crescimento |
| 12 | `FINALIZE` | `AD_FINALIZE` | 16 | Invariantes finais, save final, resumos, manifesto e fechamento |

Cenário que estoura o orçamento é `FAIL` com `note` dizendo qual orçamento
acabou. Isso é deliberado: é um achado (a máquina não terminou a sequência nos
frames que recebeu), não um incômodo a ser escondido com números maiores.

Estados de execução: `OFF → PREFLIGHT → CREATE_SANDBOX → BOOT_BASELINE →
WORLD_GENERATION → TRAVERSAL_TESTS → REVISIT_TESTS → STREAM_PRESSURE →
ENTITY_TESTS → INVENTORY_TESTS → STORAGE_TESTS → COMBINED_LOAD → SOAK_TESTS →
FINALIZE → COMPLETE|FAILED`. Um erro duro chama `ad_abort()` e fecha o
relatório no estado `FAILED`, com o motivo.

---

## 4. Captura de tela: por que não a cada frame

A política é explícita e conservadora, porque o aparelho tem ~64 MB:

* captura **nos pontos nomeados** (um por marco: cada perna de travessia, cada
  boot, cada painel) e **em frames anormais**;
* limite de **24 capturas de cena** e **6 capturas de evento** por execução;
* **no máximo 6 por cenário** e **uma por tag**: a primeira versão tirava a
  mesma imagem do painel de inventário em cinco frames seguidos e gastava 10
  dos 24 espaços antes do cenário 09 — os cenários finais ficavam sem captura
  nenhuma, inclusive o frame final.

Formato: PNG `truecolour` 8 bits cujo IDAT é um stream zlib de blocos deflate
**armazenados** (não há compressor na árvore e adicionar um só para screenshots
seria uma dependência grande para um artefato de diagnóstico). Troca
documentada: ~173 KiB por imagem a 240×240 em vez de ~20 KiB, e todo
visualizador abre. Uma faixa de diagnóstico de 4 linhas entra no topo do quadro
quando o frame pediu banner, para que a captura carregue sua própria
procedência (`TEST nn/12 <nome> RUNNING`, ms do frame, `Q` pendente, `A` idade,
`ERR`, RSS).

### 4.1 Contrato de captura (auditoria run_0002, formato 3)

A execução `run_0002-20241002T173624` aprovou 13/13 no funcional mas
arquivou evidência visual incorreta: `001-00-first-frame.png` (evento
`CREATE_SANDBOX`) mostrava o overlay `TEST 12/12 FINALIZE RUNNING`,
`014-08-inventory.png` e `015-08-craft-pane.png` mostravam a tela de
loading em vez dos painéis, e `016-04-zigzag-reversal.png` mostrava
`TEST 10/12 COMBINED_LOAD RUNNING`. A causa era tripla: o banner era
desenhado com o estado vivo na hora do desenho (não o estado que pediu a
foto), o nome/evento seguia o estado vivo na hora da escrita, e cenas de
UI eram capturadas sem exigir painel aberto sobre mundo READY.

O contrato atual, verificado pelo gate de host (`tests/test_autodebug.c`
com `--render`, 88 verificações):

* o pedido (`ad_request_shot_need`) congela estado, linha de cenário,
  `frame_id` do dispositivo e predicado de prontidão; nome do arquivo,
  estado do evento `SHOT` e faixa embutida no PNG vêm **sempre** desse
  retrato, nunca do estado vivo na hora da captura;
* predicados: `WORLD` (mundo READY, sem menu) para gameplay;
  `INVENTORY`/`CRAFT` exigem ainda painel aberto na aba pedida — sem isso
  a captura espera dentro da janela (`120` frames gameplay, `60` UI) em
  vez de arquivar loading como inventário;
* capturas de UI são ainda **escopadas por fase**: se o roteiro do painel
  avança antes da prontidão, o pedido vira `SHOT_MISSED` (ausência honesta,
  contada em `shots_missed`), nunca uma cena posterior arquivada sob a tag
  anterior;
* `001-00-first-frame` é preservação pré-draw: captura o framebuffer **antes**
  do draw do preflight (a tela de boot que `main.c` pintou), com `predraw=1`
  e estado `PREFLIGHT`;
* `04-zigzag-reversal` é pedida **antes** de fechar o cenário 04 (retrato
  `TRAVERSAL_TESTS`), `10-combined-reversal` sob `COMBINED_LOAD`, e o frame
  final (`12-final`) é descarregado de forma síncrona dentro do finalize
  para que arquivo, contadores, resumos e manifesto fechem sobre o mesmo
  conjunto;
* todo evento `SHOT` carrega `frame=<device> state=<snapshot> scen=<linha>
  scene=<classe confirmada na captura>` (`gameplay`, `inventory-pane`,
  `craft-pane`, `loading`, …), de modo que nome/evento/faixa são auditáveis
  sem decodificar pixels; capturas de UI com `scene=loading` falham o gate
  de propósito.

A execução `run_0002` fica preservada como referência do defeito; novas
baterias físicas só voltam a rodar depois que os testes curtos de host
acima demonstrarem o contrato.

---

## 5. Cenário 09: o que exatamente é testado

O desenho tem de lidar com duas propriedades reais do engine:

* o mundo residente **capturou** seu `save_root` em `world_create()`. Repontar
  `MINENANO_SAVE_DIR` a meio da execução moveria só o manifesto
  (`game_save`/`game_load` resolvem o diretório vivo) enquanto as colunas
  continuariam lendo a raiz capturada. Testar dano em arquivo que o mundo
  medido não lê não prova nada;
* passos destrutivos não podem alcançar o mundo medido.

Por isso o cenário roda no **próprio root da execução** (que já é o sandbox) e
nas **cópias** dos seus arquivos em `fixtures/`:

| Passo | Prova |
|---|---|
| Round trip | `game_set_block` (marcador no chunk do jogador) → `game_save` → alteração em memória → `game_load` → espera a **coluna do jogador** ficar READY → lê o marcador de volta |
| Inventário em disco | `world.dat` e `r.<x>.<z>.mnr` presentes, com tamanho > 0 |
| Arquivo do jogo | Abre a região e lê as 8 seções pela camada de storage (`region_store_*`); ≥ 1 legível é obrigatório |
| Cópia corrompida | Byte 0 do header invertido → `open=CORRUPT` (nunca `OK` com lixo) |
| Raiz vazia | Registro ausente → `read=MISSING` (caminho de regenerar, não de corrupção) |
| Raiz impossível | Diretório inexistente → `open=IO_ERROR` (não pode "dar certo") |
| Verificação final | Janela READY, 0 colunas estacionadas, isolamento ainda intacto |

O bitmask de achados (`findings`) nomeia o que falhou:
`1` round trip, `2` coluna estacionada durante as fixtures, `4` fixture não
aplicável neste host (→ `NOT VERIFIED`), `8` header danificado aceito, `16`
ausente não reportado como `MISSING`, `32` raiz impossível não reportada como
`IO_ERROR`, `64` arquivo escrito pelo jogo ilegível.

**Falhas que um host não consegue injetar** — cartão cheio (`ENOSPC`), montagem
somente-leitura, erro real de escrita — são reportadas `NOT VERIFIED`, nunca
`PASS`. É o caso do passo `chmod` do primeiro desenho, removido porque o Windows
não o tem e porque em root ele não recusa escrita de verdade.

### 5.1 Achado de robustez observado no passo do round trip

Imediatamente após `game_load`, `world_window_progress()` pode responder READY
enquanto o pool **ainda não contém a coluna do jogador**; nesse instante
`world_get_block` devolve "indisponível" (não terreno falso) e
`world_debug_column_state` devolve `-1`. O primeiro quadro seguinte
(`game_update`) ressincroniza a janela para a posição do jogador e a coluna
chega. A bateria passou a esperar a **coluna do jogador**, não apenas o estado
da janela — e o relatório imprime as duas medições (`ready`/`pending`, estado e
seções das duas colunas) para que o número fique registrado.

Isso não altera nenhuma garantia existente: a leitura de uma região incompleta
continua respondendo "indisponível" e o gate de colisão continua segurando o
jogador, que é justamente o contrato de "nenhum dano por dados ausentes". O
comportamento está anotado em `docs/CHUNK_STREAMING_AUDIT.md`.

---

## 6. Formato e estrutura das saídas

```
<base>/MINENANO_AUTO_DEBUG/runs/<run_id>/
  REPORT.txt              relatório completo (seções, cenários, resumo, fechamento)
  SUMMARY.txt             resumo curto (10 linhas) para leitura rápida
  summary.json            o mesmo, legível por máquina
  environment.json        ambiente + itens que dependem do aparelho (NOT VERIFIED)
  scenarios.csv           uma linha por cenário (frames, ms, fases, holds, mobs, itens, nota)
  frames.csv              os 8 piores frames por cenário (substituto limitado de um trace)
  streaming.csv           passos, seções, publicações, relights, erros, idade, fila, esperas por classe
  memory.csv              RSS e bytes residentes por cenário, contagem de entidades
  events.csv              todo evento com timestamp, tipo, estado e detalhe
  traversals.csv          uma linha por perna de travessia
  progress.txt            reescrito a cada cenário (permite saber onde a execução parou)
  MANIFEST.txt            os arquivos acima + screenshots, com tamanho e FNV1A32
  screenshots/*.png       <nnn>-<tag>.png, 240×240 truecolour
  world/                  o mundo isolado (world.dat + r.<x>.<z>.mnr)
  fixtures/               cópias usadas (e danificadas) pelas provas de storage
```

`REPORT.txt` traz, além do corpo por cenário, o resumo que a missão pediu:
`OVERALL STATUS`, `SCENARIOS`, `STARTUP`, `FRAME TIME P95/P99/MAX`, `STREAM
HOLDS`, `MAX QUEUE AGE`, `RSS INITIAL/PEAK/FINAL`, `UNEXPECTED ERRORS`,
`SCREENSHOTS`, `OUTPUT DIRECTORY`, `FRAMES TOTAL`, `SAVE DIR USED` e a linha
`NORMAL SAVES`. Cada linha é escrita com `fflush` imediato: uma execução
interrompida não pode perder em silêncio exatamente os parágrafos que explicam
por que parou.

`MANIFEST.txt` existe para provar que o relatório não mente: ele lista cada
arquivo que **existe no disco** com tamanho e hash (FNV1A32, declarado como
integridade de cópia e não como digest criptográfico). Uma captura que não
chegou não pode ser reivindicada ali.

---

## 7. Contagem de erros: "eventos" não é "erros"

`events.csv` registra **tudo**, inclusive fixtures deliberadas. O resumo conta
separadamente: `UNEXPECTED ERRORS` usa o contador de `ad_log_error` (linhas
`ERROR`), e imprime o total de eventos ao lado para que a diferença fique
visível. A primeira versão dizia "532 erros" quando os 532 eram, na maioria, a
mesma fixture de marcha reaplicada a cada quadro (corrigida: uma fixture por
volta).

### 7.1 Populações de eventos (auditoria run_0002, formato 3)

A execução `run_0002` publicava três totais incompatíveis para o mesmo fato:
`summary.json: 42`, verificação final em `REPORT.txt: 43`, linhas de dados em
`events.csv: 44`. Eram três retratos do mesmo contador em momentos diferentes
(pré-SUMMARY, pós-SUMMARY, pós-VALIDATION), o que a verificação antiga deixava
passar.

Definição atual (um significado por campo, verificado antes do manifesto):

* `events_functional` — tudo até o congelamento no finalize (evidência
  funcional + fixtures + `ADAPT` + `SHOT`/`SHOT_MISSED`);
* `events_terminal = 2` — exatamente `SUMMARY` (este arquivo) + `VALIDATION`;
* `events = events_functional + 2` — total comprometido do arquivo; é o que
  `summary.json`, `environment.json`, `SUMMARY.txt` e `REPORT.txt` imprimem;
* a verificação exige `linhas de events.csv == contadores == functional+1`
  no momento pré-manifesto (só `SUMMARY` já logado) e falha em voz alta em
  qualquer divergência — inclusive `ERROR` de escritor no meio do fechamento.

---

## 8. Métricas: definições e limites honestos

| Métrica | Definição | Limite / ressalva |
|---|---|---|
| `frame ms` | intervalo entre duas entradas consecutivas em `autodebug_frame`, medido | inclui o *sleep* de pacing no aparelho (é o que o jogador sente); no host o laço não dorme e o número é custo puro |
| `sim/stream/render ms` | tempo dentro de `game_update` / `game_load_progress` / desenho, por frame | são médias do cenário, não percentis |
| percentis | p50/p90/p95/p99/max sobre o anel de 1024 intervalos medidos | exatos enquanto o cenário couber no anel (todos cabem) |
| `holds` / `gate_blocks` | contadores de `game->stream_*` até o fim do cenário | `gate_blocks` é o gate de segurança **funcionando**, não defeito |
| `queue_max` / `oldest_age` | da telemetria do mundo (`world_telemetry`) | idade em passos de streaming, não em ms |
| `steps/sections/publishes/relights` | deltas de contadores do mundo por cenário | um `game_load`/`new_world` reinicia os contadores: o delta é **piso**, nunca negativo (contador que anda para trás é contado em `telemetry_resets`) |
| `resident bytes` | bytes residentes exatos do mundo (`world_resident_bytes`) | pool exato por construção; **não** é RSS e nunca é somado com RSS |
| `rss` | RSS do processo lido de `/proc/self/statm` | **0 = indisponível** (Windows); o relatório imprime "UNAVAILABLE", nunca um zero enganoso |
| `walked` | deslocamento entre início e fim | uma ida-e-volta tem `walked` pequeno |
| `path_blocks` | caminho somado frame a frame (segmentos > 8 blocos são relocação de save/load e não contam) | mede travessia de verdade, onde `walked` mede deslocamento |

Custo da instrumentação: contadores inteiros por frame + duas leituras de clock
por frame e um `qsort` de 1024 elementos por cenário. Nenhuma alocação por
frame; as duas alocações transitórias são os buffers do PNG (~350 KiB juntos),
liberados antes do frame seguinte. O `ad_report` faz `fflush` por linha, o que
custa ~1500 chamadas de sistema por execução — irrelevante e deliberado.

### 8.1 Populações de frames e AUTO em transitórios (auditoria run_0002)

`run_0002` informava `frames_total: 12455` com `res_frames_per_rung` somando
`12483` (diferença de 28). Eram populações diferentes somadas sem rótulo:
ticks simulados vs frames de dispositivo renderizados.

Definição atual (partição contada, não derivada):

* `frames_total` — ticks simulados (`ad_tick`); `frame_id` (`frames_device`) —
  frames de dispositivo na fronteira de `autodebug_frame`;
* `ticked_frames + nontick_rendered == frames_device` (contagem direta;
  preflight, create, transições, esperas de stream e finalize são nontick por
  construção; o frame terminal se pré-contabiliza dentro do finalize para que
  os resumos leiam contadores finais);
* `frames_rendered <= frames_device` (headless nunca renderiza); a diferença
  `frames_total - (device - nontick)` é o resto multitick (frames de transição
  que tickam duas vezes com reset de passo no meio — fluxo pré-existente,
  relatado, não escondido);
* `res_frames_per_rung` soma `frames_device`, e `resolution.csv` carrega as
  duas populações (`frame` = tick, `frame_id` = dispositivo) para que uma rampa
  seja auditável contra gaps de streaming.

AUTO continua a política compartilhada (`src/game/adapt_resolution.h`, escada
240/200/176/160/144/120, um degrau por 30 frames, `avg render > 32 ms` desce,
`< 17 ms` sobe; limiares nunca retocados para a auditoria). O que mudou foi
**quando** ela aprende: frames não representativos (sem mundo, janela ainda
em streaming — o renderer mostra sua loading barata de ~0,4 ms, sem raycast —
ou menu) **suspendem** o controlador: o acumulador congela, `ADAPT suspended`
vai para `REPORT.txt`/`events.csv`, e no `resumed` o acumulador zera para que
a primeira janela contenha só amostras de cena real. Sem isso, cada save/load
lia a loading como "folga" e fazia a serra `120→240→120` do `run_0002`
(0,36–0,49 ms de render). Painéis de UI continuam representativos de
propósito: o mundo ainda faz raycast atrás deles. Contadores
`adapt_suspended_frames`/`adapt_resumes` e os eventos `ADAPT` provam o
congelamento; o gate `test_adapt_resolution` prova a política intacta.

---

## 9. Build e empacotamento

```powershell
# host: valida a bateria inteira e os artefatos
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING -DMINENANO_AUTO_DEBUG `
  -I include -I src/game -I src/renderer -I src/platform/rg_nano `
  tests/test_autodebug.c src/game/autodebug.c src/game/game.c src/game/save.c `
  src/game/world.c src/game/region_store.c src/game/worldgen.c src/game/lod.c `
  src/game/lod2.c src/game/shapes.c src/game/mobs.c src/game/farming.c `
  src/game/world_sim.c src/renderer/sky.c src/renderer/mob_model.c `
  src/renderer/voxel_renderer.c -lm -o build/tests/test_autodebug.exe
build/tests/test_autodebug.exe              # headless: ~8 s
build/tests/test_autodebug.exe --render     # com raycast 240x240: ~3 min

# ARM + OPK separado
powershell -File build-autodebug.ps1        # build/armv7/minenano-autodebug
powershell -File build-opk-autodebug.ps1    # dist/minenano-autodebug.opk + SHA256SUMS-autodebug.txt
powershell -File verify-opk-autodebug.ps1   # conteúdo + OPK normal intacto
# Linux: scripts/build-autodebug.sh, scripts/build-opk-autodebug.sh,
#        scripts/verify-opk-autodebug.sh
```

### 9.1 O binário shipping não é afetado

Todo o código de diagnóstico vive atrás de `#ifdef MINENANO_AUTO_DEBUG`: a
inclusão em `src/main.c`, a faixa no renderer (`voxel_renderer_draw_diagnostic_bar`)
e a compilação de `autodebug.c`. Medido em 2026-10-13 (após a auditoria de
captura/consistência, formato 3):

* o binário ARM shipping (`build/armv7/minenano`, 501.644 B) **não contém**
  nenhum marcador do diagnóstico (`MINENANO_AUTO_DEBUG` e
  `MineNano Auto Debug Version`: 0 ocorrências), e o binário de diagnóstico
  (`build/armv7/minenano-autodebug`, 554.968 B) contém ambos;
* `dist/minenano.opk` continua com o hash que o `SHA256SUMS.txt` registra
  (`46daac4f827b1183fab22a8f87bb7ddf92127c76d896b2eef9ae9f91926125df`), e
  `verify-opk-autodebug` falha de propósito se isso mudar — a reconstrução do
  OPK de diagnóstico desta auditoria preservou o shipping byte a byte;
* o OPK de diagnóstico foi reconstruído e verificado
  (`dist/minenano-autodebug.opk`, gzip SquashFS, ELF ARM 32-bit EABI5
  hard-float estático); seu hash muda a cada build (carrega `build_id` com
  timestamp) e não é pinado na doc.

### 9.2 A entrada no launcher

`assets/minenano-autodebug.funkey-s.desktop`:

```ini
[Desktop Entry]
Name=MineNano Auto Debug Version
Comment=Autonomous RG Nano diagnostics; runs in its own sandbox and writes a report
Exec=minenano-autodebug
Icon=minenano-autodebug
```

O ícone é gerado com `scripts/write_icon.py <destino> --debug`, que desenha uma
moldura âmbar: em 32×32 no launcher, a entrada de diagnóstico não se confunde
com o jogo. A verificação recusa o OPK se ele carregar `Exec=minenano` ou um
executável chamado `minenano`.

---

## 10. Números do host (2026-10-13, formato 3) — nada disto é FPS do RG Nano

| Medição | Valor |
|---|---|
| Host | Windows 11, Zig 0.17.0 `-O2` |
| Bateria headless | 11.782 device (11.752 tick: 11.751 ticked + 31 nontick), ~9–10 s, `PASS`, 77 verificações |
| Bateria com render | 11.782 device renderizados, ~227 s, 19 cena + 0 anomalia + 0 missed, `PASS`, 88 verificações |
| Startup (world request → 1ª janela READY) | ~1,9 s, 320 frames |
| Frame time p95/p99/max (cenário 01, render, host) | ~40 / ~43 / ~80 ms (custo puro do host, não FPS do aparelho) |
| Holds (toda a bateria) | 0; `gate_blocks` 0; `MAX QUEUE AGE` 7 passos |
| Colunas estacionadas no fim | 0 |
| Erros inesperados | 0 |
| Eventos (render) | 52 total = 50 funcionais + 2 terminais (`SUMMARY`, `VALIDATION`) |
| Suspensões AUTO (render) | 4 resumes, 1.478 frames de loading/menu congelados |
| Screenshots | 19 PNGs 240×240 validados (chunks, CRCs, adler32, 19/19 distintos) |
| Tamanho do binário ARM | diagnóstico 554.968 B vs shipping 501.644 B |

---

## 11. O que continua `NOT VERIFIED` (depende do aparelho)

Sem um RG Nano conectado, nada disto foi medido, e nada disto é afirmado:

* inicialização real do OPK de diagnóstico pelo launcher;
* qual diretório é gravável e qual tem espaço em cada firmware (a escada de
  descoberta é uma aposta informada, não uma medição);
* FPS físico e distribuição de frame time na tela real;
* RSS do processo no aparelho (e o pico durante as capturas);
* funcionamento do `/dev/fb0` para captura no ambiente real;
* gravação dos relatórios no cartão e a extração deles;
* comportamento térmico e energético ao longo da bateria;
* término automático como o launcher o vê;
* injeção real de falha de escrita (cartão cheio, montagem somente-leitura).

O relatório e o `environment.json` de cada execução listam esses itens
explicitamente, para que um leitor não confunda campo ausente com campo
aprovado.

Limitações novas desta auditoria (formato 3, sem bateria física repetida):

* `001-00-first-frame` preserva a tela de boot pré-mundo: seu `scene=` é
  `loading` por construção (ainda não há mundo) — a prova está no
  `predraw=1` + `state=PREFLIGHT`, não na classe de cena;
* leitores do formato 2 precisam migrar: `events` agora é `functional + 2`
  (com `events_functional`/`events_terminal` separados) e o histograma por
  rung soma `frames_device`, não `frames_total`;
* 23,8 s até a primeira janela READY no `run_0002` continuam sem diagnóstico
  de causa — investigar depois, sem relaxar o gate de segurança;
* nenhuma bateria física nova foi rodada: as correções acima estão provadas
  só no host (headless + `--render`); o próximo passo físico continua pendente
  de decisão, com `run_0002` preservado como referência.

---

## 12. Arquivos

| Arquivo | Papel |
|---|---|
| `src/game/autodebug.h` | contrato: estados, cenários, máquina de estados, orçamentos |
| `src/game/autodebug.c` | autopiloto + coletor de evidências + escritor de PNG |
| `src/main.c` | substitui o laço interativo pela bateria (`#ifdef MINENANO_AUTO_DEBUG`) |
| `src/renderer/voxel_renderer.{c,h}` | faixa de diagnóstico no painel (`#ifdef`) |
| `tests/test_autodebug.c` | gate de host: roda a bateria e valida cada artefato |
| `build-autodebug.ps1` / `scripts/build-autodebug.sh` | build ARM do diagnóstico |
| `build-opk-autodebug.ps1` / `scripts/build-opk-autodebug.sh` | OPK separado |
| `verify-opk-autodebug.ps1` / `scripts/verify-opk-autodebug.sh` | verificação + OPK normal preservado |
| `assets/minenano-autodebug.funkey-s.desktop` | entrada do launcher |
| `docs/AUTO_DEBUG_RUNBOOK.md` | como extrair e analisar os resultados |

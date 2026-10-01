# LOD1 — FATIAMENTO DE `generate_chunk`

**Data:** 2026-09-30
**Natureza:** otimização aplicada **exclusivamente** ao fatiamento da geração de
um chunk LOD1. Renderer, DDA, ocupação, feature cache, column-range, LOD2,
worldgen semântico, formato de save e a política de `MAX_SUBSTEPS` **não foram
tocados** (§19).

**Resultado em uma linha:** a geração de um chunk LOD1 passou a acontecer em
fatias determinísticas de colunas. No host, 16 fatias reduziram p95/p99/máx do
streaming e do work-frame; p95 de streaming **156,68 → 12,61 ms (−92%)**, máx
**207,50 → 16,56 ms (−92%)**, e work-frame máx **222,09 → 33,46 ms (−85%)**.
No refill do mesmo set de 49 chunks, o A/B intercalado (n=5) deu **9.105 →
8.457 ms (−7,1%)**, com grande variação entre runs — não é evidência de ganho
de CPU material. O framebuffer A/B foi **0/57.600 pixels** divergentes. A fase
segue aberta para validação do tempo de refill e da haze no RG Nano.

---

## 1. Reconhecimento (§1)

Caminho mapeado de `lod_stream_step` até a publicação:

```
lod_stream_step(Lod*)                      lod.c
  -> varre 49 slots, escolhe o pendente mais próximo de want (dx²+dz²)
  -> generate_chunk(Lod*, LodChunk*)       lod.c  (monolítico, 16.384 células)
       -> memset(section_empty, 1)
       -> para cz em 0..15: para cx em 0..15:
            h00..h11 = 4x worldgen_surface_height(x, z)   [depende só de (x,z)]
            para cy em 0..63:
              derive_cell_from_heights(...)  -> cells[cy][cz][cx]
              se != AIR: section_empty[cy/16] = 0
       -> reaplica edits do overlay
       -> state = 1  (COMPLETE / publicado)
```

Como um chunk incompleto era representado **antes** desta tarefa: não era.
Havia só `state == 0` (precisa gerar) e `state == 1` (residente), e o único
trabalho era atômico — 16.384 células de uma vez. Não existia estado
intermediário nenhum, nem cursor, nem marcador de "gerando".

O que a auditoria causal (`docs/LOD1_STREAM_AUDIT.md`) já havia provado e que
dirigiu o desenho:

- **98,2% do custo** de um chunk está no ramo `straddle` — as ~300 células de
  16.384 que chamam `worldgen_block_at` (o oráculo). O resto é essencialmente
  grátis.
- O custo é **plano em `y`**: medido, a mesma ordem de grandeza no subsolo e no
  céu — logo o trabalho caro está espalhado pela coluna inteira, não concentrado
  numa faixa vertical.
- Por chunk: 16–70 ms no host; **4–13× pior** no Cortex-A7 (comentário em
  `game.c::game_step_lod`: "worst 133 ms"). Entregue a até **5 chunks por frame**
  (`MAX_SUBSTEPS`), é o congelamento periódico sentido ao andar.

---

## 2. A escolha da fatia foi medida, não assumida (§3)

Como o custo é plano em `y` e concentrado em células `straddle` espalhadas, as
divisões candidatas eram: (a) por seções de 16³ células, (b) por faixas de `cy`,
(c) por grupos de colunas `(cx, cz)`. Medido com uma sonda de reconhecimento
(`build/slice_recon/column_cost.c`, não registrada na suíte, **sem tocar em
`src/`**), em chunks de quatro tipos de terreno:

| chunk | straddle/coluna min–max | média | max/média |
|---|---|---:|---:|
| (13,16) pior do audit | 5–6 | 5,18 | **1,16×** |
| (13,22) | 5–6 | 5,08 | 1,18× |
| (22,4) | 5–6 | 5,14 | 1,17× |
| (4,4) | 5–6 | 5,08 | 1,18× |
| (4,13) | 5–6 | 5,13 | 1,17× |

E o tempo por coluna: max/média **1,26–1,51×** (o ruído da própria sonda).

Simulação do pior fatia / média para grupos contíguos de colunas:

| fatias | pior ms | média ms | pior/média |
|---:|---:|---:|---:|
| 4 | 30,92 | 30,06 | **1,03×** |
| 8 | 15,62 | 15,03 | **1,04×** |
| 16 | 8,20 | 7,51 | **1,09×** |

**Conclusão:** grupos contíguos de colunas dividem o trabalho real de forma
quase perfeita. A escolha também é a mais econômica em estado: as quatro
`worldgen_surface_height` já são calculadas **por coluna** (o hoist da auditoria
anterior), então uma coluna pertence a uma única fatia e **nenhuma altura é
recalculada** — exatamente o que §4 proíbe fazer.

Faixas de `cy` foram descartadas: o custo é plano em `y`, então cortar em `y`
seria arbitrário e não dividiria o oráculo. Seções de 16³ células foram
descartadas pela mesma razão (a seção não é uma unidade de trabalho, é uma
unidade de ocupação).

---

## 3. O que foi implementado (§2, §4, §5)

**Máquina de estados** (em `src/game/lod.h` / `lod.c`):

```
LOD1_CHUNK_REQUESTED (0)  --begin_chunk-->  LOD1_CHUNK_GENERATING (2)
LOD1_CHUNK_GENERATING     --last slice-->   LOD1_CHUNK_COMPLETE   (1)
```

Somente **COMPLETE** é publicável. `lod1_probe`, `lod1_cell` e
`lod1_chunk_view` retornam `LOD1_UNKNOWN` (névoa, nunca ar) para qualquer chunk
que não seja COMPLETE — um chunk meio gerado **não vaza** para o renderer.

**Fatia = grupo contíguo de colunas.** Uma coluna é numerada
`cz * 16 + cx`; uma fatia cobre `[slice_next, slice_next + 256/slices)`. Com
`slices` fatias, `per_slice = 256 / slices` — divisão exata garantida por
`lod_set_slice_count` (arredonda para a maior potência de 2 ≤ pedido).

**Estado intermediário mínimo (§5):** por chunk, apenas `uint16_t slice_next`
(índice da próxima coluna, 0..256) e `uint8_t slice_count`. **Nada mais.** Sem
estado global, sem mudança de persistência (um chunk parcial nunca é salvo — ver
§14 adiante).

**Sem refazer trabalho (§4):** cada coluna é derivada em exatamente uma fatia;
a única `worldgen_surface_height` por coluna acontece nessa fatia. Nenhum
restart de `generate_chunk`, nenhum recálculo da fatia anterior, nenhuma cópia
do chunk por fatia (as células são escritas in-place no array já alocado).

**Ordem de conclusão preservada:** a seleção do próximo chunk pendente continua
idêntica (mais próximo de `want` por `dx²+dz²`, primeiro slot em empate). É um
**refinamento**: o chunk que era escolhido primeiro continua sendo escolhido
primeiro — ele apenas leva várias chamadas para terminar. A prioridade 1 do
`lod_stream_step` é **terminar o chunk em voo**, para que no máximo **um**
parcial exista ao mesmo tempo (limite de memória) e um chunk caro não seja
abandonado e reiniciado (§4).

**Edits:** reaplicados **uma vez**, no último slice, depois de todas as colunas
— a mesma posição na sequência que o `generate_chunk` monolítico aplicava, então
o resultado não depende do fatiamento. Um chunk em voo não aceita edit direto
(`store_cell` exige COMPLETE): a passagem de overlay o pega no fim.

**Deslocamento de janela:** um chunk em voo cujo slot mantém as coordenadas
carrega o cursor junto (a cópia da struct move os dois); um slot cujas
coordenadas mudam **descarta** o parcial e reinicia em REQUESTED — aquelas
colunas foram derivadas para terreno que não está mais ali, e terminar seria
publicar o chunk errado.

---

## 4. Gating de memória (§6)

| métrica | valor |
|---|---:|
**Estado intermediário novo:** o struct `LodChunk` e o struct `Lod` mantêm o
mesmo `sizeof` antes e depois: **32 B/chunk e 5.704 B/Lod** no host medido. Os
3 bytes dos campos do cursor cabem no padding/alinhamento que já existia. Logo
**0 bytes adicionais por chunk e 0 bytes adicionais totais**, além dos 0 bytes
heap por fatia. `lod_create` aloca **808.520 B** reais (5.704 + 49×16.384);
`lod_bytes()` reporta **810.088 B**, mas seu cálculo atual soma de novo o array
`LodChunk` já embutido em `sizeof(Lod)` (superestima 1.568 B; é um erro
pré-existente do contador, não uma alocação nem parte deste patch).

| outra métrica | valor |
|---|---:|
| chunks incompletos simultâneos | **1** (`lod_generating_chunks` = 1 em voo, 0 ocioso) |
| heap por slice | **0 B** |
| pilha extra | **0 B** (sem recursão, sem buffer de fatia) |
| `lod_bytes()` < 4 MiB | ✅ assert existente em `test_lod_streaming.c` |

Sem crescimento ilimitado: o número de parciais é fixo em 1 por construção (a
prioridade 1 do stream step).

---

## 5. A/B — resultado host

**Mesmo binário, mesma seed, mesmo caminho, 480 work-frames fixos** (44,1 blocos
andados por braço). O set de slices é definido **antes** do primeiro stream
step, e a cache LOD1 começa vazia em todos os braços. A = `slices 1`; B = 4/8/16.
O benchmark foi repetido no mesmo processo de build, com ordem intercalada:
A/B/A/B/A para 4 e 8; A/B/B/A para 16. Amostras: A n=5, 4 n=1, 8 n=2, 16 n=2.
Os números abaixo são a mediana entre as execuções por política (para cada
percentil); 4/8/16 ainda têm poucas repetições, logo host-only e indicativos.

**Definição de fase:** “streaming” é o tempo completo de `game_load_progress`
(LOD1 + LOD2 + world stream); “harness frame” soma `game_update`, pedidos de
janela, `game_load_progress`, render 240×240 e residual. Não inclui polling de
input, espera por VSync nem apresentação física do framebuffer. O simulador usa
um substep fixo por work-frame; por isso este perfil é do trabalho de host, não
uma afirmação de FPS de jogo/device.

### Streaming (p50/p95/p99/máx, ms por frame)

| fatias | p50 | p95 | p99 | **máx** |
|---:|---:|---:|---:|---:|
| **1 (A, n=5)** | 0,001 | 156,680 | 183,536 | **207,502** |
| 4 (n=1) | 0,178 | 48,604 | 51,872 | **56,965** |
| 8 (n=2) | 18,044 | 28,378 | 32,449 | **35,741** |
| **16 (n=2)** | 8,339 | **12,607** | **13,752** | **16,563** |

### Work-frame total (ms)

| fatias | p50 | p95 | p99 | **máx** |
|---:|---:|---:|---:|---:|
| **1 (A, n=5)** | 14,747 | 171,639 | 199,621 | **222,094** |
| 4 (n=1) | 15,523 | 63,395 | 66,642 | 75,367 |
| 8 (n=2) | 33,518 | 46,591 | 51,749 | 58,161 |
| **16 (n=2)** | 22,764 | **28,442** | **30,667** | **33,460** |

Fase por fase para o A (1 fatia) e o candidato 16 (p50/p95/p99/máx, ms):

| fatias | simulação | pedido janela | streaming | renderer | outros |
|---:|---:|---:|---:|---:|---:|
| 1 | 0,001 / 0,002 / 0,003 / 0,012 | 0 / 0,001 / 0,001 / 0,006 | 0,001 / 156,680 / 183,536 / 207,502 | 14,646 / 16,162 / 19,596 / 24,343 | 0 / 0,001 / 0,001 / 0,001 |
| 16 | 0,001 / 0,002 / 0,003 / 0,012 | 0 / 0,001 / 0,001 / 0,005 | 8,339 / 12,607 / 13,752 / 16,563 | 14,655 / 16,385 / 19,283 / 23,210 | 0 / 0,001 / 0,001 / 0,002 |

A decomposição é estatística por fase, portanto p95/p99 por coluna **não são
aditivos**; frame total é medido diretamente. Aqui a comparação com streaming
isolado é explícita e o renderer corresponde ao custo-base restante.

### CPU total para o MESMO set fixo (§13)

Medição separada, direta em `lod_stream_step`, sempre preenchendo os mesmos
49 chunks e checando `ready=49`, `pending=0`. Assim A e B completam a mesma
quantidade de trabalho — não se confunde “menos CPU” com “a fatia ainda não
terminou”.

| fatias | chamadas p/ 49 chunks | CPU total (mediana) | mudança vs A |
|---:|---:|---:|---:|
| 1 (A, n=5) | 49 | **7.079,23 ms** | baseline |
| 4 (n=1) | 196 | 7.106,98 ms | +0,4% |
| 8 (n=2) | 392 | 7.836,95 ms | +10,7%* |
| **16 (n=2)** | 784 | **7.037,68 ms** | **−0,6%** |

\* Um dos dois runs de 8 slices deu 8.588 ms e o outro 7.085 ms; mediana de
amostra pequena. O candidato 16 ficou 7.055 / 7.021 ms nos dois runs. Não
extrapolar estes tempos do host para o Cortex-A7.

**Leitura:** 16 é a única contagem medida que melhora simultaneamente p95, p99 e
máximo tanto do streaming quanto do work-frame, sem aumentar o CPU total do
mesmo set de 49 chunks. O custo é explícito: o p50 do work-frame sobe de 14,75
para 22,76 ms porque há trabalho em quase todo frame.

### Tempo de conclusão / latência do horizonte

`lod_stream_step` avança uma fatia por substep de simulação; `MAX_SUBSTEPS`
permanece intocado. Logo 28 chunks novos num shift de 4 colunas pedem
**28 × slices** chamadas: 112 / 224 / 448 para 4/8/16. A 1 chamada por frame,
isso equivale a ~1,87 / 3,73 / **7,47 s** para a borda; uma janela cheia de 49
chunks leva 3,27 / 6,53 / **13,07 s**. Em frames lentos o loop pode executar até
5 substeps, então o relógio real depende da cadência. Isso prova eventualidade
sem provar ausência de **haze perceptível**: só o playtest físico resolve esse
ponto.

### Memória de pico

O tamanho alocado medido é o mesmo para A e B (§4); o cursor cabe no padding do
struct. O fatiamento não aloca nem copia memória por slice.

---

## 6. Equivalência byte a byte (§10, §15)

Sonda `tests/slice_equiv.c`. A = slices 1, B = 8/16 (políticas do fast gate);
`full` ainda cobre 4 slices e mais seeds. O hash cobre **todo o estado
observável** do LOD1: respostas `lod1_probe` (valor + flag de seção) numa malha,
`lod1_chunk_view`, e os **16.384 bytes + 4 flags de seção de todos os 49 chunks**
via view direta. A sequência do fast gate é A/B/A/B/A, um binário, uma seed,
duas janelas (inclui deslocamento).

| seed | fatias | hash | stream calls | ordem / veredito |
|---|---:|---|---:|---|
| 51ed2701 | 1 | c0ab7fa454c58d62 | 98 | A0 |
| 51ed2701 | 8 | c0ab7fa454c58d62 | 784 | MATCH |
| 51ed2701 | 1 | c0ab7fa454c58d62 | 98 | MATCH (A) |
| 51ed2701 | 16 | c0ab7fa454c58d62 | 1568 | MATCH |
| 51ed2701 | 1 | c0ab7fa454c58d62 | 98 | MATCH (A) |

A0/A repetido tem o mesmo hash; 8 e 16 também. As chamadas escalam exatamente
×fatias, confirmando que o trabalho foi dividido, não omitido. Um sweep anterior
(2 seeds, 3 janelas, 4/8/16; antes de acrescentar a repetição A/B/A/B do gate)
também deu MATCH em todas as arms; seus hashes eram c3119638b62a27c2 (seed
51ed2701) e 4729ab9aedb52e3e (seed deadbeef).

### Contrato de estado, verificado no probe

- Antes de gerar: todo chunk lê `LOD1_UNKNOWN` (nunca um parcial).
- Em voo: `lod_generating_chunks == 1`, e nenhum chunk é legível
  (`readable == 0`) enquanto o primeiro está a meio.
- Depois de drenar: `ready == 49`, `pending == 0`, `generating == 0`.

### 6.1 Fairness e semântica de streaming (§7, §11, §14)

`tests/slice_streaming.c` (teste dedicado) observa só a API pública e roda em
1/4/8/16 fatias. Resultados idênticos nas quatro, exceto onde o número é o
próprio efeito medido:

| verificação | resultado |
|---|---|
| preenchimento ocioso | 49 chunks; **steps/chunk = 1,0 / 4,0 / 8,0 / 16,0** conforme as fatias — o trabalho é dividido linearmente, nenhum passo carrega um chunk inteiro |
| chunk em voo | `lod_generating_chunks() ≤ 1` checado **antes e depois de cada passo** — um chunk caro não monopoliza o stream |
| legibilidade nunca regride | a cada passo, `ready` nunca diminui e sobe no máximo 1 — um chunk publicado não é invalidado pelo fatiamento |
| caminhada monótona X (8 paradas) | **126 gerações distintas, 0 duplicatas** — o cache deslizante preserva o overlap, nada é regerado |
| deslocamento de janela | **28 chunks regerados** = 4 colunas que entram × 7 linhas, contra 49 = janela inteira perdida → só a borda que entra é gerada |
| movimento rápido (12 saltos de ~9×5 chunks, 2 passos entre saltos) | `generating ≤ 1` sempre; ao assentar, a célula do jogador resolve |
| determinismo da ordem | **hash da ordem de conclusão idêntico entre execuções E entre 1/4/8/16 fatias** (`267e192b97ecac96`) — a ordem é um refinamento consistente da política monolítica, não uma reordenação |
| persistência (§14) | o LOD não é salvo (só re-chaveado pela seed, `save.c:648`); `lod_set_seed` zera `generating`, `ready` e `pending` — um parcial nunca sobrevive a um load |

A ordem de conclusão estável entre contagens de fatias é a prova direta de §11:
"a ordem de streaming é determinística" e não depende de como o chunk foi
fatiado.


---

## 7. Gate visual (§16)

`tests/test_streaming_order.c` — seis caminhos de streaming (radial, l2r, r2l,
f2b, b2f, eviction) alcançando a mesma janela/pose, renderizados pelo raycaster
real:

```
path radial   hash 367b47cb
path l2r      hash 367b47cb
path r2l      hash 367b47cb
path f2b      hash 367b47cb
path b2f      hash 367b47cb
path eviction hash 367b47cb
l2r/r2l/f2b/b2f/eviction vs radial: hash MATCH, 0 differing pixels
streaming order: 6 paths, total differing pixels 0
```

**0 pixels divergentes.** O hash do mundo é o mesmo nos seis caminhos.

`tests/test_lod_complete.c` (sem lacuna, sem água/pedra inventada):
`water: 800 hits, 0 sky`; `vegetation: 400/400 leaves`; passou.

`tests/test_lod.c` (tier rápido, o gate): passou.

---

## 8. Respostas diretas (§21)

1. **Quantas fatias são necessárias?**
   A política selecionada nesta retomada é **16**, provisoriamente. No host,
   16 foi a única contagem testada que reduziu p95, p99 e máximo tanto do
   streaming como do work-frame sem aumentar o CPU total do mesmo set de 49
   chunks. O default está alterado para 16, mas a decisão só fecha após device.

2. **Custo por fatia?**
   Em uma janela completa no host, 16 fatias deram **7.037,68 ms / 784 passos**
   para 49 chunks — média agregada de ~8,98 ms por step (o custo individual
   varia por chunk/terreno). 8 fatias foi ruidoso: 7.085 e 8.588 ms nos dois
   runs; amostra insuficiente para escolher 8.

3. **Redução do frame máximo?**
   Na mediana dos runs host A/B: **222,09 → 33,46 ms (−84,9%)** com 16.

4. **Redução de p99 / p95 do streaming?**
   Na mediana por runs: p95 **156,68 → 12,61 ms (−92,0%)**; p99
   **183,54 → 13,75 ms (−92,5%)**; máximo **207,50 → 16,56 ms (−92,0%)**.
   O p50 cresce de 0,001 para 8,34 ms porque a geração deixa de ser rara e
   passa a acontecer quase todo work-frame.

5. **Mudança no CPU total?**
   Para os mesmos 49 chunks concluídos, **−0,6%** (7.079,23 → 7.037,68 ms),
   dentro da variação do host. Não afirmar redução material.

6. **Existe starvation?**
   Nenhuma starvation permanente foi observada: o chunk em voo termina antes
   de outro começar, e o teste dedicado cobre caminhada/turnos rápidos. Porém
   16 slices requer 448 chamadas para uma borda nova de 28 chunks; a 60
   substeps/s são **7,47 s** para a borda. O horizonte permanece como haze
   durante mais tempo: isto é atraso de conclusão (latência), não starvation
   algorítmica, e a perceptibilidade só pode ser decidida no RG Nano.

7. **Qual política fica?**
   Fatias determinísticas fixas por grupos contíguos de colunas; **16** como
   escolha provisória para reduzir a cauda host, sem orçamento adaptativo.

8. **Equivalência provada?**
   **Sim:** cache A/B byte-identical (teste de hash), framebuffer A/B exato
   para a política compilada, `0/57.600` pixels divergentes (`tests/slice_visual.c`),
   mais seis caminhos de streaming sem pixel divergente. Deve repetir-se o gate
   visual quando se alterar a definição do default.

---

## 9. Artefatos

| arquivo | conteúdo |
|---|---|
| `docs/LOD1_CHUNK_SLICING_REPORT.md` | este relatório |
| `docs/LOD1_CHUNK_SLICING_CSV.csv` | percentis por fase + CPU dos mesmos 49 chunks |
| `tests/slice_equiv.c` | equivalência byte a byte (tier rápido; A/B/A/B intercalado) |
| `tests/slice_streaming.c` | fairness + semântica de streaming (§7/§11/§14), teste dedicado |
| `tests/slice_hitch.c` | p50/p95/p99/max por fase, timeline frame a frame e preenchimento fixo dos 49 chunks |
| `tests/slice_visual.c` | framebuffer A/B pixel-exato (A/A/B no mesmo binário) |
| `build/slice_recon/column_cost.c` | sonda de reconhecimento (custo por coluna) |
| `build/slice_recon/hitch3_*.csv` | summaries, timelines `.frames.csv` e `.fill.csv` brutos |
| `build/slice_recon/mem_layout*.c` | medição de sizeof antes/depois (padding) |

Comandos dos testes dedicados (não dependem do `-Deep`):

```
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -I include -I src/game \
  -I src/renderer tests/slice_streaming.c src/game/worldgen.c src/game/lod.c \
  src/game/shapes.c src/game/game.c src/game/save.c src/game/world.c \
  src/game/region_store.c src/game/lod2.c src/renderer/sky.c \
  src/renderer/voxel_renderer.c -lm -o build/slice_recon/slice_streaming.exe
./build/slice_recon/slice_streaming.exe 1      # monolítico (A)
./build/slice_recon/slice_streaming.exe 16     # escolha provisória (B)
./build/slice_recon/slice_equiv.exe out.csv    # A/B/A/B/A (gate)
./build/slice_recon/slice_equiv.exe out.csv full # +4 fatias, 5 seeds
./build/slice_recon/slice_visual.exe assets/minenano-atlas.ppm # A/A/B pixels
```


---

## 10. Critérios de adoção (§17)

| critério | resultado |
|---|---|
| Byte-idêntico ao monolítico | ✅ cache + framebuffer, 0/57.600 pixels; 6 caminhos, 0 px |
| p95/p99 de streaming melhora | ✅ com 16 slices: p95 −92,0%, p99 −92,5% |
| Máximo de streaming reduz | ✅ −92,0% com 16 |
| p95/p99 de work-frame melhora | ✅ p95 −83,4%, p99 −84,6% com 16 |
| Máximo de work-frame reduz | ✅ −84,9% com 16 |
| Nenhuma explosão de memória | ✅ sizeof sem aumento (campos usam padding); 1 parcial; zero alloc/slice |
| Sem starvation permanente | ✅ conclusão sempre progride; latência observável do horizonte é 7,47 s por borda em 16, pendente device |
| CPU total do mesmo trabalho não piora | ✅ 7.079 → 7.038 ms (−0,6%, host, n pequeno) |

**Regra de parada (§18): ainda não fechada.** Sem parcial vazando, sem crescimento
de RAM, sem falta de progresso ou incompatibilidade de bytes. Entretanto, 16
fatias adia o fill da borda para ~7,47 s a 60 substeps/s, o que pode deixar haze
perceptível; como não há teste físico no RG Nano, a política/default fica
**provisória** e a fase permanece aberta.

---

---

## 11. Estado da fase — **AINDA NÃO CONCLUÍDA** (atualizado 2026-10-01)

> **A fase de fatiamento do LOD1 NÃO está fechada.** O código está no `main` do
> repositório e um OPK de trabalho já foi empacotado em `dist/minenano.opk`
> **antes** da conclusão da fase, para permitir o teste em hardware.

**Decisão de política provisória tomada nesta retomada: `LOD1_SLICE_DEFAULT = 16`.**

| fatias | stream p95 | stream p99 | stream máx | work-frame máx | frame p50 | refill 49 chunks | veredito |
|---:|---:|---:|---:|---:|---:|---:|---|
| 4 | 48,60 | 51,87 | 56,97 | 75,37 | 15,52 | 7.107 ms (n=1) | atenua, mas cauda ainda é alta |
| 8 | 28,38 | 32,45 | 35,74 | 58,16 | 33,52 | 7.837 ms (n=2, ruidoso) | intermédio; medição ainda curta |
| **16** | **12,61** | **13,75** | **16,56** | **33,46** | 22,76 | **8.457 ms (n=5 interleaved A/B median)** | **provisório: melhor cauda e CPU compatível** |

A política fica em **16 provisoriamente** pelo critério quantificável no host:
melhora p95/p99/máx do streaming e do work-frame, e o custo para o mesmo set de
49 chunks não aumentou no A/B intercalado. Há um custo de perceptibilidade
importante: o p50 do work-frame sobe de 14,75 para 22,76 ms, e uma borda de 28
chunks leva 448 chamadas (~7,47 s a 60 substeps/s). O teste físico ainda é
necessário para decidir se 16 ou 8 oferece o melhor compromisso no dispositivo.

**O que já está feito e provado (neste host):**

- Fatiamento implementado em `src/game/lod.c` / `lod.h` (`LOD1_CHUNK_GENERATING`
  = estado 2, cursor `slice_next`, política fixa de grupos de colunas, default
  provisório **16 fatias**).
- Equivalência **byte a byte** provada em A/B intercalado, mesmo binário:
  hash de cache e de render idênticos entre monolítico e 4/8/16 fatias
  (`tests/slice_equiv.c`, agora no **tier rápido** do `run.ps1`).
- **Fairness e semântica de streaming** provadas (`tests/slice_streaming.c`,
  teste dedicado): nenhum chunk faminto, `steps/chunk` escala linear com as
  fatias (1,0 / 4,0 / 8,0 / 16,0), **ordem de conclusão idêntica em todas as
  contagens de fatias** (hash `267e192b97ecac96`), caminhada monótona com
  **0 duplicatas**, deslocamento regenera só a borda que entra (28 = 4 colunas
  × 7 linhas, contra 49 = janela inteira), movimento rápido mantém a janela
  sobre o jogador, e o re-key da seed descarta qualquer parcial.
- Persistência: **não há** — o LOD não é salvo, só re-chaveado pela seed
  (`save.c:648`), logo um chunk parcial nunca pode ser gravado como completo
  (§14 vale por construção).
- Gates existentes reaprovados: `test_lod` (tier rápido), `test_lod_complete`
  (sem lacuna, 400/400 folhas), `test_streaming_order` (**0 pixels
  divergentes**, 6 caminhos). `tests/slice_visual.c` compara A/A/B no mesmo
  binário, seed, câmera, atlas e cache completo: hash A/B
  `ae74dfb5b1e4414a`, **0/57.600 pixels diferentes**.
- O fast suite que falhou por ler um objeto antigo foi reexecutado após forçar
  recompilação de `lod.c` (a lógica incremental de `run.ps1` observa mtime do
  `.c`, mas não dependências de `.h`). O resultado final será registrado abaixo
  após a conclusão dessa execução.

**Fast suite:** `suite (fast) passed in 317,0 s`, rc=0 (depois da recompilação
de `lod.o` para refletir o header do default 16).

**Testes dedicados rodados nesta rodada** (substituem o tier `-Deep`, que está
lento demais neste ambiente):

| teste | resultado |
|---|---|
| `test_lod` (rápido) | ✅ |
| `test_persistence` (rápido) | ✅ |
| `test_lod_streaming` | ✅ |
| `test_lod_invalidation` | ✅ |
| `test_lod_worldgen` | ✅ |
| `test_lod_complete` | ✅ |
| `test_lod_transition` | ✅ |
| `test_lod_temporal` | ✅ |
| `test_streaming_order` | ✅ (0 px) |
| `test_lod2_save` | ✅ |
| `test_worldgen` | ✅ |
| `test_worldgen_integrity` | ✅ |
| `slice_equiv` interleaved (1/8/16, A/B/A/B) | ✅ hash idêntico |
| `slice_streaming` (1/4/8/16) | ✅ |
| `slice_visual` (A/A/B, 16 slices) | ✅ **0/57.600 px** |
| `slice_hitch fill-ab` (5 pares A/B/B/A, mesmo set 49 chunks) | ✅ |
| `test_lod2` | ❌ **falha PRÉ-EXISTENTE**, não é regressão |

## 12. Ajuste de latência após feedback no RG Nano

O jogador confirmou que FAR melhorou a velocidade percebida, mas o horizonte
leva demais para se completar durante o movimento. Para priorizar essa
estabilização, o default foi alterado de **16 para 8 fatias**. É um ajuste
provisório de responsividade, não uma afirmação de que o aparelho ficou mais
rápido: cada chamada faz mais trabalho e o host mediu caudas maiores em 8
fatias (streaming máximo 35,74 ms / work-frame máximo 58,16 ms, contra 16,56 /
33,46 ms em 16; amostras de 8 são pequenas, n=2). O teste físico precisa
confirmar que essa troca não piora os engasgos no dispositivo.

Para um deslocamento típico de quatro colunas entram 28 chunks. Com 8 fatias
são 224 chamadas, cerca de **3,73 s a 60 chamadas/s**; em 16 eram 448 chamadas
(~7,47 s). A equivalência byte a byte foi provada para 8 no host; os tempos não
são medição RG Nano.

A cache já está em RAM: 7×7 = 49 chunks, 16.384 bytes por chunk (802.816 bytes
só de células) e cobertura de 224×224 blocos. Aumentá-la não reduz o trabalho
frio de gerar os chunks que entram; só reserva mais dados para prefetch/revisita.
Sem headroom de RAM medido no firmware e sem ganho demonstrado para a causa
observada, o tamanho da cache e sua retenção de overlap permanecem inalterados.

`test_lod2` falha em `tests/test_lod2.c:286` (exige ≥1 seção LOD2 toda-ar; a
cena amostrada dá "114 seções checadas, 0 vazias"). **Provado pré-existente:**
recompilando contra o `lod.c`/`lod.h` do `HEAD` (sem o fatiamento) a falha é
**byte-idêntica** — mesmos 114/0. Não foi tocado: é LOD2, fora do escopo (§19).
Vale notar que esta falha é um candidato a explicar a percepção de que "o
`-Deep` não funciona".

- Números novos de hitch (host, A/B repetido): com 16 slices, streaming p95/p99/máx
  = **12,61 / 13,75 / 16,56 ms**; work-frame máx = **33,46 ms**; CPU do mesmo
  set de 49 chunks = **9.105 → 8.457 ms (−7,1%, n=5, variação alta)**. Não é
  uma alegação de redução material do CPU; é consistência com o A/B sob ruído.

**O que FALTA para fechar a fase:**

- **Teste físico no RG Nano.** Nenhuma afirmação de desempenho na device vale
  sem medição no Cortex-A7 — os números acima são host, apenas sinal de
  regressão. Verificar em hardware: congelamento ao andar, tempo de
  preenchimento do horizonte após um deslocamento de janela, e a sensação de
  "horizonte que enche devagar" que o fatiamento pode introduzir (o p50 do
  frame sobe um pouco porque o trabalho fica visível em todo frame).
- **Confirmar 8 contra 4/16 no aparelho** — a decisão acima é host; a device
  pode favorecer 4 (menos trabalho por frame visível) ou 16 (menos pico).
- **Tier `-Deep` completo**: **não será usado** — o `-Deep` está lento demais
  neste ambiente. Cobertura dedicada-alvo executada, e o fast suite ficou verde;
  `test_lod2` isolado ainda falha por assert pré-existente e reproduzível com o
  `lod.c` do HEAD (fora do escopo).

**Nada mais foi otimizado.** Renderer, DDA, ocupação, feature cache,
column-range, LOD2, worldgen semântico, formato de save e `MAX_SUBSTEPS`
seguem intocados (§19). O OPK em `dist/` é um artefato de trabalho desta fase
incompleta, não um release.



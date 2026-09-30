# Auditoria do port — usabilidade num painel de 1,54", FPS e gráficos

**Data:** 2026-09-29
**Alvo:** Anbernic RG Nano — ARMv7 Cortex-A7, 64 MB RAM, IPS 240×240 de 1,54",
renderização por software, sem GPU.

**Regra de leitura.** Cada número abaixo é marcado como **MEDIDO** (host ou
aparelho) ou **PROJEÇÃO**. Nada de host é promovido a afirmação sobre o
aparelho. Os per-unit do aparelho vêm da sessão v2 do perfil físico
(`docs/NANO_PERFORMANCE_PROFILE.md` §2.5) e são citados, não remedidos.

**O que já está fechado e não se refaz** (verificado no código nesta auditoria,
para não gastar tempo em listas antigas): vida desenhada sem barra de fome;
aviso de recusa tomando a linha de dica do painel; menu de pausa com pitch
derivado da altura; rótulos da fornalha vindos do vocabulário do jogo;
contraste por normal (`face_shade`); `CALIBRATE` fora do jogo; LOD2 fora do
jogo. E as três correções da sessão anterior: o column-range skip preset-gated,
o *hoist* das alturas no LOD1 e as estrelas em 1 px.

---

## 0. Sumário — o que vale mais

| # | Achado | Área | Custo do problema | Esforço | Estado |
|---|---|---|---|---|---|
| U1 | Retículo desaparecia em terreno claro | usabilidade | a mira some sobre neve/areia | trivial | **CORRIGIDO** |
| U2 | Faltavam os glifos `/` e `+` | usabilidade | 5 strings com um buraco no lugar do separador | trivial | **CORRIGIDO** |
| P1 | Column-range skip em SHORT/NORMAL | FPS | +58% a +125% de frame time | trivial | **CORRIGIDO** |
| P2 | Geração LOD1 recalculava as alturas 64× | FPS | −40% no fill da janela | pequeno | **CORRIGIDO** |
| P3 | `biome_tint`/`face_ao` re-resolvem a coluna | FPS | ~12% do draw em cena de grama | pequeno | aberto |
| U3 | O HUD come 29% da altura da tela | usabilidade | mundo visível com ~65% do painel | pequeno | aberto |
| U4 | O texto que ensina o jogo é o menor do jogo | usabilidade | 30 chamadas em scale 1 contra 10 em scale 2 | pequeno | aberto |
| G1 | Sem dither no apresentador de 565 | gráficos | bandas no gradiente de céu (metade do quadro) | pequeno | aberto |
| U5 | Sem feedback de dano | usabilidade | o jogador não percebe que está perdendo vida | pequeno | aberto |
| U7 | Ícones de item são o centro 8×8 do tile 16×16 | usabilidade | features fora do centro não aparecem | pequeno | aberto |
| U6 | **Não existe áudio nenhum** | usabilidade | o port é mudo | grande | aberto |
| P7 | O burst do LOD1 chega a 5 chunks por frame | FPS | ~130 ms em ~3 frames por shift | grande | aberto |

---

## 1. Usabilidade num painel de 1,54"

### U1 — O retículo sumia em terreno claro — **CORRIGIDO**

O retículo é o único elemento do HUD desenhado direto sobre o mundo sem barra
de fundo. O próprio arquivo estabelece a regra no comentário logo acima
(`voxel_renderer.c`, "Every HUD label sits on a dark bar: at 240x240 the sky and
terrain behind it can be any brightness"), e o retículo era a exceção: uma cruz
de 13 px, 1 px de espessura, branca ou dourada, sem contraste garantido. Contra
neve, areia ou céu claro ela simplesmente some — e é a mira da ação principal
(minerar/colocar).

Corrigido com uma borda escura de 1 px em volta de cada braço (13 pixels de
retículo, 117 escuros), em duas passadas para que as bordas não comam os pixels
claros vizinhos. Antes/depois: `build/reticle-ab.png`.

### U2 — Dois glifos que faltavam, e o buraco silencioso — **CORRIGIDO**

`glyph_for` cobre dígitos, A–Z maiúsculo e `[ ] > < - .`. Qualquer outro
caractere devolve `NULL` e **desenha nada, mas o cursor avança 4 px** — o
resultado é um buraco silencioso no meio da string, não um erro.

Varredura de todas as strings literais do renderizador contra o conjunto de
glifos: **`/` e `+` são usados em texto de UI e não existiam**.

| string | onde | o que aparecia |
|---|---|---|
| `"%s %s %u/%u"` | `tool_label`, HUD em scale 2, sempre visível jogando | `DIA PICK 1562 1562` |
| `"%s %02u/%02u"` | pane de craft, ingredientes | `PLANKS 02 03` |
| `"%u/%u"` | pane de craft, contagem | `2 3` |
| `"%d/%d COLUMNS"` | tela de carregamento | `12 25 COLUMNS` |
| `"UPDN ITEMS L+R SLOT A PIN B CLOSE"` | dica do inventário | `L R` |

Confirmado por captura antes da correção: `build/toollabel-zoom.png` mostra
`DIA PICK 1562 156` (o `/` ausente). Depois: `build/toollabel2-zoom.png` mostra
`DIA PICK 1562/1562`.

Junto, `glyph_for` agora **dobra minúsculas para maiúsculas** antes do lookup.
A fonte não tem minúsculas, e nenhuma string de UI usa — mas uma que usasse
perderia a letra em silêncio, e isso é uma classe inteira de defeito que custa
uma linha para eliminar.

### U3 — O HUD ocupa 29% da altura da tela

Geometria da faixa inferior (`draw_hotbar`, `voxel_renderer.c`), com a tela em
240 px:

| elemento | linhas | px |
|---|---|---|
| rótulo da ferramenta (scale 2) | 170–184 | 15 |
| nome do bloco selecionado (scale 2) | 186–202 | 17 |
| barra de vida (10 corações 7×6) | 204–212 | 9 |
| hotbar (9 slots 18×20) | 218–238 | 21 |
| **total** | **170–240** | **70 = 29%** |

Mais as dicas no topo (y=8, barra em 6–13). O mundo visível fica com ~65% da
altura. Num painel de 1,54" isso é muito: são 2,9 mm de altura dedicados a
rótulos que só mudam quando o jogador troca de item.

**Sugestão.** Auto-ocultar a faixa de rótulos (ferramenta + nome do bloco)
depois de ~3 s sem troca de seleção, reexibindo por ~2 s a cada troca; ou
condensar as duas linhas numa só. Nenhuma das duas mexe no mundo, e as duas são
verificáveis por captura. A hotbar e os corações devem ficar — são informação
contínua.

### U4 — O texto que ensina o jogo é o menor do jogo

Contagem no arquivo: **30 chamadas de `draw_text`/`draw_text_bar` em `scale 1`
contra 10 em `scale 2`**. E as duas dicas que ensinam os controles estão no
menor corpo:

| string | scale 1 | scale 2 | cabe em 240? |
|---|---:|---:|---|
| `"SEL USE/CRAFT"` (13 chars) | 52 px | 104 px | sim |
| `"R MINE  L PLACE  START"` (22 chars) | 88 px | 176 px | sim |
| `"A JUMP  B RUN  X PLACE  Y ITEMS"` (31 chars) | 124 px | 248 px | **não** |

Duas das três cabem em `scale 2` numa linha; a terceira precisa encurtar
(`"A JUMP B RUN X PLACE Y ITEMS"` = 28 chars = 224 px, cabe). É a mudança de
maior valor por linha de código em toda esta lista: num painel de 1,54" o
glifo de 3×5 px mede 0,49 mm de largura, e é o texto que o jogador precisa ler
enquanto joga.

### U5 — Sem feedback de dano

`grep` por `damage_flash|hurt|red_flash` em `src/`: **nada**. A vida cai (os
corações mudam), mas não há flash, borda nem agitação de câmera. Num aparelho
pequeno, com o olho no centro da tela, uma queda de vida na periferia inferior
é fácil de não ver — e cair de um penhasco passa a ser uma surpresa.

Custo: guardar `previous_health` em `Game`, comparar em `game_update`, e pulsar
uma borda vermelha de 2–3 px por ~6 frames em `voxel_renderer_draw`. Zero
pixel de mundo.

### U6 — Não existe áudio nenhum

`grep` por `snd_`, `pcm`, `alsa`, `/dev/snd`, `audio`, `sound` em `src/` e
`include/`: **vazio**. Minerar, quebrar, colocar, levar dano, abrir menu, achar
minério — tudo mudo. É a maior lacuna sensorial do port e a única desta lista
que muda a sensação do jogo, não só a legibilidade.

Não é trivial: precisa de um caminho de saída (ALSA/PCM no SoC do RG Nano),
mistura de 2–4 canais, e um banco de blips. Mas 4–6 sons de 40 ms resolvidos
por software mudariam mais a percepção de qualidade do que qualquer item
gráfico desta auditoria. **Nada foi medido nem testado no aparelho aqui** — é
uma recomendação, não um resultado.

### U7 — Ícones de item são o centro 8×8 de um tile 16×16

`draw_item_icon` amostra `atlas_alpha(tile, 4 + px, 4 + py)` — o quarto central
do tile. Medido no atlas (`assets/minenano-atlas.ppm`, 128×256, 16×16 por
tile), comparando o centro 8×8 com o tile 16×16 inteiro:

- **39 dos 40 tiles perdem 30–60% da variedade de cor** no recorte central
  (exemplos: tile 12 → 50 cores contra 121; tile 31 → 51 contra 112; tile 1 →
  34 contra 82).
- Uma feature que não esteja no centro — a bolha de um minério, uma borda de
  tijolo, a costura de uma tábua — não aparece no ícone.

Há espaço para 16×16: o slot da hotbar é 18×20 e a célula da grade do
inventário é 27×22 (com o ícone 8×8 em +3,+3 e a contagem em +14,+9). O
trabalho não é o desenho — é o layout: com um ícone 16×16 a contagem precisa
ir para o canto inferior direito **sobre** o ícone (como no original), e
`draw_number` hoje não tem sombra, então precisa de uma para continuar legível
sobre textura.

---

## 2. Desempenho

### P1 — Column-range skip em SHORT/NORMAL — **CORRIGIDO**

Detalhe completo em `docs/COLUMN_RANGE_SKIP_REPORT.md`. Resumo: o skip foi
embarcado ligado em todos os presets, e uma célula pulada não é de graça — a
simulação a percorre passo a passo e continua além do fog. Medido intercalado
(5 cenas × 3 presets × 15 repetições, mediana, flags de shipping):

| preset | OFF | ON | delta |
|---|---:|---:|---:|
| SHORT (18 steps / fog 9) | 14–16 ms | 24–38 ms | **+58% a +125%** |
| NORMAL (30/15) | 18–25 ms | 25–38 ms | **+16% a +49%** |
| FAR (240/96) | 16–27 ms | 15–25 ms | −0,1% a −11% |

Depois de preset-gated (só FAR): SHORT −1,2% a +0,1%, NORMAL −0,1% a +0,4%,
FAR inalterado.

### P2 — Geração LOD1 — **CORRIGIDO** (o *hoist*)

`generate_chunk` recalculava as quatro alturas de superfície 64 vezes por
coluna. Invertidos os laços para `(x, z)` por fora: **754 → 447 ms** no melhor
caso da janela de 49 chunks, 15,4 → 9,1 ms/chunk, byte-idêntico. Ver
`docs/LOD1_STREAM_AUDIT.md`.

### P3 — `biome_tint` e `face_ao` re-resolvem a coluna que já existe

A revisão paralela levantou isto como hipótese e marcou **"não medido"**. Medido
agora com os timers de detalhe do renderizador (1 pixel em 64; os valores abaixo
são a acumulação × 64), cena `overlook` (grama densa), FAR, 240×240, host:

| região do shade | ms | fração do shade (5,69 ms) |
|---|---:|---:|
| `ns_sh_ao` (resolve + AO + luz) | 2,18 | 38% |
| `ns_sh_tint` (bloco de tint de bioma) | 1,42 | 25% |
| `ns_sh_tex` (UV + atlas + rachaduras) | 1,36 | 24% |
| `ns_sh_core` (fog + shade final + contorno) | 1,15 | 20% |

Contadores na mesma cena: `sh_tint_eval` **37.576** (com `tint_applied` 24.213)
e `sh_ao` **37.480** com `sh_probes` **149.920** — exatamente 4 sondas por
chamada, como o código sugere.

Somados, AO + tint são **~3,6 ms de 5,7 ms de shade**, ou **~12% do draw** numa
cena de grama. `biome_tint` faz cinco `world_get_biome` por pixel de
grama/folha (o centro + 4 vizinhos a ±2 blocos) e só depois decide a cor;
`face_ao` descarta a `hit_view` que `shade_hit` já resolveu e faz o próprio
`world_resolve_column`. O vizinho está quase sempre na mesma coluna do hit, e
reusar a view sob a guarda `(px>>4, pz>>4)` é bit-exato — o mesmo padrão que o
cache de coluna por frame já usa no DDA.

### P4 — O LOD1 custa +12% a +42% do draw e vale de 0 a 16.516 pixels

Medido (host, FAR, 240×240, stats on), por cena:

| cena | draw ms | lod1 ms | raios no LOD1 | LOD1 unknown | **pixels pintados pelo LOD1** |
|---|---:|---:|---:|---:|---:|
| far | 27,7 | 6,55 | 39.539 | 2.729 | **11.107** |
| high | 31,5 | 7,16 | 47.463 | 3.056 | **16.516** |
| flat | 33,5 | 5,60 | 21.645 | 13.716 | **313** |
| overlook | 27,0 | 2,61 | 20.120 | 10.693 | **96** |
| sky | 37,2 | 4,01 | 35.614 | 9.247 | **0** |

`lod1_budget` é 0 em todas: nenhum raio esgota os 384 passos. O `unknown` é a
borda do cache (224 blocos), que no FAR fica além do fog (96) e por isso é
invisível — o desenho está correto.

**O que isto diz.** O LOD1 é barato onde não pinta nada (`sky`: 4 ms por zero
pixels) e caro onde pinta muito (`high`: 7,2 ms por 16,5 mil pixels). E
A/B intercalado do custo do LOD1 por preset (host, 240×240):

| preset | delta do LOD1 |
|---|---|
| SHORT | +0,14% / −0,09% / +0,05% |
| NORMAL | −0,21% / +0,02% / −0,20% |
| FAR | **+12,3% / +24,8% / +42,3%** |

Ou seja: **em SHORT e NORMAL o LOD1 custa zero porque nunca é alcançado** — o
orçamento (18/30 passos) não chega à borda da janela detalhada, então nenhum
raio faz o handoff. Isto fecha uma hipótese de otimização que parecia boa (não
há trabalho desperdiçado a desligar nesses presets) e confirma que o custo do
LOD1 é um problema exclusivo do FAR.

O que sobra de alavanca no FAR é o caso "cena `sky`": raios que sobem atravessam
o LOD1 até o teto do mundo para terminar em céu. O *post-fog cap* já para o raio
descendente; o ascendente não pode ser parado pela mesma regra (o céu difere da
cor do fog), então o custo ali é a travessia de seções vazias. Não há número de
ganho medido para uma mudança aqui — fica registrado como a próxima pergunta,
não como uma recomendação.

### P5 — A escada AUTO não vê o custo fixo de apresentação

`main.c` mede `render_seconds` **só em volta de `voxel_renderer_draw`** e é isso
que alimenta a escada (`ADAPT_UP_SECONDS 0.032`, `ADAPT_DOWN_SECONDS 0.017`,
`ADAPT_INTERVAL 30`). Ficam fora da conta:

- `fbdev_present`: 57.600 pixels de conversão para RGB565, **independente da
  resolução interna**;
- o upscale da resolução interna para 240×240 (dentro do draw, então este sim
  é contado).

Com o `PIXEL FILL` do aparelho em **18,29 ns/pixel** (MEDIDO, sessão v2), a
conversão de apresentação custa **~1,05 ms por frame que não encolhe quando a
escada desce**. A 30 FPS é ~3% do orçamento; a 144 px, onde o draw cai para
~9,5 ms host (~37 ms projetados no aparelho), a fração cresce. E o inverso
também vale: um frame perdido por streaming **não** aparece em `render_seconds`,
então a escada não reage a ele — o que é correto (descer a resolução não
ajudaria) mas significa que o AUTO não é um remédio para o P7.

### P6 — A escada de resolução medida

Host, FAR, LOD on, mediana de 11 repetições intercaladas:

| resolução | high | overlook | flat | razão de pixels | ms/pixel relativo |
|---|---:|---:|---:|---:|---:|
| 240 | 19,39 | 19,02 | 24,20 | 1,000 | 1,00 |
| 200 | 13,60 | 12,61 | 17,38 | 0,694 | 0,72 |
| 176 | 10,55 | 9,79 | 13,33 | 0,538 | 0,55 |
| 160 | 8,74 | 8,15 | 11,24 | 0,444 | 0,46 |
| 144 | 7,12 | 6,63 | 9,47 | 0,360 | 0,39 |

O tempo segue os pixels quase linearmente (0,360 de pixels → 0,39 de tempo).
Duas consequências:

1. **Descer a resolução é a alavanca mais forte e mais previsível que existe**
   neste renderizador — mais do que qualquer skip.
2. **PROJEÇÃO**: com o aparelho em 95,65 ms a 240×240 FAR LOD on (MEDIDO,
   sessão v2), a razão 0,39 dá **~37 ms ≈ 27 FPS a 144×144**. Isto é projeção
   por razão de pixels, não medição, e a pose da sessão v2 pode ser pior que a
   média. Ainda assim: **o FAR provavelmente não fecha 30 FPS nem no fundo da
   escada**, o que bate com o comentário já existente em `CONTROLS.md` sobre o
   144 existir porque 160 fica acima do orçamento.

### P7 — O burst do LOD1 chega a 5 chunks por frame

`MAX_SUBSTEPS = 5` e cada substep chama `game_load_progress` → `game_step_lod` →
**um** `lod_stream_step`. Com ~9,2 ms/chunk host após o *hoist*, um shift de
janela (14 chunks, a cada ~64 blocos andados) entrega **~130 ms de trabalho em
~3 frames seguidos**. É o congelamento periódico que o jogador sente ao andar.

A auditoria de streaming já provou que a política **concentra** trabalho que
existe, não o cria: 24,1 chunks gerados por 100 blocos, contra o mínimo
geométrico de 21,9 para uma janela de 7 de largura. E a mudança de "uma unidade
por frame" já foi **recusada com medição** para o mundo detalhado
(`MEMORY.md`). A causa raiz do custo por chunk continua sendo
`worldgen_block_at` (98,2% do tempo em 1,8% das células — o ramo `straddle`),
que exige instrumentar `worldgen.c` para atacar.

**Não re-propor a subdivisão sem evidência nova.** O que mudou desde a recusa
é só o custo por chunk (−40%), que muda a constante, não o argumento.

---

## 3. Gráficos

### G1 — Sem dither no apresentador de 565

`src/platform/rg_nano/fbdev.c:96-99` converte para RGB565 truncando os 3 bits
baixos de cada canal:

```c
dest[x] = (uint16_t)((((rgb >> 16) & 0xf8) << 8) |
                     (((rgb >> 8) & 0xfc) << 3) |
                     ((rgb & 0xf8) >> 3));
```

Dois defeitos no mesmo par de linhas:

1. **Truncamento, não arredondamento.** O erro é sempre para baixo, até 1 LSB
   por canal — o que empurra todo o quadro meio degrau para o escuro.
2. **Sem dither.** Num gradiente (o céu, que é metade do quadro) isso produz
   bandas visíveis: com 5 bits de verde, um gradiente de 256 níveis colapsa em
   32 degraus.

Um Bayer 4×4 indexado por `(x & 3, y & 3)` antes do truncamento custa uma
leitura de tabela e uma soma **por pixel de saída** — 57.600 pixels por frame,
fora de todo gate de raio, numa passada que já existe. As sondas leem
`fb->pixels` antes do present, então nenhuma imagem de teste muda.

**Não aplicado, e o motivo é honesto:** `fbdev.c` inclui `<linux/fb.h>` e não
compila nesta máquina host (a própria skill de build registra isso), então eu
não consigo verificar a mudança — nem a legibilidade do texto do HUD, que o
dither também afeta. A mudança é pequena e bem especificada, mas ela precisa de
uma sessão no aparelho para ser aceita. Fica como o item gráfico de maior
relação valor/risco **para quem tiver o aparelho na mão**.

### G2 — Água com mistura constante

`WATER_BLEND` é 96 de 256, fixo, sem variação com a distância ou a profundidade.
O re-cast já calcula `back_dist`, e `back_dist - distance` é a espessura de água
atravessada: escalar a mistura por ela lê como profundidade sem raio novo. Muda
pixels de água, então o gate de proveniência precisa de nova linha de base para
a água (a cobertura de água, que é o que o `src` mede, deve continuar idêntica).

### G3 — A silhueta do horizonte é worldgen

Já documentado em `LIMITATIONS.md`: um platô de +-3 blocos ao longo de mais de
200 blocos silhueta como uma aresta reta, e a 2 blocos por célula de LOD1 ele
tem topo plano. Nenhum ajuste de renderer conserta isso; precisa de terreno
diferente ou representação mais fina.

---

## 4. O que NÃO vale mexer (já refutado com evidência)

Para não repetir experimentos caros:

| ideia | veredito | onde |
|---|---|---|
| uma unidade de streaming por frame | **recusada** — 0,0% de frames bloqueados a menos, janela 2,0–4,0× mais lenta para ficar residente | `MEMORY.md`, `UX_GAMEPLAY_REVIEW_APPLIED.md` §8 |
| cache de resolução do `lod1_probe` | sem ganho medido (mediana +0,03 ms) | `lod.h`, `tests/lod_probe_ab.c` |
| desligar o LOD1 em SHORT/NORMAL | **custo já é ~0** — o orçamento não alcança a borda da janela (medido, §P4) | esta auditoria |
| subir o cache detalhado para 7×7 | pendente de benchmark no aparelho | `LIMITATIONS.md` |
| LOD2 / LOD3 / LOD4 | fechado como protótipo por acordo | `LIMITATIONS.md` |
| `CALIBRATE` como recurso | não é recurso; só harness | `MEMORY.md` |
| barra de fome / stamina / sede | nunca; `food` fica sem desenho | `MEMORY.md` |

---

## 5. Ordem sugerida

1. ~~Column-range skip preset-gated~~ — **feito**, `+58…+125%` → `~0` em SHORT/NORMAL.
2. ~~LOD1 *hoist*~~ — **feito**, `−40%` no fill da janela, byte-idêntico.
3. ~~Glifos `/` e `+`, dobra de minúsculas~~ — **feito**, 5 strings consertadas.
4. ~~Retículo com borda escura~~ — **feito**.
5. **U4 — subir as duas dicas de controle para `scale 2`** (uma por linha). Puro
   HUD, verificável por captura, maior ganho de legibilidade por linha de todo
   o relatório.
6. **P3 — `biome_tint`/`face_ao` com a view já resolvida.** ~12% do draw numa
   cena de grama, bit-exato sob a guarda de mesma coluna, mesmo padrão do cache
   de coluna por frame que já existe.
7. **U3 — auto-ocultar a faixa de rótulos do HUD.** Devolve ~15% da altura da
   tela ao mundo.
8. **G1 — dither + arredondamento no apresentador de 565.** Uma leitura de
   tabela por pixel de saída; precisa de sessão no aparelho para ser aceita.
9. **U5 — flash de dano.** Poucas linhas, zero pixel de mundo.
10. **U7 — ícones 16×16.** Precisa resolver a contagem sobre o ícone.
11. **U6 — áudio.** O maior salto sensorial e o mais caro; precisa de saída de
    áudio no SoC e um banco de sons.

---

## 6. Como reproduzir

Harnesses desta auditoria (fora da suíte, como os outros instrumentos):

```bash
# custo do LOD1 por preset + escada de resolução + split de fase
zig cc -target x86_64-windows-gnu -O2 -DMINENANO_TESTING \
  -Iinclude -Isrc/game -Isrc/renderer -Itests /c/tmp/audit_ab.c \
  tests/preview_scenes.c src/game/{shapes,game,save,world,region_store,worldgen,lod,lod2}.c \
  src/renderer/{sky,voxel_renderer}.c -lm -o build/tests/audit_ab.exe
./build/tests/audit_ab.exe assets/minenano-atlas.ppm

# rótulo da ferramenta (glifo '/')
zig cc ... /c/tmp/toollabel.c ... -o build/tests/toollabel.exe
./build/tests/toollabel.exe build/toollabel.ppm assets/minenano-atlas.ppm

# variedade de cor dos ícones no atlas
python /c/tmp/icon_stats.py assets/minenano-atlas.ppm

# varredura de caracteres sem glifo
python /c/tmp/glyph_scan.py
```

Capturas: `build/reticle-ab.png` (retículo), `build/toollabel-zoom.png` e
`build/toollabel2-zoom.png` (antes/depois do `/`), `build/inv2-hint2.png`
(o `+`), `build/night-sky-ab.png` (estrelas, sessão anterior).

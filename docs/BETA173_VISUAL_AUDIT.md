# Auditoria visual — Restauração Beta 1.7.3

Documento de direção de arte. Não é uma troca de texturas: é a auditoria do que
o Minenano mostra hoje contra a **linguagem visual** da era Beta 1.7.3, item por
item, com evidência de código e captura.

Irmãos deste documento: [BETA_1_7_3_ROADMAP.md](BETA_1_7_3_ROADMAP.md) (fases de
produto) e [BETA_1_7_3_BLOCKS.md](BETA_1_7_3_BLOCKS.md) (catálogo nominal).

> Frase de aceitação da tarefa:
> `BETA 1.7.3 VISUAL RESTORATION AUDIT CONCLUÍDO — IMPLEMENTAÇÃO FEITA POR ETAPAS E VALIDADA VISUALMENTE.`

---

## 1. Escopo e não-objetivos

**Em escopo:** paleta, texturas, iluminação, céu, fog, água, terreno, folhagem,
HUD, fonte, retículo, ícones, painéis, partículas. Tudo obtido por *assets,
paleta, iluminação, fog, UI e composição*.

**Fora de escopo, e por quê:**

| Não fazer | Motivo |
|---|---|
| Alterar o worldgen | A geração é apresentada com outra direção de arte, não reescrita. |
| Alterar a render distance | Tarefa separada; mede-se no aparelho, não aqui. |
| Otimizar o sky por FPS | Já medido: o sky não é alavanca de FPS. A mudança é artística. |
| Tocar no DDA / hot path sem prova | Ver §6. |
| Remover occupancy, feature cache, column-range | Todos têm prova de byte-identidade e de ganho. |
| Reabrir LOD2 | Recusado em rodada anterior. |
| PBR, normal maps, specular, bloom, SSAO, soft shadows, SSR, shaders | Não são a época, e o aparelho não os comporta. |
| Áudio | Frente separada. Aqui só se registra que não existe (§5.15). |
| Copiar assets/texturas/código do Minecraft ou extrair do JAR | Ver §7. |

---

## 2. Método e proveniência da evidência

### 2.1 Conjunto fixo de cenas (gate visual)

`scripts/beta173_gate.sh <before|after> [size]` captura 16 cenas em 240×240
(mais uma em 176×176) contra o atlas de `assets/`. O seletor de cena e o de
overlay são o mesmo argumento do harness (`tests/render_preview.c`), então uma
captura é **ou** câmera **ou** HUD.

| # | Cena do gate | Seletor | Fase | Dist. |
|---|---|---|---|---|
| 01 | Floresta de dia | `forest` | 0.50 | SHORT |
| 02 | Montanha / panorama | `overlook` | 0.50 | SHORT |
| 03 | Praia / oceano | `beach` | 0.50 | SHORT |
| 04 | Rio / água | `water` | 0.50 | SHORT |
| 05 | Pôr-do-sol | `overlook` | 0.75 | SHORT |
| 06 | Noite | `overlook` | 0.00 | SHORT |
| 07 | Água + terra (borda) | `border` | 0.50 | SHORT |
| 08 | Grass close-up (material) | `grass` | 0.50 | SHORT, HUD off |
| 09 | HUD + vida | `health` | 0.50 | SHORT |
| 10 | Inventário | `inventory` | 0.50 | SHORT |
| 11 | Bancada / craft | `crafting` | 0.50 | SHORT |
| 12 | Céu (zênite) | `sky` | 0.50 | SHORT |
| 13 | Floresta, FAR | `forest` | 0.50 | FAR |
| 14 | Montanha, FAR | `overlook` | 0.50 | FAR |
| 15 | Praia em 176×176 | `beach` | 0.50 | SHORT |
| 16 | Rachaduras de mineração | `mining` | 0.50 | SHORT |

Capturas **ANTES** desta rodada:
`build/beta173/before/01-forest-day.png` … `16-mining-cracks.png`
(+ `.ppm` de mesma origem). Reprocesso determinístico: mesma semente
(`0x51ed2701`), mesmo atlas, mesma câmera por cena.

**Lacuna do instrumento:** não existe cena de **caverna** nem de **vila**.
Hoje elas só podem ser julgadas pelo código de iluminação, não por captura.
Isso é uma pendência do gate, não do jogo (§5.14, P1).

### 2.2 Regra de comparação

Nada aqui se aceita por "parece muito parecido". Cada item abaixo traz:

`referência → característica observada → estado atual → diferença → ação
proposta → impacto esperado → risco → classificação → prioridade`

Classificação: **MATCH** (já é a época) · **CLOSE** (direção certa, ajuste fino)
· **DIFFERENT** (lê como outra época/estilo) · **MISSING** (não existe).

### 2.3 Ferramenta de prova para qualquer mudança de sombreamento

Qualquer item que toque `shade_hit` passa por `tests/shade_gate.c`: o mapa de
aterrissagem (`land`) e o mapa de origem (`src`) por pixel, mais os hashes dos
pixels só-céu e só-haze, têm de ficar **idênticos**; só `frame` pode mudar. É
assim que se prova que uma mudança de arte não mexeu em geometria nem em
alcance.

---

## 3. Resumo executivo

O Minenano já tem **a estrutura certa** da época: raycaster com fog que termina
exatamente onde a textura termina, paleta por colormap multiplicando camadas de
detalhe neutras, luz funcional de céu/tocha separadas, céu com sol/lua/estrelas
e nuvens geométricas. A distância para a Beta 1.7.3 não está na arquitetura —
está em **quatro números e duas decisões de cor**:

1. **Ambiente alto demais** (`ambient = 0.42 + 0.40·daylight` → 0.82 ao meio-dia)
   somado a um `face_shade` de amplitude pequena: o resultado é superfície
   lavada, sem o contraste duro topo/lateral/fundo da época.
2. **Fog curto demais** (SHORT fecha em **9 blocos**, NORMAL em **15**) e na cor
   do horizonte: o terreno vira sopa azul antes de o jogador ver qualquer coisa.
3. **Água lavada**: base `(52,110,220)` mas com `WATER_BLEND = 96/256` (37,5%)
   puxando para a superfície de trás — lê como cinza-claro, não como azul forte.
4. **Verde menta**: `GRASS_DETAIL = 204` (0,80 do branco) no detalhe neutro,
   multiplicado por um colormap claro, dá pastel em vez de verde saturado.

Somam-se a isso **duas decisões de UI** que puxam para "moderno": o painel
`PANEL_BG 0x101a24` (azul-escuro chapado, lê como app) e o ícone de hotbar, que
é um **recorte 8×8 do centro** de um tile 16×16.

---

## 4. Evidência visual (ANTES) — o que as capturas mostram

| Cena | O que a captura mostra hoje | Leitura contra a era |
|---|---|---|
| 02-mountain / 14-mountain-far | Terreno além de ~10 blocos dissolve em azul-cinza; nenhuma massa verde sobrevive | **DIFFERENT** — a era mantinha saturação muito mais longe |
| 04-river-water / 07-water-land-border | Água quase da cor do céu, sem banda visível | **DIFFERENT** — água da era é azul forte e bandeada |
| 08-grass-close | Verde menta claro, mottle suave e de baixo contraste; bloco de terra é um quadrado marrom chapado | **DIFFERENT** — era: verde mais profundo e mottle visível |
| 05-sunset | Laranja quente correto, mas o terreno some no fog quente | **CLOSE** — transição existe, densidade excessiva |
| 06-night | Noite escura de verdade, céu azul-escuro, estrelas presentes | **CLOSE** — direção certa |
| 12-sky-noon | Azul de dia bom, nuvens geométricas | **CLOSE** — borda de nuvem macia demais |
| 09-hud-health | 10 corações + hotbar compactos, sem fome | **MATCH** |
| 10-inventory | Painel azul-escuro chapado com borda fina clara | **DIFFERENT** — era: painel claro com borda escura |
| 16-mining-cracks | Teia escura legível sobre o alvo | **CLOSE** |

---

## 5. Auditoria item por item

### 5.1 Paleta geral — **DIFFERENT** (P0)

- **Referência:** cores fortes, variação simples, contraste claro, leitura
  imediata em 240×240.
- **Observado:** o colormap multiplica camadas neutras claras; o resultado em
  tela é dessaturado.
- **Estado atual:** `scripts/generate_texture_atlas.py` — `GRASS_DETAIL = 204`,
  `LEAF_DETAIL = {6:168, 124:190, 125:140}`, `DIRT_BASE = (134,96,62)`.
  O multiplicador é `tint_neutral` (`src/renderer/voxel_renderer.c`) contra
  `worldgen_grass_tint` / `worldgen_leaf_tint`.
- **Diferença:** o detalhe neutro está ~0,80 do branco onde a era ficava perto de
  0,57; a saturação final cai.
- **Ação proposta:** baixar as bases neutras (grass e folhas) e conferir o
  colormap; **não** reescrever as texturas, só o nível de detalhe. Medir o
  resultado em 08-grass-close e 01-forest-day.
- **Impacto esperado:** zero em FPS (mudança de constante de geração de atlas).
- **Risco:** baixo — mexe só no PNG/PAM do atlas; a byte-identidade do mundo não
  é afetada. `shade_gate` deve manter `land`/`src`/`sky`/`haze`.

### 5.2 Grass — **DIFFERENT** (P0)

- **Referência:** verde profundo, topo com mottle escuro/claro visível, lateral
  de terra com franja irregular.
- **Estado atual:** topo e franja já são camada neutra + colormap
  (`grass_top_pixel`, `grass_side_pixel`, `grass_fringe_depth`), franja de 2–4 px
  com sombra de 1 px. Correto em estrutura.
- **Diferença:** clareza/contraste do mottle e saturação final.
- **Ação proposta:** dentro do item 5.1 — aumentar a amplitude de
  `grass_mottle` e reduzir a base neutra.
- **Risco:** baixo.

### 5.3 Dirt — **CLOSE** (P0)

- **Estado atual:** `dirt_pixel`, base `(134,96,62)`, clumps de 3×3 e 3
  pedrinhas fixas; compartilhado com a lateral do grass.
- **Diferença:** lê chapado na captura 08 (o bloco isolado quase não mostra
  variação).
- **Ação proposta:** aumentar a amplitude do tom por clump, manter a paleta.
- **Risco:** baixo. **Não** quebrar a igualdade byte a byte entre `dirt_pixel` e
  o solo sob a franja.

### 5.4 Stone — **CLOSE** (P0)

- **Estado atual:** tile 3, fissuras determinísticas, base 126/126/128.
- **Diferença:** as fissuras são finas e regulares; a era tinha poucas fissuras
  e mais manchas.
- **Ação proposta:** menos linhas, mais patch de 2×2.
- **Risco:** baixo.

### 5.5 Cobblestone — **CLOSE** (P1)

- **Estado atual:** `cobble_pixel` faz flood fill de 6 sementes em células 2×2,
  com mortar escuro e rim iluminado — já é a leitura da era (pedras irregulares,
  não grade).
- **Diferença:** contraste do mortar.
- **Ação proposta:** ajuste de tom apenas.
- **Risco:** baixo.

### 5.6 Wood / planks — **CLOSE** (P1)

- **Estado atual:** `plank_pixel` (4 réguas, veio, nó ocre), casca com sulcos
  verticais, topo com anéis.
- **Diferença:** contraste entre réguas pequeno em 240×240.
- **Ação proposta:** engrossar a costura e o realce.
- **Risco:** baixo.

### 5.7 Leaves — **CLOSE** (P1)

- **Estado atual:** três tiles neutros com buraco de cutout agrupado por hash em
  blocos de 2 px (`leaf_hole`), tintas por colormap.
- **Diferença:** densidade/contraste; silhueta boa.
- **Ação proposta:** junto com 5.1 e 5.14.
- **Risco:** o predicado do buraco é **compartilhado** entre alpha e detalhe —
  mexer num sem o outro faz nascer texel preto opaco. Manter a regra.

### 5.8 Sand — **CLOSE** (P0)

- **Estado atual:** base `(231,219,167)`, quase sem speckle — correto para a era.
- **Ação proposta:** nenhuma além de conferir contra o fog quente.
- **Risco:** baixo.

### 5.9 Água — **DIFFERENT** (P0)

- **Referência:** azul forte, baixa complexidade, banda simples, transparência
  discreta.
- **Estado atual:** `water_pixel` (base `(52,110,220)`, uma crista clara a cada
  7 linhas); `block_color(BLOCK_WATER) = (48,104,198)`; e no caminho de
  renderização `color = lerp_rgb(color, back, WATER_BLEND)` com
  `WATER_BLEND = 96` (37,5%), mais `UNDERWATER 0x18407c` a 107/256 submerso.
- **Diferença:** o blend de 37,5% para a superfície de trás lava a cor; nas
  capturas 04 e 07 a água é quase da cor do céu.
- **Ação proposta:** reduzir `WATER_BLEND` e/ou subir a saturação da base;
  conferir a banda em 04 e 07. **Não** adicionar reflexo, SSR ou shader.
- **Impacto esperado:** zero em FPS (uma constante de blend).
- **Risco:** `WATER_BLEND` é coberto por `tests/blend_ab.c` — a mudança tem de
  manter o teste coerente; a continuação de re-cast da água não pode mudar.

### 5.10 Glass — **CLOSE** (P1)

- **Estado atual:** moldura de 1 px, glints de canto, cutout binário.
- **Ação proposta:** manter; só alinhar a cor ao item 5.1.
- **Risco:** baixo.

### 5.11 Minérios — **CLOSE** (P1)

- **Estado atual:** `ore_pixel` desenha 3 pepitas sólidas com rim claro em cima/
  esquerda e escuro embaixo/direita — exatamente a direção de luz única da era.
- **Ação proposta:** nenhuma estrutural.
- **Risco:** baixo.

### 5.12 Iluminação direcional — **DIFFERENT** (P0)

- **Referência:** contraste claro topo/lateral/fundo, sombras fortes, pouca
  aparência de luz ambiente moderna.
- **Estado atual:** `src/renderer/sky.c` monta por frame
  `face_light[axis][step+1] = ambient + direct·0.34·daylight + direct_moon·0.30·moon_weight`,
  com `ambient = 0.42 + 0.40·daylight` (→ **0.82** ao meio-dia). O contraste fixo
  por orientação é `face_shade` em `voxel_renderer.c` (~L4781): topo **1.00**,
  N/S **0.84**, L/O **0.68**, fundo **0.52**.
- **Diferença:** com ambiente 0.82, a faixa efetiva de uma face ao meio-dia vai
  de ~0,82 a ~1,16 — quase plana. A era tinha ambiente baixo e degraus duros.
- **Ação proposta:** baixar o ambiente de dia e/ou ampliar `face_shade`
  (topo 1.00, N/S ~0.80, L/O ~0.60, fundo ~0.50), preservando a assinatura da
  função. Uma constante por vez, com captura 01/02/12 antes e depois.
- **Impacto esperado:** zero em FPS (constantes por frame).
- **Risco:** o céu amostra `face_light`; qualquer mudança tem de manter
  `sky`/`haze` do `shade_gate` idênticos ou a mudança está errada.
- **Prova obrigatória:** `tests/shade_gate.c` — só `frame` pode mover.

### 5.13 Luz funcional (tocha, caverna, noite) — **CLOSE** (P0)

- **Estado atual:** `sky_light_scale` e `block_light_scale`, ambos
  `0.10 + 0.90·nível/15`, combinados por **máximo** (não multiplicação);
  `LIGHT_NIGHT_FLOOR 0.26` impede a noite de zerar.
- **Diferença:** a noite (captura 06) já lê escura e as tochas são absolutas —
  bom. Falta evidência de **interior**: sem cena de caverna não há captura.
- **Ação proposta:** criar a cena de caverna (item do gate) antes de julgar.
- **Risco:** baixo.

### 5.14 Fog / distância atmosférica — **DIFFERENT** (P0)

- **Referência:** distância atmosférica da era — o terreno perde saturação
  gradualmente, mas continua legível.
- **Estado atual:** `render_dist_presets` em `voxel_renderer.c`:
  **SHORT `{18 passos, fog 9.0}`**, **NORMAL `{30, 15.0}`**,
  **FAR `{240, 96.0, skip 1}`**. `MAX_FOG = 1.00`, `fog_color = sky_horizon`,
  e `ray_fog_distance` também define onde a textura termina.
- **Diferença:** SHORT fecha o fog em **9 blocos**. Nas capturas 02 e 14 o
  terreno vira azul antes de o olho ler qualquer forma. A era fechava muito mais
  longe.
- **Ação proposta:** afastar o fim do fog de SHORT/NORMAL **sem** mudar a
  render distance, e/ou reduzir a inclinação do fog (fog não-linear: começa
  tarde e sobe rápido no fim). Isso é paleta/curva, não alcance.
- **Impacto esperado:** nenhum em FPS (a curva é uma multiplicação por pixel; o
  custo de célula está em `ray_max_steps`/`ray_lod_distance`, que não mudam).
  **Medir mesmo assim** com o A/B intercalado, porque o caminho de haze pode
  mudar de contagem.
- **Risco:** **alto e conhecido.** `MAX_FOG = 1.00` e textura = fog são o que
  torna a borda do cache invisível por construção. Mexer na curva pode
  reintroduzir a "barreira retangular no horizonte" de
  `docs/LOD1_DEBUG.md`. Toda mudança aqui exige captura de 13/14 (FAR) além de
  02.

### 5.15 Céu — **CLOSE** (P1)

- **Referência:** azul limpo, gradiente simples, transição de horizonte.
- **Estado atual:** `sky.c` — zênite dia `0x4a83c4`, horizonte dia `0x9bc9e1`,
  zênite noite `0x111b36`, horizonte noite `0x304363`, crepúsculo
  `0x71578b`/`0xf0a05b`, chão dia `0x304d32` / noite `0x18271f`.
- **Diferença:** o gradiente já está na direção certa; o crepúsculo é o que mais
  se aproxima.
- **Ação proposta:** **não otimizar**. Só alinhar o crepúsculo e o chão se a
  captura 05 pedir.
- **Risco:** baixo, mas `sky` é hashado no `shade_gate`.

### 5.16 Nuvens — **DIFFERENT** (P1)

- **Referência:** nuvens geométricas, quads brancos chapados, bordas duras.
- **Estado atual:** campo de 64×64 células de 4 blocos, patch de 8 células
  (32 blocos), máscara de bitmap 8×8 com rotação; `cloud_opacity = 0.32 +
  0.58·daylight` (→ **0,90** de dia).
- **Diferença:** opacidade alta + bordas suavizadas faz a nuvem ler como massa
  mole, não como bloco.
- **Ação proposta:** endurecer a borda e reduzir a opacidade máxima de dia;
  manter a deriva.
- **Risco:** baixo.

### 5.17 Sol / lua / estrelas — **MATCH** (P2)

- **Estado atual:** sol e lua com núcleo e realce; estrelas em grade de cubemap
  de ~1 px (`STAR_CELLS 200`), o que resolveu o defeito dos "estilhaços de lua".
- **Ação proposta:** nenhuma.
- **Risco:** não tocar sem motivo.

### 5.18 HUD (vida) — **MATCH** (P0)

- **Estado atual:** 10 corações acima da hotbar a partir de `game->health`;
  **sem** barra de fome; **sem** CALIBRATE como funcionalidade. Ocupa pouco da
  tela.
- **Ação proposta:** nenhuma estrutural; conferir contraste do coração contra
  areia/neve.
- **Risco:** baixo.

### 5.19 Ícones (hotbar / inventário / craft) — **DIFFERENT** (P1)

- **Referência:** item imediatamente identificável, silhueta forte, aparência
  pixel-art.
- **Estado atual:** `draw_item_icon` (`voxel_renderer.c:1264`) desenha um
  **recorte 8×8 do centro** do tile 16×16 — `atlas_alpha(tile, 4 + px, 4 + py)`.
  O cubo na mão usa a face lateral inteira.
- **Diferença:** o recorte central perde a silhueta: uma planta, uma tocha ou um
  trilho viram manchas, porque a arte deles está nas bordas do tile.
- **Ação proposta:** avaliar o tile 16×16 completo reduzido, ou um recorte
  escolhido por bloco (topo para blocos maciços, tile inteiro para sprites
  cross). Manter o custo: hoje é um blit de 8×8; 16×16 é 4× os pixels de ícone,
  e há até 9 slots de hotbar + grade de inventário.
- **Impacto esperado:** pequeno e localizado (só UI desenhada quando aberta).
  **Medir** o frame com o inventário aberto antes e depois.
- **Risco:** médio — o inventário desenha dezenas de ícones.

### 5.20 Fonte — **CLOSE** (P1)

- **Estado atual:** bitmap 3×5 (glifo 3 px, 5 px de altura, avanço 4 px);
  minúsculas dobradas para maiúsculas; `?` e `:` **sem glifo** (buraco silencioso
  que ainda avança 4 px).
- **Ação proposta:** corrigir só legibilidade, espaçamento, glifos e escala;
  **não** trocar por fonte moderna. Adicionar os glifos que faltam.
- **Risco:** baixo. Antes de adicionar qualquer string nova, rodar a varredura de
  glifos (`docs/PORT_AUDIT_2026-09-29.md` §6).

### 5.21 Retículo — **MATCH** (P2)

- **Estado atual:** `draw_reticle` com borda escura de 1 px, desenhada em duas
  passadas para não comer os pixels claros; é o único elemento de HUD sobre o
  mundo sem barra de fundo.
- **Ação proposta:** nenhuma. **Não** criar mira sofisticada.
- **Risco:** não tocar.

### 5.22 Pause / inventário / bancada — **DIFFERENT** (P1)

- **Referência:** caixas pixeladas, texturas simples, contraste forte, layout
  compacto, parte do mesmo jogo.
- **Estado atual:** `PANEL_BG 0x101a24`, `PANEL_EDGE 0x92a0a7`, borda de 2 px,
  preenchimento chapado, abas `BLOCKS / ITEMS / CRAFT`, texto branco/dourado.
- **Diferença:** o painel azul-escuro chapado lê como app moderno, não como a
  caixa clara com borda escura da era.
- **Ação proposta:** trocar a dupla de cores para o par claro/escuro da era,
  manter a estrutura (nada de gradiente, canto arredondado ou sombra).
- **Risco:** baixo — as cores são constantes de UI. **Não** alterar a lógica de
  crafting.

### 5.23 Partículas / feedback — **CLOSE** (P1)

- **Estado atual:** rachaduras de mineração em 10 estágios (tiles 112–121),
  partículas de quebra, destaque de face. Captura 16 mostra a teia legível.
- **Ação proposta:** avaliar o tamanho/cor das partículas contra a paleta nova;
  manter tudo em pixel art barata.
- **Risco:** baixo.

### 5.24 Áudio — **MISSING** (registro)

- **Estado atual:** não existe áudio algum — nenhum ALSA/PCM/`/dev/snd` em
  `src/`. Mineração, colocação, dano e menus são silenciosos.
- **Ação proposta:** **nenhuma nesta tarefa.** Frente separada.
- **Risco:** —

### 5.25 Terreno e composição — **CLOSE** (P0/P2)

- **Estado atual:** massas verdes, cortes fortes, árvores volumosas; a
  complexidade cai com a distância pelo LOD1.
- **Diferença:** a composição é prejudicada principalmente pelo fog curto
  (§5.14) e pela paleta lavada (§5.1) — não pelo worldgen.
- **Ação proposta:** nenhuma mudança de worldgen. Só arte.
- **Risco:** —

### 5.26 Árvores / folhagem — **CLOSE** (P1)

- **Estado atual:** copas compactas, troncos legíveis, três espécies (oak,
  birch, spruce) separadas por sprite e não por matiz.
- **Diferença:** contraste do cutout e saturação.
- **Ação proposta:** junto com 5.1/5.7.
- **Risco:** manter o predicado de buraco compartilhado (§5.7).

---

## 6. Regra de não-tocar no hot path sem prova

O visual **tem** de sair de assets, paleta, iluminação, fog, UI e composição.
Portanto:

- Não alterar o DDA para conseguir o visual.
- Não remover occupancy, feature cache nem column-range skip.
- Não reabrir LOD2.
- Não adicionar shader pesado nem pós-processamento caro.
- Qualquer item acima que por acaso toque `shade_hit` passa obrigatoriamente por
  `tests/shade_gate.c` com `land`/`src`/`sky`/`haze` idênticos.
- Qualquer item que mude tempo de frame é medido com o **A/B intercalado**
  (`tests/lod_benchmark.c`), nunca sequencial — a variância host é ±20% entre
  execuções.

---

## 7. Copyright e licença

- **Nada** de textura, asset, código ou dado proprietário do Minecraft foi
  copiado, e nada foi extraído do JAR.
- O atlas é **arte original procedural** gerada por
  `scripts/generate_texture_atlas.py`; o ícone e os arquivos C são originais do
  repositório, sob MIT (`docs/LEGAL.md`).
- Referências visuais da Beta 1.7.3 foram usadas **só para estudar** proporção,
  paleta, contraste, iluminação, composição, densidade e comportamento
  atmosférico.
- `LibreProg` (assets livres para Beta 1.7.3) permanece **referência de direção e
  de licenciamento**, não fonte de cópia. Se algum asset livre for de fato
  incorporado, registrar em `docs/LEGAL.md`: origem, licença, arquivo, autor.
- **Estado atual:** nenhum asset de terceiro foi incorporado nesta rodada; logo
  `docs/LEGAL.md` não precisa de alteração.

---

## 8. Priorização

### P0 — o núcleo da nostalgia

| Item | Classificação | Ação |
|---|---|---|
| 5.12 Iluminação direcional | DIFFERENT | baixar ambiente de dia, ampliar `face_shade` |
| 5.1 Paleta | DIFFERENT | baixar bases neutras, conferir colormap |
| 5.9 Água | DIFFERENT | reduzir `WATER_BLEND`, saturar a base |
| 5.14 Fog | DIFFERENT | afastar/suavizar a curva sem mudar o alcance |
| 5.2/5.3/5.4 Grass / Dirt / Stone | DIFFERENT/CLOSE | amplitude de mottle e de tom |
| 5.18 HUD vida | MATCH | conferir contraste |

### P1 — estrutura

| Item | Classificação | Ação |
|---|---|---|
| 5.26 Árvores / 5.7 Leaves | CLOSE | contraste de cutout e saturação |
| 5.5 Cobblestone | CLOSE | tom do mortar |
| 5.6 Wood / planks | CLOSE | costura e realce |
| 5.10 Glass | CLOSE | alinhar cor |
| 5.23 Partículas | CLOSE | tamanho/cor |
| 5.22 Painéis | DIFFERENT | par claro/escuro da era |
| 5.19 Ícones | DIFFERENT | recorte por bloco |
| 5.16 Nuvens | DIFFERENT | borda dura, opacidade |
| 5.20 Fonte | CLOSE | glifos e espaçamento |
| 5.15 Céu | CLOSE | crepúsculo |
| cena de caverna (gate) | MISSING | instrumento antes de julgar 5.13 |

### P2 — cosmético

5.17 Sol/lua/estrelas (MATCH) · 5.21 Retículo (MATCH) · 5.8 Sand (CLOSE) ·
5.11 Minérios (CLOSE) · 5.25 Composição (CLOSE).

---

## 9. Ordem de implementação (uma categoria por vez)

Depois de cada categoria: **testes → captura → comparação visual → A/B**. Não
implementar tudo de uma vez.

1. **Paleta + blocos fundamentais** (5.1–5.4, 5.8) — só o gerador de atlas.
2. **Iluminação** (5.12, 5.13) — `sky.c` + `face_shade`.
3. **Água** (5.9).
4. **Fog / céu** (5.14, 5.15, 5.16).
5. **HUD** (5.18, 5.20, 5.21).
6. **Ícones** (5.19).
7. **Partículas** (5.23).
8. **UI secundária** (5.22).

Cada etapa fecha com `build/beta173/after/<cena>.png` ao lado de
`build/beta173/before/<cena>.png`, e a frase de aceitação do topo deste
documento só vale quando as 16 cenas estiverem capturadas nas duas pastas.

---

## 10. Pendências conhecidas deste documento

- **Cena de caverna e cena de vila não existem** no harness. Até existirem, 5.13
  (luz funcional de interior) e a leitura de "vila" ficam julgadas só por código.
- **Nenhuma captura no RG Nano físico** nesta rodada. Todo número aqui é sinal de
  regressão em host, nunca promessa de desempenho no aparelho.
- O item 5.14 é o de **maior risco** do documento; qualquer mudança de curva de
  fog exige as capturas FAR (13/14) e a checagem da barreira de horizonte de
  `docs/LOD1_DEBUG.md`.

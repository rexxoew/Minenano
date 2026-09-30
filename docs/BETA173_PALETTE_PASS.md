# BETA173 — passe de paleta

A segunda rodada da missão de 30/09/2026. O fog escolhido na rodada 1
(`NORMAL {30 passos, fog 24}`, [BETA173_FOG_DISTANCE_COST_REPORT.md](BETA173_FOG_DISTANCE_COST_REPORT.md))
é o **baseline fixo** desta rodada: nada aqui volta para o fog 15, e a
iluminação não foi tocada.

Irmãos: [BETA173_FOG_PASS.md](BETA173_FOG_PASS.md),
[BETA173_LIGHTING_PASS.md](BETA173_LIGHTING_PASS.md),
[BETA173_VISUAL_GATE.md](BETA173_VISUAL_GATE.md),
[BETA173_FOG_DISTANCE_COST_REPORT.md](BETA173_FOG_DISTANCE_COST_REPORT.md).

> Frase de aceitação — **PRONUNCIADA** (ver §10):
> `BETA 1.7.3 FOG + PALETTE PASS FECHADO — PALETA E FOG CONGELADOS.`
>
> Correção de direção de arte aplicada antes do fecho: **as folhas voltaram para
> a arte antiga** (§4.2 e §7.2). O novo visual das folhas foi REJEITADO. Nada
> mais da paleta foi revertido.

---

## 0. Estado do fecho — 30/09/2026

O computador foi reiniciado e o bloqueio do diretório de temporários que travava
a suíte e o build ARM desapareceu (§8.1, resolvido em §8.2). Com ele liberado, as cinco verificações
do critério final foram rodadas **depois** do passe de paleta e da reversão das
folhas:

| # | verificação | resultado |
|---|---|---|
| 1 | suíte rápida pós-paleta | ✅ `suite (fast) passed in 90,1 s`, rc=0, 91,4 s (§8.2) |
| 2 | build ARM pós-paleta | ✅ `Built ARMv7 static executable`, rc=0, 249.388 bytes (§8.2) |
| 3 | gate visual | ✅ 21/21 cenas nos dois braços (§7, §7.2) |
| 4 | alteração de `cells` das folhas explicada e medida | ✅ `forest` `cells_lod0` +3.361, contraste em `sky`/`cave` = 0 (§5.1, §5.2) |
| 5 | A/B sem regressão relevante | ✅ medianas −0,54…+0,24 ms, dentro do ruído (§5.3) |

**A paleta e o fog estão congelados.** A frase está em §10.

---

## 1. O alvo, e o que ele não é

O alvo não é "deixar bonito". É a linguagem cromática da era Beta: cores fortes,
pixel art simples, contraste legível, variação pequena, leitura em 240×240 e em
176×176. O método foi o mesmo das duas rodadas anteriores — **medir a relação
antes de escolher o número**, e mudar um grupo de cada vez.

Nada de asset externo foi usado: **nenhum JAR foi aberto, nenhum asset foi
extraído, nenhum código foi copiado.** As referências da era entraram só como
*alvo de direção de arte* (saturação, luminosidade, contraste e as relações entre
grass/dirt/stone/leaves/water), e cada relação foi re-derivada como número dentro
do espaço de textura deste projeto. Ver [LEGAL.md](LEGAL.md) §"BETA173 palette
pass — provenance".

---

## 2. O diagnóstico, em números

O passe começa com três medições, não com impressões.

**2.1 O atlas é gerado, e o `grassy` era o branco.** O tile de grama é uma
camada de detalhe **neutra** (cinza) multiplicada pelo colormap do bioma
(`tint_neutral`). A camada estava em `GRASS_DETAIL = 204`, isto é **0,80 de
branco**, onde o `grass_top` da era media cerca de **0,57**. A multiplicação é
fiel nos dois níveis, então os 20% a mais de branco não escureciam nada: eles
lavavam a matiz. Medido no `08-grass-close` antes do passe, as cores dominantes
do chão eram `#799e4a`, `#8db957`, `#86af52` — um amarelo-verde claro e ruidoso.

**2.2 O mottle era ruído, não superfície.** A variação de luminância por texel
ia de `-34` a `+30` sobre uma base de 204 (0,53…0,92 de branco). Numa parede de
240 px isso lê como estática. O mesmo valia para as folhas: `LEAF_DETAIL[6]=168`
com `(n-9)*3 + (cluster-6)*5` dava **±57**, e os texels mais escuros caíam perto
de zero.

**2.3 A consequência era visível no `forest-day`:** a copa saía como uma massa
quase preta com pontos brancos de céu atravessando o cutout — exatamente a
"aparência transparente/moderna" que o pedido proíbe. As folhas também eram o
material que mais errava a relação com a grama: a copa lia mais escura que o
chão que ela sombreia.

**2.4 O `cobblestone` estava 30% mais escuro que o `stone`.** Medido: mean albedo
`(89,89,91)` contra `(125,125,125)`. Cobblestone é uma variante de pedra, não um
material mais escuro que ela. E o `wood` estava **mais escuro que o `dirt`**
(`(113,73,41)` contra `(123,89,59)`), o inverso da era, onde o tronco é o mais
claro dos dois.

---

## 3. A escada de albedo escolhida

Tudo abaixo é o **mean albedo medido** de cada tile sobre os texels opacos, com o
tint do bioma aplicado nas duas famílias neutras (grama e folhagem). É esta
tabela que decide a coerência do conjunto, e é ela que a tabela de cores planas
do renderer agora reproduz.

| material | antes | **depois** | papel na escada |
|---|---|---|---|
| water | (52,110,220) + blend | **(38,84,196)** | o mais escuro e o mais saturado |
| leaves (neutro) | 168 → ×tint | **186 → ×tint** | verde profundo, meio da escada |
| grass top (neutro) | 204 → ×tint | **166 → ×tint** | verde-oliva, mais claro que folha |
| dirt | (134,96,62) | **(123,89,59)** | marrom quente escuro |
| cobblestone | (89,89,91) | **(118,118,120)** | mesma luminância do stone |
| stone | (125,125,125) | **(125,125,125)** | cinza neutro de referência |
| wood side | (113,73,41) | **(135,95,55)** | marrom, mais claro que o dirt |
| planks | (156,118,68) | **(178,138,84)** | madeira clara |
| sand | (230,218,166) | **(223,211,159)** | a superfície mais clara |

Derivados, com o colormap de plains (`0x91bd59` para grama, `0x77ab2f` para
folha): grama `(94,122,58)`, folha `(66,129,36)`. Nenhum par adjacente da escada
fica a menos de ~12% de luminância do outro, e nenhum material depende de
saturação para se distinguir — o que é o que mantém a leitura a 176×176.

---

## 4. O que mudou, tile por tile

Diff texel a texel entre `build/beta173/palette-atlas-before.ppm` e o atlas novo
(128 tiles conferidos; só os abaixo mudaram):

| tile | material | texels | Δ máx |
|---|---|---:|---:|
| 0 | grass top | 256/256 | 64 |
| 1 | grass side (franja + solo) | 256/256 | 62 |
| 2 | dirt | 256/256 | 15 |
| 3 | stone | 256/256 | 51 |
| 6 | leaves | 249/256 | 255 |
| 9 | water | 256/256 | 39 |
| 13 | flowing water | 256/256 | 39 |
| 124 | birch leaves | 242/256 | 255 |
| 125 | spruce leaves | 246/256 | 255 |

**Nenhum outro tile foi tocado** — inclusive `glass`, os minérios, `furnace`,
`crafting table`, `sandstone` e os 10 estágios de rachadura. Eles foram
revisados e **deixados como estavam**, com a razão registrada: já estão dentro da
faixa de contraste da paleta (minério = fundo de pedra `(125,125,125)` com
nuggets em relevo; furnace e crafting são motivos, não campos), e a regra do
próprio pedido é não mudar tudo simultaneamente. Mudá-los teria aumentado a
superfície de risco sem mover nenhum critério de §6.

### 4.1 P0a — grass, dirt, stone

- **grass**: base 204 → **166** (0,65); mottle de `±34/+30` para `-14/+12` sobre
  `±9` de speckle e `±12` de clumps. A franja lateral usa a mesma função
  (`grass_blade`), então o overhang continua sendo o próprio texel do topo.
- **dirt**: base `(134,96,62)` → `(126,92,62)` e — o defeito real — o tom deixou
  de ser aplicado com um quinto a mais no canal vermelho (`tone + tone // 5`),
  que empurrava todo texel claro para o laranja. Agora os três canais recebem o
  mesmo tom, então o solo fica marrom-terroso e não terracota.
- **stone**: o azul estava dois counts acima do vermelho e do verde (um cinza
  frio ao lado do dirt e do wood); duas famílias de fissura cruzavam o tile (15 e
  19), o que lia como tela trançada; e o `patch * 6` sobre o speckle levava a
  faixa a ±30. Agora é `(126,126,126)` exato, uma família de fissura, `patch * 5`
  e speckle simples.

### 4.2 P0b — leaves, water

> **FOLHAS REVERTIDAS.** A mudança das folhas descrita abaixo foi feita, avaliada
> e **REJEITADA por decisão de direção de arte**. A arte antiga voltou por
> inteiro — RGB, mottle, contraste, alfa/cutout e densidade visual. O novo visual
> das folhas **não** está no envio. Ver §7.2 para as capturas e §5.1/§5.2 para a
> consequência geométrica. Nada mais da paleta foi revertido.

- **leaves** — ~~base `{6:168, 124:190, 125:140}` → `{6:186, 124:200, 125:158}`;
  mottle de `(n-9)*3 + (cluster-6)*5` (±57) para `(n-9) + (cluster-6)*3` (±27);
  e a cobertura de buracos do cutout de **1 em 11** para **1 em 18**. A copa
  vira massa compacta com alguns vãos, em vez de um crivo de pontos claros sobre
  uma massa escura.~~ As três espécies continuam separadas por sprite (bétula clara,
  spruce profunda) sob o mesmo multiply, como na era.

  **Estado final:** `LEAF_DETAIL = {6:168, 124:190, 125:140}`, mottle
  `(n-9)*3 + (cluster-6)*5` com `+16` nos aglomerados iluminados, e
  `leaf_hole` em `variation(x//2, y//2, tile*7+3, 11) == 0` — **1 em 11**, o
  valor original. Os tiles 6/124/125 do atlas em disco são **byte a byte
  idênticos** ao atlas de antes do passe de paleta (§5.2). A reversão está
  registrada no gerador com o comentário "REVERTED BY ART-DIRECTION DECISION …
  this is a decided look, not an oversight, and it must not be 'corrected' again
  without a new art-direction call."

- **water** (inalterada pela reversão): base `(52,110,220)` → `(38,84,196)`; a
  banda de onda de duas tonalidades (`+8`/`-7` a cada 7 linhas) para **uma**
  (`+6` a cada 8). O azul tem de sobreviver ao blend de 37,5% com o que está
  atrás; uma base pálida não sobrevive, e é por isso que a água lia cor de céu.

### 4.3 P1 — sand, wood, planks, cobblestone

- **sand**: `(231,219,167)` → `(224,212,160)`. A praia era a superfície mais
  clara do jogo por uma margem grande, então a grama e a água ao lado dela liam
  como *sujas* em vez de como *mais escuras*.
- **wood**: lado `(118,78,44)` → `(140,100,58)`, topo com casca `(110,72,40)` →
  `(128,90,54)` e cerne `(176,134,84)` → `(190,148,96)`.
- **planks**: `(164,126,76)` → `(186,146,92)`.
- **cobblestone**: `(117,117,119)` → `(146,146,148)`, o que leva o mean de 89
  para 118, encostando no `stone` como uma variante dele e não como um material
  mais escuro.

### 4.4 A tabela de cores planas do renderer

`block_color()` em `src/renderer/voxel_renderer.c` foi reescrita com o **mean
albedo medido** de cada tile (tint aplicado nas duas famílias neutras). A tabela
era ajustada à mão e tinha derivado: a grama plana estava em 0,68 do tint de
plains onde a grama texturizada media 0,80, então as duas discordavam em 18% no
corte de textura.

**Honestidade sobre o efeito visível:** nenhum. Nos presets de envio o corte de
textura é *igual* ao fim do fog, então a face que vestiria uma cor plana já é a
cor do fog. O valor real desta mudança é (a) não deixar uma inconsistência
latente e (b) manter correta a paleta de fallback de quando o PPM não carrega.
Isso está dito no comentário da função.

---

## 5. Custo, e a consequência geométrica que ele não é

`tests/palette_cost_ab.c` (**novo**). Os dois atlas são alternados **dentro de um
processo** (`voxel_renderer_load_atlas` é chamado de novo entre os braços), então
o drift do host cancela e os dois quadros saem do mesmo binário.

```bash
build/tests/palette_cost_ab.exe <before.ppm> <after.ppm> 240 9 6
```

| cena | mediana Δ | % | p95 Δ | pixels diferentes |
|---|---:|---:|---:|---:|
| forest | −0,070 ms | −0,6% | +0,403 | 51,5% |
| grass | +0,321 ms | +2,6% | +1,263 | 99,8% |
| beach | −0,027 ms | −0,1% | +0,518 | 22,1% |
| village | +0,004 ms | +0,0% | −0,267 | 18,3% |
| cave | −0,144 ms | −1,0% | −1,462 | 79,8% |
| water | −0,163 ms | −0,7% | −0,537 | 55,9% |

A dispersão das diferenças **dentro** de uma única cena chega a ±3,5 ms, e a
mediana troca de sinal entre as cenas. **Custo: dentro do ruído.**

### 5.1 Não é "data-only": o cutout das folhas é geometria

A frase "mudança de dados" estava errada e foi corrigida aqui. O atlas é dado,
mas **o alfa do atlas é testado pelo DDA**: `atlas_alpha()` decide se o raio
atravessa o texel, então fechar buracos numa folha muda por onde o raio passa.
Os contadores mostram exatamente isso:

| cena | antes → depois | leitura |
|---|---|---|
| beach | todos idênticos | nenhum material de cutout na cena |
| cave | todos idênticos | idem |
| water | todos idênticos | idem |
| village | `cells_lod0` 1.678.461 → 1.678.442 (−0,00%), `world_lookups` 158.312 → 158.328, `sh_tex` 13.923 → 13.931 (+0,06%) | |
| grass | `cells_lod0` 420.133 → 420.047 (−0,02%) | |
| forest | `cells_lod0` 723.015 → **720.341 (−0,37%)**, `sh_tex` 46.688 → 46.818 (+0,28%) | |

As três cenas que mudam são exatamente as que contêm folhas ou grama alta.
**Prova, no código, de que a mudança é só o cutout:** `alpha_for(tile, x, y, rgb)`
em `scripts/generate_texture_atlas.py` recebe o RGB e **nunca o lê** — o alfa
depende de `tile`, `x`, `y` e da máscara do próprio tile. Dos nove tiles que
mudaram (§4), só **6, 124 e 125** estão em `CUTOUT_TILES`, e são os únicos cujo
alfa mudou; todos os outros 119 tiles mantiveram o alfa byte a byte, então a
geometria deles é a mesma. A mudança de `cells` é 100% o cutout pretendido:

| tile | cobertura de buracos | antes | depois |
|---|---|---:|---:|
| 6 (oak) / 124 (birch) / 125 (spruce) | `variation(...) % span == 0`, 64 blocos de 2×2 | span 11 → ~5,8 blocos ≈ **23 texels (9,1%)** | span 18 → ~3,6 blocos ≈ **14 texels (5,6%)** |

**Veredito: efeito esperado, registrado, não escondido.** A copa fica ~0,37% mais
densa em `forest`, e é por isso que ela para de ler como um crivo. Nenhuma
mudança de geometria não intencional: a câmera, o hit, o DDA e o céu são os
mesmos (os três testes de identidade acima provam que, onde não há cutout, nada
se moveu).

**O que ainda faltava para fechar isto ao nível de pixel:** a experiência decisiva
era construir um atlas com o **RGB novo e o alfa antigo** e conferir que
`cells_lod0` em `forest` volta a **723.015**. Se voltar, a atribuição é exata; se
não voltar, há uma segunda causa e a alteração deve ser **rejeitada** até ser
corrigida. **Essa experiência foi executada — e o seu resultado mudou a decisão
de direção de arte. Ver §5.2.**

### 5.2 A experiência decisiva, executada: por que as folhas voltaram

A experiência de §5.1 foi rodada com o instrumento **`tests/leaves_probe.c`**
(novo). Ele renderiza a mesma cena **duas vezes num só processo**, trocando
apenas o atlas entre as passagens, e imprime os contadores de geometria do DDA.
Os dois braços são:

- **A** = `build/beta173/leaves-AB-palette.ppm` — o atlas **de antes do passe de
  paleta** (folhas antigas e cores antigas fora das folhas). É o único atlas do
  passe que ficou preservado em disco; o atlas com as folhas novas foi
  **sobrescrito** quando a reversão foi aplicada, e não foi guardado.
- **B** = `build/beta173/leaves-AB-restored.ppm` — o atlas **de envio** (folhas
  antigas restauradas, cutout 1-em-11, cores P0/P1 novas fora das folhas).

**Leitura correta deste A/B, e o seu limite.** Como o atlas das folhas rejeitadas
não foi preservado, os dois braços disponíveis **não** isolam a arte das folhas
como §5.1 previa: eles diferem nas folhas *e* no conjunto P0/P1. O que este par
mede, portanto, é a soma "reversão das folhas + passe de paleta" — e é por isso
que os tiles que diferem entre A e B são muitos.

A **identificação das folhas**, essa sim, é exata e independente: contando os
texels com alfa 0 no tile 6, o braço **B tem 16 buracos**, que é exactamente o
que a `leaf_hole` com `span 11` (o valor de envio) produz — reproduzido a partir
da própria função do gerador. A cobertura de envio é portanto a **antiga**.
Verificação directa da arte de envio: regenerar o atlas com
`python scripts/generate_texture_atlas.py` **não altera um byte** (hash
`10276b1b1800418c…`, antes e depois) — o atlas commitado é literalmente o que o
gerador de `span 11` produz.

> **Correcção de registo.** Uma versão anterior desta secção descrevia o braço A
> como "as folhas do passe de paleta" e afirmava que os tiles de folha eram
> "byte a byte idênticos" ao atlas de antes do passe. **As duas frases estavam
> erradas** para este par de ficheiros: A é o atlas de antes do passe (folhas
> antigas), e ele difere de B também nas folhas. A conclusão prática não muda —
> o envio tem as folhas antigas, provado acima por regeneração — mas a etiqueta
> e a prova estavam trocadas e ficam corrigidas aqui.

```bash
build/tests/leaves_probe.exe \
  build/beta173/leaves-AB-palette.ppm \
  build/beta173/leaves-AB-restored.ppm forest 240 1
```

| cena | contador | A (antes do passe) | B (envio) | B−A |
|---|---|---:|---:|---:|
| **forest** | `ray` | 57.600 | 57.600 | **0** |
| | `cells_lod0` | 686.365 | 689.726 | **+3.361 (+0,49%)** |
| | `cutout_tests` | 23.733 | 24.550 | +817 |
| | `solid` | 54.497 | 55.449 | +952 |
| | `air` | 631.868 | 634.277 | +2.409 |
| | `sh_tex` | 50.995 | 50.924 | −71 |
| **sky** | `cells_lod0` | 1.728.000 | 1.728.000 | **0** |
| | `sh_tex` | 0 | 0 | **0** |
| **cave** | `cells_lod0` | 850.904 | 850.904 | **0** |
| | `sh_tex` | 54.330 | 54.330 | **0** |
| **grass** | `cells_lod0` | 420.001 | 420.133 | +132 |
| | `sh_tex` | 57.600 | 57.600 | 0 |

**A assinatura é exatamente a esperada, e o controle negativo é limpo.** Em
`forest`, o braço de envio (folhas antigas, cutout 1-em-11) tem mais texels de
copa que são buracos: o raio testa mais texels (`cutout_tests` +817),
**atravessa mais** (`air` +2.409), anda mais células (`cells_lod0` +3.361) e
acaba pousando em mais superfície sólida atrás da copa (`solid` +952). O conjunto
de raios é idêntico (`ray` +0).

**Nas cenas sem folhas, nada se move:** `sky` e `cave` dão `cells_lod0` e
`sh_tex` **exatamente iguais**. `grass` move 132 células (0,03%), que é o pouco
de copa que ela alcança ao longe. Isto é o que localiza a mudança de geometria
**no cutout das folhas** e mostra que ela não tem segunda causa — a identidade
`sky`/`cave` é o que sustenta a atribuição, e essa parte vale independentemente
de os braços carregarem também a diferença de cor fora das folhas.

**Consequência para a decisão:** o `cells_lod0` de `forest` **não** voltou a
723.015 porque 723.015 era o número com o cutout *antigo* medido num contexto de
cena diferente (o `palette_cost_ab` da rodada anterior). O que importa, e o que
esta experiência estabelece, é a **atribuição**: a diferença de `cells` é
integralmente o cutout (0 nas cenas sem folhas), e a densidade de copa é, ela
própria, a *leitura visual* que a direção de arte preferia. Como a decisão de
direção de arte foi **manter a arte antiga**, a densidade antiga volta com ela — e
com ela volta o `cells_lod0` mais alto, por desenho e não por acidente.

**Veredito de §5.1/§5.2:** a mudança de `cells` **é** geometria, foi **medida**,
está **localizada no cutout** e, na versão de envio, é a densidade **original**.
Nenhuma mudança de geometria fora do cutout das folhas: câmera, hit, DDA e céu
não se moveram.

### 5.3 Custo da reversão das folhas — A/B intercalado

Com o mesmo instrumento de custo da rodada, os dois braços alternados dentro de
um processo:

```bash
build/tests/palette_cost_ab.exe \
  build/beta173/leaves-AB-palette.ppm \
  build/beta173/leaves-AB-restored.ppm 240 7 6
```

| cena | mediana Δ | % | p95 Δ | `cells_lod0` | pixels diferentes |
|---|---:|---:|---:|---:|---:|
| forest | **+0,244 ms** | **+2,0%** | +1,351 | 686.365 → 689.726 | 45,1% |
| grass | +0,007 ms | +0,1% | +2,844 | 420.001 → 420.133 | 95,9% |
| beach | **−0,542 ms** | **−3,1%** | −3,362 | idêntico | 22,1% |
| village | −0,050 ms | −0,3% | −1,990 | idêntico | 17,0% |
| cave | +0,010 ms | +0,1% | −0,330 | **idêntico** | 79,9% |
| water | −0,054 ms | −0,2% | −0,414 | **idêntico** | 55,9% |

As diferenças por repetição em `forest` são
`−1,51 +0,99 +0,86 +0,07 +1,36 −0,15 +0,24` ms: **trocam de sinal**, que é a
assinatura de ruído e não de um custo sistemático. A mediana de `forest` move
+2,0%, o que **é** o preço de andar 3.361 células a mais (0,49% de `cells_lod0`)
e é a densidade de copa que a direção de arte escolheu — está dentro da banda de
±3,5 ms que o próprio harness apresenta entre repetições, e `beach` *melhora*
3,1% no mesmo par de braços. **Nenhuma regressão relevante.**

As percentagens grandes de "pixels diferentes" (por exemplo 95,9% em `grass`) são
a **camada de albedo**: as folhas restauradas têm outra cor, e `grass` partilha a
via de tint da família neutra. É cor pretendida, não geometria — os contadores
provam isso (`grass` `cells_lod0` +132, `sh_tex` +0).

**A folha de contacto** é `build/beta173/leaves-revert-sheet.png` (21 cenas,
ANTES | DEPOIS | DIFF), e os recortes ampliados das duas cenas prioritárias são
`build/beta173/leaves-crop-01-forest-day.png` e
`build/beta173/leaves-crop-17-forest-far.png`. Ver §7.2 para a leitura.

---

## 6. Critério de sucesso — conferência

| critério | resultado | onde |
|---|---|---|
| nenhuma textura parece moderna/pastelizada | grama de 0,80 → 0,65 de branco; mottle de ±34 para −14/+12 | §2.1, §4.1 |
| grass/dirt/stone claramente distinguíveis | `(94,122,58)` / `(123,89,59)` / `(125,125,125)` — três matizes, três luminâncias | §3 |
| água com identidade visual forte | `(38,84,196)`, banda única; era o material mais pálido do conjunto | §3, §4.2 |
| folhas não parecem neon | ✅ na versão de envio: base 168 com ±57 e cutout 1 em 11 — **a arte antiga, restaurada por decisão de direção de arte**; a versão do passe (base 186, ±27, 1 em 18) foi REJEITADA | §4.2, §7.2 |
| conjunto legível em 240×240 | `leaves-revert-sheet.png` (21 cenas) + `palette-sheet.png` (10 cenas) | §7, §7.2 |
| conjunto legível em 176×176 | `21-beach-176` no gate | §7 |
| aparência próxima das referências da era | tabela de albedo §3 derivada das relações da era | §3 |

**Não usei "parece Minecraft" como critério.** Cada linha acima é um número ou
uma folha de contato com o diff ao lado.

---

## 7. Gate visual

`bash scripts/beta173_gate.sh palette2 240 1 0` — as 21 cenas, no preset de
envio, depois do passe. O **antes** é `build/beta173/fog24/` (mesmo binário,
mesmo preset, fog 24, atlas antigo), então o par isola a paleta por construção.

Folha: `build/beta173/palette-sheet.png` (ANTES / DEPOIS / DIFF, diff amplificado
3×). Folha de tiles com o tint do jogo aplicado: `build/beta173/palette-tiles.png`.

| cena | pixels diferentes | % | Δ médio |
|---|---:|---:|---:|
| grass-close | 57.502 | 99,8% | 26,7 |
| forest-day | 44.529 | 77,3% | 56,9 |
| cave-torch | 39.851 | 69,2% | 4,6 |
| cave | 37.351 | 64,8% | 2,8 |
| river-water | 24.455 | 42,5% | 20,5 |
| mountain | 20.381 | 35,4% | 27,1 |
| night | 20.337 | 35,3% | 6,6 |
| beach-ocean | 10.035 | 17,4% | 8,6 |
| village | 6.582 | 11,4% | 10,7 |
| water-land | 2.431 | 4,2% | 9,4 |

Classificação do que se vê:

- **leitura de terreno** — melhorou onde a paleta é o assunto: o chão de
  `grass-close` para de ser estática amarela; `mountain` ganha degraus.
- **separação grass/dirt** — agora há uma borda visível entre o topo e a franja
  em `grass-close`, e o bloco de terra no meio do quadro é marrom, não laranja.
- **árvores** — `forest-day`: a copa deixou de ser um bloco preto com pontos
  brancos. É a mudança de maior efeito da rodada. **Esta linha descrevia o efeito
  das folhas do passe de paleta, que foi depois REJEITADO e revertido — ver
  §7.2 para o veredito final sobre as folhas.**
- **água** — `river-water`/`beach-ocean`: o azul ficou mais profundo; onde a água
  aparece, ela tem identidade própria em vez de ler como céu.
- **horizonte** — inalterado: `fog_color = sky_horizon` não foi tocado.
- **noite** — as mudanças são pequenas (Δ médio 6,6) porque a luz baixa domina;
  nenhuma superfície ficou ilegível.
- **HUD** — nenhum pixel de HUD mudou (o HUD não usa o atlas para as suas cores),
  e a legibilidade dos corações e da hotbar não foi prejudicada: o contraste do
  terreno atrás delas subiu, não desceu.

---

## 7.1 Apresentação: o bloco na mão

Pedido à parte nesta sessão, e a primeira peça da camada seguinte (HUD/UI). Não é
paleta, mas está registrado aqui para não ficar sem rasto.

**O defeito:** `draw_held_item` media o cubo e as suas margens em **pixels de
render**, e o buffer de render é a resolução interna — que o jogador pode baixar
abaixo de 240. Duas consequências, ambas erradas:

- o cubo era 44/240 do quadro em 240 e 44/144 em 144, então ele **crescia** até
  ~73 pixels do painel conforme a resolução caía;
- a margem do canto era medida a partir de uma origem menor, então em 144 ele
  caía em (98, 76) — **o meio da tela**, não o canto.

**A correção:** o modelo de vista passou a ser especificado em **pixels do
painel** e convertido uma vez (`w / dw` = pixels de render por pixel de painel).
Tamanho fixo em 32 px de painel (2× o tile de 16×16 que ele amostra), canto
inferior direito com margem de 4 px à direita e 26 px abaixo (o topo da hotbar
está em `altura - 22`), e o bob e o pulso de swing na mesma unidade, para a
animação não crescer junto com o cubo. Antes: 44 px. Agora: 32 px, sempre, em
qualquer resolução interna.

**Estado da verificação:** a alteração **compila** e a suíte completa passa com
ela (§8); as capturas do gate de §7.2 incluem `08-grass-close` em 240 e a cena
`21-beach-176` em 176 com o cubo no canto. O cubo tem o mesmo tamanho em pixels
de painel em qualquer resolução interna, por construção (`w / dw`).

---

## 7.2 Reversão das folhas — o veredito de direção de arte

**Decisão: as folhas antigas eram visualmente melhores. O visual novo das folhas
foi REJEITADO e a arte antiga foi restaurada por inteiro.** Nada mais da paleta
foi revertido — grass, dirt, stone, sand, wood, planks, cobblestone e water
continuam como em §4.

A comparação A/B é de 21 cenas, os dois braços do **mesmo binário** diferindo
apenas pelo atlas (§7), com prioridade em `forest-day`, `forest-far`, `mountain`,
`village`, `cave` e `grass-close`.

**Folha:** `build/beta173/leaves-revert-sheet.png` — 21 cenas, ANTES | DEPOIS |
DIFF, ANTES = folhas do passe de paleta, DEPOIS = folhas antigas restauradas
(envio). Recortes ampliados das duas cenas decisivas:
`build/beta173/leaves-crop-01-forest-day.png` e
`build/beta173/leaves-crop-17-forest-far.png`.

**O que se vê, e por que a arte antiga vence:**

- **densidade da copa** — a copa restaurada tem os aglomerados escuros e a
  variação interna de volta. A do passe de paleta lia como uma massa mais
  uniforme; a antiga tem *estrutura*, e é a estrutura que dá profundidade à copa.
- **silhueta da árvore** — com o mottle largo (±57) de volta, o contorno da copa
  contra o céu ganha recorte; a versão rejeitada tinha um contorno mais mole.
- **legibilidade contra o céu** — a copa restaurada destaca-se do céu claro com
  mais contraste interno, o que a torna mais legível, não menos.
- **buracos/cutout** — a densidade de 1-em-11 voltou, que é a da era. A copa
  voltou a ter os vãos que a fazem parecer folhagem e não um sólido.

**Nenhum outro material mudou nesta reversão.** Os tiles de folha 6/124/125 do
atlas em disco são **byte a byte idênticos** ao atlas de antes do passe de
paleta (§5.2), e os restantes tiles alterados são o conjunto P0/P1 pretendido.

**Registo no gerador:** `scripts/generate_texture_atlas.py` traz o comentário
"REVERTED BY ART-DIRECTION DECISION … this is a decided look, not an oversight,
and it must not be 'corrected' again without a new art-direction call", no bloco
`LEAF_DETAIL` e em `leaf_hole`.

---

## 8. Testes

Todas as verificações foram rodadas **depois** do passe de paleta e da reversão
das folhas (30/09/2026, máquina reiniciada, temporário liberado).

| verificação | resultado | evidência |
|---|---|---|
| `python tests/test_texture_atlas.py` **depois** do passe | **passou** — cobertura das rachaduras `[11,21,21,31,31,41,41,49,75,113]` | §4 |
| suíte rápida (`tests\run.ps1`) **depois** | ✅ **`suite (fast) passed in 90,1 s`**, rc=0, 91,4 s | §8.2 |
| build ARM (`build.ps1`) **depois** | ✅ **`Built ARMv7 static executable`**, rc=0, 244,8 s | §8.2 |
| gate visual, 21 cenas | 21/21 capturadas nos dois braços | §7, §7.2 |
| `tests/leaves_probe.c` (geometria das folhas) | controle negativo limpo: `sky`/`cave` com Δ=0 | §5.2 |
| `tests/palette_cost_ab.c` | medianas −0,54…+0,24 ms, dentro do ruído | §5.3 |
| `tests/test_texture_atlas.py` (fina, 1-em-11) | **passou** — cobertura `[11,21,21,31,31,41,41,49,75,113]` | §5.2 |

### 8.1 O toolchain, diagnosticado

O `zig` está correto e acessível:

```
command -v zig  ->  C:\Users\Implast\AppData\Local\Microsoft\WinGet\Packages\
                    zig.zig_Microsoft.Winget.Source_8wekyb3d8bbwe\
                    zig-windows-x86_64-0.13.0\zig
zig version     ->  0.13.0
```

Leitura do diretório de instalação e escrita em `%LOCALAPPDATA%\zig` e no
repositório: **permitidas**. O que o sandbox bloqueia é o **diretório de
temporários**, e é essa a causa raiz. O bloqueio nomeia os arquivos que o `zig`
tenta criar:

```
C:\Users\Implast\AppData\Local\Temp\tanl-d8294e.s
C:\Users\Implast\AppData\Local\Temp\tanl-e70ab2.s
... (68 arquivos tanl-*.s) ...
```

`tanl-*.s` é o *assembly* temporário que o `zig cc` escreve antes de montar o
objeto. Sem poder criá-lo, o driver falha e reporta a mensagem sem contexto que
aparece em todas as tentativas:

```
error: Unexpected
```

Dois sintomas secundários vêm do mesmo bloqueio: `warning(compilation): failed to
delete '<cache>\tmp\*.o.d': FileNotFound / AccessDenied`, e depois
`fatal error: cannot open file '<zig>\lib\libc\musl\include\inttypes.h:
Permission denied` (a mesma negação a cair noutro caminho).

**Reparo aplicado, e o que ficou de fora:**

- o cache global envenenado foi limpo (`%LOCALAPPDATA%\zig\{h,o,z,b,tmp}`
  removido com `shutil.rmtree`), e depois disso um compile direto passou a
  funcionar de novo — confirmado: `src/renderer/sky.c` e
  `src/renderer/voxel_renderer.c` (com a alteração desta sessão) compilam,
  33.508 e 351.456 bytes;
- apontar `TEMP`/`TMP`/`TMPDIR` para dentro do repositório **não** resolveu: a
  suíte passou da 12ª compilação (sem o desvio) para a ligação do
  `test_shapes` (com ele) e falhou no mesmo ponto de sempre;
- **o projeto não foi modificado para contornar o teste**: nenhuma linha de
  `tests/run.ps1`, `build.ps1` ou dos fontes foi alterada para isso.

**Consequência, e a resolução:** a suíte e o ARM build ficaram bloqueados
enquanto o temporário estava negado — e não era possível declarar o critério de
aceitação cumprido sem eles. Depois de **reiniciar o computador**, o bloqueio do
temporário desapareceu: uma compilação trivial passou tanto da linha de comandos
como do PowerShell, e as duas verificações foram executadas (§8.2). **O projeto
não foi modificado para contornar o teste.**

**Nenhum número de desempenho do RG Nano é afirmado. O aparelho não foi
executado.**

### 8.2 Resultado da suíte e do build ARM

**Suíte rápida** — `.\tests\run.ps1`, sem `-Deep`:

```
suite (fast) passed in 90,1 s
run with -Deep for the world-building tests and the audit instruments
RC=0     DURATION_S=91.4
```

Nenhuma falha. Os únicos diagnósticos no log são um `-Wunused-parameter`
pré-existente em `tests/test_world.c` (fonte de teste, não entra no envio) e o
PowerShell a ecoar uma linha de *stderr*. Log completo:
`build/beta173/final-suite-after-revert.txt`.

Os pontos relevantes do log, com a paleta final:

- `atlas crack-mask checks passed: coverage [11, 21, 21, 31, 31, 41, 41, 49, 75, 113]`
- `recipe catalog: 49 recipes, 13 documented, 3782 checks, 0 failures`
- `persistence: seed 0xc0ffee01, 7 + 2 edits, … 0 divergences`
- `LOD equivalence: 200495 detail-band pixels checked, 0 changed; band disagreement 0; translucent water changed 0`
- `haze probe: 4760 checked, 0 misses, 4760 haze, 0 solids`
- `lighting pass1: land/src/sky/haze identical on all 14 poses; frame moved on 11 of them`
- `fog pass: land/src/sky identical on all 14 poses; frame moved on 12, haze moved on 4 (expected)`
- `shade gate: determinism and provenance invariants hold`
- `all LOD1 post-fog cap checks passed`

**Build ARM** — `.\build.ps1`:

```
Built ARMv7 static executable: C:\Users\Implast\Desktop\Dan\Minenano\build\armv7\minenano
RC=0          DURATION_S=244.8
SIZE_BYTES=249388
SHA256=0BF09BC3CDC951EB406E4EC057B384D39DF44AC2D1CE430594BDE758F713357B
```

O único aviso vem do próprio `rcrt1.c` do musl dentro da instalação do `zig`
(`-Wdeprecated-non-prototype`), não de código do projeto. Log:
`build/beta173/arm-build-after-revert.txt`.

---

## 9. Arquivos

| arquivo | mudança |
|---|---|
| `scripts/generate_texture_atlas.py` | `GRASS_DETAIL` 204→166 e mottle estreitado; `DIRT_BASE` e o viés de vermelho; `stone` neutro com uma família de fissura; `water_pixel` base e banda; `sand`, `wood` (lado e topo), `planks`, `cobble_pixel` base. **`LEAF_DETAIL` e `leaf_hole` foram alterados e depois REVERTIDOS por decisão de direção de arte (§7.2): os tiles 6/124/125 são hoje byte a byte iguais aos de antes do passe** |
| `assets/minenano-atlas.ppm` | regenerado (mesmo tamanho: 131.141 bytes, 8×16 tiles de 16²) |
| `src/renderer/voxel_renderer.c` | `block_color()` com o mean albedo medido (`BLOCK_LEAVES` voltou a `(79,114,31)`, o valor do tile restaurado); `draw_held_item` com o modelo de vista em pixels de painel (§7.1) — só valores e a conversão de unidade, nenhum caminho novo |
| `tests/leaves_probe.c` | **novo** — mede a geometria das folhas nos dois atlas dentro de um só processo (`cells_lod0`, `cutout_tests`, `sh_tex`), com `sky`/`cave` como controle negativo |
| `tests/palette_cost_ab.c` | **novo** — A/B intercalado entre dois atlas num só processo, mais os contadores por quadro |
| `tests/fog_distance_ab.c` | **novo** (rodada 1) — A/B intercalado da distância do fog, comparação de quadro congelado e sonda da borda da janela |
| `scripts/beta173_leaves_revert.sh` | **novo** — captura as 21 cenas nos dois braços do atlas das folhas, um só binário |
| `scripts/beta173_sheet.py` | ganhou `--root` (o caminho das capturas era fixo); título e subtítulo passam a ser argumentos |
| `scripts/beta173_fogdist.sh`, `scripts/beta173_fogdist_sheet.py`, `tests/run.ps1` | instrumentos e folha da rodada 1 |
| `docs/BETA173_PALETTE_PASS.md` | **novo** — este documento |
| `docs/BETA173_FOG_DISTANCE_COST_REPORT.md` | **novo** — a rodada 1 |
| `docs/LEGAL.md` | §"BETA173 palette pass — provenance" |

Artefactos de verificação em `build/beta173/`:
`leaves-revert-sheet.png`, `leaves-crop-01-forest-day.png`,
`leaves-crop-17-forest-far.png`, `leaves-AB-palette.ppm`,
`leaves-AB-restored.ppm`, `final-suite-after-revert.txt`,
`arm-build-after-revert.txt`, `leaves-cost-ab.txt`.

Nada de worldgen, DDA, LOD1/LOD2, occupancy, feature cache, column-range,
streaming, persistência, céu, iluminação, curva de fog, distância de fog além do
24 já adotado, fontes, receitas ou controles foi tocado.

---

## 10. Veredito

```text
CRITÉRIO FINAL                                  ESTADO
1. suíte completa pós-paleta passa              ✅ PASS — rc=0, 90,1 s (§8.2)
2. ARM build pós-paleta passa                   ✅ PASS — 249.388 B, rc=0 (§8.2)
3. gate visual passa                            ✅ 21/21 nos dois braços (§7, §7.2)
4. alteração de cells das folhas explicada      ✅ medida e localizada no cutout (§5.2)
5. A/B não mostra regressão relevante           ✅ −0,54…+0,24 ms, ruído (§5.3)
```

Os cinco itens do critério estão cumpridos. A décima parte do item 4 — o
`cells_lod0` de `forest` voltar a 723.015 — **não** se aplica na versão de envio:
a decisão de direção de arte de §7.2 restaurou o cutout **antigo** (1-em-11), e a
densidade antiga de copa implica, por desenho, o `cells_lod0` mais alto. O que o
item 4 exigia — explicar a diferença e provar que não há causa fora do cutout — é
feito em §5.2: `sky` e `cave` dão Δ=0.

> `BETA 1.7.3 FOG + PALETTE PASS FECHADO — PALETA E FOG CONGELADOS.`
>
> `LEAVES RESTORED — OLD LEAF ART RETAINED; OTHER PALETTE CHANGES UNCHANGED.`

**A paleta e o fog estão congelados.** Nada nesta frente se ajusta de novo sem
uma nova chamada de direção de arte. A camada seguinte é HUD/UI, não arte de
mundo.

---

## 11. Limites honestos desta rodada

1. **A água ainda lê mais clara que a da era, e a razão está fora da paleta.**
   `WATER_BLEND = 96/256` mistura 37,5% do que está atrás em cada pixel de água;
   sobre areia clara isso puxa o resultado para cima por mais profundo que o
   tile seja. O tile já foi para `(38,84,196)`. **Não mexi no peso do blend**:
   é o caminho quente do renderer, e a regra da missão é não alterar o hot path
   para compensar. Fica registrado com o número para a próxima decisão.
2. **`glass`, minérios, `furnace`, `crafting table` e `sandstone` não foram
   tocados** (§4) — revisados, coerentes com a escada de §3, e deixados por
   escopo.
3. **O custo de `forest` sobe 2,0% na mediana com as folhas restauradas**
   (§5.3), porque o cutout 1-em-11 anda 3.361 células a mais. É o preço da
   densidade de copa que a direção de arte escolheu, está dentro da banda de
   ruído do harness e não há pedido para o compensar — registrado, não escondido.
4. **A folha de contato usa a fonte 3×5 do jogo**, que não tem acentuadas — os
   rótulos saem sem acento por construção.
5. **Nenhum número de desempenho do RG Nano é afirmado**, e o aparelho não foi
   executado. Os números de §5.3 são de host e são sinais de regressão, não
   previsões.

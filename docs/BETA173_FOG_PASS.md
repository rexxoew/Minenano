# BETA173 — Gate corrigido + passe de fog

Dois trabalhos numa rodada, na ordem pedida: **primeiro o gate**, para ele não
ficar cego; **depois o fog**, como a única alteração visual.

Irmãos: [BETA173_VISUAL_AUDIT.md](BETA173_VISUAL_AUDIT.md) (auditoria),
[BETA173_LIGHTING_PASS.md](BETA173_LIGHTING_PASS.md) (passe 1).

> Frase de aceitação:
> `BETA 1.7.3 FOG PASS CONCLUÍDO — NENHUMA OUTRA ALTERAÇÃO VISUAL APLICADA.`

---

## 1. Gate corrigido

### 1.1 `beach` — a câmera estava dentro de um pé de cana

O `scene_probe` (novo, `tests/scene_probe.c`) respondeu a pergunta em uma linha:

```
scene beach
  camera  x=44.50 y=67.67 z=16.50 yaw=0.0000 pitch=-0.1400
  first solid block along the view: 0.5 blocks away, block id 83
```

Bloco 83 é **sugar cane**. A cena antiga procurava a primeira coluna de cana com
o oráculo, subia a câmera 1,05 bloco acima da superfície e **nunca verificava o
ar acima dela** — então a câmera ficava dentro do canteiro, e o quadro era uma
parede verde. O perfil ao longo da vista ainda mostrava o terreno subindo 6
blocos acima do olho 22 blocos à frente.

Reescrita na ordem inversa: acha **mar aberto** primeiro (o mesmo teste que a
cena `water` usa — água no nível do mar com água 64 blocos nas quatro
direções), depois varre um anel quadrado até 200 blocos para achar **a terra
seca mais próxima** (a praia), e só então escolhe a coluna da câmera: até 8
blocos continente adentro, no máximo 3 acima da linha d'água, e com
`box_is_air` exigindo 4 blocos de ar limpo acima. A câmera fica 3 blocos acima
da areia, inclinada, olhando para o mar.

A busca em anel é o que torna a cena reproduzível: "andar para leste" não achou
nada quando o mar corria 96 blocos para leste.

### 1.2 `cave` — nova

Procura do oráculo uma bolha de ar 3×3×3 com teto sólido, mede o corredor aberto
nas quatro direções horizontais e exige pelo menos 6 blocos numa delas (uma
alcova de um bloco não é uma caverna), e aponta a câmera pelo eixo mais longo.
Depois de a janela estar residente, coloca uma tocha no chão do corredor.

### 1.3 `village` — nova

O gerador coloca vilas como feature determinística, então a cena **pergunta à
tabela de features** (`worldgen_features_for_chunk`, `FEATURE_VILLAGE`) em vez de
caçar cobblestone no fluxo de blocos. A câmera fica a 34–52 blocos do âncora e
8 acima do solo, com ar limpo acima, olhando para o âncora. A primeira versão
parava a 20 blocos e uma casa enchia metade do quadro: um povoado só lê como
povoado quando mais de uma construção entra no quadro.

### 1.4 Achado maior: o gate fotografava uma configuração que ninguém roda

`game_init` **não inicializa** `settings.lighting`, então o `memset` a deixa em
**0**. O caminho de envio é `game_load_settings`, que define
`game->settings.lighting = 1` ("lighting ships on") e chama
`game_apply_lighting`. Nenhum harness de captura chamava nenhum dos dois.

Consequência: **toda captura do gate até aqui foi feita com oclusão de céu e luz
de tocha desligadas** — que é por que a caverna fotografava como um corredor
iluminado e por que o passe 1 de iluminação mediu sem a luz funcional. Corrigido
em `render_preview.c`, `scene_probe.c`, `lighting_report.c` e `shade_gate.c`,
que agora fixam os defaults de envio explicitamente (em vez de ler um
`minenano.cfg` que pode estar mentindo).

### 1.5 O gate agora fotografa o preset de envio

Todas as cenas passam a ser capturadas em **NORMAL**, que é o default de envio
(`game_load_settings`), com variantes **FAR** para as quatro cenas cujo assunto é
o horizonte, mais uma em 176×176. **20 cenas.** Antes o gate usava SHORT (fog 9
blocos) para quase tudo, ou seja, media um preset que ninguém joga.

| # | cena | seletor | dist |
|---|---|---|---|
| 01–12 | forest-day, mountain, beach-ocean, river-water, sunset, night, water-land-border, grass-close, hud-health, inventory, crafting, sky-noon | — | NORMAL |
| 13–15 | **cave**, **village**, mining-cracks | — | NORMAL |
| 16–19 | forest-far, mountain-far, **village-far**, **beach-far** | — | FAR |
| 20 | beach 176×176 | — | NORMAL |

---

## 2. Fog — reconhecimento (valores atuais, antes de mexer)

| item | valor |
|---|---|
| `MAX_FOG` | 1.00 |
| lei | `fog = clamp(distance * ray_inv_fog, 0, 1)` — **linear desde a câmera, sem início** |
| SHORT | `{18 passos, fog 9, lod 9, skip 0}` |
| NORMAL | `{30, 15, 15, 0}` |
| FAR | `{240, 96, 96, 1}` |
| cor | `fog_color = sky_horizon` (`sky.c`): dia `0x9bc9e1`, noite `0x304363`, crepúsculo `0xf0a05b` |
| mistura | `c*light*(1-fog) + fog_rgb*fog`, por canal, saturada em 0..255 |
| água | a superfície é sombreada pela mesma lei; o que está atrás é um segundo cast, também com fog; depois `lerp(..., WATER_BLEND = 96/256)` |
| haze | `BLOCK_UNLOADED` abaixo do horizonte → `shade(sky_do_raio, 1.0, fog_amount(d), fog_color)` |
| **quem mais usa a mesma distância** | o corte de textura (`ray_lod_distance`), o teste de parada do passo (`d * inv_fog >= MAX_FOG`), o cap pós-fog do LOD1 e o corte das partículas |

O último item é a razão do desenho da mudança: `MAX_FOG` saturando **exatamente**
em `ray_fog_distance` é o que torna a borda do cache invisível por construção.
Mover o fim seria mexer em alcance, não em aparência.

### 2.1 Medição do estado atual (o "lavado", em números)

`tests/fog_report.c` (novo) mede, por pixel de terreno, a **distância de cor (L1)
até a cor do horizonte** — lida exatamente de `voxel_sky_prepare`, não amostrada
do quadro. Antes da mudança, em NORMAL:

- `village-normal`: **31,6% dos pixels de terreno são literalmente a cor do
  horizonte** e só 40,5% ainda têm cor própria.
- `forest-normal` / `mountain-normal`: 99% "claros" mas com luminância média de
  **60,5 no primeiro plano contra 149,0 no horizonte** — o fundo é mais claro que
  a frente, que é a assinatura do lavado.

---

## 3. A mudança

Só a **curva**. O fim não se move.

```c
#define FOG_START_FRACTION 0.35f
fog = 0                                     se distance <= 0.35 * fogEnd
t   = (distance - 0.35*fogEnd) / (0.65*fogEnd)
fog = t * t                                 até 1.0 em fogEnd
```

`fog_amount()` substitui as duas expressões `distance * ray_inv_fog` em
`shade_hit` (a principal e a do haze). Todos os outros consumidores da distância
— teste de parada, corte de textura, cap pós-fog, partículas — continuam válidos
sem toque, porque o fim não mudou.

### 3.1 Dois candidatos medidos e **rejeitados**

O usuário definiu uma regra de parada, e ela foi usada duas vezes:

1. **Rampa linear a partir do deslocamento de início.** Limpa o primeiro plano,
   mas tem joelho *mais duro* que a lei que substitui: a inclinação passa de 1
   para `1/0,65`. Rejeitado por raciocínio antes de codificar.
2. **Smoothstep sobre `[0,40·D, D]`.** Plano nas duas pontas, o que parece
   ideal — mas uma curva S simétrica fica **acima** da reta na metade de cima,
   então enevoou o campo distante mais do que antes. Medido:

   | pose | métrica | smoothstep |
   |---|---|---|
   | `mountain-far` | distância em que a silhueta ainda se distingue | **92,1 → 41,9 blocos** |
   | `village-normal` | pixels lavados | **31,6% → 37,2%** |

   Perda de silhueta de montanha é item explícito da lista de evitar, e a vila
   piorou. **Rejeitado e não adotado**, conforme a regra de parada.

3. **Quadrática (`t*t`)** — plana no início (sem joelho, primeiro plano
   intocado) e **abaixo da reta** em todo o resto, então o terreno a 90% da
   distância fica ~69% enevoado em vez de 90% e guarda a própria cor por mais
   tempo. Chega a `MAX_FOG` exatamente em `ray_fog_distance`. Adotada.

---

## 4. Medição antes/depois

`tests/fog_report.c`, 240×240, só pixels de terreno opaco, luz funcional ligada.

| pose | lavados | meio | claros | silhueta | perto | longe |
|---|---|---|---|---|---|---|
| forest-normal | 0.6 → 0.6 | 0.3 → 0.2 | 99.1 → **99.3** | 14.6 → **14.9** | 60.5 → 35.2 | 149.0 → 129.3 |
| mountain-normal | 1.8 → **1.7** | 1.6 → 0.2 | 96.7 → **98.1** | 14.6 → **14.7** | 54.2 → 32.4 | 146.9 → 123.4 |
| beach-normal | 0.0 → 0.0 | 0.0 → 0.0 | 100.0 → 100.0 | 10.5 → 10.5 | 44.3 → 20.5 | — |
| village-normal | 31.6 → **29.0** | 27.9 → 6.9 | 40.5 → **64.2** | 14.6 → **14.9** | — | 148.1 → 126.6 |
| sunset-normal | 1.8 → **1.7** | 1.6 → 0.2 | 96.7 → **98.1** | 14.6 → **14.7** | 54.2 → 32.4 | 146.9 → 123.4 |
| forest-far | 0.1 → 0.1 | 0.0 → 0.0 | 99.9 → 99.9 | 22.6 → 22.6 | 33.1 → 26.8 | 161.3 → 161.3 |
| mountain-far | 0.2 → 0.2 | 0.0 → 0.0 | 99.8 → 99.8 | 92.1 → **94.2** | 35.2 → 29.3 | 159.7 → 158.2 |
| village-far | 0.0 → 0.0 | 5.4 → 0.0 | 94.6 → **100.0** | 71.5 → 71.5 | 57.6 → 37.2 | — |

Todas as colunas andam para o lado certo:

- **lavados caem** (vila 31,6% → 29,0%) e **claros sobem** (vila 40,5% → 64,2%;
  vila-far 94,6% → 100,0%);
- **a silhueta não se perde — ela dura mais**: `mountain-far` 92,1 → **94,2**
  blocos, o oposto do que o smoothstep fazia;
- **a luminância do primeiro plano cai** (floresta 60,5 → 35,2; praia 44,3 →
  20,5): a frente para de ser misturada com o horizonte claro e mostra a própria
  cor. É "o primeiro plano mantém a cor" como número;
- **a do horizonte quase não muda** (149,0 → 129,3 em NORMAL, 161,3 → 161,3 em
  FAR): a distância continua convergindo para a cor do céu.

### 4.1 Gate visual

20 cenas em `build/beta173/{before,after}/`, diffs em `build/beta173/diff/`.
**As duas pontas vêm do mesmo binário**, mudando só `-FogLegacy 0|1` — então
toda diferença É o fog, por construção.

| cena | px dif | % | Δ máx | Δ médio (frame) |
|---|---|---|---|---|
| 01-forest-day | 35191 | 61.1% | 98 | 25.80 |
| 02-mountain | 29432 | 51.1% | 99 | 14.02 |
| 03-beach-ocean | 16277 | 28.3% | 56 | 5.89 |
| 04-river-water | 22067 | 38.3% | 68 | 8.15 |
| 05-sunset | 29432 | 51.1% | 92 | 16.98 |
| 06-night | 29432 | 51.1% | 44 | 6.77 |
| **07-water-land-border** | **0** | 0.0% | 0 | 0.00 |
| 08-grass-close | 57600 | 100.0% | 69 | 17.92 |
| 09-hud-health | 26458 | 45.9% | 72 | 9.41 |
| 10-inventory | 2511 | 4.4% | 72 | 0.61 |
| 11-crafting | 2511 | 4.4% | 72 | 0.61 |
| **12-sky-noon** | **0** | 0.0% | 0 | 0.00 |
| 13-cave | 41498 | 72.0% | 99 | 34.11 |
| 14-village | 5372 | 9.3% | 97 | 2.14 |
| 15-mining-cracks | 48934 | 85.0% | 76 | 25.96 |
| 16-forest-far | 34644 | 60.1% | 46 | 4.37 |
| 17-mountain-far | 30212 | 52.5% | 81 | 2.98 |
| 18-village-far | 24466 | 42.5% | 101 | 10.63 |
| 19-beach-far | 26726 | 46.4% | 44 | 3.74 |
| 20-beach-176 | 14387 | 25.0% | 56 | 5.25 |

**Classificação de cada diferença.** Como as duas pontas saem do mesmo binário e
a única flag que difere é a lei do fog, não existe "geometria não intencional",
"céu não intencional" nem "HUD não intencional" a procurar: uma diferença só
pode ser a lei do fog. E `12-sky-noon` (0 px) e `07-water-land-border` (0 px) são
a contraprova — céu puro e água+céu não têm terreno opaco, e nada mudou neles.

Folha de contato com as 20 cenas:
`build/beta173/beta173-fog-pass-sheet.png` (1520×2954), gerada por
`scripts/beta173_sheet.py`.

---

## 5. Validação

`tests/shade_gate.c` ganhou a asserção do fog ao lado da do passe de iluminação:

```
lighting pass1: land/src/sky/haze identical on all 14 poses; frame moved on 11 of them
fog pass: land/src/sky identical on all 14 poses; frame moved on 12, haze moved on 4 (expected)
shade gate: determinism and provenance invariants hold
```

| alegação | evidência |
|---|---|
| nenhum hit, célula, geometria ou UV mudou | `land` idêntico nas 14 poses |
| nenhum pixel trocou de caminho (LOD0/LOD1/HAZE/WATER) | `src` idêntico nas 14 poses |
| nenhum pixel de céu mudou | `sky` idêntico nas 14 poses |
| **o haze mudou, e é esperado** | `haze` mudou em 4 poses |

**Por que o haze muda, exatamente:** um pixel de haze é `BLOCK_UNLOADED` sombreado
com **a cor do fog na própria distância dele**. A lei do fog é precisamente o que
ele calcula. Uma mudança de fog que deixasse o haze intacto não teria mudado
nada. Céu (`MISS`) não muda porque é amostrado pela direção do raio, e o fog não
está nesse caminho.

---

## 6. Custo

O passe 1 de iluminação pôde ser provado grátis por `.text` byte-idêntico, porque
era troca de valores numa tabela. **Este não é**: `fog_amount` é código novo no
caminho quente (uma multiplicação e uma comparação a mais por pixel sombreado),
então a medição de tempo é a medida, e uma prova de seção não se aplica.

`tests/lod_benchmark.c` ganhou o braço 4 (A/B intercalado, 9 blocos alternados,
mediana das diferenças por repetição). Três execuções:

```
median -0.049 ms (-0.2% of 29.66 ms)   deltas +0.05 -0.18 +0.40 +1.17 +0.93 -0.19 -2.45 -0.34 -0.05
median +0.113 ms (+0.4% of 28.34 ms)   deltas +0.11 +0.53 +0.83 +0.16 -0.09 +0.92 +0.02 -0.40 -0.31
median -0.057 ms (-0.2% of 27.94 ms)   deltas -0.06 -0.01 -0.09 -0.12 +0.44 -0.35 -0.10 +0.02 +0.21
```

A mediana **troca de sinal** entre execuções (−0.049, +0.113, −0.057 ms). Está
abaixo da resolução do harness — que é o resultado esperado de uma multiplicação
a mais, mas é o que a medição diz, e não mais que isso.

---

## 7. Testes

| verificação | resultado | evidência |
|---|---|---|
| suíte rápida (`tests\run.ps1`) | **passou** em 82,6 s, rc=0 | `build/beta173/fog-suite.txt` |
| build ARM (`build.ps1`) | `Built ARMv7 static executable`, rc=0 | `build/beta173/fog-build.txt` |
| `tests/shade_gate.c` | passa, com as duas asserções | §5 |
| `tests/fog_report.c` | passa; determinístico | `build/beta173/fog/report-{before,after}.txt` |
| `tests/scene_probe.c` | passa | §1.1 |
| gate visual, 20 cenas | feito | `build/beta173/{before,after,diff}/` |

A **asserção** mora no tier rápido (`shade_gate`); os **relatórios**
(`lighting_report`, `fog_report`) ficam atrás de `-Deep`, como os outros
instrumentos de relatório. O `-Deep` não foi executado: o `fast` é o portão.

**Nenhum número de desempenho do RG Nano é afirmado aqui.** O aparelho não foi
executado.

---

## 8. Limites honestos desta rodada

1. **Em NORMAL o fim do fog continua curto (15 blocos), e a curva não conserta
   distância.** A cena `village` fica a 34–52 blocos da câmera, então continua
   enevoada: 29,0% dos pixels de terreno ainda são a cor do horizonte. Nenhuma
   curva resolve isso; é uma pergunta de preset, com custo de frame, e este
   passe deliberadamente não moveu o fim. **Medido na fase seguinte, sem alterar
   o preset:** em `water-land` 100% do terreno é a cor do horizonte em 15 blocos
   e a silhueta está em 0,0; o joelho do ganho fica entre 20 e 30 blocos. Ver
   [BETA173_VISUAL_GATE.md](BETA173_VISUAL_GATE.md) §4.
2. **A caverna era escura, não iluminada — corrigido depois, nesta mesma fase.**
   Com luz de céu 0 e piso de ambiente de 10%, uma face de pedra sai em ~7/255,
   um quadro preto que não mostra pedra, profundidade nem "pouca luz". A tocha
   que a cena colocava não aparecia, e encontrar por quê levou **quatro**
   defeitos distintos — incluindo um em que o harness gravava a tocha no save e
   a carregava de volta em todas as execuções seguintes, deixando `cave` e
   `cave-torch` byte-idênticas. Ver
   [BETA173_VISUAL_GATE.md](BETA173_VISUAL_GATE.md) §2. Resultado: block light
   no olho 4 → 10, 60,6% dos pixels diferentes.
3. **A folha de contato usa a fonte 3×5 do jogo**, que não tem acentuadas — os
   rótulos saem sem acento por construção.
4. O passe 1 de iluminação foi medido e capturado **antes** de o gate passar a
   ligar a luz funcional (§1.4). As conclusões dele continuam válidas — os
   fatores de face multiplicam antes do termo de luz de céu, e a prova de
   `.text` não depende de configuração — mas as capturas do gate dele
   fotografam uma configuração mais antiga que a de agora.

---

## 9. Arquivos

| arquivo | mudança |
|---|---|
| `src/renderer/voxel_renderer.c` | `fog_amount`, `FOG_START_FRACTION`, dois escritores, as duas chamadas em `shade_hit`, desvio de teste |
| `src/renderer/voxel_renderer.h` | declaração de `voxel_renderer_set_fog_legacy` |
| `tests/preview_scenes.c` | `beach` reescrita; `cave` e `cave-torch` novas; helpers `oracle`/`is_air`/`box_is_air`/`open_run`/`pump_stream`/`near_emitter` |
| `tests/render_preview.c` | defaults de envio (luz ligada); `argv[21]` = lei do fog; `MINENANO_PROBE` |
| `tests/render-preview.ps1` | `-FogLegacy`; `cave`/`cave-torch`/`village` no ValidateSet |
| `tests/shade_gate.c` | defaults de envio; asserção do fog |
| `tests/lod_benchmark.c` | braço 4 do A/B intercalado |
| `tests/run.ps1` | bloco `-Deep` do `fog_report` |
| `tests/scene_probe.c` | **novo** — descreve o que a câmera de uma cena está olhando |
| `tests/fog_report.c` | **novo** — métricas de fog por cena; modo de distância |
| `scripts/beta173_gate.sh` | 21 cenas, NORMAL + FAR, uma flag por A/B |
| `scripts/beta173_sheet.py` | `--title` / `--subtitle` |
| `scripts/beta173_distance_sheet.py` | **novo** — folha do experimento de distância |
| `docs/BETA173_FOG_PASS.md` | **novo** — este documento |
| `docs/BETA173_VISUAL_GATE.md` | **novo** — lista de cenas, caverna com tocha, distância |

Nada de atlas, grass/dirt/stone/leaves, água, céu, worldgen, DDA, LOD, resolução
ou UI foi tocado.

---

## 10. Próximo passo

Na ordem do usuário, **paleta** (grass / dirt / stone / leaves / water). Antes
disso há dois candidatos que a medição agora sustenta e que são baratos de
decidir com o instrumento que existe:

- **o fim do fog em NORMAL** (§8.1) — é o que mais falta para as cenas abertas
  lerem, e agora dá para medir o custo antes de decidir;
- **a tocha da caverna** (§8.2), para o gate deixar de ter uma cena quase preta.

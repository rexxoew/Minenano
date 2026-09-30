# BETA173 — distância do fog em NORMAL: custo e decisão

A segunda metade da pergunta que [BETA173_VISUAL_GATE.md](BETA173_VISUAL_GATE.md)
§4 deixou em aberto. Aquela medição disse o que a **distância** do fog faz com a
imagem, e disse explicitamente que não tinha medido o custo porque fixou `steps`
alto para isolar o efeito visual. Este documento mede o custo.

Irmãos: [BETA173_FOG_PASS.md](BETA173_FOG_PASS.md) (a curva),
[BETA173_LIGHTING_PASS.md](BETA173_LIGHTING_PASS.md) (os fatores de face),
[BETA173_VISUAL_GATE.md](BETA173_VISUAL_GATE.md) (a lista de 21 cenas).

> Frase de aceitação:
> `BETA 1.7.3 FOG DISTANCE PASS CONCLUÍDO — FOG NORMAL 15 -> 24, CUSTO ZERO,
> NENHUMA OUTRA FRENTE ALTERADA.`

---

## 1. O que foi medido, e com que instrumento

`tests/fog_distance_ab.c` (**novo**). Um binário, uma cena, uma câmera, uma fase
do dia; a única coisa que difere entre os dois braços é a configuração de
distância de renderização fixada por `voxel_renderer_set_ray_budget`. Os braços
**alternam dentro de cada repetição** e o número de manchete é a **mediana das
diferenças por repetição**, porque um "tudo A, depois tudo B" não resolve alguns
milissegundos num host cuja variância é de dezenas de por cento.

```bash
build/tests/fog_distance_ab.exe assets/minenano-atlas.ppm 240 7 6
```

7 repetições × 6 quadros por braço, 240×240, HUD desligado, luz funcional ligada,
LOD1 ligado, cap pós-fog ligado, mesmas cenas do gate visual. **BENCHMARK DE
DESKTOP — nenhum número do RG Nano é afirmado.**

### 1.1 As configurações candidatas

`render_dist_presets` amarra três números (orçamento de passos, fim do fog, corte
de textura). As candidatas são escritas por extenso:

| nome | passos | fog | corte de textura | nota |
|---|---:|---:|---:|---|
| `n15` | 30 | 15 | 15 | o preset de envio, referência |
| `n24s30` | **30** | **24** | 24 | fog 24 com o orçamento de envio mantido |
| `n24` | 48 | 24 | 24 | fog 24 com a convenção de 2× |
| `n30s40` | 40 | 30 | 30 | fog 30 com 10 blocos de margem |
| `n30` | 60 | 30 | 30 | fog 30 com a convenção de 2× |
| `n30s30` | 30 | 30 | 30 | fog 30 com o orçamento de envio (margem 0) |
| `n24_hi` / `n30_hi` | 240 | 24 / 30 | idem | o orçamento fora do caminho |

---

## 2. O achado que reorganiza a pergunta

**O passo detalhado não tem parada por fog.** Ele termina em um bloco sólido, na
borda do mundo ou no orçamento (`cast_impl`, `ray_max_steps`). O fog só decide a
**cor** de um pixel; não decide até onde o raio anda.

Consequência direta, e é ela que decide tudo: **enquanto o orçamento não muda, a
distância do fog é um parâmetro puramente de sombreamento.** Os contadores provam
isso — e não por inferência, porque são iguais dígito a dígito:

| cena | config | cells LOD0 | cells LOD1 | raios LOD1 | skips | world lookups | paradas de orçamento |
|---|---|---:|---:|---:|---:|---:|---:|
| village | `n15` | 1.678.461 | 0 | 0 | 0 | 158.312 | 43.677 |
| village | **`n24s30`** | **1.678.461** | **0** | **0** | **0** | **158.312** | **43.677** |
| water-land | `n15` | 1.728.000 | 0 | 0 | 0 | 143.136 | 57.600 |
| water-land | **`n24s30`** | **1.728.000** | **0** | **0** | **0** | **143.136** | **57.600** |
| mountain | `n15` | 914.427 | 0 | 0 | 0 | 136.956 | 20.179 |
| mountain | **`n24s30`** | **914.427** | **0** | **0** | **0** | **136.956** | **20.179** |
| forest | `n15` | 723.015 | 0 | 0 | 0 | 128.046 | 10.912 |
| forest | **`n24s30`** | **723.015** | **0** | **0** | **0** | **128.046** | **10.912** |
| beach | `n15` | 1.305.600 | 0 | 0 | 0 | 132.689 | 34.334 |
| beach | **`n24s30`** | **1.305.600** | **0** | **0** | **0** | **132.689** | **34.334** |
| cave | `n15` | 850.904 | 0 | 0 | 0 | 203.438 | 3.270 |
| cave | **`n24s30`** | **850.904** | **0** | **0** | **0** | **203.438** | **3.270** |

O que **muda** é só a partição dos pixels sombreados entre o caminho texturizado e
o caminho de cor plana, porque `textured = distance < ray_lod_distance` e o corte
de textura acompanha o fog (como os presets o têm):

| cena | `n15` tex / plana | `n24s30` tex / plana |
|---|---|---|
| village | 10.088 / 3.835 | 13.923 / 0 |
| mountain | 36.784 / 637 | 37.421 / 0 |
| forest | 46.447 / 241 | 46.688 / 0 |
| beach | 21.471 / 1.795 | 23.266 / 0 |
| cave | 48.232 / 6.098 | 54.330 / 0 |

Ou seja: o fog 24 move **até 6.098 pixels** da cena `cave` da cor plana para a
textura, e mais nenhum trabalho.

---

## 3. Custo — A/B intercalado

Mediana das diferenças por repetição, em milissegundos, e o mesmo número como
percentual da mediana do braço A. Positivo = mais caro.

| par | village | water-land | mountain | forest | beach | cave | cave-torch | sunset | night |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `n15 → n24s30` | **+0,10** | **−0,15** | **+0,10** | **+0,14** | **−0,07** | **+0,32** | **+0,13** | **+0,08** | **+0,09** |
| `n15 → n24` | +6,88 | +8,93 | +3,28 | +1,62 | +5,85 | +0,53 | +0,47 | +3,10 | +3,06 |
| `n15 → n30s40` | +4,44 | +4,58 | +1,89 | +0,93 | +3,61 | +0,34 | +0,21 | +1,63 | +1,58 |
| `n15 → n30` | +10,51 | +15,24 | +5,01 | +3,03 | +9,93 | +0,60 | +0,41 | +5,28 | +5,03 |
| `n24 → n30` | +3,25 | +6,26 | +2,02 | +1,33 | +4,02 | −0,04 | −0,01 | +2,11 | +2,01 |
| `n24_hi → n30_hi` | −0,34 | −0,06 | −0,10 | +0,02 | −0,15 | +0,13 | −0,11 | +0,15 | +0,02 |

| par | village | water-land | mountain | forest | beach | cave | cave-torch | sunset | night |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `n15 → n24s30` | +0,5% | −0,9% | +0,7% | +1,1% | −0,4% | +2,4% | +1,0% | +0,6% | +0,7% |
| `n15 → n24` | +38,0% | +53,1% | +22,3% | +12,8% | +33,9% | +4,0% | +3,5% | +21,5% | +21,5% |
| `n15 → n30s40` | +24,6% | +27,2% | +13,0% | +7,5% | +21,0% | +2,6% | +1,6% | +11,3% | +11,1% |
| `n15 → n30` | +58,2% | +90,1% | +34,2% | +24,2% | +58,0% | +4,6% | +3,1% | +36,8% | +35,3% |
| `n24 → n30` | +12,8% | +24,5% | +11,5% | +9,5% | +17,3% | −0,3% | −0,1% | +12,1% | +11,5% |
| `n24_hi → n30_hi` | −1,1% | −0,1% | −0,4% | +0,1% | −0,4% | +1,0% | −0,8% | +0,6% | +0,1% |

### 3.1 Cauda

Δ do p95 (ms), mesma medição:

| par | village | water-land | mountain | forest | beach | cave | cave-torch | sunset | night |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `n15 → n24s30` | −2,93 | −0,35 | +1,25 | −0,19 | −0,43 | +1,29 | +0,35 | −0,06 | +0,06 |
| `n15 → n24` | +7,14 | +9,42 | +6,74 | +1,67 | +0,13 | +2,05 | +0,41 | +3,22 | +3,07 |
| `n15 → n30s40` | +4,62 | +6,59 | +1,58 | +0,90 | +3,69 | +0,56 | −1,74 | +1,64 | +1,02 |
| `n15 → n30` | +10,41 | +15,14 | +5,75 | +3,75 | +9,54 | +0,64 | +0,41 | +8,39 | +6,67 |
| `n24 → n30` | +2,06 | +5,98 | +2,05 | +2,58 | +4,04 | −0,18 | +2,73 | +1,41 | +2,22 |
| `n24_hi → n30_hi` | −1,07 | −0,07 | −0,68 | −0,32 | −0,21 | +0,25 | +0,16 | −1,35 | −0,26 |

`n15 → n24s30` troca de sinal entre as nove cenas (−0,15 … +0,32 ms) e a dispersão
das diferenças **dentro** de um único par chega a ±1,4 ms. O par está abaixo da
resolução do instrumento; é o resultado esperado de uma troca de limiar, e é o que
a medição diz.

### 3.2 Decomposição: quanto é DDA, quanto é LOD1, quanto é sombreamento

| parcela | evidência | tamanho |
|---|---|---|
| **DDA detalhado** | `cells_lod0` escala com o orçamento, não com o fog: 1,68 M (30 passos) → 2,34 M (48) → 2,64 M (60) na `village` | **é o custo** |
| **LOD1** | `lod1_rays` = **0** em todas as cenas com o orçamento de envio. A 48 passos: 2.272 raios na `village`, 400 na `water-land`, 275 na `beach`, a 0,016–0,149 ms. Nos orçamentos de 240 passos: 1,65–3,00 ms de 25–40 ms | **≤ 0,15 ms no orçamento de envio** |
| **sombreamento / textura** | `sh_flat` → 0 (até 6.098 pixels na `cave` mudam de caminho); `ms_shade` 27,6 → 27,3 ms na `village` | **dentro do ruído** |
| **fog 24 → 30** | `cells_lod0`, `cells_lod1`, `lod1_rays`, `section_skips` **idênticos** com o orçamento fora do caminho; −0,34…+0,15 ms | **zero** |

### 3.3 Distância de travessia, limiar do LOD1, e a borda da janela

Medido por cena (`probe_window`, quatro eixos horizontais, primeiro chunk que
`world_resolve_column` recusa):

| cena | +x | −x | +z | −z | menor |
|---|---:|---:|---:|---:|---:|
| village | 40 | 41 | 37 | 44 | **37** |
| water-land | 36 | 45 | 48 | 33 | **33** |
| mountain / sunset / night | 48 | 33 | 48 | 33 | **33** |
| forest | 34 | 47 | 36 | 45 | **34** |
| beach | 48 | 33 | 46 | 35 | **33** |
| cave / cave-torch | 36 | 45 | 48 | 33 | **33** |

Com isso, as três ordens que fazem o quadro ser barato e a névoa ser uniforme:

```
fim do fog (24)  <  orçamento (30 passos >= 30 blocos)  <  borda da janela (33)
```

- `fog < orçamento` — o fog satura antes de o orçamento acabar, então uma parada
  de orçamento nunca mostra terreno a meio-nevoado;
- `orçamento < janela` — o LOD1 **nunca é acionado** em NORMAL (`lod1_rays` = 0),
  que é o que mantém o custo baixo;
- `fog < janela` — a borda do cache continua invisível por construção.

---

## 4. Visual — o que cada candidata compra

`bash scripts/beta173_fogdist.sh` captura as nove cenas em cada braço **de um só
binário**, mudando apenas os três números fixados. Folha:
`build/beta173/fogdist/fogdist-sheet.png` (candidata + diferença amplificada 3×),
foco em `fogdist-focus.png`.

Pixels diferentes contra o envio (`n15`), e o Δ médio desses pixels:

| cena | `n24s30` | `n24` | `n30s40` | `n30` |
|---|---:|---:|---:|---:|
| village | 16,0% (Δ96) | 32,3% (Δ72) | 26,7% (Δ98) | 42,1% (Δ75) |
| **water-land** | **0,0%** | 4,7% (Δ69) | 0,6% (Δ37) | 19,1% (Δ51) |
| mountain | 13,0% (Δ41) | 13,0% | 13,0% | 13,5% |
| forest | 12,6% (Δ20) | 12,6% | 12,6% | 12,9% |
| beach | 15,8% (Δ24) | 23,5% | 20,8% | 28,5% |
| cave | 39,2% (Δ76) | 42,7% | 42,3% | 42,7% |
| cave-torch | 38,2% (Δ74) | 41,7% | 41,4% | 41,7% |
| sunset | 13,1% (Δ41) | 13,1% | 13,1% | 13,5% |
| night | 12,1% (Δ21) | 12,1% | 12,1% | 12,6% |

### 4.1 Classificação

- **melhor leitura de terreno** — `village`: em 15 o quadro é uma parede de névoa
  com uma silhueta; em `n24s30` a faixa de 15–24 blocos vira terraço verde com
  vegetação; em `n24`/`n30` aparecem duas e três casas. `cave`: a bolha azul do
  corredor encolhe e o corredor passa a ler como pedra.
- **horizonte** — inalterado em todas as candidatas: `fog_color = sky_horizon` e o
  fim do fog só decide *onde* o terreno para de ter cor própria.
- **silhueta** — `mountain`/`sunset`/`night` saturam em `n24s30` (13,0%) e não
  mudam mais com 48 ou 60 passos: aquela vista não vai além de ~24 blocos.
- **excesso de visibilidade** — nenhuma candidata abre o horizonte a ponto de
  quebrar a linguagem Beta; `n30` é a que mais se aproxima de "render distance
  longo", e a diferença contra `n15` na `beach` (28,5%) é mar a mais, não detalhe
  moderno.
- **fora da linguagem Beta** — nada. Nenhuma candidata introduz transição suave,
  reflexo ou gradiente novo; só muda onde o cinza-esverdeado da névoa começa.
- **o que nenhuma distância de fog conserta** — `water-land`: **0 de 57.600 raios
  chegam a tocar terreno** com o orçamento de envio, então a cena inteira é céu,
  e mover o fim do fog não move um pixel (0,0%). É a limitação registrada em §6.

---

## 5. Decisão

**NORMAL passa a `{30 passos, fog 24, corte de textura 24, skip 0}`.**

Aplicado em `src/renderer/voxel_renderer.c` (`render_dist_presets[1]` e os três
inicializadores estáticos que o acompanham). O orçamento de passos **não** mudou.

Por quê, nos quatro critérios que o pedido fixou:

1. **leitura visual** — é a mudança que a auditoria pediu: a faixa de 15–24 blocos
   deixa de ser cor de horizonte. 12–39% do quadro muda em sete das nove cenas, e
   nas três onde a vista não vai além de 24 blocos (`mountain`, `sunset`, `night`)
   a candidata mais cara não compra nada a mais (13,0% contra 13,0%).
2. **custo mediano** — −0,15 … +0,32 ms; o pior caso é +0,32 ms na `cave` (+2,4%).
   Está dentro da faixa de ruído do próprio instrumento (§3.1).
3. **p95/p99** — inalterados. O trabalho **por raio** é idêntico (contadores de
   §2), então não há como a cauda mudar; medido, o Δ do p95 vai de −2,93 a +1,29 ms.
4. **coerência com a estética Beta 1.7.3** — o fog 24 com o orçamento de envio
   mantém a névoa como *parede de distância* com um primeiro plano legível, que é
   o que a era Beta fazia com "render distance normal". O 15 apagava o terreno; o
   30 exige um passo mais longo para entregar o que promete.

**Por que não 30.** Ele é igualmente de graça com o orçamento de envio, mas:

- deixa o fim do fog a **3 blocos** da borda da janela (medida: 33 blocos) em vez
  de 9 — e é essa margem que mantém a borda do cache invisível;
- o que as cenas abertas não têm é **travessia**, não fim de fog: com o mesmo
  orçamento, 30 compra quase nada que 24 já não compre (§4);
- entregar o que ele promete custa um passo mais longo, e um passo mais longo é
  exatamente o que é caro (+0,34 … +4,58 ms com 40 passos; +0,60 … +15,24 ms com 60).

**Por que não 15.** É o valor que a auditoria mediu como defeito: `water-land` com
100% dos pixels de terreno na cor do horizonte e silhueta em 0,0; `village` com
60,5% lavado. Nenhuma curva de fog conserta isso (BETA173_FOG_PASS §8.1), e a
distância é de graça.

### 5.1 O que a decisão NÃO conserta, com número

O orçamento de 30 passos continua sendo o teto de alcance, e uma parada de
orçamento pinta o **céu da direção do raio** — abaixo do horizonte isso é o blend
`sky_horizon → ground_horizon` de `voxel_sky_sample`, não a cor do fog. Essa
população é **a mesma de antes** (43.677 raios na `village`, 57.600 na
`water-land`, idênticos em `n15` e `n24s30`), então não é regressão desta rodada —
mas é uma frente separada e mensurada:

| comparação (fog 24) | village | water-land | mountain | forest | beach | cave |
|---|---:|---:|---:|---:|---:|---:|
| orçamento 24 → 30 | 18,4% | 0,0% | 1,0% | 0,2% | 9,1% | 18,0% |
| orçamento 30 → 48 | 20,9% | 10,1% | 0,1% | 0,0% | 12,2% | 5,7% |
| orçamento 48 → 240 | 20,0% | 43,7% | 6,2% | 2,9% | 17,1% | **0,0%** |

Ou seja: com fog 24, o quadro **não** converge com 30 passos, nem com 48 — a `cave`
converge (0,0% de 48 para 240), as cenas abertas não. Fechar essa faixa exige o
orçamento chegar à borda da janela (33–48 blocos), e isso custa o que a tabela de
§3 diz. **Não foi feito aqui**: é uma alteração de orçamento, não de fog, e o
escopo desta missão é uma alteração estética de cada vez. A decisão fica
registrada com o preço medido.

---

## 6. Testes

| verificação | resultado | evidência |
|---|---|---|
| suíte rápida (`tests\run.ps1`) | **passou** em 74,2 s, rc=0 | `build/beta173/fogdist/suite-fog24.txt` |
| build ARM (`build.ps1`) | `Built ARMv7 static executable`, rc=0 | `build/beta173/fogdist/build-arm-fog24.txt` |
| gate visual, 21 cenas, preset de envio | 21/21 ok | `build/beta173/fog24/` |
| `tests/fog_distance_ab.c` | determinístico; duas execuções com deltas iguais dentro de ±0,3 ms | `ab3.csv`, `ab4.csv` |
| `tests/test_renderer.c` | passa — a invariante do recíproco do fog cobre os dois escritores, e o preset é um deles | §5 |
| `tests/shade_gate.c` | passa — as asserções de iluminação e de fog são sobre a *lei*, não sobre o preset | §5 |

Nenhum número de desempenho do RG Nano é afirmado. O aparelho não foi executado.

---

## 7. Arquivos

| arquivo | mudança |
|---|---|
| `src/renderer/voxel_renderer.c` | `render_dist_presets[1]` `{30, 15, 15, 0}` → `{30, 24, 24, 0}`; os três inicializadores estáticos (`ray_fog_distance`, `ray_lod_distance`, `ray_inv_fog`, `ray_fog_start`, `ray_inv_fog_span`) alinhados a 24; o comentário da entrada com a razão e a medida |
| `tests/fog_distance_ab.c` | **novo** — A/B intercalado + comparação de quadro congelado + sonda da borda da janela |
| `scripts/beta173_fogdist.sh` | **novo** — as nove cenas × cinco braços, de um só binário |
| `scripts/beta173_fogdist_sheet.py` | **novo** — folha candidata + diferença |
| `tests/run.ps1` | o instrumento entra no bloco `-Deep`, com repetições curtas |
| `docs/BETA173_FOG_DISTANCE_COST_REPORT.md` | **novo** — este documento |

Nada de worldgen, DDA, LOD1/LOD2, occupancy, feature cache, column-range,
streaming, persistência, atlas, paleta, céu ou UI foi tocado.

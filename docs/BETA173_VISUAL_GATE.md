# BETA 1.7.3 — Gate visual

A lista definitiva de cenas do gate, o que cada uma prova, e as duas medições
que fecharam o gate antes da paleta: a caverna com tocha e a avaliação da
distância de fog em NORMAL.

Irmãos: [BETA173_VISUAL_AUDIT.md](BETA173_VISUAL_AUDIT.md) (auditoria),
[BETA173_LIGHTING_PASS.md](BETA173_LIGHTING_PASS.md) (passe 1),
[BETA173_FOG_PASS.md](BETA173_FOG_PASS.md) (gate + curva de fog).

> Frase de aceitação:
> `GATE BETA 1.7.3 FECHADO — PALETA LIBERADA PARA A PRÓXIMA FASE; NENHUMA
> ALTERAÇÃO DE PALETA APLICADA.`

---

## 1. A lista definitiva — 21 cenas

`bash scripts/beta173_gate.sh <before|after> [size] [face_shade] [fog_legacy]`

| # | cena | seletor | dist | HUD | prova |
|---|---|---|---|---|---|
| 01 | forest-day | `forest` | NORMAL | on | folhagem, tronco, solo tintado |
| 02 | mountain | `overlook` | NORMAL | on | panorama, degraus, horizonte |
| 03 | beach-ocean | `beach` | NORMAL | on | areia, mar aberto, céu |
| 04 | river-water | `water` | NORMAL | on | água, transparência, blend |
| 05 | sunset | `overlook` | NORMAL | on | crepúsculo, fog quente |
| 06 | night | `overlook` | NORMAL | on | noite, contraste, lua |
| 07 | water-land-border | `border` | NORMAL | on | água + céu, sem terreno opaco |
| 08 | grass-close | `grass` | NORMAL | **off** | material puro, sem HUD por cima |
| 09 | hud-health | `health` | NORMAL | on | corações, hotbar |
| 10 | inventory | `inventory` | NORMAL | on | painel, grade, ícones |
| 11 | crafting | `crafting` | NORMAL | on | bancada |
| 12 | sky-noon | `sky` | NORMAL | on | céu puro, sem terreno |
| 13 | **cave** | `cave` | NORMAL | on | interior sem luz artificial |
| 14 | **cave-torch** | `cave-torch` | NORMAL | on | interior com tocha |
| 15 | **village** | `village` | NORMAL | on | estruturas, terreno, vegetação, céu |
| 16 | mining-cracks | `mining` | NORMAL | on | rachaduras, partículas |
| 17 | forest-far | `forest` | **FAR** | on | horizonte, LOD1 |
| 18 | mountain-far | `overlook` | **FAR** | on | silhueta distante |
| 19 | village-far | `village` | **FAR** | on | povoado legível à distância |
| 20 | beach-far | `beach` | **FAR** | on | mar até o horizonte |
| 21 | beach-176 | `beach` | NORMAL | on | escada de resolução (176×176) |

Todas em 240×240 (menos a 21), todas em **NORMAL** — o preset de envio — mais
quatro variantes FAR. Nenhuma câmera dentro de bloco, verificado por
`tests/scene_probe.c` (§3).

Contraprovas embutidas: `12-sky-noon` e `07-water-land-border` não têm terreno
opaco, então qualquer mudança que os toque está errada por construção.

---

## 2. Caverna com tocha — a cadeia de defeitos

A cena `cave` existia e era geometricamente válida, mas a tocha da captura
anterior não aparecia. Encontrar por quê levou **quatro** defeitos distintos,
cada um escondido atrás do anterior. Vale registrar todos, porque cada um é um
modo de falha reutilizável.

### 2.1 A tocha nunca era colocada

```c
if (is_air(game, tx, cy, tz) && !is_air(game, tx, cy - 1, tz))   /* antigo */
```

A bolha que a busca aceita tem 3 blocos de altura, mas o espaço **abaixo** dela
também pode estar aberto. Numa caverna mais alta, `is_air(tx, cy-1, tz)` é
verdadeiro, a condição inteira falha e **nada é escrito** — em silêncio.

### 2.2 A correção seguinte tirou a tocha do quadro

Andar para baixo até achar o chão parecia a correção óbvia. Numa caverna alta
isso coloca a tocha vários blocos abaixo do olho, fora do campo de visão: o
volume de luz dizia que ela estava lá, a captura não mostrava nada. A tocha é
posta no **nível do piso da bolha**, que é onde a câmera está.

### 2.3 `recenter_caches` apagava a escrita

Depois de escrever, a cena chamava `recenter_caches` para "atualizar a luz".
Essa chamada faz `world_request_window` primeiro, o que marca a coluna para
**recarregar do gerador** — e o recarregamento descarta a edição.

O certo é `pump_stream` (`game_load_progress` em laço, **sem** pedir janela):
`world_set_block` marca a coluna `light_dirty`, e é o passo de stream que
reconstrói o volume de luz.

### 2.4 O harness persiste num diretório de save de verdade — e o pior defeito

Mesmo com a tocha escrita e o relight feito, `cave` e `cave-torch` saíram
**byte-idênticos**. `world_get_light` concordava dígito a dígito.

O harness roda contra `build/tests/` como raiz de save, então `world_set_block`
é **gravado num arquivo de região**. A primeira execução de `cave-torch` deixou
a tocha em `r.0.0.mnr`, e toda execução seguinte — **inclusive `cave`** — a
carregou de volta. As duas cenas descreviam o mesmo mundo, e o sintoma era
indistinguível de um caminho de luz funcional quebrado.

Correção: **cada cena escreve explicitamente todas as células de que depende.**
`cave` escreve ar na célula da lâmpada (limpando sobras) e `cave-torch` escreve
a tocha. A regra geral: uma cena que edita precisa ser idempotente contra o que
a execução anterior salvou.

### 2.5 A bolha já estava iluminada

Por último: a bolha que a busca escolhia já estava a **block light 13** por causa
de um emissor do gerador. Uma tocha ali não acrescenta nada. A busca passou a
exigir uma bolha **escura** — `near_emitter` varre ±12 blocos pelo oráculo e
rejeita a bolha se houver qualquer emissor.

### 2.6 Resultado

| | block light no olho | pixels diferentes |
|---|---|---|
| `cave` | **4** | — |
| `cave-torch` | **10** | 34.892 de 57.600 (**60,6%**), Δ máx **197** |

Determinístico: duas execuções de `cave-torch` dão o mesmo md5. A tocha aparece
no quadro, no centro, abaixo do retículo, sobre pedra, com teto sólido e
profundidade.

![cave vs cave-torch](../build/beta173/scenes/cave-torch.png)

---

## 3. Estado do gate — nenhuma câmera dentro de bloco

`tests/scene_probe.c` responde, por cena: a câmera, o primeiro bloco sólido ao
longo da vista, o perfil de superfície, quantas colunas de um anel estão acima
do olho, e o que o volume de luz tem no olho.

| cena | primeira parede | leitura |
|---|---|---|
| beach | 43,0 blocos | mar aberto à frente, areia sob a câmera |
| cave | 8,5 blocos | 96 de 96 colunas do anel acima do olho — subterrâneo de verdade |
| village | 16,0 blocos (cobblestone) | uma casa é o objeto mais próximo |
| forest | — | tronco a 6–10 blocos, com 5 blocos de ar conferidos |
| water | — | mar com água 64 blocos nas quatro direções |

Nenhuma cena usa aproximação: todas vêm do oráculo (`worldgen_block_at`,
`worldgen_surface_height`, `worldgen_features_for_chunk`), nunca da janela
residente — senão a câmera mudaria conforme o que já tivesse sido carregado.

---

## 4. NORMAL 15 blocos — medição, sem alterar o preset

O valor de envio não foi tocado. A avaliação usa o override de diagnóstico
`voxel_renderer_set_ray_budget` (o mesmo que o `-Fog` do harness usa), com o
corte de textura acompanhando o fog como os presets fazem, e `steps` fixado alto
para que o orçamento de passos não seja o limitador — a pergunta é o que a
**distância do fog** faz com a imagem.

```bash
build/tests/fog_report.exe assets/minenano-atlas.ppm 240 0 <fog_distance>
```

Métricas por pixel de terreno opaco: `washed` = a cor do horizonte (distância de
cor L1 ≤ 12), `clear` = ainda a própria cor (≥ 60), `silh` = maior distância em
que o terreno ainda se distingue do horizonte.

| cena | métrica | **15 (envio)** | 20 | 24 | 30 | 40 | FAR 96 |
|---|---|---|---|---|---|---|---|
| forest | washed | 0,6% | 0,1% | 0,1% | 0,1% | 0,1% | 0,1% |
| forest | silh | 14,9 | 19,8 | 22,6 | 22,6 | 22,6 | 22,6 |
| mountain | silh | 14,7 | 19,8 | 21,5 | 27,6 | 37,8 | **94,2** |
| village | **washed** | **60,5%** | 29,6% | 13,0% | 7,5% | 0,8% | 0,0% |
| village | clear | 34,9% | 61,0% | 83,6% | 91,4% | 98,5% | 100,0% |
| village | silh | 14,9 | 19,8 | 23,8 | 29,7 | 39,6 | 71,5 |
| water-land | **washed** | **100,0%** | 99,8% | 77,6% | 46,0% | 16,0% | 1,1% |
| water-land | silh | **0,0** | 19,8 | 23,8 | 29,7 | 39,7 | **95,1** |
| beach | silh | 10,5 | 10,5 | 10,5 | 10,5 | 10,5 | 10,5 |

Folha comparativa: `build/beta173/fog/beta173-fog-distance-sheet.png`.

### 4.1 O que a tabela diz

- **`water-land` em 15 é o caso extremo: 100% dos pixels de terreno são a cor do
  horizonte e a silhueta está em 0,0.** Não é "lavado" — é ausência de terreno.
- **`village` em 15: 60,5% lavado, só 34,9% com cor própria.** O povoado fica a
  34–52 blocos, ou seja, inteiramente além do fim do fog.
- **`beach` não muda com a distância** (10,5 em todas): o mar é plano e não tem
  estrutura vertical para a silhueta medir. É o controle negativo da tabela.
- **`forest` satura em 22,6 já em 24 blocos** — o terreno daquela vista não vai
  além disso, então mais distância não compra nada ali.
- **A curva de ganho tem joelho entre 20 e 30** e achata depois: vila 60,5 →
  29,6 (20) → 13,0 (24) → 7,5 (30) → 0,8 (40); água/terra 100 → 99,8 → 77,6 →
  46,0 → 16,0.

---

## 5. Testes

| verificação | resultado | evidência |
|---|---|---|
| suíte rápida (`tests\run.ps1`) | **passou** em 68,6 s, rc=0 | `build/beta173/fog-suite2.txt` |
| build ARM (`build.ps1`) | `Built ARMv7 static executable`, rc=0 | `build/beta173/fog-build2.txt` |
| `tests/shade_gate.c` | passa (asserções de iluminação e de fog) | §BETA173_FOG_PASS |
| `tests/scene_probe.c` | passa | §3 |
| gate, 21 cenas | capturado e diffs gerados | `build/beta173/{before,after,diff}/` |

**Nenhum número de desempenho do RG Nano é afirmado aqui.** O aparelho não foi
executado.

---

## 6. Respostas

**A) A caverna com tocha está visualmente válida?**
**Sim.** A tocha aparece no quadro, sobre pedra, com teto sólido, sem céu direto
e com profundidade. Medido: block light no olho **4 → 10**, **60,6%** dos pixels
diferentes, Δ máximo 197, e duas execuções dão o mesmo md5. O caminho até aqui
exigiu corrigir quatro defeitos (§2) — inclusive um que fazia o harness gravar a
tocha no save e carregá-la de volta em todas as execuções seguintes.

**B) NORMAL 15 é visualmente adequado?**
**Não.** Em `water-land`, 100% dos pixels de terreno são a cor do horizonte e a
silhueta está em 0,0 — a cena não tem terreno legível. Em `village`, 60,5% estão
lavados e o povoado inteiro cai além do fim do fog. Duas das cinco cenas
medidas mostram quase só céu. `beach` e `forest` não sofrem, e servem de
controle: o problema não é geral, é das cenas **abertas**.

**C) Um NORMAL maior parece necessário para a estética?**
**Sim**, para as cenas abertas. A folha comparativa mostra a diferença sem
precisar de números: em 15 e 24 a vila e a água/terra são praticamente céu; em
40 aparecem casas, terraços e vegetação; em 96 o povoado lê inteiro.

**D) Que intervalo merece o próximo experimento?**
**20–30, com 24 e 30 como os dois candidatos.** É onde o joelho está: 24 leva a
vila de 60,5% para 13,0% de lavado e a água/terra de 100% para 77,6%; 30 leva a
7,5% e 46,0%. Acima de 40 sobra pouco (0,8% e 16,0%) e o custo continua subindo.
Duas ressalvas antes de escolher: o preset move o **orçamento de passos** e a
**distância do LOD1** junto com o fog, então a decisão precisa de medição de
custo intercalada (`tests/lod_benchmark.c`, braço 0) — que este experimento
**não** fez, de propósito, porque ele fixou `steps` alto para isolar o efeito
visual.

**O preset não foi alterado nesta tarefa.**

---

## 7. Emenda 2026-10-08 — interiores e ícones re-capturados

O lote de sobrevivência (§`docs/CHANGELOG.md`) mexeu em três coisas que o gate
vê: o ícone de item passou a amostrar o **tile inteiro** (16×16 → 8×8 por
subamostra 2×2, no lugar do crop central), o fog de **SHORT foi 9 → 12**
(passo 18 → 22), e o dano passou a piscar a tela. As cenas de interior do §1
(`13-cave`, `14-cave-torch`, `15-village`) foram re-capturadas em 240×240
NORMAL com o renderer de envio, junto de `10-inventory` e do catálogo `items`:

| cena | luminância média | p10 | p50 | p90 | cores (RGB distintos) |
|---|---|---|---|---|---|
| 13-cave | 20,9 | 10 | 14 | 43 | 560 |
| 14-cave-torch | 61,7 | 19 | 63 | 100 | 1063 |
| 15-village | 118,5 | 52 | 111 | 187 | 7980 |
| 10-inventory | 169,4 | 133 | 198 | 198 | 684 |
| items (catálogo) | 168,9 | 101 | 198 | 198 | 1451 |

Leitura: a caverna sem tocha continua sendo o preto honesto (1% de pixels
quase-pretos, mas 560 cores e p90 = 43 — há estrutura, não é quadro vazio), a
caverna com tocha acende o bolsão (p50 63 contra 14), e a vila é a cena de
maior variedade do gate (7 980 cores). Nenhuma cena virou quadro liso.

Reprodução: `powershell -File tests/render-preview.ps1 -Overlay <cena>
-OutputName gate-<cena> -RenderDist 1` para cada captura, a fotometria com
`python scripts/gate_capture_stats.py <capture.ppm>...` e a folha de contato com
as cinco em `python scripts/gate_contact_sheet.py` (escreve
`build/gate-sheet.html`, PNGs embutidos como data URI, um arquivo só). Nenhum
número de RG Nano é afirmado aqui — o aparelho não foi executado.

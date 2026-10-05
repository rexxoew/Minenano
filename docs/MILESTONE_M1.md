# Milestone M1 — render quality congelada (2026-10-05)

Este documento **congela** o estado visual e de distância de render que o projeto
considera a melhor versão até aqui. Ele não é um plano: é um contrato. Enquanto o
M1 valer, nenhuma rodada pode alterar os números da §3 sem provar, com medição,
que o resultado é igual ou melhor, e sem atualizar este arquivo.

> Frase de aceitação:
> `MILESTONE M1 FECHADO — RENDER, FOG, PALETA, LUZ, CÉU E UI CONGELADOS EM 05/10/2026.`

A imagem de referência do M1 está versionada em
[`docs/images/milestone-m1/`](images/milestone-m1/) — 21 capturas de 240×240 (e
uma de 176×176) do binário de hoje. Elas são a prova visual do que se está
protegendo: qualquer passe futuro gera as mesmas 21 cenas e compara contra elas.

---

## 1. O que o M1 protege

| # | ativo congelado | onde ele mora |
|---|---|---|
| 1 | Distância de render e curva de fog dos quatro presets | `render_dist_presets`, `src/renderer/voxel_renderer.c` |
| 2 | Contraste por orientação de face | `face_shade`, `src/renderer/voxel_renderer.c` |
| 3 | Escada de albedo dos materiais | `scripts/generate_texture_atlas.py` + `assets/minenano-atlas.ppm` |
| 4 | Céu, crepúsculo, noite, nuvens, estrelas, corpos celestes | `src/renderer/sky.c` |
| 5 | Luz funcional de tocha/caverna e piso noturno | `src/renderer/sky.c`, `shade_hit` |
| 6 | Janela residente + LOD1 (7×7 chunks de 32 blocos, poda interior E.1) | `src/game/lod.c` |
| 7 | HUD, painéis, fonte e ícones | `src/renderer/voxel_renderer.c` |

O item 7 é o único que este milestone **já declara não estar** na linguagem da
época: a auditoria o classifica DIFFERENT (`BETA173_VISUAL_AUDIT.md` §5.19, §5.22)
e a próxima rodada visual ataca exatamente ele. O M1 congela o valor de partida
para que o depois seja comparável.

---

## 2. Evidência de fechamento (medida hoje, 05/10/2026)

| verificação | comando | resultado |
|---|---|---|
| suíte rápida | `powershell -File tests/run.ps1` | **passou** em **160,3 s**, rc=0 — `build/milestone-fast.log` |
| build ARM | `powershell -File build.ps1` | `Built ARMv7 static executable`, rc=0 — `build/milestone-arm.log` |
| gate visual, 21 cenas | `bash scripts/beta173_gate.sh milestone-m1 240` | 21/21 capturadas, 0 falhas |
| deriva do gate | `python scripts/ppm_diff.py` por cena, contra o conjunto de 04/10 | **21/21 cenas com 0 pixels diferentes** |

A deriva zero é o resultado que importa: o binário de hoje (que inclui a poda
interior LOD1 E.1) reproduz **byte a byte** o conjunto visual do passe de nuvens
de 04/10. Não existem duas verdades visuais no repositório — existe uma.

### 2.1 Hashes congelados

| artefato | sha/md5 |
|---|---|
| `assets/minenano-atlas.ppm` | md5 `cb40847d01aede2d501c1c236e4c287d` |
| `build/armv7/minenano` (281.664 bytes, 05/10 13:35) | md5 `2b8c4529d7bfcf24375818039a62e08d` |

O atlas é o ativo que mais passos visuais atravessa; o hash dele é a âncora da
paleta. Regenerar o atlas muda este hash, e a mudança passa a ser uma mudança de
paleta com direito a A/B (`tests/palette_cost_ab.c`) e gate próprios.

---

## 3. Os números congelados

### 3.1 Distância de render (o que o pedido chama de "distância de render")

`render_dist_presets` — quatro presets, `{passos, fog, lod1, skip}`:

| preset | passos de raio | fim do fog | distância LOD1 | skip de seção vazia |
|---|---:|---:|---:|---|
| TINY | 12 | 6,0 | 6,0 | ligado |
| SHORT | 18 | 9,0 | 9,0 | ligado |
| **NORMAL (envio)** | **30** | **24,0** | **24,0** | ligado |
| FAR | 160 | 96,0 | 38,0 | ligado |

O NORMAL é o preset de envio e o que a folha de gate inteira fotografa. Ele foi
escolhido em `BETA173_FOG_DISTANCE_COST_REPORT.md`: subir o fog de 15 para 24
deixa `cells_lod0`, `cells_lod1`, `lod1_rays`, `section_skips`, `world_lookups`
e `miss_budget` **idênticos** nas nove cenas medidas, com custo dentro do ruído
(−0,15…+0,32 ms). Foi 30 recusado porque coloca o fim do fog a 3 blocos da borda
interna da janela residente (medidos 33) em vez de 9.

**Regra do M1:** mexer nesses quatro pares exige, no mínimo, (a) as capturas FAR
do gate (17–20) antes e depois, (b) o A/B intercalado de `tests/lod_benchmark.c`,
e (c) a checagem da barreira de horizonte de `docs/LOD1_DEBUG.md`. Um número de
fog novo sem essas três coisas não substitui este.

### 3.2 Luz por face (topo é a referência imóvel)

| face | fator | 
|---|---:|
| topo | 1,00 |
| norte/sul | 0,74 |
| leste/oeste | 0,58 |
| fundo | 0,42 |

Fonte: `face_shade` em `shade_hit`, passe 1 de iluminação. `.text` provado
byte-idêntico por `scripts/beta173_cost_proof.sh` (custo zero de instrução).

Contraste medido antes/depois: laterais N/S −11%, L/O −14,5%, fundo −19%, topo
0 px. A razão topo:lateral L/O na pose `forest-day` vai de 3,2:1 para 3,7:1.

### 3.3 Escada de albedo (mean albedo medido sobre texels opacos)

| material | valor | papel |
|---|---|---|
| water | (38,84,196) | o mais escuro e mais saturado |
| leaves (neutro) | 186 × tint | verde profundo |
| grass top (neutro) | 166 × tint | verde-oliva, mais claro que folha |
| dirt | (123,89,59) | marrom quente escuro |
| cobblestone | (118,118,120) | mesma luminância do stone |
| stone | (125,125,125) | cinza neutro de referência |
| wood side | (135,95,55) | mais claro que o dirt |
| planks | (178,138,84) | madeira clara |
| sand | (223,211,159) | a superfície mais clara |

### 3.4 Céu e ciclo

| grandeza | valor |
|---|---|
| zênite dia / noite / crepúsculo | `0x4a83c4` / `0x111b36` / `0x71578b` |
| horizonte dia / noite / crepúsculo | `0x9bc9e1` / `0x304363` / `0xf0a05b` |
| chão dia / noite | `0x304d32` / `0x18271f` |
| ambiente | `0,42 + 0,40 · daylight` |
| lua direcional | `0,50 · moon_weight` |
| piso noturno | 0,32 |
| opacidade de nuvem | `0,32 + 0,48 · daylight` (0,80 ao meio-dia) |
| visibilidade de estrela | `smoothstep(0,52, 0,90, noite)` |

### 3.5 Janela residente e LOD1

- Detalhado: 5×5 chunks de 16×16×128 (≈1,6 MiB), 80×80 blocos.
- LOD1: cache 7×7 chunks de 32 blocos = 224×224 blocos, célula de 2×2×2; poda
  interior E.1 ligada por padrão (45 chunks residentes típicos, −65.536 bytes
  exatos).
- `ray_lod_distance` em FAR = 38,0 (a borda da janela), para o LOD0 manter
  textura completa até a borda e o LOD1 desenhar cor plana sob o fog.

---

## 4. Como reproduzir o M1

```bash
# 1. suíte rápida (o portão) — ~160 s
powershell -ExecutionPolicy Bypass -File tests/run.ps1

# 2. build ARM
powershell -ExecutionPolicy Bypass -File build.ps1

# 3. gate visual completo (21 cenas, 240×240 + 176×176)
bash scripts/beta173_gate.sh milestone-m1 240

# 4. comparar contra a referência congelada
for f in build/beta173/milestone-m1/*.ppm; do
  b=$(basename "$f" .ppm)
  python scripts/ppm_diff.py build/beta173/after/"$b".ppm "$f" | head -2
done
```

`build/beta173/after/` é o conjunto de 04/10 (passe de nuvens) e
`build/beta173/milestone-m1/` o de hoje; os dois são idênticos pixel a pixel, e
os PNGs de referência estão versionados em `docs/images/milestone-m1/`.

---

## 5. As 21 cenas e o que cada uma prova

| # | cena | prova |
|---|---|---|
| 01 | forest-day | folhagem, tronco, solo tintado, fog NORMAL |
| 02 | mountain | panorama, degraus de face, horizonte |
| 03 | beach-ocean | areia, mar aberto, céu |
| 04 | river-water | água, transparência, blend de 37,5% |
| 05 | sunset | crepúsculo e fog quente |
| 06 | night | leitura noturna, contraste, lua |
| 07 | water-land-border | água + céu, sem terreno opaco (contraprova) |
| 08 | grass-close | material puro sem HUD |
| 09 | hud-health | corações, hotbar, rótulos |
| 10 | inventory | painéis, grade, ícones (item aberto do M1) |
| 11 | crafting | bancada, receitas |
| 12 | sky-noon | céu puro, nuvens de borda dura |
| 13 | cave | interior sem luz artificial |
| 14 | cave-torch | interior com tocha (block light 4 → 10) |
| 15 | village | estruturas, terreno, vegetação, céu |
| 16 | mining-cracks | dez estágios de rachadura, partículas |
| 17–20 | FAR (forest, mountain, village, beach) | horizonte, LOD1, ausência de barreira retangular |
| 21 | beach 176×176 | escada de resolução |

---

## 6. O que o M1 não afirma

- **Nada foi medido no RG Nano neste fechamento.** Todo número é host. O
  desempenho do aparelho continua sendo o de `docs/NANO_PERFORMANCE_PROFILE.md`,
  e nenhuma captura deste milestone vem do handheld.
- A suíte `-Deep` não foi executada aqui; o portão do M1 é a suíte rápida, como
  em todos os passes anteriores (`docs/TESTING.md`).
- O item 7 da §1 (HUD/painéis/ícones) está congelado no estado **não-época**, de
  propósito: ele é o alvo declarado da próxima rodada, e o M1 é a linha de base
  contra a qual essa rodada será medida.

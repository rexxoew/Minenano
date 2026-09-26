# Post-fog cap — quantificação do ganho (2026-09-25)

Responde: **quanto desempenho real `lod1_post_fog_cap_enabled = 1` economizou
no caminho shipping do renderer?** A decisão de código (`ADOPTED`) não muda;
esta fase só mede. Nenhuma otimização nova foi implementada.

## 1. Método

- Ferramenta nova `tests/post_fog_quantify.c` + `tests/post-fog-quantify.ps1`.
  Interleaved **A B A B ...** (A = cap OFF, B = cap ON), **6 pares de warmup
  descartados + 60 pares medidos** por bloco, com `now_ns()` (QPC) em torno de
  cada `voxel_renderer_draw`.
- Igualdade mantida: mesmo seed (`0x51ed2701`), mesma câmera (cenas de
  `tests/preview_scenes.c`), `day_phase` 0.35, budget **240 steps / fog 96 /
  lod 96** (preset FAR), section skip e LOD1 skip ON, LOD ON, resolução
  idêntica dentro do bloco. **Única variável = o flag do cap.**
- 12 cenas × 3 resoluções (240², 176², 160² — resolução como instrumento de
  medição, nunca como otimização) × 60 pares = **2.160 pares**.
- Contadores (`LodStats`) são coletados fora da janela cronometrada e
  acumulados ao longo dos 60 pares: células LOD0/LOD1, probes, section
  skips, `ns_cast`/`ns_cast_lod1`/`ns_shade`, cap stops.
- **Identidade verificada em todos os 2.160 pares** (frame ON comparado
  pixel a pixel com o frame OFF do mesmo par) e de novo pelas 12 capturas
  frescas de `tests/post-fog-cap.ps1`.
- Artefatos: `build/post-fog-quantify.csv` (36 linhas), log
  `build/quant-run2.log`, `build/postfog/summary.csv`.
- Ruído de fundo medido com as cenas-controle `sky`/`climbing` (cap não
  remove célula alguma): oscilação de −0,026 a **+0,775 ms** conforme
  resolução/corrida. Deltas abaixo de ~0,4 ms @240 são ruído; os deltas de
  `high`/`far` (2,9–4,0 ms) ficam bem acima.

Reproduzir:

```text
powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\post-fog-quantify.ps1 -Pairs 60
powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\post-fog-cap.ps1
```

## 2. Tabela principal (240×240, cena `far` — grande terreno distante)

| Configuração | Frame mediano | P95 | Probes | Células | FPS estimado |
|---|---|---|---|---|---|
| CAP OFF | 25,845 ms | 29,456 ms | 1.045.500 | 1.045.500 | 38,7 |
| CAP ON | 21,832 ms | 25,932 ms | 634.660 | 634.660 | 45,8 |
| DELTA | **−4,013 ms** | −3,524 ms | **−410.840** | **−410.840** | **+7,1** |

Cena `high` (montanhas/câmera alta), 240×240: OFF 26,478 / ON 23,575 /
**DELTA −2,903 ms (−11,0%)**, P95 33,121 → 28,674, FPS 37,8 → 42,4,
células −417.610.

## 3. Por resolução (mediana das 12 cenas)

| Resolução | OFF | ON | DELTA | GAIN | cenas mais rápidas |
|---|---|---|---|---|---|
| 240×240 | 26,828 ms | 25,427 ms | **−0,352 ms** | **1,3%** | 9/12 |
| 176×176 | 13,858 ms | 13,641 ms | **−0,157 ms** | **1,1%** | 11/12 |
| 160×160 | 11,550 ms | 11,611 ms | −0,022 ms | 0,2% | 8/12 |

A mediana global é diluída porque metade das cenas tem pool pequeno (≤40 mil
células) ou nulo. Nas cenas que carregam a banda LOD1 o ganho é estável e
**independente da resolução**:

| Cena | 240×240 | 176×176 | 160×160 |
|---|---|---|---|
| `high` | −2,903 ms (−11,0%) | −1,671 ms (−11,9%) | −1,516 ms (−10,9%) |
| `far`  | −4,013 ms (−15,5%) | −1,968 ms (−14,7%) | −1,374 ms (−13,3%) |

O percentual ser quase o mesmo nas três resoluções é o esperado: o cap
remove uma **fração constante** do trabalho LOD1 (~38–39% das células), e
células escalam com os pixels.

## 4. Tabelas completas por resolução

### 240×240

| Cena | OFF med | ON med | DELTA | % | P95 OFF | P95 ON | Células LOD1 (removidas) | Stops |
|---|---|---|---|---|---|---|---|---|
| flat | 24,117 | 23,934 | +0,182 | +0,8% | 28,573 | 28,305 | 504.659 (−24.853) | 530 |
| low | 29,618 | 28,670 | +0,948 | +3,2% | 34,077 | 34,854 | 806.995 (−40.922) | 1.183 |
| high | 26,478 | 23,575 | +2,903 | +11,0% | 33,121 | 28,674 | 1.097.688 (−417.610) | 19.599 |
| far | 25,845 | 21,832 | +4,013 | +15,5% | 29,456 | 25,932 | 1.045.500 (−410.840) | 18.653 |
| worldgen | 24,489 | 23,975 | +0,514 | +2,1% | 29,644 | 28,513 | 827.229 (−37.015) | 1.062 |
| border | 27,650 | 27,535 | +0,115 | +0,4% | 30,101 | 32,284 | 493.811 (−37.332) | 4.089 |
| water | 40,467 | 40,503 | −0,036 | −0,1% | 48,513 | 47,239 | 797.276 (−19.567) | 2.277 |
| seam | 22,457 | 22,476 | −0,019 | −0,1% | 25,935 | 25,457 | 576.782 (−6.684) | 2.508 |
| region | 27,178 | 26,880 | +0,298 | +1,1% | 30,667 | 30,802 | 681.801 (−41.393) | 2.715 |
| sky | 30,932 | 30,157 | +0,775 | +2,5% | 36,312 | 38,423 | 240.774 (0) | 0 |
| climbing | 28,951 | 28,546 | +0,406 | +1,4% | 34,758 | 34,573 | 373.268 (0) | 0 |
| descending | 22,460 | 22,855 | −0,395 | −1,8% | 26,234 | 26,325 | 344.935 (−18.792) | 332 |

Os deltas negativos de `water`/`seam`/`descending` (−0,04 a −0,40 ms) estão
dentro do ruído medido; `sky`/`climbing` (0 células removidas, +0,78/+0,41 ms)
*são* o ruído — o cap não fez nada ali, como manda a regra de escape.

### 176×176

| Cena | OFF med | ON med | DELTA | % | Células LOD1 (removidas) | Stops |
|---|---|---|---|---|---|---|
| flat | 13,212 | 12,902 | +0,310 | +2,3% | 270.635 (−13.773) | 295 |
| low | 16,013 | 15,744 | +0,268 | +1,7% | 434.222 (−21.852) | 619 |
| high | 14,040 | 12,370 | +1,671 | +11,9% | 590.870 (−224.970) | 10.434 |
| far | 13,347 | 11,379 | +1,968 | +14,7% | 562.147 (−221.019) | 10.037 |
| worldgen | 13,676 | 13,768 | −0,092 | −0,7% | 444.128 (−21.518) | 639 |
| border | 13,602 | 13,515 | +0,087 | +0,6% | 265.913 (−19.181) | 2.106 |
| water | 23,376 | 23,101 | +0,275 | +1,2% | 427.901 (−10.943) | 1.238 |
| seam | 12,206 | 12,180 | +0,026 | +0,2% | 310.738 (−3.808) | 1.390 |
| region | 14,927 | 14,722 | +0,204 | +1,4% | 366.109 (−22.057) | 1.439 |
| sky | 16,602 | 16,599 | +0,003 | +0,0% | 129.512 (0) | 0 |
| climbing | 16,765 | 16,682 | +0,083 | +0,5% | 200.744 (0) | 0 |
| descending | 12,390 | 12,280 | +0,110 | +0,9% | 186.470 (−9.966) | 177 |

### 160×160

| Cena | OFF med | ON med | DELTA | % | Células LOD1 (removidas) | Stops |
|---|---|---|---|---|---|---|
| flat | 10,453 | 10,152 | +0,301 | +2,9% | 224.481 (−11.141) | 243 |
| low | 12,759 | 12,714 | +0,045 | +0,4% | 359.575 (−18.500) | 539 |
| high | 13,864 | 12,348 | +1,516 | +10,9% | 488.439 (−185.979) | 8.605 |
| far | 10,363 | 8,989 | +1,374 | +13,3% | 465.049 (−182.823) | 8.197 |
| worldgen | 10,976 | 11,211 | −0,235 | −2,1% | 367.970 (−17.543) | 497 |
| border | 11,093 | 11,065 | +0,028 | +0,3% | 219.395 (−16.587) | 1.791 |
| water | 17,392 | 17,376 | +0,015 | +0,1% | 352.515 (−8.144) | 1.016 |
| seam | 10,125 | 10,111 | +0,013 | +0,1% | 257.135 (−2.947) | 1.185 |
| region | 14,334 | 13,751 | +0,583 | +4,1% | 301.999 (−18.495) | 1.190 |
| sky | 12,007 | 12,011 | −0,004 | +0,0% | 107.007 (0) | 0 |
| climbing | 12,159 | 12,184 | −0,026 | −0,2% | 165.294 (0) | 0 |
| descending | 10,725 | 11,116 | −0,391 | −3,6% | 153.310 (−7.976) | 140 |

## 5. Células → probes → DDA → tempo (240×240, médias de 60 draws)

| Cena | Células removidas | = probes removidos | `cast_lod1` OFF→ON | `cast` OFF→ON | Frame (mediana) |
|---|---|---|---|---|---|
| far | 410.840 (−39,3%) | 410.840 | 10,50 → 7,21 ms (−3,29) | 19,27 → 15,66 ms | −4,013 ms |
| high | 417.610 (−38,0%) | 417.610 | 10,64 → 7,46 ms (−3,18) | 21,13 → 17,70 ms | −2,903 ms |
| low | 40.922 (−5,1%) | 40.922 | 7,50 → 7,29 ms | 22,48 → 22,23 ms | −0,948 ms |
| region | 41.393 (−6,1%) | 41.393 | 5,51 → 5,23 ms | 21,02 → 20,69 ms | −0,298 ms |
| sky | 0 | 0 | 3,90 → 4,06 ms (ruído) | 24,50 → 25,03 ms | ruído |

Cada célula LOD1 removida é, na mesma contagem, **uma probe removida e um
passo DDA removido** (`lod_lookups` e `cells[1]` coincidem par a par em todas
as 36 linhas do CSV). A cadeia é medida, não presumida: `far` perde 410.840
células/probes → o estágio LOD1 cai 3,29 ms → o frame cai 4,01 ms. A
linearidade **não** é exata entre cenas (`high` remove até mais células que
`far` mas ganha menos frame): o restante do frame (LOD0, shade,escala) é
custo fixo que o cap não toca. Section skips caem de 339.866 para 319.082 em
`far` (−6,1%): menos células, menos saltos.

## 6. Verificação visual da implementação medida

- **2.160 pares** (12 cenas × 3 resoluções × 60): **0 px** diferentes entre
  OFF e ON — falha o run se houver qualquer diferença (o teste retorna 1).
- `tests/post-fog-cap.ps1` reexecutado de ponta a ponta nesta fase:
  **12/12 cenas, `pixels_diff 0`** em `build/postfog/summary.csv` (PPM/PNG
  novos em `build/postfog/`).
- Suíte completa `tests/run.ps1` **exit 0** (inclui
  `test_lod_post_fog_cap`); build ARM `build.ps1` **0 avisos**.

## 7. ARM / device

**ARM/device measurement unavailable** — `qemu-arm` não está instalado neste
ambiente e o RG Nano físico não é usado por regra da fase. Isso fica
separado do benchmark host acima.

O que existe e é operacional é o **modelo** (não é medição): fórmula do
próprio projeto `model_ns = pixels×(pixel_ns+shade_ns) + cells×dda_ns +
texels×texture_ns`, calibrado com
`docs/nano_profile-rg_nano-2026-09-25-v2.txt` (`dda_ns 28,365203`,
`frame_lod1_ns 95,65 ms` no device). Aplicando Δcélulas @240:

| Cena | Δcélulas | Projeção de economia |
|---|---|---|
| high | −417.610 | ≈ **−11,85 ms**/frame |
| far | −410.840 | ≈ **−11,65 ms**/frame |
| region/low | −41.393 / −40.922 | ≈ −1,2 ms |
| demais | ≤ 37.332 | ≤ −1,1 ms |
| sky/climbing | 0 | 0 |

Projeção, não FPS de Nano: nenhum número de device foi medido ou afirmado.

## 8. Classificação: **GAIN CONFIRMED**

- Duas corridas completas do interleaved (60 pares cada) + validação
  preliminar com `tests/lod-benchmark.ps1` (`far` −2,239 ms / −16,4% em
  9×12): `high` e `far` ganham em **todas** as corridas e nas **três**
  resoluções, entre **−10,9% e −15,5%** de frame.
- Cenas-controle sem pool (0 células removidas) ficam dentro do ruído —
  sanity check de que o ganho vem do cap e não de efeito de ordem.
- Não há REGRESSION consistente: os deltas negativos isolados (≤0,40 ms)
  não se repetem entre corridas/resoluções.
- Nada foi revertido: o cap continua default ON.

## 9. Respostas objetivas

1. **O cap reduziu trabalho?** Sim, medido: células LOD1, probes e passos DDA
   caem juntos em 10 das 12 cenas; `sky`/`climbing` ficam intactos (0 stops,
   células idênticas), como previsto.
2. **Quanto?** Nas cenas de banda (240²): `far` −410.840 células (−39,3%),
   `high` −417.610 (−38,0%), `low` −40.922 (−5,1%). No cenário de pior caso
   o cap remove ~38–39% de toda a célula LOD1 do frame.
3. **Quanto tempo de CPU?** Host: `far` −4,013 ms/frame (25,845 → 21,832,
   −15,5%), `high` −2,903 ms (26,478 → 23,575, −11,0%), `low` −0,948 ms;
   estágio `cast_lod1` isolado: 10,50 → 7,21 ms (`far`). Mediana das 12
   cenas: −0,352 ms @240, −0,157 @176, −0,022 @160. Device: unavailable;
   modelo projeta ≈ −11,7 a −11,9 ms nas cenas pesadas.
4. **O ganho é consistente?** Nas cenas com pool grande, sim (2 corridas ×
   3 resoluções × estágio, 10,9–15,5%). Em deltas < 0,4 ms @240, não —
   estão no ruído (±0,004..±0,775 ms medido nas cenas-controle).
5. **A imagem permaneceu idêntica?** Sim: 0 px em 2.160 pares do benchmark e
   0 px nas 12 capturas OFF/ON/DIFF refeitas (`summary.csv` zerado).
6. **Próximo gargalo mensurável:** em `far`@240 com o cap ON o frame de
   21,83 ms abre em `cast` 15,66 ms (dos quais LOD1 residual 7,21 ms →
   **LOD0 detalhado ≈ 8,5 ms**) + resto ≈ 6 ms (escala/blit/sky). Em
   `water` o componente maior é o shade/transparência (18,79 ms), que o cap
   não toca. Ou seja: o próximo alvo mensurável é o **cast LOD0** (e o
   blending de água em cenas de mar), não mais o pós-fog do LOD1.

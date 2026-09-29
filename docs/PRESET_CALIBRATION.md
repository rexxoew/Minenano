# Calibração final de presets — baseline de configuração

**Status: MEDIDO no host. NENHUMA OTIMIZAÇÃO APLICADA. Nenhum `src/`
tocado; nenhuma projeção Nano.**

**Veredito em uma linha:** gameplay = **176 / NORMAL / LOD OFF**
(ou AUTO, que equivale a isso em hardware lento); qualidade =
240 / FAR / LOD ON; FPS máximo = 160 ou 144.

## 1. Tabela (24 linhas = 12 cenas x 2 fases, PLAIN = verdade shipping)

| preset | med | p95 | max | FPS(med) | ≤33,3ms |
|---|---:|---:|---:|---:|---:|
| 240 / FAR / LOD ON (ref) | 19,0 | 22,3 | 39,4 | 45–78 | 22/24 |
| 240 / NORMAL / LOD OFF | 22,3 | 31,3 | 31,6 | 32–81 | 24/24 |
| 200 / NORMAL / LOD OFF | 15,9 | 21,8 | 23,1 | 43–122 | 24/24 |
| **176 / NORMAL / LOD OFF** | **12,4** | **17,2** | **17,3** | **58–155** | 24/24 |
| 160 / NORMAL / LOD OFF | 10,3 | 14,1 | 14,6 | 68–189 | 24/24 |
| 144 / NORMAL / LOD OFF | 8,3 | 11,8 | 11,8 | 85–230 | 24/24 |

Cells escalam com pixels (flat 227k→82k ≈ (144/240)²). AUTO (limiares
32/17 ms do `main.c`) **estaciona em 240 nas 24 linhas no host** —
no host AUTO ≡ 240/NORMAL/OFF; a escada só morde em hardware mais
lento. Modelo só de render (present/sleep reais fora).

## 2. Correção a uma recomendação anterior

**240/NORMAL/LOD OFF NÃO é baseline geral**: no host ele é *mais
lento* que 240/FAR/LOD ON em 7/12 cenas (sky 31 vs 17, far 24 vs 13,
high 29 vs 17 — mesmo com menos cells!). Efeito combinado do preset:
NORMAL desliga section-skip + entry-vertical (shipped assim) e o custo
por célula em céu aberto triplica (~105 vs ~32 ns); o walk LOD1 do FAR
custa menos do que os skips economizam. Só vence no denso (water 31
vs 39) e empata no plano. Recomendação antiga superada por medição.

## 3. Visual (flat/far/water, noon)

- Conteúdo NORMAL vs FAR (fog 15 vs 96, sem LOD): flat 58% px (Δmax
  188), water 66% (Δ64), far 19% (Δ69) — horizonte próximo + haze,
  sem terreno distante. É o preço, não um bug.
- Só-resolução (rung→240 vs 240 nativo): 19–57% px com Δmax 140–177 —
  deslocamentos de borda de 1 px do upscale não-inteiro (o shimmer
  conhecido); 200≈176≈160≈144 entre si. PPMs em
  `build/preset-<cena>-<cfg>.ppm` + diffs `*-vs-ref-diff.ppm`.

## 4. Baseline recomendado

```text
jogo normal:  176 / NORMAL / LOD OFF  (ou AUTO = adapta até aqui)
fps máximo:   160 (144 se precisar)
qualidade:    240 / FAR / LOD ON
evitar:       240 / NORMAL / LOD OFF como default
```

Depois disto: congelar o renderer por uma rodada e voltar a gameplay —
a cadeia de otimizações estruturais está esgotada no host.

## 5. Reproduzir

```text
zig cc ... tests/preset_calibration.c tests/preview_scenes.c ... \
  -o build/preset_calibration.exe
MINENANO_SAVE_DIR=build/preset-calib-save \
  ./build/preset_calibration.exe assets/minenano-atlas.ppm all
```

Artefatos: `build/preset_{raw,agg,ladder,visual}.csv` + PPMs.
Limites: fileiras sequenciais por cena (fileira ~1 s, deriva limitada);
fases 0.00/0.50 (fase move <1,5 ms); sem Nano.

CALIBRAÇÃO DE PRESETS CONCLUÍDA — NENHUMA OTIMIZAÇÃO APLICADA.

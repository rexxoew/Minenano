# SKY PIXEL profile — medido, não otimizado

**Status: MEDIDO no host. NANO: NÃO MEDIDO. Nenhuma otimização aplicada —
nenhum arquivo de comportamento foi tocado para medir.**

**Resposta em uma linha:** o sky path custa **0–8,9% do draw no host
(mediana 2,15%, média 2,93%)**, 0,4–1,3 ms nas cenas de jogo típicas;
mesmo um céu gratuito não fecha o gap de 33 ms. **Sky rejeitado como
prioridade; voltar ao DDA.**

## 1. Método

Harness `tests/sky_pixel_profile.c` (shipping FAR 240x240, colrange ON,
HUD off): 13 cenas x 4 fases x 9 reps = 468 draws (`build/sky_pixel_raw.csv`,
agregado em `build/sky_pixel_agg.csv`), mais fan direto de
`voxel_sky_sample()` 3 hemisférios x 4 fases (`build/sky_pixel_fan.csv`).

Instrumentação test-only, shipping intacto (ARM shipping rebuilda
byte-idêntico ao binário colrange-ON `B8F37243…`):
- `ns_sky`/`sky_samples` em `LodStats` — sub-região temporizada do shade
  path nos 3 call sites (`miss`, `water-back`, `haze-sky`); `test_renderer`
  passa, frames inalterados.
- `SkyStats` em `sky.h/sky.c` — contadores de sub-path
  (up/down, cloud_eval/hit, sun/moon_hit, star_eval/hit).

## 2. Sky % do renderer (host, mediana de 9 reps)

| cena | 0.00 | 0.25 | 0.50 | 0.75 | sky ms típico |
|---|---:|---:|---:|---:|---:|
| sky (tudo céu) | 8.88 | 7.65 | 7.51 | 7.92 | 2.2–2.6 |
| far | 7.20 | 6.65 | 6.53 | 6.75 | 1.6–1.8 |
| high | 4.52 | 4.23 | 4.21 | 4.40 | 1.2–1.3 |
| border | 4.10 | 3.82 | 3.58 | 3.59 | 1.1–1.3 |
| low | 3.56 | 3.08 | 3.06 | 3.27 | 0.9–1.1 |
| flat | 2.75 | 2.39 | 2.37 | 2.45 | 0.7–0.8 |
| forest | 2.43 | 2.15 | 2.06 | 2.08 | 0.5–0.6 |
| seam/region/worldgen | 1.8–2.2 | — | — | — | 0.5–0.7 |
| water | 1.53 | 1.34 | 1.35 | 1.38 | 0.7–0.8 |
| descending | 0.31 | 0.29 | 0.27 | 0.28 | 0.07–0.08 |
| down | 0.00 | 0.00 | 0.00 | 0.00 | 0 (0 samples) |

Geral (52 linhas): min 0,00 / mediana 2,15 / média 2,93 / max 8,88%.

## 3. Decomposição

Fan direto, ns/call (mediana): **down 17–24** (só gradiente),
**level 20–26** (+dots celestiais), **up 29–36** (+cloud ± star).
Draw confirma 32–45 ns/sample (inclui clock + contadores).

- Cloud: avaliada em 5–94% dos up-samples conforme a cena/altura da
  câmera (worldgen 0,05 — câmera acima de `CLOUD_ALTITUDE`, early-out
  correto); blend só no hit (6–38% onde avaliada).
- Sol/lua: hit ≈ 0 em todas as 52 linhas (max moon 0,027 numa cena) —
  projetá-los 1x/frame economizaria ~nada nestas poses.
- Estrelas: só à meia-noite (`star_eval` = up em 0.00, 0 nas demais) —
  o gate `visibility < 0.01` funciona.

## 4. Tetos teóricos (host)

- Céu inteiro gratuito: ≤8,9% pior caso, ≤4,5% em vista jogável típica.
- Só cloud eliminada: ~10 ns x up-samples ≈ 0,2 ms no flat (0,7%).
- Sol/lua 1x/frame: ≈0 aqui. LUT de gradiente: fração dos ~20 ns base.

## 5. Decisão

1. **Sky = 2–3% do renderer no host.** Não é o gargalo.
2. Varia 0–9% por cena/direção (cresce com pixels de céu, não com fase —
   fase move <1,5pp em toda cena).
3. Dominante no up-path: cloud eval (~1/3 do custo do sample); sol/lua
   irrelevantes nestas poses; star só à meia-noite.
4. Teto: céu grátis ≈ −2,6 ms no melhor cenário extremo, −0,5–1,3 ms
   no jogo típico — uma ordem abaixo dos 33 ms.
5. **Não justifica otimização. REJEITADO como prioridade; voltar ao DDA**
   (restam 4,2M de 9,5M cells: sólidos/água, near-field, haze, caudas).

## 6. Nano

**NANO: NÃO MEDIDO.** O A7 penaliza float/divisão mais que o host, então
a fração no aparelho pode diferir — para qualquer direção. Sem estágio
`SKY PIXEL` na calibração (`src/game/calib.c`, formato v2) não há como
precificar; esse instrumento é o follow-up sugerido (tarefa separada,
só instrumentação). Nenhum "X ms no Nano" é afirmado aqui.

## 7. Reproduzir

```text
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I include -I src/game -I src/renderer \
  tests/sky_pixel_profile.c tests/preview_scenes.c src/game/shapes.c \
  src/game/game.c src/game/save.c src/game/world.c src/game/region_store.c \
  src/game/worldgen.c src/game/lod.c src/game/lod2.c src/game/calib.c \
  src/renderer/sky.c src/renderer/voxel_renderer.c -lm \
  -o build/sky_pixel_profile.exe
MINENANO_SAVE_DIR=build/sky-profile-save ./build/sky_pixel_profile.exe \
  assets/minenano-atlas.ppm all 240
```

SKY PIXEL PROFILADO — NENHUMA OTIMIZAÇÃO APLICADA.

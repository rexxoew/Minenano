# Where the remaining FPS is, and which levers are still untried

**Status:** audit only. Nothing in this document changes the renderer, and no
code was modified to produce it. Every number is labelled with the level of
evidence it comes from (`docs/NANO_PERFORMANCE_PROFILE.md` §"three levels").

**Why this document exists.** The renderer has already absorbed a long series of
optimisations — the empty-section skip, the section-entry vertical occupancy, the
LOD1 occupancy skip, the post-fog cap, the frame-column cache, the water re-cast
continuation, the native-resolution write path. Several plausible ideas were
measured and rejected in writing. This is the current map of what is left, with
the measurements that make each entry checkable.

---

## 1. Where the frame goes today

**Instrument:** the RG Nano's own `PERFORMANCE CALIBRATION` profile
(`docs/nano_profile-rg_nano-2026-09-25-v2.txt`), applied to the work counters of
a host run of `tests/automated_benchmark.c`. This is the **calibrated model** —
not a measurement. Its measured anchor is the profile's own two frame stages.

**Device, measured (the profile):** FRAME LOD OFF **67.04 ms (14.9 FPS)**,
FRAME LOD ON **95.65 ms (10.5 FPS)**, FAR preset, 240x240.

**Device per-unit costs used below:** `dda_ns` 28.37 ns/cell, `shade_ns`
92.20 ns/pixel, `texture_ns` 61.08 ns/texel, `pixel_ns` 18.29 ns/pixel.

### 1.1 Per scene, 240x240, FAR, on the device's own world

```text
./build/perf-suite.exe assets/minenano-atlas.ppm 30 240 1 all --target=nano \
    --profile=docs/nano_profile-rg_nano-2026-09-25-v2.txt --seed=2798201826
```

| scene | LOD off, model | traversal | **traversal share** | LOD on, model | distant cells |
|---|---:|---:|---:|---:|---:|
| stress | 28.50 ms | 19.63 | 68.9% | 36.74 ms | 284,730 |
| forward | 36.67 | 28.43 | 77.5% | 60.08 | 580,134 |
| sky | 39.71 | 31.61 | 79.6% | 59.51 | 424,283 |
| air | 41.21 | 34.30 | 83.2% | 83.98 | 697,541 |
| idle | 49.90 | 41.81 | 83.8% | 72.23 | 566,993 |
| terrain | 53.22 | 45.13 | 84.8% | 72.23 | 566,993 |
| transition | 57.22 | 49.25 | 86.1% | 105.00 | 749,368 |
| horizon | 61.55 | 54.16 | 88.0% | 82.39 | 550,971 |
| water | 75.43 | 67.05 | 88.9% | 101.73 | 633,093 |

The three non-traversal terms are near-constant across scenes, because they are
priced per pixel and the pixel count never moves:

| term | 240x240 | share of the LOD-off frame |
|---|---:|---:|
| framebuffer store | 1.05 ms | 1.4 – 3.7% |
| shading arithmetic (`shade()`) | 5.31 ms | 7.0 – 18.6% |
| texture fetch | 0.5 – 3.3 ms | 1.3 – 5.8% |
| **traversal (DDA cell steps)** | **19.6 – 67.1 ms** | **69 – 89%** |

This is the same conclusion §2.5 of `NANO_PERFORMANCE_PROFILE.md` reached on
the first clean profile, reproduced on the current code: **traversal is the
frame, and the other three terms together cannot close a 33 ms gap.**

### 1.2 What "traversal" is spent on

From the same suite, the primary detailed walk visits 0.55 M – 1.36 M cells at
FAR, plus 0.09 M – 0.61 M cells the section-entry test simulates instead of
walking. The material census already in the tree (`tests/column_census.c`,
`docs/LOD0_COLUMN_SKIP_REPORT.md` §19) says:

- **air is 81.8%** of the primary walk's cells;
- **99.9% of that air sits above the column's own top solid block**
  (7,020,381 of 7,024,987 cells).

So the traversal is almost entirely "stepping through air above the terrain",
and the existing mechanisms already remove the part of it that is provably
empty *at the 16^3-section granularity*.

---

## 2. The levers, ranked

### A. Render resolution — the only lever with a measured path to 30 FPS

Already implemented and shipping: `RENDER SIZE: AUTO|240|200|176|160|144`
(`src/main.c`, `adapt_ladder`), with an adaptive ladder driven by the measured
render time and 32/17 ms hysteresis. `RENDER SIZE: AUTO` is the default.

Measured on the current code, means over the eight scenarios, same world, FAR:

| resolution | pixels | LOD off, model | cells | LOD on, model | distant cells |
|---|---:|---:|---:|---:|---:|
| 240x240 | 57,600 | 49.26 ms | 1,060,952 | 74.18 ms | 562,807 |
| 176x176 | 30,976 | **26.49 ms** | 570,627 | 39.90 ms | 303,029 |
| 160x160 | 25,600 | **21.89 ms** | 471,455 | 33.00 ms | 250,942 |

The cell counts scale **exactly** with the pixel count (176^2/240^2 = 0.5378,
570,627/1,060,952 = 0.5378; 160^2/240^2 = 0.4444, 471,455/1,060,952 = 0.4444),
and the traversal share is 83.7% at every resolution. There is one ray per
framebuffer pixel, so this is a lever rather than a coincidence.

Dividing by the model's median bias (0.84, `NANO_PERFORMANCE_PROFILE.md` §2.5),
the device lands at roughly:

| resolution | device, LOD off | device, LOD on |
|---|---:|---:|
| 240x240 | ~58.6 ms (17 FPS) | ~88.3 ms (11 FPS) |
| 176x176 | **~31.5 ms (32 FPS)** | ~47.5 ms (21 FPS) |
| 160x160 | **~26.1 ms (38 FPS)** | ~39.3 ms (25 FPS) |

**This is the whole answer to "more FPS now, without touching the renderer".**
The two things to check on the device first are the `RENDER SIZE` and
`RENDER DIST` settings: at a fixed 240 with FAR, the handheld is at ~15 FPS by
construction, and no renderer work changes that by more than a few ms.

### B. Conditional occupancy test — small, bit-exact, never tried

This is the renderer's own listed candidate
(`docs/LOD0_PRIMARY_CAST_REPORT.md` §16): *"tornar o teste de ocupação
condicional (só re-testar a seção quando `y>>4` ou a coluna mudarem), removendo
o load por iteração sem tirar nenhum salto."*

Today `cast_impl` evaluates, **per DDA cell** (`voxel_renderer.c:2952`):

```c
const int skipping = section_skip && view.section_empty != NULL &&
                     view.section_empty[y >> 4] != 0;
```

That is a shift, a pointer dereference and an L1 byte load on every one of the
0.55–1.36 M cells a FAR frame walks. The answer can only change when `y>>4`
changes, when the column changes, or when a jump lands somewhere new — and the
loop **already tracks exactly those events** in `ent_valid` (set to 0 on the
Y-section crossing at `:3860`, on a chunk re-resolve at `:3905`, and on both
jump paths at `:3345` and `:3433`). Caching the flag at section entry and
testing a register instead of memory is bit-exact by construction.

- **Ceiling:** a 2–4 cycle saving out of the ~34 cycles a cell costs on the
  A7 (28.37 ns at 1.2 GHz) is 6–12% of the traversal term, i.e. **~5–8 ms of a
  67 ms frame**. That figure is derived from the instruction mix, not measured,
  and must be settled with the interleaved A/B in `tests/lod_benchmark.c`.
- **Caveat if `lod0_vertical_skip_enabled` is ever re-enabled** (default 0): the
  rejected per-voxel vertical skip at `:3438` adopts a simulated position
  without invalidating `ent_valid`, so the section-entry test is skipped for the
  section it lands in. Today that only costs speed, but a cached occupancy flag
  would inherit the same staleness.

### C. Column-top air skip behind the image gate — the biggest untried lever

The census says the remaining traversal is air above the terrain, at a
granularity finer than the 16^3 section. A per-chunk-column heightmap
(`col_top[16][16]`, ~256 B/column, maintained like `section_min`/`section_max`:
expanded conservatively on writes, never shrunk) would let a ray jump over a
column's own air instead of stepping through it.

It was **stopped**, and the reason is recorded
(`docs/LOD0_COLUMN_SKIP_REPORT.md` §19): no *bit-exact* closed form exists for a
Y-plane jump — 95.5% of the float values diverge and 0.4% of the destination
cells diverge from the stepwise walk.

But the same report leaves the escape hatch open, and it has never been tried
(§21): *"Um salto NÃO bit-exato, atrás do gate de imagem. A fase provou que o
caminho bit-exato não existe para plano Y. O que não foi testado ... é aceitar
a divergência de 1 ulp e provar 0 px por medição."*

The precedent for accepting it is already in the tree: **the shipping
empty-section skip is itself a division-based jump** (`:3372`,
`bx = ((float)(sec_x + 16) - px) / rx`), and `docs/LOD0_PRIMARY_CAST_REPORT.md`
records its cost as *"descending 70 px cumulative over 64 pairs, ~1 px/pair"*.
The project already ships a jump with that class of divergence; the question is
only whether the column-top version stays under the same image gate.

- **Ceiling:** the largest in the renderer. If the air above the terrain can be
  jumped instead of walked, the traversal term — 69–89% of the frame — is the
  term that shrinks. Nothing else on this list has that reach.
- **Cost to find out:** one flag-gated mechanism, the twelve-scene preview gate
  already used for LOD1, plus a pose sweep at `tests/pose_sweep.c` scale. If it
  fails the gate, the result is a rejected experiment with a recorded
  measurement — which is how the section skip itself earned its place.

### D. Per-cell arithmetic — measured, and not the lever

Do not spend time here. Removing the per-cell index rebuild (six integer ops,
`voxel_renderer.c:3920`) measured **−0.118 ms mean at 240x240, with the sign
flipping in 4 of 12 scenes** — inside the host noise floor
(`docs/LOD0_CAST_OVERHEAD_REPORT.md`). Two further arithmetic rewrites of the
hot loop were rejected for the same reason, and `-O3 -funroll-loops` was worth
under 1%. The loop is not ALU-bound; it is bound by the number of iterations.

### E. The distant level (LOD1)

At FAR the distant walk costs the device **+28.6 ms per frame** (the profile's
own two frame stages), and adds 0.28 M – 2.03 M cells. Two mechanisms are
already adopted (occupancy skip: −49% of distant cells; post-fog cap: −38%),
and the probe-per-step was already replaced by a direct chunk view
(`voxel_renderer.c:2053`).

What the docs list as still open (`docs/LOD1_OPTIMIZATION.md` §6):

1. stop generating and holding LOD1 chunks no ray can reach (a **memory** win,
   not an FPS one);
2. a genuinely aggregated distant representation — the LOD2 replacement
   prototype exists and is closed as a prototype (default OFF);
3. fewer `lod1_probe` calls per step — already done.

Note the asymmetry that the profile already states: at SHORT and NORMAL the
distant level is nearly free (+0.3 to +0.8 ms) because the fog ends before the
handoff distance. **LOD1 is a FAR-preset cost paid for horizon, not a saving.**

### F. The sky path — not priced by the profile at all

`voxel_sky_sample` (`src/renderer/sky.c:286`) runs once for every pixel that
misses the world, and for every haze pixel. It does: a lerp on the zenith
gradient; `sample_cloud` (a float division, a `wrap_cell` pair and a table
lookup); `sample_celestial` (two `celestial_coordinates` calls, each three dot
products, a division and four compares); and `sample_star` (a `hash32`).

**The calibration has no stage for any of it.** The profile's per-pixel stages
are `PIXEL FILL` and `SHADE PIXEL`, and `SHADE PIXEL` is *"one `shade()` call:
light, fog, clamps"*. So the model's 5.31 ms shade term is a **floor** for
sky-heavy views, and the scene-to-scene spread the model cannot explain is
partly here.

Candidates that cannot change the picture:

- project the sun and moon directions into screen space **once per frame** and
  skip `sample_celestial` entirely when neither can be on screen;
- skip `sample_cloud` when `cloud_opacity` is negligible or the layer is out of
  range for the whole frame;
- replace the zenith/horizon lerp with a per-frame gradient LUT indexed by
  `ray_y / norm`.

**Measure it first** — add a `SKY PIXEL` calibration stage in the same shape as
`VOXEL_CALIB_SHADE`. Without it, this is the one per-pixel cost in the frame
that no instrument in the repository prices.

### G. Non-render frame time — measured by nothing

The profile's two frame stages are whole `voxel_renderer_draw` calls. The real
frame also runs, in `src/main.c:313`:

- `game_update` up to `MAX_SUBSTEPS = 5` times per frame (physics, item
  entities, break particles, furnace and autosave ticks);
- `game_load_progress` once per substep — one world streaming unit plus one
  `lod_stream_step`, and `lod_stream_step` **generates a whole LOD1 chunk** each
  time it is called (`src/game/lod.c:305`, `generate_chunk`).

At 14 FPS the loop is running **four simulation substeps per rendered frame**.
None of that appears in the 67.04 / 95.65 ms figures.

The instrument already exists: the `PERF OVERLAY` frame-ms reading versus the
calibration screen's `FRAME LOD OFF` figure. If they disagree by more than a
few ms on the device, the next target is not the renderer, and the renderer
audit above is measuring the wrong thing.

---

## 3. What not to spend time on

| idea | why not |
|---|---|
| cheaper per-cell arithmetic (index rebuild, branchless DDA, `-O3`) | measured, inside the noise floor, two rejections already on record |
| a wider detailed window (7x7) | more traversal, not less; still disabled pending a device benchmark, and it is not an FPS lever |
| LOD1 chunk pruning | a memory win, not an FPS one |
| more `lod1_probe` micro-optimisation | already a direct chunk view |
| the per-voxel vertical skip | rejected: overhead exceeds the saving in 6 of 12 scenes |

---

## 4. Recommended order

1. **Check the settings on the device** (`RENDER SIZE`, `RENDER DIST`) and read
   the PERF overlay. If `RENDER SIZE` is a fixed 240, that alone is the gap.
2. **Measure the non-render frame time** — PERF overlay frame ms against the
   `FRAME LOD OFF` figure the profile already records (67.04 ms, §1). The
   calibration screen that produced that figure is no longer in the game, so
   the comparison is against the stored number, not against a re-run. Cheap,
   and it decides whether the rest of this list is even the right list.
3. **B (conditional occupancy test)** — the cheapest change with no image risk.
   Bit-exact by construction; settle the size with the interleaved A/B.
4. **C (column-top air skip, behind the image gate)** — the only mechanism with
   the reach to close a 33 ms gap. Run it as a measurement, and be willing to
   reject it in writing.
5. **F (sky path)** — add the `SKY PIXEL` stage first, then decide.

---

## 5. Reproducing §1

```text
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
    -I include -I src/game -I src/renderer \
    tests/automated_benchmark.c src/game/shapes.c src/game/game.c \
    src/game/save.c src/game/world.c src/game/region_store.c \
    src/game/worldgen.c src/game/lod.c src/game/lod2.c src/game/calib.c \
    src/renderer/sky.c src/renderer/voxel_renderer.c -lm -o build/perf-suite.exe

# the device's own world, the device's own per-unit costs
./build/perf-suite.exe assets/minenano-atlas.ppm 30 240 1 all --target=nano \
    --profile=docs/nano_profile-rg_nano-2026-09-25-v2.txt --seed=2798201826
# the same at 176 and 160 for the resolution table
./build/perf-suite.exe assets/minenano-atlas.ppm 30 176 1 all --target=nano \
    --profile=docs/nano_profile-rg_nano-2026-09-25-v2.txt --seed=2798201826
```

The profile is `profile_version 2`, so `entry_test_ns` and `water_blend_ns` are
absent and the benchmark reports those two terms as missing rather than as zero.
That is expected and does not affect the traversal share above.

---

## Update 2026-10-04 — o estado de cada alavanca (rodada de avaliação)

Relido contra os relatórios que chegaram depois deste documento. As linhas
acima não foram editadas; o status de cada alavanca hoje:

| Alavanca | Status hoje | Evidência |
|---|---|---|
| A. Resolução de render | embarcada (escada AUTO) | `src/main.c`; §1 acima |
| B. Teste de ocupação condicional | **ADOTADO** (aqui constava "never tried") | `docs/OCCUPANCY_CACHE_REPORT.md` — adotado, com gate `tests/occ_cache_gate.c` e bench intercalado |
| C. Salto de ar do topo de coluna | **superseded pela medição** | o salto de *intervalo* por coluna (column-range) foi adotado (−55,7% do walk, 0 px) e re-gateado a FAR; `docs/DDA_POST_COLUMN_RANGE_PROFILE.md`:99,3% do ar restante é "outband tails" de1 célula — não há mais pool para um salto novo |
| D. Aritmética por célula | rejeitada (inalterado) | §3 acima |
| E. Nível distante | 2 mecanismos embarcados; item1 com número desatualizado — ver nota | `docs/LOD1_OPTIMIZATION.md` §6 |
| F. Caminho do céu | **MEDIDO, rejeitado como prioridade** | `docs/SKY_PIXEL_PROFILE.md`:0–8,9% do draw (mediana2,15%),0,4–1,3 ms de cena — "voltar ao DDA" |
| G. Tempo de frame fora do render | **MEDIDO** | `docs/FULL_FRAME_PROFILE.md` §11 (2026-10-04): sim≈0, stream≈0 em jogo estável; só refill events movem a agulha |

**Nota sobre E.1 (podar chunks LOD1 inalcançáveis).** A cifra "5×5 de7×7 =
51% de `lod_bytes`" não reproduz contra a estrutura atual:
`LOD1_CHUNK_BLOCKS = 32` (`lod.h`), então o cache7×7 cobre224 blocos e a
janela residente é de80 blocos (`WORLD_CACHE_SIDE 5`); no máximo **2×2 =4
de49 chunks (≤8%)** cabem inteiramente dentro dela. Antes de abrir essa
fase, re-medir o conjunto alcançável — a conta de51% não vale para o
tamanho de chunk atual, e o alvo real pode ser ~6× menor do que o documento
anuncia.

**Remedição concluída (2026-10-05, `docs/LOD1_REACH_CENSUS.md`).**
Instrumentado só em árvore de censo (`build/lod1-reach/`, `src/` intacto):
152 posições (grade interior + bordas com clamp + 4 fases de chunk) × cap
de fog ON/OFF, ~2,56 M de raios no preset FAR com janelas cheias
(mundo 25/25, LOD 49/49 COMPLETE, 0 pendente em todas). Resultado: **4
interiores em todas as 152 posições (mín=máx=4) e 0 probes neles em ambos
os modos** — alvo de poda **4/49 = 8,2% dos bytes de chunk (~64 KiB)**,
nunca 25/49 (51%). `LOD1_OPTIMIZATION.md` §6 e `LOD1_CODE_AUDIT.md` fileira
13/§13 atualizados; continua sendo ganho de memória/geração, não de FPS.

**Adotado (2026-10-05).** O streamer suprime o 2×2 interior (nunca gera,
libera as células, regenera sob demanda com edits reaplicados) atrás de
`lod_set_prune_enabled` (default ON). Gate `tests/lod1_prune_gate.c` no tier
rápido (0 raios diferentes OFF-vs-ON, −65.536 bytes exatos, shift regenera)
e `tests/lod1_reach_census.c` no tier Deep re-medindo o invariante. Continua
ganho de memória/geração, não de FPS.

**Conclusão, agora datada:** na host não resta alavanca desta lista que não
fuja medida, adotada ou rejeitada por medição. As alavancas abertas são de
aparelho — `RENDER SIZE`/`RENDER DIST` no RG Nano, LOD2 (default OFF até
evidência de RAM/frame) e a remedição do AUTO no dispositivo.

**Pós-atribuição (mesma data, mais tarde).** O A/B intercalado contra a
árvore baseline reconstruída pinada (`fc29f7e`) resolveu os "+17…48%": as
linhas short/normal eram artefato de baseline (hoje é mais rápido ali).
Sobraram **duas regressões reais e medidas na host** — o custo extra de
amostragem LOD1 no preset far (degrau em `bc5ea30`, +10–16%) e o termo de
refill (`recenter` stream ×2,1–2,5: derivação do worldgen v6 menos o memo
de `b6db6f1`) — ambas candidatas a alavanca, ambas exigindo medição
dedicada antes de qualquer política. Método e números em
`docs/FRAME_PROFILE_AB_INVESTIGATION.md` e `FULL_FRAME_PROFILE` §11.

# LOD1 post-fog cap — relatório final da fase (2026-09-25)

Hipótese: *depois do fog saturar, parte do traversal LOD1 pode ser
interrompida sem alterar a imagem* (`LOD1_POST_FOG_CAP`). Fluxo exigido:
MEDIR → MODIFICAR → COMPARAR → VALIDAR → DECIDIR, com a regra de que
qualquer diferença visual não absorvida pelo fog significava **NÃO ADOTAR**.
Conta exata abaixo; a versão longa está em `LOD1_PERFORMANCE.md` §10.

1. **Objetivo e escopo.** Provar ou refutar a hipótese no renderer LOD1 do
   port para o Anbernic RG Nano. Fora de escopo por acordo: LOD2, mudar o
   fog, cross-fade, reduzir render distance, worldgen/input, ressuscitar
   `lod1_chunk_view`.

2. **Restrições de ambiente.** RG Nano físico não usado; `qemu-arm` não
   instalado → o passo de ARM desta fase é o modelo `--target=nano`
   calibrado com `docs/nano_profile-rg_nano-2026-09-25-v2.txt`
   (`dda_ns 28.365203`, `frame_lod1_ns 95.65 ms`), limitação documentada
   (§10.4). Host: `zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra`,
   0 avisos exigido.

3. **Linha de base (FASE 1).** `build.ps1` ARM 0 erros/0 avisos;
   `tests/run.ps1` exit 0. Re-executados no fim da fase com o mesmo
   resultado (ver itens 12 e 13).

4. **Instrumentação.** Contadores novos em `LodStats`
   (`voxel_renderer.h`): `lod1_cap_stops`, `lod1_fog_steps_up`,
   `lod1_fog_steps_down`. O split por direção era a prova prévia do pool
   que o cap poderia remover.

5. **Modificação.** `cast_lod1_impl` (`voxel_renderer.c`, ~1529): para
   `ry <= 0` e `d_blocks * (1.0f / ray_fog_distance) >= MAX_FOG` (a
   expressão exata com que `shade_hit` faz clamp, `MAX_FOG` 1.00), retorna
   `handoff_haze(d_blocks, …)` — a cor que a caminhada continuaria produzir
   — antes da probe. Setter `voxel_renderer_set_lod1_post_fog_cap`; default
   era OFF durante a medição, virou **ON** na decisão.

6. **Metodologia de identidade.** Doze cenas compartilhadas
   (`tests/preview_scenes.c`, consumidas por `render_preview`,
   `lod_benchmark` e o teste) renderizadas duas vezes (cap 0/1) sob o
   preset shipping (240 steps, fog 96, skip on, LOD on), 57.600 px
   comparados um a um. Artefatos: `tests/lod_post_fog_cap.c` (teste C),
   `tests/post-fog-cap.ps1` + `scripts/ppm_diff.py`
   (`build/postfog/*-cap-{off,on,diff}.ppm/.png`, `summary.csv`).

7. **Resultado de identidade: 0 px nas 12 cenas.** Todos os pares idênticos;
   as doze linhas de `build/postfog/summary.csv` com `pixels_diff 0`. Nenhuma
   diferença fora do fog porque nenhuma diferença houve.

8. **Prova de disparo (sem identidade vacua).** Com o cap ligado:
   `lod1_cap_stops` 530 (flat) a 19.599 (high) por cena; células LOD1
   removidas: high −417.610, far −410.840, low −40.922, region −41.393,
   border −37.332, worldgen −37.015, flat −24.853, water −19.567,
   seam −6.684, descending −3.603; **sky e climbing: 0 stops e células
   idênticas** (pool de escape intacto, 23.539/43.687 raios que atravessam
   o fog subindo). `lod1_fog_steps_down == 0` por construção: todo passo
   pós-fog com `ry <= 0` é interrompido antes do contador.

9. **Correção de armadilha nas cenas (não era bug do renderer).** As
   primeiras execuções do teste falhavam com `cells 0`/`miss: init 57.600`:
   cenas varriam `game_block` sobre janela parcialmente residente (câmera
   sorteada por execução) e duas câmeras terminavam acima de
   `WORLD_HEIGHT` (y ≥ 128 ⇒ todas as misses no init — frame "perfeito" e
   vacuo). Corrigido: poses derivadas do oráculo
   (`worldgen_surface_height`) com `place()` que prende os pés abaixo de
   `WORLD_HEIGHT − 3`; teste agora também falha se o pool de escape estiver
   vazio ("vacuous exemption") ou se o cap não disparar numa cena de
   terreno.

10. **Ganho medido (intercalado, host).** `tests/lod_benchmark.c`
    `interleaved_ab what = 2` (off/on alternado, 9 reps × 12 frames):
    mediana **−2,469 ms high**, **−2,510 ms far**, −0,988 ms relief,
    −0,554 worldgen, −0,509 low, −0,189 flat; ≈0 em sky/climbing/region
    (pool vazio ou de escape), coerente com o padrão de disparo.

11. **Projeção ARM.** Δcélulas × `dda_ns` (modelo do próprio projeto):
    **high ≈ −13,0 ms, far ≈ −12,7 ms, relief ≈ −4,5 ms, low ≈ −4,1 ms**
    por frame de 95,65 ms medido no dispositivo. Sem qemu e sem hardware,
    fica como projeção — sentido positivo, magnitudes plausíveis.

12. **Testes registrados e suíte verde.** `tests/lod_post_fog_cap.c` entrou
    em `tests/run.ps1` (bloco espelhando o do `test_renderer` +
    `preview_scenes.c`, `-DMINENANO_TESTING`) e em `tests/run.sh`;
    `docs/TESTING.md` com o check 28 e a entrada na lista de binários.
    Suíte completa: **exit 0** com o cap já como default; build ARM
    **0 avisos**.

13. **Decisão: ADOPTED.** Todos os quatro critérios da fase se sustentam:
    identidade (0 px × 12), ganho intercalado no host, suíte + build
    limpos, projeção ARM positiva. Default virou
    `lod1_post_fog_cap_enabled = 1` (`voxel_renderer.c`); rollback = setter
    com 0 ou voltar o default (contadores mantêm a medição reproduzível).
    Documentação atualizada: `LOD1_PERFORMANCE.md` §7 (entrada antiga
    marcada como superseded) + §9 + **§10 nova**, `PERFORMANCE.md` (parágrafo
    de rejeição agora aponta para a adoção), `TESTING.md`.
    **Fechamento quantitativo** (fase posterior, dedicada): ver
    `POST_FOG_CAP_QUANTIFICATION.md` — 60 pares intercalados × 12 cenas ×
    3 resoluções, **GAIN CONFIRMED** (`far` −4,013 ms / −15,5% e `high`
    −2,903 ms / −11,0% a 240², estável −11..−15% em 176²/160², 0 px em
    2.160 pares).

14. **Achados registrados, não corrigidos aqui.** (a) `lod_equivalence_report`
    (A/B do occupancy-skip) falha **1 px** em `high`/`far`: pixel (150, 115),
    delta 11, determinístico, `#7ab879` vs `#85c37e`, path 2 (LOD1) — bug
    pré-existente exposto pelas câmeras novas, presente com o cap OFF.
    (b) Nenhum número de FPS de device foi produzido ou afirmado.
    (c) O perfil usado é `nano_profile-rg_nano-2026-09-25-v2.txt`
    (`build/perf-home/nano_profile.txt` é sintético, não medido).

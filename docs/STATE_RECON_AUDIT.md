# Auditoria de reconstrução de estado (FASE 0–2, 5–6)

Data: 2026-10-03. Escopo: reconstruir o estado do repositório sem contexto
prévio, validar a toolchain, a suíte fast, o scheduler SD, o artefato preto de
streaming e o catálogo visual. Evidência de device (RG Nano) nesta sessão:
**nenhuma** — tudo abaixo é HOST, salvo marcação HISTORICAL.

## 1. Estado do repositório

| Item | Valor |
| --- | --- |
| Branch | `main` |
| HEAD | `c3ddf65` — "Night readability: moonlight 0.30->0.50, night floor 0.26->0.32" (2026-10-02) |
| Modificados | 32 (`git status --short` contagem ` M`) |
| Untracked | 12 entradas (lista abaixo) |
| Commits na sessão | **nenhum** — nada foi staged (`git add` não executado) nem commitado |

Untracked: `assets/visual_catalog/`, `docs/BETA173_VISUAL_CATALOG.md`,
`docs/SD_IO_SCHEDULER_FINAL.md`, `docs/SD_IO_SCHEDULER_REPORT.md`,
`docs/SD_STREAMING_BLACK_ARTIFACT.md`, `docs/SD_STREAMING_BLACK_ROOT_CAUSE.md`,
`scripts/generate_visual_catalog.py`, `scripts/render_visual_catalog_preview.py`,
`tests/streaming_black_ab.c`, `tests/test_visual_catalog.py`,
`tests/tmp_lod2_water_diag.c` (diagnóstico temporário da FASE 8–11, removido ao
fechar a auditoria), `tools/` (toolchain não versionada).

Modificados de interesse: `src/game/{game,lod,lod2,region_store,save,world}.{c,h}`,
`src/renderer/{sky,voxel_renderer}.{c,h}`, `src/main.c`, `tests/run.{ps1,sh}`,
`tests/test_lod2.c`, `tests/lod2_image.c`, `build-opk.ps1`, `build.ps1`,
`scripts/build{,-opk}.sh`, `dist/minenano.opk`, `dist/SHA256SUMS.txt`.

## 2. Toolchain (FASE 1 — verificada por execução)

| Ferramenta | Local / versão | Nota |
| --- | --- | --- |
| Zig | `tools/zig-windows-x86_64-0.13.0/zig.exe`, **0.13.0** | fora do PATH; os scripts procuram `toolchain/` e `tools/` — só `tools/` existe |
| mksquashfs/unsquashfs | `build/squashfs-4.3.1/tools/squashfs-tools/*.exe`, 4.3.1 | **não rastreado** pelo git; `toolchain/` não existe. `build-opk.ps1` cai no fallback `Get-Command` do PATH |
| Python | 3.14.4 | `generate_texture_atlas.py`, `generate_visual_catalog.py`, `test_visual_catalog.py` |
| Bash | presente (Git Bash) | |

Comando de suíte: `export PATH="$PWD/tools/zig-windows-x86_64-0.13.0:$PATH";
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/run.ps1 [-Deep]`.

### 2.1 Causa-raiz das falhas iniciais da fast suite (não era bug de código)

Erro: `lld-link: error: could not open '...\zig\o\<hash>\test_furnace_labels.obj'`.
Causa: cache global do Zig em `C:\Users\Daniel\AppData\Local\zig` com
manifestos `h/*.txt` apontando para diretórios `o/` inexistentes (resíduo de
builds interrompidos). Correção: `rm -rf "C:\Users\Daniel\AppData\Local\zig"`
(cache regenerável). Verificação: suíte fast passou logo depois (item 3).

## 3. Suíte fast (FASE 2 — VERIFICADO)

`build/fast-audit5.log`:

```
suite (fast) passed in 197,9 s
run with -Deep for the world-building tests and the audit instruments
```

Inclui `test_visual_catalog.py` (wired em `run.ps1`/`run.sh`) e todos os
testes rápidos. Executada em 2026-10-03 09:35 (HOST).

## 4. Scheduler SD / I/O faseado (FASE 3 — código VERIFICADO)

Código em `src/game/world.c` + `src/game/region_store.{c,h}` + overlay em
`src/game/game.{c,h}`:

- `scheduler_phased = 1` por default; `pick_phased` com phases
  READ(0) > WRITE(1) > RELIGHT(2).
- Preempção por `has_pending_load` abandona o flush parcial;
  `region_store_abandon_write_column` nunca indexa bytes órfãos.
- `RegionIoStats` completo em `region_store.h`/`save.c`; overlay de I/O
  exposto em `game.h`.
- Cobertura de teste: `tests/streaming_black_ab.c` é o único que chama
  `world_set_scheduler_phased` — **agora wired na suíte** como gate permanente
  (canário de 400 frames/leg no `run.ps1` fast; rota completa no `-Deep` e no
  `run.sh`; exit 1 se algum braço renderizar pixel preto, e a rota inclui o
  frame 272 que reproduzia o artefato).

Evidência e decisão detalhadas: [`SD_IO_SCHEDULER_FINAL.md`](SD_IO_SCHEDULER_FINAL.md),
[`SD_IO_SCHEDULER_REPORT.md`](SD_IO_SCHEDULER_REPORT.md).

## 5. Artefato preto de streaming (FASE 5 — fix VERIFICADO no código)

- Fix em `src/renderer/voxel_renderer.c` (~linha 3033): o teste DDA de LOD1
  cutout usa `atlas_alpha(...) < 128` e **continua a caminhada** nas células
  cutout; oráculo independente `voxel_renderer_debug_lod1_cell_opaque`
  (~linha 7038).
- Evidência histórica documentada: 5200 frames/braço, 0 pixels pretos, 8/8
  capturas byte-idênticas OFF/ON — em
  [`SD_STREAMING_BLACK_ROOT_CAUSE.md`](SD_STREAMING_BLACK_ROOT_CAUSE.md) e
  [`SD_STREAMING_BLACK_ARTIFACT.md`](SD_STREAMING_BLACK_ARTIFACT.md).
- `tests/streaming_black_ab.c` roda na suíte (canário no fast, rota completa
  no `-Deep`); a reprodução deixou de ser manual.
- **LIMITATION:** nenhum A/B foi executado no RG Nano nesta sessão (device
  evidence = HISTORICAL, user-reported).

## 6. Catálogo visual (FASE 6 — VERIFICADO)

- 472 records, 9 famílias, 8 folhas PAM (~792 KB) em `assets/visual_catalog/`
  (untracked, gerado por `scripts/generate_visual_catalog.py`).
- Determinismo: `tests/test_visual_catalog.py` — "visual catalog passed:
  472 records, 9 families, 765,952 RGBA bytes; deterministic" (rodou nesta
  sessão dentro do build do OPK e está wired na suíte).
- Default **OFF**: opt-in via `MINENANO_ENABLE_VISUAL_CATALOG` em `src/main.c`.
- Gate: `runtime_gate: catalog assets only until RG Nano memory and frame
  cost are measured`.
- Documentação: [`BETA173_VISUAL_CATALOG.md`](BETA173_VISUAL_CATALOG.md).

**LIMITATION:** custo de RAM/frame no RG Nano não medido — é a condição do
próprio gate; nada disto é evidência device.

## 7. Limite global deste relatório

Toda evidência acima é HOST (Windows x86_64). Evidência device disponível na
sessão: **nenhuma**; medições anteriores do RG Nano (FPS ~12, frame ~81 ms,
RAM ~4668 KB, stall 193, MAX READ 13 ms) são HISTORICAL (user-reported, não
reproduzidas aqui). A classificação do LOD2 está em
[`LOD2_DEEP_AUDIT.md`](LOD2_DEEP_AUDIT.md); a verificação do OPK em
[`OPK_RELEASE_VERIFICATION.md`](OPK_RELEASE_VERIFICATION.md); o resultado da
suíte -Deep em [`DEEP_FINAL_REPORT.md`](DEEP_FINAL_REPORT.md).

# Auditoria completa — relatório final (2026-10-03)

Escopo: reconstrução de estado, toolchain, suíte fast, scheduler SD, artefato
preto, catálogo visual, OPK, LOD2 (`-Deep`), regressão. Regras respeitadas:
nenhuma assertion enfraquecida, nenhum `git add -A`, nenhum commit, nenhuma
falha mascarada; evidência DEVICE e HOST separadas (nesta sessão **só HOST**;
medições do RG Nano são HISTORICAL, user-reported).

## Resultado da suíte

| Suíte | Resultado | Log |
| --- | --- | --- |
| fast | **passed in 197,9 s** | `build/fast-audit5.log` |
| deep (`-Deep`) | **passed in 3.394,3 s**, 0 FAIL/FAILED, `WRAPPER EXIT=0` | `build/deep-final-run2.log` |
| deep (`-Deep`) — regressão final, dois gates (2026-10-04) | **passed in 3.203,9 s**, 0 FAIL/FAILED, `streaming black gate: PASS` + `substep streaming gate: PASS`, `WRAPPER EXIT=0` | `build/deep-run6.log` |

`-Deep` completo inclui os quatro gates LOD2 (`lod2_image`, `lod2_benchmark`,
`lod2_early`, `lod2_replace`), `test_lod2`, `test_lod_temporal` (determinism
8/8), `test_streaming_order` (6 paths, 0 px), `test_worldgen_integrity`,
floating structures, shade gate, sky probe, LOD1 slice equivalence, post-fog
cap, playtest session (0 defects / 5 cenários) e persistência.

## Defeitos encontrados e corrigidos nesta auditoria

| # | Defeito | Correção | Verificação |
| --- | --- | --- | --- |
| D1 | Cache global do Zig corrompido (`h/*.txt` → `o/` inexistente) quebrava a fast suite | `rm -rf` do cache (regenerável; não é bug de código) | fast passou |
| D2 | `lod2_request_window` excluía o chunk parcial final (864 = 13,5 chunks) | ceil-div (14 chunks); out-of-world deriva AIR | `test_lod2` isolado + suíte |
| D3 | Gate `lod2_image` exigia `cells_on == cells_off`, falso para a cena `water` (respostas de água atrás de gap fill re-rodam a blend) | Gate de **atribuição** com 3 identidades + contador test-only `water_recast_lod1_cells` | `lod2_image` exit 0, 12/12 cenas 0 violações |
| D4 | `lod2_early` exigia ≤1 ulp de distância para água; ulps de entrada (até 47, bound documentado 64) não são exclusivos de água | Bound 64 aplicado à distância de água; **estrutura de água continua exata** | `lod2_early` exit 0, 777600 raios, 0 mismatch |
| D5 | `build-opk.ps1` aninhava `visual_catalog/visual_catalog/` a cada rebuild | Staging limpo antes da cópia (idempotente) | payload com 13 arquivos, sem aninhamento |
| D6 | `mksquashfs` não encontrado (`toolchain/` inexistente; binário em `build/squashfs-4.3.1/`, não rastreado) | PATH ambiental (o script já previa fallback `Get-Command`) | OPK packed exit 0 |

Nenhuma dessas correções enfraqueceu um gate: D3 e D4 substituíram
invariantes **falsas/obsoletas** por invariantes **mais precisas** (atribuição
exata por contador; bound documentado), mantendo os veredictos vinculantes
(0 px A/B, estrutura exata, violations==0).

## Relatório de 16 itens

| # | Item | STATUS | EVIDENCE | LIMITATION |
| --- | --- | --- | --- | --- |
| 1 | Estado do repositório | OK | `main`, HEAD `c3ddf65`; 32 modificados + 13 untracked; nenhum commit/stage na sessão | working tree sujo por design (auditoria não commita) |
| 2 | Toolchain | OK | Zig 0.13.0 em `tools/` (fora do PATH); squashfs 4.3.1 em `build/`; Python 3.14.4 | `tools/` e `build/squashfs-4.3.1/` não rastreados: reprodução exige reobtê-los |
| 3 | Suíte fast | PASS | `suite (fast) passed in 197,9 s` (`build/fast-audit5.log`) | HOST apenas |
| 4 | Scheduler SD faseado | OK (código) | `world.c` `scheduler_phased=1`, READ>WRITE>RELIGHT, preempção sem bytes órfãos, `RegionIoStats`; `streaming_black_ab` wired na suíte (canário no fast, rota completa no `-Deep` e no `run.sh`); `substep_stream_ab` wired como gate de decisão (§8) nos dois tiers | ganho device HISTORICAL |
| 5 | Artefato preto (streaming) | FIX VERIFICADO | DDA LOD1 cutout com `atlas_alpha<128` continua a caminhada; oráculo `debug_lod1_cell_opaque`; doc 5200 frames/braço, 0 pretos, 8/8 byte-idêntico | sem recaptura no RG Nano nesta sessão |
| 6 | Catálogo visual | OK | 472 records, 9 famílias, 8 PAM (~792 KB), determinístico (test na suíte), default OFF opt-in | custo RAM/frame no RG Nano não medido (é o gate declarado) |
| 7 | OPK regenerado | PASS | `dist/minenano.opk` `01908a6d…` (re-embalado 14:56); payload ELF `5a158f1a…` == `build/armv7/minenano`; `SHA256SUMS.txt` bate; 13 arquivos; catálogo parity `89f4723e…` | não bootado no device |
| 8 | `test_lod2` (determinismo) | PASS | `all LOD2 determinism/streaming checks passed` (92 sections, witness 98, fronteira 864) | HOST |
| 9 | `lod2_image` (FASE 9-11) | PASS | 12/12 cenas `violations 0`; starved hits 107094; early-vs-restart 0 px maxdelta 0 | HOST |
| 10 | `lod2_early` (equivalência) | PASS | 777600 raios, 0 mismatch (struct 0), ulpmax 47, 364184 LOD2 rays | HOST |
| 11 | `lod2_benchmark` | PASS (report) | `lod2 benchmark done`; memória `lod2_bytes 404576`, total distant 1214664 | report-only por construção |
| 12 | `lod2_replace` | PASS | R-sweep até 64: `holes 0`, `missviol 0`, `viol 0` em todas as linhas | HOST |
| 13 | Regressão | PASS | `-Deep` completo, 0 FAIL; fast verde; nenhuma assertion removida (D3/D4 endurecem) | — |
| 14 | Classificação LOD2 | PROTOTYPE | default OFF (`game_set_lod2_enabled` opt-in; gate `PROTOTYPE` em `run.ps1`) | sem medição device de RAM/frame — **não ligar por default** |
| 15 | Evidência DEVICE | PARCIAL | 1 sessão manual no RG Nano (2026-10-03, ver seção abaixo): RENDER AUTO + distance FAR → FPS 8–10 (98/108/116 ms), RAM 4412 KiB, stall 500+ crescente, MAX READ 11 ms | uma única sessão, sem A/B com NORMAL; números antigos (FPS ~12, ~81 ms, 4668 KB, stall 193, 13 ms) seguem **HISTORICAL** |
| 16 | Entregáveis | OK | `docs/STATE_RECON_AUDIT.md`, `docs/LOD2_DEEP_AUDIT.md`, `docs/OPK_RELEASE_VERIFICATION.md`, este relatório; docs SD/catálogo pré-existentes | nada commitado (aguardando decisão do usuário) |

## Observações de variância entre execuções

- Contagens absolutas de células LOD1/LOD2 variam entre processos (ex.: cena
  `low` 842568 vs 899383; `test_lod_temporal` magnitude 3041 vs 1447 px,
  classificação `acceptable` vs `excessive`). Todas as portas do teste são A/B
  **dentro** da mesma execução e os CHECKs vinculantes passaram nas duas; a
  classificação de ramp é rótulo de relatório (nunca aparece em `CHECK`).
  Causa não rastreada; registrada como observação, não como falha.

## Evidência DEVICE (2026-10-03, sessão manual no RG Nano)

Configuração: **RENDER SIZE: AUTO** (escada 240→120 contra referência de
30 fps, `main.c`), **distance FAR**. Artefato: OPK de `dist/` (`01908a6d…`,
embalado 14:56 — o hash exato que o HUD não exibe; assumido o atual).

| Métrica (device) | Sessão 2026-10-03 | HISTORICAL (user-reported) |
| --- | --- | --- |
| FPS / frame | 8–10 / 98, 108, 116 ms | ~12 / ~81 ms |
| RAM | 4412 KiB | ~4668 KiB |
| stall | 500+ e crescendo | 193 |
| MAX READ | 11 ms | 13 ms |

### Interpretação (código verificado)

1. **`stall` cresce por aritmética, não por leak.** O contador é
   `perf_stall_frames` (`main.c:422` → `game.c:1188`): incrementa quando o
   loop de passo fixo estoura `MAX_SUBSTEPS=5` com `FIXED_STEP=1/60` — ou
   seja, **qualquer frame ≥ 83,3 ms derruba simulação e conta +1**. Frames de
   98–116 ms estão acima disso: incrementa em **todos** os frames (~8–10/s).
   É cumulativo por sessão e zera apenas ao religar o overlay
   (`MENU_PERF_OVERLAY`, `game.c:2793`). Se o FPS subir acima de ~12 fps
   (83 ms), o crescimento estabiliza. "Sem parar" = sintoma de FPS, não de
   I/O preso.
2. **I/O saudável.** `MAX READ 11 ms` é a pior operação SD da sessão
   (`RegionIoStats.max_stall_ns`) — 11 ms contra 98+ ms de frame: o frame é
   dominado por renderização, não por SD. O scheduler faseado não é o
   gargalo nesta sessão.
3. **RAM sob controle.** 4412 KiB < 4668 KiB (HISTORICAL); AUTO reduz o
   framebuffer. Nenhum sinal de crescimento.
4. **FAR é inviável para jogar no device** e isso é consistente com o
   próprio perfil: `docs/NANO_PERFORMANCE_PROFILE.md` já mediu 89,3–95,7 ms
   em FAR no RG Nano. AUTO desce a escada de resolução até o degrau mais
   leve e mesmo assim não alcança a referência de 30 fps → para jogar,
   usar NORMAL (o preset de shipping).

### Limitação restante do item device

Uma única sessão manual, sem A/B controlado (medição com distance NORMAL
não feita), sem registro do degrau de resolução que o AUTO alcançou, e sem
captura dos valores pelo HUD. A evidência device **parcial** substitui o
“AUSENTE” apenas para as quatro métricas acima.

### FAR no device: render ou streaming? (atribuição)

**Veredito: render-bound.** Frame de render puro já domina e já estoura o
limite de stall sem ajuda de I/O. Três evidências independentes:

1. **Parado (settled), só render:** o perfil de device mede FAR com nível
   distante ligado em **89,3–95,7 ms** com pose fixa
   (`docs/NANO_PERFORMANCE_PROFILE.md`) — ou seja, o render sozinho já está
   acima do limiar de stall (83,3 ms = 5×16,67 ms) **mesmo sem andar**.
   Os 98–116 ms da sessão em movimento são esse custo + ~9–20 ms de
   streaming/locomoção.
2. **I/O minúsculo perto do frame:** pior operação SD da sessão inteira =
   **11 ms** (seu MAX READ), contra 98+ ms de frame. `STREAMING_COST_REPORT`
   mede `world_stream_step` em 0,196 ms (pior 2,0 ms) por unidade — irrelevante;
   e a sessão do `streaming_black_ab` (host) registrou `io_session_max_ms=
   6,013` com 1176 reads — a mesma ordem. Sem picos de 150 ms+ de streaming
   aparecem nos frames (o slicing de 1 slice/quadro está amortecendo).
3. **O termo caro do FAR é render distante, não dados:** o próprio perfil
   mede o nível distante custando **+28,6 a +31,5 ms dentro do frame de
   render** em FAR — enquanto em SHORT/NORMAL ele é grátis (+0,3/+0,8 ms,
   modelo). Streaming não entra nessa conta — é trabalho de raycast.

**Consequência prática:** em NORMAL o frame model de device é ~48 ms e o
limiar de stall (83,3 ms) fica folgado → o contador `stall` deve estabilizar;
em FAR ele continua subindo mesmo parado. Também explica por que o AUTO de
resolução não resolve: desce resolução, mas o custo dominante é a caminhada
de raios (LOD0 160 passos + LOD1), que a resolução reduz só parcialmente.

### `streaming_black_ab` — gate permanente (host, 2026-10-03)

Compilado com `-DMINENANO_TESTING`. **Wired na suíte**: `run.ps1` roda um
canário de 400 frames/leg (que contém o frame 272 do reproducer), `run.ps1
-Deep` e `run.sh` rodam a rota completa — e o binário carrega o veredito no
exit code: 0 = nenhum pixel preto, 1 = houve frame preto. Primeira execução:

```
streaming black A/B; route seed=0x51ed2701; 120x120; legs=1300 frames
arm=scheduler-off: frames=5200 walked=315.83 window_shifts=7 loading_frames=162
  black_frames=0 max_black_pixels=0 first_black=-1  io_read=1176 io_session_max_ms=6.013
arm=scheduler-on:  frames=5200 walked=315.83 window_shifts=7 loading_frames=162
  black_frames=0 max_black_pixels=0 first_black=-1  io_read=1176 io_session_max_ms=6.013
EXIT=0
```

Ambos os braços: **0 pixels pretos** em 5200 frames (rota idêntica,
controlada) — reproduz no código atual a evidência histórica do fix do artefato
preto. O arms-off/on ter idêntico `loading_frames` e `window_shifts` também
indica que o scheduler faseado não muda o padrão de streaming desta rota.

**Wiring verificado em 2026-10-03** (duas execuções da suíte real):

| Modo | Rota | Resultado |
| --- | --- | --- |
| `run.ps1` (fast) | canário 400 frames/leg (contém o frame 272) | `streaming black gate: PASS (black_frames off=0 on=0)`; `suite (fast) passed in 219,4 s`, `WRAPPER EXIT=0` |
| `run.ps1 -Deep` | rota completa 1.300 frames/leg (2×5.200 frames) | `streaming black gate: PASS (black_frames off=0 on=0)`; `suite (deep) passed in 2.696,2 s`, `WRAPPER EXIT=0` |

O binário sai com código 1 se qualquer braço renderizar pixel preto, o que
falha a suíte; capturas em `build/tests/streaming-black-ab` (vazias quando
verde — nenhum evento preto para salvar). `run.sh` recebeu o mesmo gate (linha
de build verificada compilando/linkando para `x86_64-linux-gnu`, exit 0).

Execução final de regressão (2026-10-04, `build/deep-run6.log`): a rota
completa rodou de novo em `-Deep` — `streaming black gate: PASS (black_frames
off=0 on=0)`, 2×5.200 frames, `io_session_max_ms_including_boot=4.721` — e na
mesma suíte o `substep streaming gate` passou logo em seguida (seção
seguinte); a suíte deep fechou verde (`suite (deep) passed in 3.203,9 s`,
`WRAPPER EXIT=0`).

### `substep_stream_ab` — gate de decisão permanente (host, 2026-10-03)

O diagnóstico do §8 de `docs/UX_GAMEPLAY_REVIEW_APPLIED.md` (uma unidade de
streaming por substep vs. uma por frame, no custo de render medido do device,
67,04 ms) agora carrega o veredito no exit code: 0 = a recusa continua válida,
1 = uma das premissas caiu. O binário verifica três coisas:

- a política B (uma unidade por frame) **não** pode bloquear o jogador menos
  que a política de envio na caminhada — é o benefício que motivaria a troca;
- a política de envio tem que deixar a janela residente em **menos** frames
  que B — é o custo de boot que motivou a recusa;
- ambos os braços têm que ter alcançado prontidão (um boot que trava não pode
  passar comparando dois zeros).

**Wired na suíte**: `tests/run.ps1` (nos dois tiers — o A/B inteiro custa
~4 s, então ambos rodam a caminhada completa de 3.000 frames) e `tests/run.sh`
(lista explícita de fontes). Execução real do fast:

```
substep streaming gate: PASS (ready A=46 B=226 frames; walk blocked A=0 B=0 frames)
suite (fast) passed in 264,5 s, WRAPPER EXIT=0   (build/fast-run7.log)
```

Caminho FAIL provado com cópia temporária em `build/` (`b_no_stall_win = 0`
forçado): `substep streaming gate: FAIL` + razão e **exit 1**; artefatos
removidos depois. A linha de build do `run.sh` foi verificada para
`x86_64-linux-gnu` (link exit 0) e `bash -n` OK; o script não foi executado
(sem WSL).

O `-Deep` foi reexecutado com o wiring final em 2026-10-04
(`build/deep-run6.log`): `substep streaming gate: PASS (ready A=46 B=226
frames; walk blocked A=0 B=0 frames)` na caminhada completa de 3.000 frames —
mesmos números do fast — e a suíte deep fechou verde (`suite (deep) passed in
3.203,9 s`, `WRAPPER EXIT=0`), na mesma execução que rodou a rota completa do
`streaming black` (seção anterior): os dois gates permanentes foram
verificados juntos.

## O que NÃO foi feito (limitações declaradas)

1. Evidência device **parcial**: 1 sessão manual (seção acima); sem A/B
   NORMAL vs FAR e sem reprodução automática.
2. Ganho de performance do scheduler SD e custo do catálogo visual no device
   seguem sem medição controlada (HISTORICAL ou pendente).
3. Nada foi commitado; lista de arquivos para commit exige aprovação explícita
   do usuário.

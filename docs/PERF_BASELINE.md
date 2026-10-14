# Linha de base de performance — travessia e streaming (host)

Ferramenta: `tests/traverse_bench.c` (corpus determinístico A–I sobre o
loop real: `game_update` + `game_load_progress` + catch-up como `main.c` +
`voxel_renderer_draw` a 240×240 no modo render). Comparação:
`scripts/compare_bench.py` (vereditos PASS/WARNING/REGRESSION/FAIL/
NOT VERIFIED/INCONCLUSIVE, limiares com piso absoluto anti-jitter).

**Tudo abaixo é HOST. Nada aqui é FPS do RG Nano.**

## 1. Ambiente da medição

| Item | Valor |
|---|---|
| Data | 2026-10-13 |
| Host | AMD Ryzen 5 4600G, Windows 11 |
| Toolchain | Zig 0.13.0, `-O2`, `x86_64-windows-gnu` |
| Revisão | `d22f90f` + árvore de trabalho (sem commit) |
| Seed / frames / voltas | `0x51ed2701`, 1000 (800 pressure), laps 3 |
| Render | nativo 240×240 (`--render`) e sim-only (`--no-render`) |
| Save dir | isolado por modo (`MINENANO_SAVE_DIR`) |
| RSS | 0 no Windows (sem contabilidade por processo; igual ao hardening) |

## 2. Tempos por frame, modo render (ms, host)

| Cenário | sim p95 | sim max | render p95 | render max | holds |
|---|---:|---:|---:|---:|---:|
| walk_px / nx / pz / nz | 0,08–0,10 | 0,05–0,14 | 9,7–12,2 | — | 0 |
| walk_diag | 0,07 | 0,09 | 9,7 | — | 0 |
| walk_strafe | 0,07 | 0,14 | ~10 | — | 0 |
| walk_strafe | 0,07 | 0,14 | ~10 | — | 0 |
| revisit | 0,07 | 0,05 | 9,4 | — | 0 |
| pressure (sprint+luz+edições) | 0,07 | 0,09 | 9,5 | — | 0 |
| entities (12 mobs + 56 itens) | 0,08 | 0,09 | 11,2 | — | 0 |
| inventory (60 frames UI) | 0,06 | 0,05 | 12,2 | — | 0 |
| combined (+save/load no meio) | 0,08 | 0,08 | 10,2 | — | 0 |
| soak ×3 voltas | 0,07–0,10 | 0,05–0,07 | 9,6–10,5 | — | 0 |

Simulação: centésimos de ms. Render domina o frame no host (~10 ms p95).
Holds de gate: zero em todos os cenários após a centralização no jogador
(antes: 183 só na diagonal — ver §5).

## 3. Streaming por cenário (unidades do scheduler)

| Cenário | passos | seções | publica | relights | req→pronto pior |
|---|---|---:|---:|---:|---:|
| boot (janela cheia) | 226 | 200 | 25 | 0 | 8 passos |
| walks | ~1100 | 160 | 20 | 0 | 8 passos |
| revisit (ida+volta) | ~1030 | 40 | 5 | 0 | 8 passos |
| pressure | ~2165 | 160 | 20 | 308 | 8 passos |
| storage (save/load) | — | — | — | — | save 77,8 ms / load 10,0 ms |

Shift de 1 coluna = 40 seções em **todas** as direções (era 200 no
sentido −x/−z antes da correção do slide). Relights drenam após loads
(fase 2) e nunca bloqueiam movimento. LOD nunca em frame com movimento
(verificado no código + `stream_p95` sem outliers de slice).

## 4. Memória

- Detalhe residente medido == matemática dos pools: 1.658.200 B (25 colunas
  sem luz), 2.477.400 B (com luz). `world_resident_bytes()` exato.
- RSS no Windows: 0 (sem API); no Linux/device via `/proc/self/statm`
  (mesmo padrão do hardening). Pico RSS: só em Linux/dispositivo.
- Soak ×3 voltas: bytes residentes, holds, erros e hp idênticos por volta;
  sem crescimento. Vazamento exigiria RSS do SO em execuções longas —
  procedimento pronto, número do aparelho pendente.

## 5. Variabilidade entre execuções (mesma revisão, mesmo host)

Duas rodadas completas antes/depois da centralização no jogador: deltas de
centésimos de ms no sim (ex.: 0,026→0,033) e de décimos no stream
(0,285→0,525) com causa idêntica — jitter de host, não regressão. Por
isso os limiares têm piso absoluto (`floor`): abaixo dele, qualquer delta
lê PASS. Re-rodar antes de declarar regressão; o comparador nunca compara
host × ARM/QEMU/dispositivo como performance.

## 6. O que este baseline cobre e o que falta

- Cobre: distribuição de frame no host, custo por subsistema (sim/stream/
  render separados), fila e idade, holds e blocos do gate, erros por causa,
  bytes residentes, invariantes de segurança por frame, comparação
  automática antes/depois.
- Falta (só no aparelho): FPS/latência reais no Cortex-A7, pressão de RAM
  com 64 MB, microSD real (leituras/fsync), framebuffer e entrada física.
  Roteiro: `docs/POST_AUDIT_HARDENING.md` + `CHUNK_STREAMING_AUDIT.md` §11.

## 7. Bateria autônoma (MineNano Auto Debug Version) — mesma metodologia

`tests/test_autodebug.c` roda a bateria de diagnóstico inteira no host, com o
engine compilado com `-DMINENANO_AUTO_DEBUG` (o mesmo fluxo do OPK), e valida os
artefatos que ela produz. Duas variantes:

| Variante | Comando | Frames | Parede (host) | Frame p95/p99/max (cenário 01) |
|---|---|---:|---:|---|
| headless (sem render) | `build/tests/test_autodebug.exe` | 11.431 | ~8 s | 7,89 / 9,13 / 14,38 ms |
| render 240×240 | `... --render assets/minenano-atlas.ppm` | 11.602 | ~2 min 48 s | 26,82 / 30,18 / 34,22 ms |

Amostras por cenário (variante render, `scenarios.csv`), em ms:

| Cenário | mean | p95 | sim mean | stream mean | render mean |
|---|---:|---:|---:|---:|---:|
| 01 BOOT_BASELINE | 8,38 | 26,8 | ~0 | 4,91 | (medido no cenário) |
| 03 TRAVERSAL_DIRECTIONS | 20,14 | 26,9 | 0,024 | 0,64 | ~19,5 |
| 05 REVISIT_MEMORY | 18,84 | 26,5 | 0,027 | 0,036 | ~18,8 |
| 08 INVENTORY_CRAFT | 2,44 | 4,5 | 0,003 | 0,65 | ~1,8 |
| 11 SOAK_X3 | 13,16 | 26,7 | 0,026 | 0,96 | ~12,2 |

Holds 0, blocos do gate 0, `MAX QUEUE AGE` 7 passos, colunas estacionadas 0 e 0
erros inesperados em toda a bateria. 24 screenshots × 173.118 B ≈ 4,15 MiB por
execução.

**Definições que valem para comparar:** o `frame ms` é o intervalo **medido**
entre entradas consecutivas do frame (inclui o pacing no aparelho; no host o
laço não dorme e o número é custo puro); `sim`/`stream`/`render` são médias do
cenário e não têm percentil; `resident bytes` é o pool do mundo (`world_resident_bytes`)
e **nunca** se soma com RSS; RSS é 0 no Windows (imprime `UNAVAILABLE`).

**Limites de representatividade:** estes números são do host e não dizem nada
sobre o FPS do RG Nano — são a mesma bateria que o aparelho roda, com orçamentos
em frames (não em segundos), o que permite comparar a *sequência* e os
contadores, nunca o tempo. O aparelho ainda não foi medido (§6).

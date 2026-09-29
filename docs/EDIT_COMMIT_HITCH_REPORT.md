# HITCH edit→commit — diagnóstico completo, correção RECUSADA por evidência

**Status: DIAGNOSTICADO no host. NENHUMA MUDANÇA DE CÓDIGO — nenhuma
correção atinge o critério (ganho mensurável em p95/p99 sem comprometer
persistência). RENDERER NÃO ALTERADO (nem precisaria: o hitch é I/O).**

**Resposta em uma linha:** o frame de BREAK/PLACE custa o mesmo que um
frame normal (edit ≈ ctrl, mutação em microssegundos); todo o custo mora
num ÚNICO sync por coluna no passo final do commit — 3 ms em dia quieto,
mediana 240 ms / max 977 ms em dia ruidoso, ou seja, **dominado pelo
ambiente (OS/AV/disco), não pelo algoritmo**. 1 sync por edit é o mínimo
teórico com o contrato atual; qualquer "correção" trocaria durabilidade
por velocidade sem medição no aparelho. STOP aplicado, como no
column-skip.

## 1. Método

Harness `tests/edit_commit_hitch.c` (já existia, observability-only,
rebuildado limpo na árvore atual): 33 BREAK + 27 PLACE + 1 parcial via
input real (`INPUT_BREAK`/`INPUT_PLACE`, creative), posições variadas
(surface/chunk-border/section-near/subsolo), frame loop shipping
(FIXED_STEP, MAX_SUBSTEPS), lighting ON, preset normal/lod_off.
Timers agregados por fase (licão do SHADE profile: sem timer por
operação). Artefatos: `build/edit-hitch-rerun/edit_{trials,frames,
commit}.csv`. Comparado com a corrida quieta de 2026-09-28
(`build/edit-hitch/`).

## 2. Números (host, rerun de hoje vs dia quieto)

| métrica | break hoje | place hoje | dia quieto |
|---|---:|---:|---:|
| edit frame med / ctrl med | 9,83 / 9,58 | 8,70 / 9,69 | 8,51 / 8,30 |
| mutação (edit_sub0) | ~0,004 ms | ~0,003 ms | ~0,003 ms |
| 8 section writes (total) | ~0,2 ms | ~0,2 ms | ~0,2 ms |
| passo final (commit+sync) med / max | 240 / 977 ms | 236 / 441 ms | ~3 / ~6 ms |
| crescimento por commit | ~3–5 KB | ~3–5 KB | idem |
| save/load roundtrip | 34/34 válidos | 27/27 válidos | idem |

Ledger (trial 12): 8 writes de 0,01–0,07 ms; `write_last`
(commit_write_column: backpatch + index + **1 sync**) = 785,8 ms sozinho.

## 3. Atribuição: ambiente, com duas provas

1. **Prova isolada:** loop de 20× {write 4 KB + fsync} no mesmo disco:
   primeiro 197 ms, depois 2,5 ms estáveis. O OS pune o flush, não o
   algoritmo.
2. **Prova histórica:** mesmo binário-conceito, mesma máquina, dia
   quieto = 3 ms; hoje = 240 ms de mediana com outliers de até 977 ms
   e um trial de 28 ms no meio (trial 36) — assinatura de interferência
   externa, não de crescimento algorítmico (arquivos têm só ~100 KB).

Relight/derivados ≈ 0; dirty propagation = 1 flag; preparação ≈ 0.

## 4. Por que nenhuma correção se qualifica

- O commit já faz o mínimo contratual: **1 sync por coluna** (fix A1;
  o comentário em `region_store.c:798-804` documenta a garantia).
- As 8 escritas custam 0,2 ms — não há o que agrupar (candidato C vazio).
- Adiar o sync (candidato D) estende a janela de perda e muda o
  contrato de durabilidade — sem decisão de produto + medição no
  aparelho, proibido pelos critérios da tarefa.
- Em dia quieto o hitch total é ~3 ms (10% de um frame de 30 ms);
  otimizar 3 ms de I/O ruidoso não passa no "reduzir p95/p99
  mensuravelmente".

## 5. Devolvida ao futuro (com protocolo)

Quando houver acesso ao Nano: medir o passo `write_last` no microSD
(mesmo harness, `--rawdir`), f1/f2/f3/estável, 30+30. Se o sync do
aparelho for dezenas de ms de forma consistente (não esporádica),
reabrir com as opções: batch por janela de tempo com prova de
crash-safety (two-slot já tolera escrita rasgada), ou sync deferido
com contrato explícito. **NANO: NÃO MEDIDO.**

## 6. Reproduzir

```text
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I include -I src/game -I src/renderer \
  tests/edit_commit_hitch.c tests/preview_scenes.c src/game/shapes.c \
  src/game/game.c src/game/save.c src/game/world.c src/game/region_store.c \
  src/game/worldgen.c src/game/lod.c src/game/lod2.c src/game/calib.c \
  src/renderer/sky.c src/renderer/voxel_renderer.c -lm \
  -o build/tests/edit_commit_hitch.exe
MINENANO_SAVE_DIR=build/edit-hitch-rerun/save \
  ./build/tests/edit_commit_hitch.exe assets/minenano-atlas.ppm \
  --rawdir=build/edit-hitch-rerun
```

HITCH EDIT→COMMIT: DIAGNOSTICADO — CORREÇÃO RECUSADA POR EVIDÊNCIA;
RENDERER NÃO ALTERADO.

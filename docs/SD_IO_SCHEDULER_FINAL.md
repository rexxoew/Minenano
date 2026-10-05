# SD I/O scheduler: evidência e decisão

Status: **melhora relatada no RG Nano; a origem host do preto foi confirmada e
corrigida; scheduler ainda sem commit enquanto o gate profundo e a recaptura
final no RG Nano não forem resolvidos.**

## Host A/B disponível na árvore

O relatório já existente em `docs/SD_IO_SCHEDULER_REPORT.md` registra esta
comparação, com mesma seed/rota e 4000 frames:

| Métrica | Scheduler legado | Scheduler READ > WRITE > RELIGHT |
|---|---:|---:|
| Frames com loading wall | 61 | 42 (-31%) |
| Frames bloqueados para frente | 212 | 154 |
| Shifts / crossings | 10 / 28 | 9 / 26 |
| READ / WRITE / FSYNC / OPEN | 1408 / 160 / 24 / 52 | 1376 / 152 / 23 / 47 |
| Pior frame host | 116.8 ms | 311.6 ms |
| Média de fsync host | 12.3 ms | 33.4 ms |

O próprio relatório marca tempos absolutos do host como instáveis; o sinal mais
claro é menos frames de bloqueio durante streaming. O pior frame e a média de
fsync não melhoram nesse ensaio e não devem ser apresentados como ganho.

## RG Nano informado pelo usuário

Na configuração com scheduler phased, o usuário relatou que a exploração ficou
muito mais fluida e que as pausas deixaram de atrapalhar. Overlay reportado:

| Campo | Resultado |
|---|---:|
| FPS / frame | 12 FPS / 81 ms |
| RAM | 4668 KB |
| Stall | 193 |
| IO da janela R/W/F | 0.0 / 0.0 / 0.0 ms |
| Máximo acumulado | READ 13 ms |

O `0.0 ms` é da janela recente; `READ 13 ms` é o maior stall acumulado. Os
números sustentam a melhora subjetiva de streaming, mas não há medição A/B no
device com scheduler legado, nem dados de save/load íntegro associados a esta
captura.

## Artefato visual e integridade

Foi relatada uma nova aparição transitória de áreas pretas durante exploração.
A auditoria por pixel reproduziu 9 pixels pretos no frame 272, com scheduler
OFF e ON. A causa confirmada foi um texel transparente da folha de folhas
aceito como hit opaco pelo LOD1; o scheduler não criou o caso. O DDA agora
amostra o alfa da face de entrada e continua a caminhada quando o alfa é zero.
O relatório completo está em
[`SD_STREAMING_BLACK_ROOT_CAUSE.md`](SD_STREAMING_BLACK_ROOT_CAUSE.md).

Na mesma rota de 5.200 frames por braço após o fix, ambos os modos ficaram com
0 frames pretos e as oito capturas comuns ficaram byte-idênticas. Isso fecha o
reproducer host. O device ainda não foi recapturado com o binário corrigido,
então não atribuo essa prova host a uma captura de hardware que não existe.

Na auditoria inicial, os três executáveis citados eram binários pré-existentes,
e o `tests/run.ps1` não rodou porque Zig estava fora do PATH. Esse registro foi
superado: em 2026-10-02, o fast gate foi recompilado e passou. O gate profundo
foi executado, mas parou no assert preexistente do protótipo LOD2 em
`tests/test_lod2.c:286`: 114 seções verificadas e nenhuma seção vazia, embora o
teste exija pelo menos uma. A ordem e a equivalência LOD2 passaram antes desse
assert. LOD2 está fora do escopo e não foi alterado. Depois de excluir esse
assert, os testes de integridade do worldgen, estruturas flutuantes e ordem de
streaming passaram; as seis rotas de streaming tiveram zero pixels diferentes.
A recaptura no RG Nano ainda está pendente.

## Decisão

**Não commitado.** O fix visual está aplicado e o gate rápido terminou com
PASS. O gate de adoção ainda requer:

1. resolver ou aceitar explicitamente a falha LOD2 fora de escopo para obter um
   deep PASS completo;
2. nova captura no RG Nano com scheduler phased para conferir o mesmo evento;
3. save/load e streaming íntegros no gate final;
4. decisão de adoção registrada com os números disponíveis do RG Nano.

O scheduler não foi alterado nesta correção. Não iniciar coalescing de reads,
prefetch direcional ou batching de FSYNC enquanto esses gates estiverem abertos.

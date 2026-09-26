# LOD0 cast overhead não atribuído — auditoria, decomposição e conclusão: NOT PROVEN (2026-09-27)

Fase de auditoria, sem otimização. Nada em `src/`, `include/`, flags, presets,
resolução ou mecanismos foi alterado; só arquivos novos de medida
(`tests/ship_frame_bench.c`, `tests/cast_body_audit.c`,
`tests/ray_setup_audit.c`) e este relatório.

**Resposta:** os ~17,5 ms não eram um mistério de microarquitetura esperando um
skip — o modelo antigo omitia o termo dominante, e o "210 ns/raio" da
auditoria anterior **não se sustenta como medição**: a coluna `rays` é quase
constante (57.600 em 11 de 12 cenas), logo intercepto e coeficiente por raio
são degenerados (intercepto −5,3 ms, erros ±0,4…3 ms), e o número ainda carrega
relógios de profiler + contagem de teste. Medições limpas desta fase: setup
por raio ≤ ~8 ns (≈0,5 ms/frame), compilador já eliminou a duplicação de
divisões, direção já é incremental. Nenhuma parcela isolada explica o resíduo;
não há UMA otimização provada. **NOT PROVEN → PARAR.**

---

## 1. Baseline

Código final pós-Iteration 33 (entry ON no FAR). Números primários:
`build/q-lod0-audit.csv` (audit, contadores on, hud 1, FAR 240/96/skip 1),
frames shipping-equivalentes das fases anteriores e calibração desta execução
(DDA 2,5488 ns/célula, skip 10,6933 ns/salto; `blocks[index]` 0,25,
resolve 3,61 ns). Sem dupla contagem: `cast_lod0 = ns_cast − ns_cast_lod1`,
`ns_shade` nunca somado (`cast+shade` excede o frame em todas as cenas).

## 2. Modelo teórico e o que ele omite

Modelo antigo (`células × DDA + saltos × skip`): sky 3,385 + 1,734 = 5,119 ms
contra cast 22,597 ms. O modelo contém só a aritmética do passo e do salto.
Omite: setup por raio, saída por raio, corpo além da aritmética, calls,
instrumentação — esta fase mediu cada um (ou limitou) abaixo.

## 3. Instrumentação: resíduo não é artefato (mas o "210 ns" é)

Mesmo fonte, com/sem `-DMINENANO_TESTING` (hud ON e entry ON ambos, 60
frames/cena): testing excede shipping em **+0,15…+1,23 ms (+0,9…+4,8 %)** —
sky +0,92, water +1,23, down +0,45. Pequeno ante 17,5 ms: metodologia validada.
Porém os relógios `PROF_*` (2× `QueryPerformanceCounter` por `cast()`, por
shade) e a contagem por iteração vivem **dentro** dos números de audit — logo
todo coeficiente derivado só de números audit carrega teste junto.

## 4. Microbench do corpo por estágios (mesmas iterações)

Réplica cumulativa do corpo, 2 M iterações, melhor de 5 (limites: sem spills
do original, sem calls, sem resolve — piso, não teto):

| estágio | ns/iteração | Δ |
|---------|------------:|--:|
| A DDA-only | 1,95 | — |
| B +index rebuild | 2,18 | +0,23 |
| C +block fetch | 2,28 | +0,10 |
| D +hit classify (previsível) | 2,31 | +0,02 |
| E +section tests (flag, banda, entrada, borda-Y) | 3,69 | **+1,39** |

Corpo replicável: **3,7 ns** (teste de seção é o maior Δ interno — e a decisão
por entrada funciona). Real audit ≈ 10 ns/célula: o resto é chunk/resolve
amortizado, spills, frontend, mispredicts e contagem de teste.

## 5. Microbench do setup por raio (mesmos 57.600 raios)

| estágio | ns/raio | Δ |
|---------|--------:|--:|
| A direção (adds afins) | 2,41 | (piso do harness) |
| B +floor×3+bounds | 1,29 | ~0 (ruído de layout) |
| C +`ddd`×3 (3 divs) | 4,50 | +3,2 (≈1 ns/div encadeada) |
| D +`tx`×3 (mults) | 4,63 | +0,2 |
| E +`ddd`×3 duplicado | 6,19 | +1,6 |
| F +resolve+índice+sx | 7,87 | +1,7 |
| G `cast()` real âncora | ~442 | (walk completo, cross-check) |

Setup total replicado: **~8 ns/raio (≈0,5 ms/frame)**. E−D subestima o
duplicado real: o compilador fez CSE das expressões idênticas no harness
(como fez no renderer — §6).

## 6. Assembly e divisões (o compilador já fez o trabalho)

`cast_impl` (x86-64, `-O2`, shipping): 1656 insns, 451 com memória (220 no
corpo 2009–2745), prólogo com 8 GPR + 8 XMM spillados, frame 760 B, 9 `callq`
(resolve×2, `tile_for_block`×6 cutout-only, handoff×1), **11 sites `divss`**.
Mapeados: 5 em caminho cutout raro (thin quads), 4 no salto de seção
(condicional, amortizado), **~2 no setup** — as 6 divisões-fonte do setup
(3 + 3 duplicadas) colapsaram por CSE, como no microbench. **Não existe
redundância de divisão para remover.** Direção por pixel já é incremental no
`draw` (1 add/eixo/px; `1/rx` é não-linear, não pré-computável por linha).
Resolve: hit de cache no chunk da câmera (comum), miss raro; 2º site só em
troca de chunk (necessário). Registrar spills/reloads existe (frame 760 B),
mas nenhum ponto isolado: é soma.

## 7. Por cena e a degenerescência do "210 ns/raio"

`cast_lod0` audit: ns/célula 17,0 (sky) vs 39,1 (far) com o mesmo passo de
2,5 ns — a assinatura de custo fixo por raio amortizado sobre 23,1 vs 4,3
células/raio. Mas `rays ≈ 57.600` constante ⇒ regressão
`−5,3 ms + 209,8 ns/raio + 9,98 ns/célula` tem intercepto negativo e erros
±3 ms: **210 ns não é medição, é artefato de colinearidade + relógios de
teste**. Cross-check limpo (CAST RAY 235 ns/raio) mistura walks de tamanhos
distintos e também não separa setup de saída. Correção registrada aqui para
que ninguém otimize um número fantasma.

## 8. Tabela obrigatória (melhor decomposição honesta)

| Componente | ns/iteração | ns/raio | ms/frame (sky) | % do cast |
|------------|------------:|--------:|:--------------:|----------:|
| passo DDA | 2,5 | — | 3,39 | 15 |
| índice+fetch+classify | ~0,4 | — | 0,5 | 2 |
| testes seção/entrada | ~1,0 | — | 1,3 | 6 |
| setup medido (§5) | — | ~8 | 0,5 | 2 |
| chunk/resolve amortizado | ~0,6 | — | 0,8 | 4 |
| saídas (stores/handoff/miss) | — | dezenas | 1–3 | ~10 |
| spills/frontend/mispredicts + handoff-setup (resíduo fino) | ~4–6 | — | ~8–12 | ~45 |
| instrumentação (só audit) | ~0,7 | ~30 (relógios) | ~0,9 | 4 |

"8 ns do DDA" nunca existiu: iteração ≈ 10 ns audit porque iteração ≠ passo,
e o resto difuso não tem um endereço único — por isso nenhum skip adicional
o removeu nas fases rejeitadas.

## 9. Regra de parada aplicada

Decomposição não isola UMA parcela dominante e acionável (maior item medido e
acionável: setup ~8 ns ≈ 0,5 ms; divs já CSEadas; direção já incremental;
resolve necessário; saídas pequenas e dispersas). Microbenchmark melhor ≠
frame melhor aqui. Sem implementação, sem BEFORE/AFTER (nada mudou; gates
vigentes — smoke, post-fog 12 cenas, cacheab/resumeab — seguem verdes por
construção). **NOT PROVEN → PARAR.** Segunda otimização: proibida e
desnecessária de propor.

## 10. Arquivos (só medida)

`tests/ship_frame_bench.c`, `tests/cast_body_audit.c`, `tests/ray_setup_audit.c`,
este relatório. Nenhum `src/`/`include/` tocado, nenhum flag, nenhum preset.

## 11. Próximo alvo recomendado (medição, não otimização)

Instrumentação fina por saída de raio (setup vs hit-stores vs handoff-setup
vs miss), separando o que hoje é um bloco — ou PMC de hardware (ciclos,
stalls de frontend, `divss` retiradas) para fechar os ~4–6 ns/célula
residuais. Só depois disso uma reescrita do hot loop teria alvo comprovado;
duas reescritas aritméticas já foram NOT ADOPTED por não se pagarem.

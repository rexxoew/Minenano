# Water transparency path — auditoria do custo restante e decisão: **NOT PROVEN / STOP** (2026-09-27)

Fase de auditoria, sem nova otimização e sem alterar water resume, post-fog
cap, frame-column cache, section-entry, section skip, fog, resolução, render
distance, worldgen ou DDA. O que muda nesta fase é só instrumentação de medida
(test-only, custo shipping zero): dois contadores de decomposição do re-cast +
colunas/prints de água no modo `waterab` do harness existente.

**Decisão: NOT PROVEN — parar.** A auditoria com o código final mostra que o
custo restante é traversal per-ray necessário (97,3 % dentro da coluna de
água, 2,6 % de busca do sólido atrás), sem duplicação restante (o resume já
removeu prefixo + setup), sem reutilização segura entre rays (31.785
conflitos mesma-entrada→backs-diferentes em censo frame-inteiro) e sem busca
atrás encurtável (0,84 células/pixel). Nenhuma das 7 direções candidatas tem
remoção de trabalho 0px comprovada. Nenhum pixel tocado, nenhum gate novo
necessário além dos já verdes.

---

## 1. Estado inicial

Shipping pós-Iteration 33 (FAR): LOD1 + post-fog cap + frame-column cache +
water resume + section skip + section-entry entry-vertical. Defaults e presets
intocados. `water_resume_enabled = 1`, preset FAR.

## 2. Caminho atual da água (10 pontos localizados)

| # | Item | Onde (`src/renderer/voxel_renderer.c`) |
|---|------|----------------------------------------|
| 1 | Hit de água | teste de solidez em `cast_impl`: `solid && pass_water && block_is_water(id)` → atravessável (~linha 2074) |
| 2 | `CastLanding` | struct do estado vivo (~1614); gravado só em hit de água (2196–2209): célula, tx/ty/tz, travelled, face, steps_used, index, coluna, `distant` |
| 3 | `cast_resume` | continua do landing (1979–…) ou do zero se `NULL` |
| 4 | Setup do 2º traversal | resume adota tudo (1927–1939): sem `floor`, sem divisões de `tx`, sem `world_resolve_column`; só `ddx/ddy/ddz` (3 divs) são refeitos no caminho compartilhado (1996–1998) |
| 5 | Traversal na água | mesmo `cast_impl` com `pass_water = 1` (água não-sólida; poços profundos mostram o fundo) |
| 6 | Saída da água | implícita: primeira célula não-água continua até o 1º sólido (sem teste dedicado) |
| 7 | Sólido atrás | mesmo teste de solidez + cutout/alpha do caminho normal (pass 1) |
| 8 | Shade do back | `shade_hit(back_id, face, dist, …)` (3417) ou céu se `!found` (3427) |
| 9 | Blend | `lerp_rgb(water, back, 96)` (3451); sem refração/reflexão, 1 re-cast/pixel, sem recursão |
| 10 | Lookups/cálculos duplicados | prefixo (339.452 células) e setup (floor+tx+resolve+38.132 lookups) — ambos removidos pelo resume; resta só o item 4 (3 divs) |

Fluxo: PRIMARY (origem câmera, `pass_water = 0`) → HIT ÁGUA → SHADE ÁGUA →
`cast_resume` (landing ou `NULL` se `distant`) → SHADE BACK (ou céu) → BLEND.

## 3. Baseline A/B refeita no código final (FASE2)

`waterab` interleaved A B A B …, 64 pares + 6 warm-up, cena `water`, FAR
240/96/skip 1, `hud 1`: A = água ON (shipping), B = passthrough do primário
(pergunta diferente — diagnóstico, não adoção).

| | A (ON) | B (passthrough) | Δ |
|---|---:|---:|---:|
| frame mediano | 48,687 ms | 41,733 ms | **+6,954 (+14,3 %)** |
| rays | 91.653 | 57.600 | +34.053 (= water px) |
| cells LOD0 | 1.483.214 | 1.448.488 | +34.726 |
| section skips L0 | 14.144 | 14.144 | 0 |
| `ns_cast` | 39,709 | 36,598 | −3,111 |
| px diff (64 pares) | — | — | 1.905.890 (≈ water px/par; esperado) |
| micro lookup/fetch | resolve 3,66 / get 4,12 / `blocks[i]` 0,25 ns | — | lookup não é gargalo |
| estágios | DDA 2,37 ns/cél, skip 10,73 ns/salto, shade 2,90, texel 2,89 | — | — |

Água custa ≈ +7 ms com contadores (inflado; o lean da quantificação deu o
número shipping-equivalente por cena).

## 4. Decomposição do custo (FASE3–5)

Contadores por braço A (médias/par):

| Contador | Valor | Leitura |
|---|---:|---|
| water px | 34.053 | denominador (rays 91.653 = 57.600 + 34.053) |
| re-cast cells | 1.086.909 | o "≈1,09 M" citado (era 1.100.465 pré-33; entry cobre parte) |
| prefixo (pré-superfície) | 886 | só fallback `distant` (0,08 %); resume removeu 99,9 % dos 339.452 |
| **dentro da água** | **1.057.578** | **97,3 % — travessia da coluna (novo)** |
| **atrás (gap + sólido)** | **28.445** | **2,6 % — 0,84 células/px (novo)** |
| prefixo+dentro+atrás | 1.086.909 | fecha exato com re-cast (contabilidade honesta) |
| back-sky / near / deep | 0 / 213 / 33.300 | 0 % céu; 0,6 % imediato; 97,8 % profundo |
| bloco água (relógio) | 20,765 ms | **inclusivo** (ver tabela abaixo) |

| Estágio | Tempo (A) | Natureza | Soma ao frame? |
|---------|----------:|----------|----------------|
| frame (verdade) | 48,687 | exclusivo | **sim (único)** |
| `ns_cast` | 39,709 | inclusivo (contém re-cast + handoff LOD1) | não (sobrepõe shade) |
| `ns_shade` | ≈23,1 | inclusivo/sobreposto (re-cast roda dentro dele) | não (`cast+shade` > frame: OVERLAP) |
| bloco água | 20,765 | inclusivo (contém traversal + back-`shade_hit`; dentro de cast e shade) | não |
| blend (1 lerp/px) | não instrumentado (≈0,1 ms por ordem de grandeza) | exclusivo trivial | irrelevante |
| setup 2º cast | 3 divs `ddd` + 0 loads (resume) | exclusivo residual | ≈0,1–0,3 ms (não medido isolado; não alegado) |

**18,669 ms nunca foi custo extra**: é relógio inclusivo dentro de cast e
shade. O custo real é frame +6,95 (audit) pelo par água ON/OFF.

**O que o 2º cast faz que o 1º já sabe (FASE4): nada reutilizável além do já
adotado.** Back (material/face/distância/AO/fog) é desconhecido atrás da
superfície; o blend exige o hit completo (textura por tile+UV, luz por face+AO
de 4 vizinhos, fog por distância). Prefixo, floor/divisões/resolve e 38.132
lookups já removidos pelo resume (prefixo 886 = só fallback distante).

## 5. Coerência espacial (FASE6, censo frame-inteiro, 57.600 raios × 2)

| Métrica | Valor |
|---|---|
| water px | 34.053 |
| entry-cells distintas | 557 (61,1 px/célula) |
| back-cells distintas | 1.730 (19,7 px/célula) |
| **conflitos (mesma entry → backs diferentes)** | **31.785 em 557 chaves** |
| vizinho direita mesmo back | 85,0 % (28.814/33.882) |
| vizinho baixo mesmo back | 67,9 % (22.958/33.812) |
| back-sky | 0 |

61 px dividem a célula de entrada mas divergem em diagonal dentro da coluna
(por isso 31.785 conflitos): entry **não determina** o back. Vizinhos concordam
muito, mas 15 %/32 % discordam exatamente nas bordas — qualquer chave mais
grossa que o raio exato muda pixels de borda. Reuso C/D exigiria verificação
por raio de custo ≥ walk. **Coerência existe, reutilização segura não.**

## 6. Casos de água (FASE7)

Rasa (≤2 atrás): 213 px; raso (3–15): 540 (histórico); profunda (≥16):
33.300; imediato vs distante cobertos; aberta-até-horizonte (back-sky): 0 px
no set (nenhuma cena dedicada — registrado, não assumido); costa/borda:
region 1.040 px near-only (prefixo 63.176 = re-cast a partir da origem, sem
resume — fallback preservado); sob-céu: 0; grandes superfícies: water 34.053;
pequenas: region 1.040; múltiplas camadas: `pass_water` atravessa todas
(comentário do código: sem recursão, 1 re-cast).

## 7. Direções julgadas (FASE8, uma a uma)

- A) dispensar re-cast: back-sky 0, 34.053 precisam do back; near-213 precisa
  de face/dist exatas. **Não.**
- B) limitar após a saída: 0,84 células/px — já mínimo. **Não.**
- C/D) reuso por entry/destino: 31.785 conflitos; 15 %/32 % de bordas
  discordantes. Qualquer cache violaria 0 px. **Não.**
- E) setup duplicado: só restam 3 divs `ddd` (≈0,1–0,3 ms, não isolado).
  Tocar o caminho compartilhado por décimos com risco de regressão em 57.600
  raios/frame é desproporcional. **Não.**
- F) shade/blend duplicado: shade da superfície e do back variam por raio
  (texel na borda já provou sensibilidade a 1 ulp na fase vertical); AO muda a
  cor em até 28 %; blend é 1 lerp (≈0,1 ms). Nada dispensável a 0 px. **Não.**
- G) coerência vertical/horizontal: refutada pelos conflitos (§5). **Não.**
- Hipótese futura (não desta fase, sem prova): metadado de laje d'água
  contígua por coluna para fast-forward внутри-slab — exigiria estrutura
  persistida + lifecycle de edits/streaming; desproporcional aqui.

**NOT PROVEN: nenhuma remoção 0px de trabalho com complexidade aceitável.**

## 8. Gates (FASE10–11)

Sem B, sem BEFORE/AFTER: nada mudou no renderer. Valem os gates vigentes,
reconfirmados pós-instrumentação: `sectionentryab` water 240/176 e region 240
(0 px, sintéticos 112/112), `cacheab`/`resumeab` 0 px na suíte, `test_renderer`
0 px. Hit equivalence: mesmo binário/caminho — nenhuma divergência possível;
o censo entry/back é consistente com resume (backs idênticos por construção
orçamento+tie-break, provado no relatório resume + `resumeab` verde).

## 9. Benchmark de adoção (FASE12)

Não aplicável (sem B). O benchmark válido da água continua o `waterab` do §3
(diagnóstico ON vs passthrough) mais o lean FAR da quantificação.

## 10. Sem água / resoluções (FASE13–14)

Instrumentação 100 % sob `MINENANO_TESTING` (contadores + bloco de
contagem + prints do harness): release compila com 0 warnings e nenhum branch
novo — custo shipping zero por construção. Suite verde (abaixo) cobre
flat/down/high/sky/border/far (0 regressão plausível: walk inalterado).
176/160: gates vigentes + spot checks water 176/region 240 0 px (§8);
comportamento idêntico por construção (mesmo caminho).

## 11. Regressão e ARM (FASE16/15)

- `tests/run.ps1`: **exit 0** (game/world/region/persistência 3 sessões,
  worldgen 54 seeds, LOD/invalidação/streaming-order 6×0 px, temporal 8/8,
  sky, calib, smoke 210.943 px 0, post-fog 12 cenas idênticas).
- `build.ps1` ARMv7: **exit 0**, 0 errors, 0 warnings.
- `ARM/DEVICE MEASUREMENT UNAVAILABLE`.

## 12. Tabela obrigatória (FASE17)

Sem B não há Antes/Depois de otimização; a linha honesta é a decomposição do
estado shipping (A = água ON FAR):

| Cena | Frame | Water Recast | Cells LOD0 | Recast split (prefixo/dentro/atrás) | Px |
|------|------:|-------------:|-----------:|------------------------------------:|---:|
| water (A) | 48,687 | 20,765 (inclusivo) | 1.483.214 (recast 1.086.909) | 886 / 1.057.578 / 28.445 | 34.053, diff N/A |

## 13. Decisão: **NOT PROVEN / STOP**

- Auditoria mostra o path a ≈2,6 % do mínimo por pixel atrás da água e 97,3 %
  do re-cast em travessia per-ray divergente sem atalho 0px.
- Reduzir cells sem reduzir frame não se aplica (nada proposto); mudar 1 px
  não ocorreu (nada mudado).
- Maior parte do custo (travessia da laje) é real e necessária por raio.

## 14. Arquivos (só medida)

- `src/renderer/voxel_renderer.{h,c}` — 2 contadores test-only +
  bloco de contagem test-only (shipping idêntico).
- `tests/lod0_audit.c` — colunas/prints de água no `waterab`.
- `tests/water_coherence.c` — censo entry/back (novo, medida).
- `docs/WATER_TRANSPARENCY_OPT_REPORT.md` — este relatório.
- Artefatos `build/`: `q-waterab-far.csv`, `lod0-water-ab-{a,b}-h1w0.ppm`.

## 15. Próximo gargalo

NEXT GARGALO = overhead não-atribuído do loop LOD0 por raio (+6…+25 ms/frame
no perfil pós-33: modelo passos+saltos explica só 1,5–5,1 ms do cast
9,6–28,7 ms; ex.: sky +17,48, region +17,13, low +14,84)

EVIDÊNCIA = 17,478 ms não-atribuídos na cena sky (cast LOD0 22,597 − modelo
5,119), padrão repetido em 11 de 12 cenas; water é o caso especial onde o
bloco atribuível (re-cast 1,09 M) é mensurável — e esta fase provou esse bloco
irredutível a 0 px com complexidade aceitável.

Recomendação: instrumentação mais fina do loop (setup/hit/AO/resolve por
raio) antes de qualquer reescrita do hot loop — duas reescritas aritméticas já
foram NOT ADOPTED por não se pagarem.

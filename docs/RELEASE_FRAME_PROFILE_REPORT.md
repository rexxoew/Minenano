# Release frame profile — blocos reais do frame pós-Iteration 33 (2026-09-27)

Fase de medição, sem otimização e sem alterar shipping: LOD1 post-fog cap,
frame-column cache, water resume, conditional section-entry, section skip,
fog, resolução, render distance e worldgen intocados. Mudanças desta fase:
só medida (`tests/feature_gross_ab.c` novo; `tests/render_preview.c`
`argv[18]` entry; colunas de água no `waterab` — tudo test-only).

**Resultado:** tabela de blocos por cena + contribuição de cada feature
adotada, tudo no mesmo código. O frame FAR é dominado por cast+shade
sobrepostos (≈85–100 % somados sem aditividade); por feature, section skip
responde por até +173 % sem ele (far), entry por −19 % (water), LOD1 por
−36 % de caminhada extra em troca do horizonte (far), água por −10 %
(passthrough, outra pergunta). Nenhum bloco novo dominante além dos já
conhecidos: **NOT PROVEN → STOP** (sem alvo de alto nível inédito).

---

## 1. Baseline

Builds desta execução (`zig cc -O2`, x86-64): testing (`-DMINENANO_TESTING`)
para switches/gates, shipping (sem a macro) para o frame verdade. Mesma seed
`0x51ed2701`, day 0,35, 12 cenas `preview_scenes`, caches recentrados,
`hud 0` nos A/B lean (auditoria usa `hud 1`, rotulado onde aparece).
Fumaça do renderer verde antes de medir (detail-band 210.943 px, 0).

## 2. Método

- Frame verdade: binário shipping, 60 frames/cena, mediana (sem contadores,
  sem relógios no hot loop).
- Deltas por feature: binário de teste, `stats OFF` (lean), A B A B …,
  64 pares + 6 warm-up (inflação residual de teste quantificada no §3).
- Atribuição por bloco: modo audit (`stats ON`) só para forma (cast/lod1/
  shade/lookups/water-split); números absolutos de audit são inflados e
  nunca decidem.
- Regra de soma: nenhum estágio inclusivo é somado (§4).

## 3. Overhead da instrumentação (A = shipping puro, B = teste stats OFF)

Mesma fonte, mesmos flags default, 60 frames/cena (hud ON ambos):

| cena | A shipping | B teste | Δ | % |
|------|----------:|--------:|--:|--:|
| down | 10,074 | 10,519 | +0,445 | +4,4 |
| sky | 22,069 | 22,988 | +0,919 | +4,2 |
| flat | 18,111 | 18,972 | +0,861 | +4,8 |
| low | 21,752 | 22,493 | +0,741 | +3,4 |
| far | 12,959 | 13,194 | +0,235 | +1,8 |
| high | 16,028 | 16,176 | +0,148 | +0,9 |
| water | 31,509 | 32,743 | +1,234 | +3,9 |
| seam | 19,980 | 20,757 | +0,777 | +3,9 |
| region | 23,440 | 23,912 | +0,472 | +2,0 |
| worldgen | 17,587 | 18,043 | +0,456 | +2,6 |
| border | 18,426 | 18,671 | +0,245 | +1,3 |
| descending | 15,896 | 16,309 | +0,413 | +2,6 |

Branches de teste nunca tomados + variáveis não dobradas: **+0,1…+1,2 ms
(+1…+5 %)**. Pequeno ante os blocos (§6–7); os deltas lean entre braços do
mesmo binário cancelam quase todo ele (ambos os braços pagam igual).

## 4. Frame total shipping — FAR 240² (referência desta fase)

Medianas shipping, 60 frames (hud ON):

down 10,074 · sky 22,069 · flat 18,111 · low 21,752 · far 12,959 ·
high 16,028 · water 31,509 · seam 19,980 · region 23,440 · worldgen 17,587 ·
border 18,426 · descending 15,896 ms.

## 5. Blocos: cast, shade, water, LOD1 (audit, forma — não soma)

FAR, hud 1 (inflado; forma válida, absolutos não decidem):

| cena | cast total | cast LOD0 | LOD1 parte | shade | lookups |
|------|----------:|----------:|----------:|------:|--------:|
| down | 10,231 | 10,231 | 0,000 | 4,148 | 244.478 |
| sky | 28,818 | 24,716 | 4,102 | 2,391 | 262.772 |
| flat | 21,947 | 17,266 | 4,681 | 3,791 | 265.584 |
| low | 28,012 | 20,627 | 7,385 | 3,533 | 302.685 |
| far | 16,913 | 10,332 | 6,580 | 2,785 | 288.477 |
| high | 20,160 | 12,890 | 7,270 | 2,959 | 336.342 |
| water | 39,418 | 31,272 | 8,146 | 25,170 | 365.609 |
| seam | 24,497 | 19,249 | 5,248 | 3,818 | 335.097 |
| region | 27,918 | 21,797 | 6,121 | 5,300 | 338.995 |
| worldgen | 21,532 | 16,192 | 5,340 | 3,803 | 287.687 |
| border | 22,637 | 17,606 | 5,032 | 3,276 | 339.537 |
| descending | 18,640 | 16,579 | 2,061 | 4,075 | 327.113 |

`cast+shade` excede o frame em todas (ex. water 64,6 > 50,0 audit):
OVERLAP — re-cast dentro da região de shade; `ns_cast` contém re-cast +
handoff. Mapa honesto:

| Estágio | Tempo | Natureza | Soma ao frame? |
|---------|------:|----------|----------------|
| frame | §4 | exclusivo | **sim (único)** |
| cast total | §5 | inclusivo (contém LOD1 + re-cast) | não |
| cast LOD0 | §5 − LOD1 | inclusivo (contém re-cast) | não |
| LOD1 parte | §5 | exclusivo dentro do cast | como fração do cast |
| shade | §5 | sobreposto ao re-cast | não |
| bloco água | 20,525 water (audit) | inclusivo (traversal + back-shade; dentro de cast e shade) | não |

## 6. Feature A/B grosso — FAR 240² lean (A = shipping, B = sem a feature)

| feature \ cena | down | sky | flat | low | far | high | water | seam | region | worldgen | border | desc |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| section skip (B−A) | −0,21 | **+18,16** | +1,36 | +4,13 | **+22,28** | **+25,92** | +0,75 | +7,04 | +1,74 | +1,79 | **+16,50** | +7,99 |
| entry (B−A)* | +0,60 | −4,18 | −1,59 | −2,25 | +0,44 | +0,24 | −8,68 | −0,67 | −4,90 | −0,44 | −2,98 | −0,18 |
| water→pass (B−A) | +0,04 | +0,12 | +0,08 | +0,17 | −0,01 | +0,00 | **−3,26** | +0,06 | −0,89 | +0,17 | +0,04 | +0,05 |
| LOD off (B−A) | +0,01 | −2,22 | −3,09 | −4,85 | −4,58 | −5,11 | −5,74 | −3,52 | −5,03 | −3,71 | −3,02 | −1,39 |

ms, medianas 64 pares. *entry: A = ON (shipping), B = OFF — sinal invertido
na tabela-fonte; aqui já expresso como B−A para comparar (negativo = a
feature economiza). Pixels: entry 0 em 36/36; skip 0 exceto descending 70
cumulativos (~1 px/par, rasante herdado e documentado); water e LOD diferem
por construção (outra pergunta/imagem).

Leitura por feature (fatia do frame shipping que cada mecanismo remove):

- **section skip: o maior bloco isolado** — sem ele, far +173 %, high +164 %,
  sky +79 %, border +90 %, descending +49 %, seam +35 %, low +19 %; water
  +2 %, down −2 % (custa onde não dispara, sabido).
- **entry: −19…−3 %** onde há banda vazia (water/sky/region/border/flat/low),
  ~0 em high/descending/seam/worldgen, +5 % down / +3 % far (sem
  oportunidade: teste puro).
- **LOD1: −8…−36 % de caminhada extra** (far −4,6, high −5,1, water −5,7 ms)
  em troca do horizonte (far 2.083.200 px diferentes/64 pares — esperado).
  Sky 0 px (só céu além da janela).
- **água: −10 % no water** (−3,26 lean; +6,95 audit-inflado), −3,8 % em
  region (1.040 px), ~0 e 0 px nas demais — custo isolado aos pixels de água.

## 7. Água (objetivo especial)

Custo real (lean): −3,26 ms sem ela no water; audit decompõe o ON em
1.086.909 células de re-cast = prefixo 886 + **dentro 1.057.578 (97,3 %)** +
atrás 28.445 (0,84/px), back-sky 0, bloco inclusivo 20,525. Shade 25,170
(contém os dois shades + blend). Nada somado como aditivo.

## 8. Cast como bloco (objetivo especial)

Sem decompor instrução (proibido e já demonstrado insustentável): o cast
LOD0 audit vai de 10,2 (down) a 31,3 ms (water); no shipping lean o par
entry OFF→ON mostra sua fração removível (§6). Micro-deltas de estágio
(calibração: DDA 2,38, skip 10,88 ns) servem só de forma.

## 9. Framebuffer/present e profiler externo

Present/OS.HUD: fora do renderer (`fbdev`), sem instrumentação disponível —
não medido, não alegado (hud ON em shipping e teste igualmente).
`perf`: inexistente (Windows); QEMU: ausente; toolchain = só zig.
`PMC/EXTERNAL PROFILER UNAVAILABLE`.

## 10. Resoluções

Entry 176²/160² lean (0 px, mesmos sinais do 240²): 176² water −18,5 %,
sky −13,2 %, region −14,9 %, border −12,1 %; down +5,4 %, far +3,1 %;
160² idem (−18,8…−12,4 %; down +5,4 %, far +3,2 %). Escala ≈ nº de raios,
como esperado de custo por voxel/raio (não provado linear — apenas
consistente).

## 11. Tabela principal (FAR 240², ms medianas lean)

| Cena | Frame (ship) | Cast | Shade | Water | LOD1 | FB/Present | Outros |
|------|------------:|-----:|------:|------:|-----:|-----------:|--------|
| down | 10,07 | ~10,2* | ~4,1* | 0 | 0 | n.m. | ~0 |
| sky | 22,07 | ~24,7* | ~2,4* | 0 | ~4,1* | n.m. | ~0 |
| flat | 18,11 | ~17,3* | ~3,8* | 0 | ~4,7* | n.m. | ~0 |
| low | 21,75 | ~20,6* | ~3,5* | 0 | ~7,4* | n.m. | ~0 |
| far | 12,96 | ~10,3* | ~2,8* | 0 | ~6,6* | n.m. | ~0 |
| high | 16,03 | ~12,9* | ~3,0* | 0 | ~7,3* | n.m. | ~0 |
| water | 31,51 | ~31,3* | ~25,2* | ~3,3 lean (−10 %)† | ~8,1* | n.m. | ~0 |
| seam | 19,98 | ~19,2* | ~3,8* | 0 | ~5,2* | n.m. | ~0 |
| region | 23,44 | ~21,8* | ~5,3* | ~0,9 lean† | ~6,1* | n.m. | ~0 |
| worldgen | 17,59 | ~16,2* | ~3,8* | 0 | ~5,3* | n.m. | ~0 |
| border | 18,43 | ~17,6* | ~3,3* | 0 | ~5,0* | n.m. | ~0 |
| descending | 15,90 | ~16,6* | ~4,1* | 0 | ~2,1* | n.m. | ~0 |

\*: forma audit (inflada, hud 1); †water/region por A/B lean (exclusivo
relativo). Cast/shade/LOD1/water sobrepõem-se — a tabela lê-se por coluna de
feature (§6), nunca somando a linha.

| Feature (FAR) | OFF | ON (ship) | Δ mediano típico |
|---------------|-----|-----------|------------------|
| section skip | +0,8…+25,9 ms sem ele | base | maior bloco isolado |
| section-entry | +0,2…+8,7 ms sem ele | base | −3…−19 % |
| water (só px água) | −3,3 ms sem ela (outra imagem) | base | −10 % no water |
| LOD1 (caminha+horizonte) | −1,4…−5,7 ms sem ele (sem horizonte) | base | custo do horizonte |

## 12. Conclusão e próximo gargalo

Nenhum bloco inédito e dominante: o frame é cast (≈60–85 % como envoltório
inclusivo) + shade sobreposto; por mecanismo, section skip > entry > água
(só-água) ≈ LOD1-horizonte, todos conhecidos e com gates. Custo “outros”
residual ≈ 0 em todas (frame ≈ cast inclusivo + HUD/hotbar fora do renderer).

**NOT PROVEN → STOP** (sem alvo de alto nível inédito para uma fase de
otimização).

## 13. Regressão

Suite e ARM desta fase serão executados no fechamento; até aqui: fumaça 0 px,
`sectionentryab` water/region/176 0 px pós-mudanças de harness, builds
`-Wall` limpas (testing e release). Nenhum `src/` tocado (só `tests/` + docs).

## 14. Arquivos e artefatos

- `tests/feature_gross_ab.c` (novo; A/B magro das 4 features).
- `tests/render_preview.c` (`argv[18]` entry — medida visual).
- `build/q-gross-{lod,skip,water}-240.csv`, `build/q2-far{240×3,176,160}-lean.csv`,
  `build/q-audit-far.csv`, `build/qprev-*-{off,on,diff}.{ppm,png}`,
  `build/q-{short,normal}-lean.csv`.

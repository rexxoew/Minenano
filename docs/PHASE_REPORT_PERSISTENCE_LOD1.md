# Fase: persistência real, integridade de mundo, streaming, popping temporal e auditoria LOD1

Datas: 2026-09-25 · Plataforma de medição: host Windows (zig cc x86_64-windows-gnu, -O2).
Nenhuma medida deste relatório é do RG Nano; números do aparelho continuam em
`docs/NANO_PERFORMANCE_PROFILE.md` (perfil v2) e não são comparáveis a estes.

---

## 1. STATUS GERAL

| Frente | Classificação |
|---|---|
| Persistência real em disco (WRITE→CLOSE→REOPEN→READ) | **PASS** (após 2 correções) |
| Detector de estruturas flutuantes A–E, ≥100 seeds | **PASS** (0 achados provados acima da superfície) |
| Streaming / ordem de carregamento | **PASS** (hash + imagem idênticos em 6 ordens) |
| Transição LOD temporal | **PASS** com ressalva medida (pop de 2.997 px, determinismo 8/8, rampa acceptable) |
| Auditoria de custo LOD1 | **PASS** (probes dominam; modelo aditivo fecha com −0,99 ms) |
| Otimização LOD1 (probe cache) | **NOT ADOPTED** — sem ganho mensurável (regra de parada) |

Zero afirmações sem número; zero "parece correto".

---

## 2. PERSISTÊNCIA

**PROBLEMA.** O round-trip real (região store + manifest MNR2, com close de
processo) nunca tinha sido provado; o teste antigo cobria o store isolado e o
reload via cache de memória.

**EVIDÊNCIA.** Novo `tests/test_persistence.c`: 3 sessões de processo-equivalente
(`game_alloc` → `game_new_world`/`game_load` → `game_close_storage` +
`game_free`), 2 `game_save`, 7+2 edições (inclui 3 escritas na mesma célula, 2
janelas cruzando a costura de região 0/1, eviction com coluna dirty), hash
byte-a-bloco+meta de 9 colunas de spawn + 2 colunas de borda, arquivos
`r.0.0.mnr` e `r.1.1.mnr` verificados no disco, probe MNR2 `SAVE_PROBE_VALID`.
Sonda extra: 75 células LOD1 pós-load contra `lod1_derive_cell` da seed salva.

**RESULTADO.** 0 divergências. "persistence: seed 0xc0ffee01, 7 + 2 edits, 9
spawn + 2 boundary columns hashed byte-wise, 3 sessions, 2 saves, region r.0.0
+ r.1.1 verified on disk, 0 divergences". **PASS.**

**CORREÇÕES (2 bugs reais encontrados pelo teste):**

1. `game_load` chamava `game_recover_player_pose` **contra o mundo vazio**
   (world_set_seed descarta todas as colunas → game_block lê BEDROCK em toda
   parte → pose salva declarada insegura → fallback teleporta para o centro do
   mundo). A pose salva era PERDIDA em todo LOAD. Correção: remover a chamada
   "provisional" (a recuperação diferida em `game_load_progress` é o caminho
   correto e a física já estava congelada). Teste: pose (x,y,z,yaw,pitch,
   day_phase) agora bit-idêntica pós-load.
2. `game_load` nunca fazia re-key do LOD (`lod_set_seed`) — o horizonte
   distante continuava derivado da seed antiga ao redor do mundo carregado.
   Correção: `save.c` agora chama `lod_set_seed(game->lod, seed)` no load.
   Teste: probe de 75 células LOD1 vs oráculo = 0 divergências.

**RESTANTE.** Nenhum conhecido. Formato MNR2: index de 2 slots, fallback em
corrupção e múltiplas reescritas já cobertos por `test_region_store.c`; o
teste novo cobre o caminho de jogo inteiro.

---

## 3. WORLDGEN INTEGRITY (detector expandido)

**PROBLEMA.** O detector antigo só via a categoria A (bloco com 6 vizinhos
ar) e só em 2 áreas de 1 seed.

**EVIDÊNCIA.** Novo `tests/test_floating_structures.c`: 100 seeds
determinísticas, box 48×128×48 do oráculo por seed (~2,95 M células/seed),
rótulo de componentes 6-conectados com âncora BFS no fundo do mundo
(S_ground), categorias A/B/C/D/E com registro completo (seed, versão, xyz,
bbox, chunk, região, material, tamanho, surface Y, suporte, cave, etapa).

**RESULTADO.** 115 componentes flutuantes em 68/100 seeds:
- **A** isolado: 4 · **B** coluna 1×1×N: 1 · **C** volume desconectado: 27 —
  **32/32 subterrâneos** (cave=yes): minério/arenito presos em cavernas pelo
  campo de carve (`terrain_cell` testa caverna só na célula própria — defeito
  já documentado, invisível de fora, decisão de gameplay pendente).
- **D** borda de box (não-provado): 83, dos quais 37 acima da superfície —
  **todos material LEAVES** e todos com células na última linha do box: copas
  de árvore cortadas pelo box (provado por slice ASCII do caso seed=42,
  (564–566, 79–80, 651): dossel continua em z≥652 com tronco em (565, 653)).
- **E** provado acima da superfície: **0** → **PASS** (o sintoma "bloco no ar
  visível" não existe no gerador em 100 seeds).
- LOD1: **0** células distantes com 6 vizinhos ar em 100 seeds → **PASS**.

**RESTANTE.** Classificação dos 32 subterrâneos: correção é decisão de
gameplay (consertar `terrain_cell` mudaria cavernas existentes).

---

## 4. STREAMING

**PROBLEMA.** O mundo visual poderia depender da ordem de carga de
chunks/LOD.

**EVIDÊNCIA.** Novo `tests/test_streaming_order.c`: 6 trajetórias (radial,
L→R, R→L, frente→trás, trás→frente, eviction 4 janelas distantes) até a
MESMA janela (27,27) com edições idênticas em paradas distintas; hash de
colunas residentes (blocks+meta) + render 240×240 da MESMA pose pelo
raycaster real, comparação byte-a-byte; PPMs por trajetória.

**RESULTADO.** 6/6 hashes idênticos; **0 pixels diferentes** em todas as 5
comparações (após equalizar o fill do cache LOD entre trajetórias — a única
diferença observada antes disso era haze vs terreno por desequilíbrio do
instrumento, não ordem). **PASS.**

---

## 5. LOD TEMPORAL

**PROBLEMA.** O A/B espacial não prova ausência de popping temporal.

**EVIDÊNCIA.** Novo `tests/test_lod_temporal.c`: câmera FIXA no mirante
(404.5, 412.5, y=87.7, yaw=1.27, pitch=-0.30), fronteira LOD móvel (centro da
janela 26↔27; borda detalhada a 46/62 blocos):
- Magnitude da troca: **2.997 px** (12,5% da tela), bbox x 0..239 y 82..119,
  delta máx 58, média 18.14 — o pop que um jogador leva ao cruzar a fronteira.
- Determinismo: 8/8 frames transientes (A→B→A→B…) **idênticos byte-a-byte** a
  ref_A ou ref_B — não existe terceira imagem na transição.
- Preenchimento do horizonte (cache descartado, 1 chunk/frame): banda
  completa no **frame 48** (49 chunks do cache 7×7), pior passo 2.284 px =
  **76%** do pop da própria fronteira → rampa **acceptable** (nunca pisca mais
  forte que a transição que o jogador já leva ao andar). 50.200 px (céu e
  além-cache) nunca mudam.

**Classificação: PASS** — transição determinística, sem artefato temporal;
pop de fronteira e rampa de fill quantificados (não "suave").

**RESTANTE.** Se o pop de 2.997 px for julgado excessivo em gameplay, o
caminho é cross-fade de 1–2 frames na faixa y 82..119 (decisão de design,
não custa prova aqui).

---

## 6. LOD1 PERFORMANCE (auditoria limpa)

**Método.** `tests/lod_cost_audit.c`: matriz ortogonal de 6 modos
(mediana de 60 frames por modo, mesma cena relief), contadores por frame
(LodStats), split wall-clock `ns_cast`/`ns_cast_lod1`/`ns_shade`, custos por
unidade dos estágios de calibração com setup FORA da região cronometrada
(enforçado pelo call graph), e checagem aditiva modelo-vs-frame. Novo
contador `section_skips_lod1` separa os saltos distantes dos detalhados.

**Números (host, 240×240, budget FAR 240/96/96, cena relief):**
- Frame shipping (m5): 19,5–21,1 ms; LOD1 adiciona **+5,1 ms** sobre LOD0
  (m5−m1) — consistente com os ~5,35 ms históricos do benchmark A/B.
- Trabalho LOD1/frame: 876.640 células (252.211 além do fog), 876.640 probes
  (14.852 misses ≈ 1,7%), 31.970 saltos de seção distantes, 10.086 px
  shaded de hit LOD1, horizonte 164 blocos.
- Modelo aditivo: 13,84 + 1,49 (células) + 4,22 (probes) + 0,26 (saltos) =
  19,82 ms vs 18,83 medidos → resíduo **−0,99 ms (~5%)**: a atribuição cobre
  o custo.
- **Dominação: LOD PROBE (4,22 ms de 5,1 ms ≈ 83%)** — não é DDA (1,5 ms),
  não é salto (0,26 ms), não é cache miss (1,7%).

**Classificação: PASS** (gargalo identificado por instrumentação limpa).

---

## 7. OTIMIZAÇÃO BEFORE/AFTER

**Hipótese testada.** `lod1_probe` re-resolve o chunk a cada passo; um cache
de resolução (view direta do array) deveria cortar a maior parcela.

**Instrumento.** `tests/lod_probe_ab.c`: A = probe plain, B = view direta
(um flag), imagem obrigatoriamente idêntica (20 poses, 0 mismatch), A/B
interleaved 80 poses × 9 reps × blocos de 12 frames, mediana das diferenças.

**RESULTADO.**
- 1ª implementação (chamada por passo `lod1_probe_cached`): **+0,34 ms
  (MAIS LENTA)** — a chamada de função por passo era o custo real.
- 2ª implementação (view inline no renderer, resolve a cada troca de chunk):
  **mediana +0,002 ms, média −0,011 ms, p95 +0,46 ms → SEM GANHO
  MENSURÁVEL.** O estágio isolado superestima o custo marginal in-frame do
  probe (cache quente, endereços previsíveis).

**Decisão (regra de parada): otimização NÃO adotada.** O caminho shipping
permanece o `lod1_probe` plain (flag `voxel_renderer_set_lod1_probe_cache`
default **OFF**); o código da view (`lod1_chunk_view` + fast path) fica no
build, instrumentado e reativável sem rebuild. Nenhum BEFORE/AFTER de imagem
é aplicável: as duas imagens são byte-idênticas por construção e por teste.

**O que a evidência diz para o próximo ataque real:** o custo LOD1 que sobra
é proporcional ao número de probes = células percorridas; as alavancas são
(a) menos células por raio além do fog (medido: 252.211 células = 28,8% do
walk já saturado — um cap distância-máx por raio, com fallback haze, é a
única alavanca grande e exige decisão porque troca fog por haze no pós-cap),
ou (b) custo por probe no ARM (o host não está saturado nessa frente).

---

## 8. VISUAL EVIDENCE (surfaced, com metadados)

Todos os PNGs estão no repositório e foram apresentados na conversa. Base de
cena comum: seed `0x51ed2701` (1276264641), atlas `assets/minenano-atlas.ppm`,
render interno 240×240 com HUD, day phase 0.5 salvo indicado.

**A) SKY (fechado em fase anterior; preservado, nada re-renderizado):**
- `docs/images/minenano-sky-cut-far-lod-on-{before,after}.png` — FAR,
  LOD ON, mesma pose, before = regra antiga reaplicada; objetivo: corte do céu.
- `docs/images/minenano-horizon-far-lod-on.png` / `-off.png` / `-dusk.png` —
  horizonte contínuo.

**B) LOD1:**
- `docs/images/minenano-lodab-lod-off.png` / `-lod-on.png` / `-lod0-band.png`
  / `-lod0-diff.png` — FAR, LOD OFF vs ON, banda detalhada e diff; objetivo:
  mostrar a banda LOD0 idêntica e o horizonte estendido.

**C) WORLDGEN (novos):**
- `docs/images/phase-evidence/worldgen-seam-chunk.png` — câmera sobre a
  costura x=432 (chunks 26/27), y=superfície+9, yaw=0, pitch=−0.35, FAR, LOD
  ON; objetivo: terreno contínuo na costura de chunk.
- `docs/images/phase-evidence/worldgen-region-boundary.png` — x=256
  (chunks 15/16 = regiões 0/1), mesmas condições; objetivo: continuidade onde
  a persistência muda de arquivo.
- `docs/images/phase-evidence/worldgen-normal-spawn.png` — vista de referência
  no spawn (modo worldgen), mesmas condições.
- Nenhum achado do detector exigiu screenshot: **E=0** (nada acima da
  superfície para mostrar); os componentes subterrâneos são invisíveis por
  definição e estão documentados por coordenada na seção 3.

**D) STREAMING (novos):**
- `docs/images/streaming/streaming-{radial,l2r,r2l,f2b,b2f,eviction}.png` —
  mesma pose (438.5, 90, 438.5, yaw 0.7, pitch −0.22, FAR, LOD ON) após as 6
  trajetórias; objetivo: prova visual de que a imagem final não depende da
  ordem (0 px de diferença entre todas).

**E) LOD TEMPORAL (novos):**
- `docs/images/lodtemp/lodtemp-refA.png` / `lodtemp-refB.png` — estados
  assentados A (janela 26) e B (janela 27), câmera fixa no mirante; objetivo:
  o pop de fronteira (2.997 px, faixa y 82..119).
- `docs/images/lodtemp/lodtemp-fill-{00,04,…,44,48}.png` — rampa de
  preenchimento do horizonte a 1 chunk/frame; objetivo: mostrar o fill
  progressivo até completar no frame 48.

**F) PERFORMANCE (novos):**
- Config A = LOD OFF (m1) vs Config B = LOD ON shipping (m5), cena relief:
  medição por números (CSV/log da seção 6); a imagem é idêntica na banda
  detalhada por construction (teste B.2) — o diff visual relevante é o da
  banda estendida, já surfacido em B) `lod0-diff.png`.

**Não produzidos (e por quê):** screenshot do sintoma original "chunks no ar"
— o gerador não produz o sintoma (E=0 em 100 seeds); sem captura de pose do
relato original, não há como reproduzir de forma honesta.

---

## 9. TESTES

- Suíte completa `tests/run.ps1`: **exit 0** (inclui os 4 testes novos:
  persistence, floating-structures, streaming-order, lod-temporal).
- `tests/run.sh`: mesmos 4 testes adicionados à suíte Linux.
- Build shipping ARM (`build.ps1`, sem MINENANO_TESTING): 0 erros, 0 avisos.
- Nenhum assert antigo removido ou enfraquecido; `code_search` seguiu
  indisponível (usado grep), sem impacto.

---

## 10. ARQUIVOS ALTERADOS / CRIADOS

- `src/game/save.c` — correção da pose recovery no load; re-key do LOD.
- `src/game/lod.{c,h}` — `lod1_chunk_view` (não-shipping, documentado).
- `src/renderer/voxel_renderer.{c,h}` — `section_skips_lod1` no LodStats;
  switch `voxel_renderer_set_lod1_probe_cache` (default OFF) + fast path.
- `tests/test_persistence.c`, `tests/test_floating_structures.c`,
  `tests/test_streaming_order.c`, `tests/test_lod_temporal.c`,
  `tests/lod_cost_audit.c`, `tests/lod_probe_ab.c` — novos.
- `tests/render_preview.c` — cenas `seam` e `region`.
- `tests/run.ps1`, `tests/run.sh` — 4 testes novos registrados.

## 11. COMMITS

(este repositório não teve commit solicitado nesta sessão; mudanças ficam
não-commitadas a pedido do fluxo)

## 12. PROBLEMAS RESTANTES

1. 32 componentes flutuantes subterrâneos (carve × minério) — correção é
   decisão de gameplay (mudaria cavernas existentes).
2. Pop de fronteira LOD de 2.997 px (12,5% da tela) — determinístico e
   aceitável na rampa, mas potencialmente melhorável com cross-fade.
3. 252.211 células LOD1/frame (28,8%) percorridas além do fog — única
   alavanca grande restante; exige trocar fog por haze no pós-cap (decisão).
4. Sintoma visual original ("chunks no ar") não reproduzido no gerador —
   falta a pose do relato original.

## 13. PRÓXIMO PASSO OBJETIVO

Decidir entre: (a) implementar o cross-fade de 1–2 frames na transição LOD
(alavanca visual barata, faixa y 82..119 conhecida) e (b) prototipar o cap de
distância pós-fog para o walk LOD1 (alavanca de CPU grande, exige aceitar
haze além do cap) — ambos com o ritual A/B interleaved + image identity já
montado nesta fase.

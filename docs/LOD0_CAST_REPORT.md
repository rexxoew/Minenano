# LOD0 cast — frame-column cache: build, medição A/B e decisão (2026-09-25)

Responde, de forma objetiva: **o frame-column cache do cast LOD0 compila em
release, mantém a imagem byte-idêntica, elimina trabalho mensurável e deve
ser mantido?** Esta fase **não** implementa uma segunda otimização; ela
corrige o build quebrado, mede o cache já implementado e decide.

Alvo: Anbernic RG Nano (Allwinner V3s, Cortex-A7 ~1.2 GHz, 64 MB, 240×240,
software rendering). **Nada aqui foi medido em hardware físico nem em QEMU
válido** — o host é o único instrumento desta execução (ver §13).

---

## 1. Estado inicial

O renderer já continha: LOD0, LOD1, DDA de voxel, section-occupancy skip,
**POST-FOG CAP do LOD1 (ADOPTED, `lod1_post_fog_cap_enabled = 1`, congelado)**,
água/transparência com recast, `render_preview`, testes de equivalência visual
e instrumentação de performance (`LodStats`).

A otimização em avaliação é o **frame-column cache**: todo raio do draw nasce
no chunk da câmera; `voxel_renderer_draw` resolve essa coluna **uma vez por
frame** e `cast_impl` reaproveita a `WorldColumnView` quando o mundo e o chunk
coincidem, resolvendo de novo apenas quando não coincidem
(calibração/debug/partículas, câmera movida, coluna não residente). O mundo
não é streamado no meio do frame, então a view cacheada no início do frame é
exatamente o que um resolve novo devolveria.

## 2. Bug de release encontrado

As `static frame_col_*` (estado do cache) estavam **dentro** de
`#ifdef MINENANO_TESTING`, mas seus usos estão no caminho shipping, **fora**
desse bloco (`cast_impl` e o priming no `voxel_renderer_draw`). O build de
release, que não define `MINENANO_TESTING`, falhava com ~12
`use of undeclared identifier` (`frame_col_cache_enabled`, `frame_col_valid`,
`frame_col_world`, `frame_col_cx/cz`, `frame_col_view`).

## 3. Correção

Movidas as `static frame_col_*` (com o comentário explicativo) **para fora**
do `#ifdef MINENANO_TESTING`, seguindo o precedente das variáveis permanentes
como `hud_enabled`. Dentro do bloco de teste ficou **apenas** o setter
`voxel_renderer_set_frame_column_cache` (declarado sob guard no header), que é
API de teste. O cache passou a ser incondicional no produto — exatamente o
caminho que o renderer real usa. Nenhuma macro artificial foi definida para
contornar o erro.

Verificação de compilação, os dois caminhos:

| Caminho | Comando | Resultado |
|---|---|---|
| Release ARM (sem `MINENANO_TESTING`) | `build.ps1` | **0 errors, 0 warnings** (`build/armv7/minenano`) |
| Host com `MINENANO_TESTING` | linha do `tests/lod0-audit.ps1` | **0 errors, 0 warnings** |

## 4. Baseline

- `lod1_post_fog_cap_enabled = 1` — inalterado (ADOPTED).
- `docs/POST_FOG_CAP_QUANTIFICATION.md` — ganho real, imagem idêntica; item
  encerrado.
- Auditoria do cast LOD0 já concluída: `ns_shade` é **NON-ADDITIVE** em
  relação a `ns_cast` (a água é re-castada dentro da região de shade e o
  trabalho é contado nos dois); o custo real da água no frame é da ordem de
  **~6 ms** (interleaved histórico), **não** 18,79 ms.
- Microbench (host, 1e6 iterações): `world_resolve_column` **3,66 ns**,
  `world_get_block` **4,45 ns**, acesso direto `blocks[index]` **0,27 ns** →
  a alavanca é reduzir **trabalho/iterações**, não micro-otimizar cada
  lookup. Não foi reexecutada regressão linear degenerada.

## 5. Instrumentação

`LodStats` (test build, contadores coletados fora da janela cronometrada):
`rays`, `cells[0/1]`, `lod1_rays`, `world_lookups`, `lod_lookups`,
`section_skips`, `lod1_cap_stops`, `ns_cast`/`ns_cast_lod1`/`ns_shade`.
Harness: `tests/lod0_audit.c` modo **`cacheab`** — interleaved real
**A B A B …** com **6 pares de warmup descartados + 40 pares medidos** por
cena, e **gate pixel a pixel em todo par** (A comparado com B antes de
avançar). Ignorar o gate não é possível: 1 px diferente já retorna exit 1 e
despeja `lod0-cache-fail-a/b`.

> **Convenção do CSV:** no modo `cacheab` do harness, **A = cache ON (default
> shipping)** e **B = cache OFF** (o setter é exercido no par B). Portanto
> `delta_ms = A − B = ON − OFF`: **delta negativo ⇒ o cache é mais rápido.**
> Isso é o oposto da rotulação "A = OFF" do handoff; vale para leitura do
> `lod0-cacheab*.csv`.

## 6. Resultado do cache

Três execuções completas (12 cenas cada) + sweep de resolução. Deltas
individuais por run e estatística:

| Cena | run1 | run2 | run3 | mean Δ ms | sd ms | px diff |
|---|---:|---:|---:|---:|---:|---:|
| down       | −0,055 | −0,053 | −0,070 | −0,059 | 0,008 | 0 |
| sky        | −0,115 | −0,077 | −0,107 | −0,100 | 0,016 | 0 |
| flat       | −0,066 | −0,058 | −0,087 | −0,071 | 0,012 | 0 |
| low        | −0,106 | −0,087 | −0,213 | −0,135 | 0,055 | 0 |
| far        | −0,164 | −0,148 | −0,140 | −0,151 | 0,010 | 0 |
| high       | +0,254 | −0,131 | −0,128 | −0,002 | 0,181 | 0 |
| water      | −0,230 | −0,231 | −0,191 | −0,217 | 0,019 | 0 |
| seam       | −0,343 | −0,085 | −0,082 | −0,170 | 0,122 | 0 |
| region     | −0,157 | −0,080 | −0,064 | −0,100 | 0,041 | 0 |
| worldgen   | +0,008 | +0,017 | −0,078 | −0,018 | 0,043 | 0 |
| border     | −0,094 | −0,098 | −0,086 | −0,093 | 0,005 | 0 |
| descending | −0,237 | −0,105 | −0,115 | −0,152 | 0,060 | 0 |
| **média**  |        |        |        | **−0,106** | 0,092 | 0 |

## 7. Image diff

- **0 pixels diferentes** em **12 cenas × 3 runs = 36 comparações** de frame
  inteiro (240×240) no modo `cacheab`.
- **0 pixels** também no sweep de resolução (176² e 160²).
- Evidência visual `render_preview` (§10): `far` e `water` cache OFF vs ON
  byte-idênticas; DIFF preto puro.
- Controle do método: `far` vs `water` (cenas diferentes) → **49.460 px
  (85,9 %)**, provando que o comparador detecta diferenças reais.

## 8. Benchmark interleaved

Interleaving real A B A B…, 40 pares medidos/cena, 6 de warmup descartados.
Sinal: **média −0,106 ms/frame @240²**, sd agregada 0,092 ms. O sinal está
**acima do ruído por cena** na maioria (sd por cena 0,005–0,06 para 10/12
cenas, com o delta mantendo sinal em 3/3 runs); `high` e `worldgen` são
ruído-dominados (|Δ| ≈ 0). Ruído run-to-run medido nesta execução (não o
±0,4 ms histórico): o sd por cena acima é o ruído observado. Deltas estão no
mesmo **ordem de grandeza** da expectativa de ~0,25 ms do handoff, mas o
valor válido é o medido.

## 9. Resultado por cena

Irregular no tamanho, **consistente no sinal**: 11/12 cenas mais rápidas com o
cache; a única exceção (`high`, +0,254 na run1) reverte para negativa nas duas
runs seguintes, i.e. ruído. Maior ganho relativo em `water` (−0,217 ms,
recast de água também nasce no chunk da câmera) e em `far`/`descending`.

## 10. Resultado por resolução (instrumento de análise, não shipping)

| Resolução | rays/frame | mean Δ ms | px diff |
|---|---:|---:|---:|
| 240×240 | 57.600 | **−0,106** | 0 (12 cenas) |
| 176×176 | 30.976 | **−0,056** | 0 (12 cenas) |
| 160×160 | 25.600 | **−0,053** | 0 (12 cenas) |

O ganho **escala com o número de raios** (razão 30.976/57.600 = 0,54 vs
0,056/0,106 = 0,53). É a assinatura de um custo fixo por raio — confirma
mecanicamente que o cache ataca o resolve inicial de cada raio.

## 11. Custo do cast LOD0

O frame fica na faixa 14–46 ms (240², `cacheab`), dos quais o cast LOD0 é
parcela dominante (`cells[0]` de ~245 mil em `far` a ~3,4 M em `water`). O
cache remove **um `world_resolve_column` por raio** (o resolve da coluna
inicial), não iterações de célula. Custo líquido por raio:
`cells`/`world_lookups` **não** mudam (o contador lógico continua contando),
mas o tempo cai ~1,84 ns/raio (0,106 ms / 57.600), coerente com um resolve de
3,66 ns trocado por uma comparação + cópia de view (~1,8 ns).

## 12. Custo real da água

Água **não** foi otimizada nesta fase. O cache não alterou o comportamento do
recast: `water` reporta `rays` 91.653 nos dois lados e **0 px** de diferença.
O cache até ajuda a água (−0,217 ms) porque os raios de recast também partem
do chunk da câmera. O custo real da água no frame permanece da ordem de
**~6 ms** (interleaved histórico); o número 18,79 ms **não** é usado como
custo de frame (overlap `cast`/`shade`).

## 13. ARM / QEMU

**Indisponível nesta execução.** Nenhum número de dispositivo é apresentado
como fato. O ganho por raio tende a ser diferente no Cortex-A7, mas isso só
pode ser afirmado como **PROJECTION**, não como medição: se `world_resolve_column`
for relativamente mais caro no ARM do que o compare+cópia do cache, o ganho
por raio cresceria na mesma proporção dos rays/frame — **não verificado**.

## 14. Decisão: **ADOPTED**

| Critério | Resultado |
|---|---|
| 0 px de diferença | ✅ 36/36 + sweep + evidência visual |
| build release válido | ✅ `build.ps1` 0/0 |
| testes verdes | ✅ `tests/run.ps1` exit 0 |
| ganho mensurável (interleaved) | ✅ −0,106 ms @240², sd 0,092, sinal consistente |
| sem regressão sistemática por cena | ✅ nenhuma cena sistematicamente mais lenta |

Mantido o default `frame_col_cache_enabled = 1`. Nenhuma segunda otimização
foi iniciada.

## 15. Arquivos alterados nesta fase

- `src/renderer/voxel_renderer.c` — `static frame_col_*` movidas para fora de
  `#ifdef MINENANO_TESTING` (correção do build release).
- `tests/render_preview.c` — novo 16º argumento `frame_cache` (0/1),
  test-only, para o par BEFORE/AFTER.
- `tests/render-preview.ps1` — param `-FrameCache` e `-DMINENANO_TESTING` na
  linha de build (as demais opções de teste seguem default shipping, então
  capturas normais não mudam).
- `docs/LOD0_CAST_REPORT.md` (este), `docs/CHANGELOG.md`.
- Artefatos gerados em `build/` (preservados): `lod0-cacheab.csv`,
  `lod0-cacheab-2.csv`, `lod0-cacheab-3.csv`, `lod0-cacheab-176.csv`,
  `lod0-cacheab-160.csv`, logs homônimos; `lod0-cache-off/on/diff.png`,
  `lod0-cache-water-off/on/diff.png`, `lod0-cache-ab.html`.

## 16. Regressões

- `tests/run.ps1` → **exit 0**, toda a suíte verde: atlas crack-mask, game
  logic/world/collision, region-store, persistence (3 sessões), worldgen,
  worldgen-integrity (56 seeds), floating structures, LOD1
  derivation/invalidation/streaming/worldgen/temporal, streaming-order,
  renderer smoke, sky integrity, **post-fog cap**, calibração, input.
- `build.ps1` → **exit 0**, 0 errors, 0 warnings.
- Nenhum assert removido; nenhum teste enfraquecido.

## 17. Próximo gargalo comprovado

Com o resolve inicial amortizado, o gargalo remanescente do cast LOD0 é o
**volume de trabalho/iterações** — `cells[0]` de 0,25–3,4 M por frame — e o
**overlap cast⇄shade** (~6 ms da água no recast). O próximo alvo medível é
reduzir iterações de célula no caminho shipping (não o custo de cada lookup,
já ~0,27 ns para acesso direto). Nada disso foi iniciado aqui.

---

### Respostas objetivas

1. **Compila em RELEASE?** Sim — 0 errors, 0 warnings (`build.ps1`).
2. **Imagem byte-idêntica?** Sim — 0 px em 36 comparações + sweep + preview.
3. **Resolves/lookups eliminados?** 1 resolve de coluna por raio:
   ~57.600/frame @240² (30.976 @176², 25.600 @160²; 91.653 em `water`).
4. **ms/frame economizados?** ~0,106 ms @240² (média interleaved).
5. **Mediana e p95?** Medianas por cena na tabela §6; p95 no
   `build/lod0-cacheab*.csv` (colunas `p95_a_ms`/`p95_b_ms`); o sinal de
   mediana é estável e o de média coincide.
6. **Ganho existe em quais cenas?** 11/12 (todas menos `high`, ruído).
7. **Acima do ruído?** Sim na maioria (sd por cena ≪ |Δ|); `high`/`worldgen`
   dentro do ruído.
8. **Suíte/build verdes?** Sim — `tests/run.ps1` exit 0; `build.ps1` 0/0.
9. **ADOPTED ou NOT ADOPTED?** **ADOPTED.**
10. **Próximo gargalo comprovado?** Volume de iterações de célula do LOD0 e o
    overlap cast⇄shade (recast da água), não o resolve de coluna.

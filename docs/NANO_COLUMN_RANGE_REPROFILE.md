# COLUMN RANGE SKIP — reprofile físico no RG Nano

> **NOTA 2026-09-29.** O skip passou a ser **preset-gated** (só FAR, via
> `section_skip`). Este protocolo já fixa FAR ("240 steps / fog 96"), então
> continua válido como está — mas o A/B **só faz sentido em FAR**. Em SHORT e
> NORMAL as duas builds agora executam o mesmo caminho (o ramo está desligado
> nos dois lados) e o resultado seria delta zero por construção. O motivo está
> medido em `docs/COLUMN_RANGE_SKIP_REPORT.md`: o skip é +58% a +125% mais
> lento em SHORT e +16% a +49% em NORMAL, e −0,1% a −11% em FAR.

**Status: DEVICE NOT TESTED.** Nenhum número físico existe ainda para o
column-range skip. O host mediu cells −55,75% e A/B intercalado 9/9 mais
rápido (`docs/COLUMN_RANGE_SKIP_REPORT.md`), mas host não é Nano. Este
documento é o protocolo + a ficha de registro. Preencher os TBD no aparelho.

**Baseline físico conhecido (pré-colrange, mesma metodologia):**
`START → CALIBRATE`, 240x240, FAR —
LOD OFF **67,04 ms (~14,9 FPS)**, LOD ON **95,65 ms (~10,5 FPS)**
(`docs/nano_profile-rg_nano-2026-09-25-v2.txt`).
Atenção: o baseline veio de outra pose/sessão; a comparação válida é
A vs B **na mesma pose**, não B vs 67,04 ms.

## 1. Artefatos A/B (construídos no host, Zig 0.13, `build.ps1`)

Duas builds shipping (sem `MINENANO_TESTING`) que diferem **somente** no
default de `lod0_column_range_skip_enabled`
(`src/renderer/voxel_renderer.c:273`). O setter
`voxel_renderer_set_column_range_skip` é test-only (`#ifdef
MINENANO_TESTING`), então não há toggle em runtime no aparelho.

| build | flag | SHA-256 | caminho |
|---|---|---|---|
| B (ON, shipping atual) | `= 1` | `B8F372438201A0755C201A730B93998F747776423369EF44D5EE4F7568798D37` | `build/device-ab/minenano-colrange-ON` |
| A (OFF, controle) | `= 0` | `61BE833E0CE3D2769E2084D8F79B29DED21CD9AA9888E905B931BF6601EF82FF` | `build/device-ab/minenano-colrange-OFF` |

`build/armv7/minenano` reconstruído após o restore = hash do ON
(verificado). Empacotar cada binário no OPK pelo processo de release
(`build-release.ps1`) ou copiar o binário + `assets/minenano-atlas.ppm`
conforme o firmware permitir.

## 2. Controle (isolar somente OFF vs ON)

- Mesmo aparelho, mesmo firmware, mesmo SD, mesma carga/bateria.
- Mesmo save/seed, **mesma pose** (posição + yaw + pitch — o custo por
  célula varia 1,6–8x com a pose).
- `START → CALIBRATE`, 240x240, FAR (240 steps / fog 96), em ambas.
- Depois: `START → PERF OVERLAY` na mesma cena para frame/FPS/RSS/stalls.
- Alternar A/B/A/B, múltiplas repetições. Registrar cada repetição,
  não só a média.
- **Não mudar nesta rodada:** render size (fixo 240), render distance,
  LOD (fase 3 primeiro OFF, fase 4 ON), occupancy, sky, shade, textura.

## 3. Ficha LOD OFF (primeiro)

| rep | OFF frame ms | OFF FPS | ON frame ms | ON FPS | delta ms | delta % |
|---|---:|---:|---:|---:|---:|---:|
| 1 | TBD | TBD | TBD | TBD | TBD | TBD |
| 2 | TBD | TBD | TBD | TBD | TBD | TBD |
| 3 | TBD | TBD | TBD | TBD | TBD | TBD |

Resumo: média / mediana / p95 / p99 / máximo — TBD.
`nano_profile.txt` de cada run anexar (traz seed, pose, `resident_kib`).

## 4. Ficha LOD ON (depois)

Mesma tabela com LOD ON (baseline conhecido ~95,65 ms / ~10,5 FPS).
Pergunta: o skip LOD0 mantém ganho com LOD1 ativo? **Não alterar LOD1.**

| rep | OFF frame ms | OFF FPS | ON frame ms | ON FPS | delta ms | delta % |
|---|---:|---:|---:|---:|---:|---:|
| 1 | TBD | TBD | TBD | TBD | TBD | TBD |

## 5. Orçamento

Após o resultado, comparar com 33,33 ms (30 FPS) usando o frame medido —
"perto de 33 ms" não é 30 FPS garantido.

## 6. Classificação (só o físico decide)

A — ganho forte / B — moderado / C — pequeno / D — sem ganho / E — regressão.
TBD.

Se ON ≈ OFF apesar de −55,75% cells: investigar a discrepância
traversal-vs-frame, **sem alterar o algoritmo ainda**.

## 7. STOP RULE

Nenhuma nova otimização nesta rodada. Com ganho claro: manter ON.
Artefatos brutos (CSVs, `nano_profile.txt` A/B, firmware, seed, resolução,
render distance, LOD, repetições) anexar aqui.

"COLUMN RANGE SKIP — REPROFILE FÍSICO CONCLUÍDO; NENHUMA NOVA OTIMIZAÇÃO APLICADA."
— pendente (frase só vale após os TBD preenchidos).

# RG Nano validation — build/OPK prontos, dispositivo indisponível: NOT PROVEN / STOP (2026-09-27)

Fase de validação, sem otimização e sem reabrir post-fog cap, frame-column
cache, water resume, section-entry, section skip ou qualquer outro mecanismo.
Mudanças desta fase: só medida/preparação (`tests/feature_gross_ab.c`,
`argv[18]` entry no `render_preview`, colunas de água no `waterab`,
`tests/water_coherence.c`, binários ARM de medição) + este relatório.

**Resultado: o pacote e o protocolo estão prontos, mas não há hardware.**
Nenhum RG Nano conectado (USB limpo, sem FunKey/Anbernic/ADB), sem `adb`,
sem QEMU (toolchain = só `zig` + `squashfs-tools` vendored). Todas as seções
de medição no dispositivo abaixo estão marcadas UNAVAILABLE — nenhum número
de FPS/RAM/thermal é alegado. **NOT PROVEN → STOP.**

---

## 1. Hardware / firmware-ambiente

Alvo (não presente): Anbernic RG Nano — tela 240×240, Allwinner V3s
Cortex-A7 ~1,2 GHz, 64 MB DDR2, Linux (FunKey-S/NeoBox); app lê `/dev/fb0` e
`/dev/input/event*` (permissões e mapeamento nunca confirmados em hardware —
`docs/HARDWARE.md`). Firmware do aparelho que receberá o pacote: **desconhecido**
(SD/USB/SSH variam por firmware — parte do que precisa ser validado).

## 2. Build (FASE1)

`build.ps1` (ARMv7 static, `arm-linux-musleabihf -mcpu=cortex_a7 -O2
-DNDEBUG -fno-math-errno -ffp-contract=fast`, sem `MINENANO_TESTING`):
**exit 0, 0 errors, 0 warnings** → `build/armv7/minenano` (206.764 B,
ELF32 LE machine 40). Sem `MINENANO_TESTING` no build release (verificado):
toda instrumentação de teste dobra para nada no binário do aparelho.

Mecanismos ADOPTED confirmados ativos no shipping (fonte):

| mecanismo | default shipping | preset |
|-----------|-----------------|--------|
| post-fog cap | 1 | sempre |
| frame-column cache | 1 | sempre |
| water resume | 1 | sempre |
| section skip | 1 | FAR (SHORT/NORMAL 0) |
| section-entry vertical | 1 | FAR (SHORT/NORMAL 0, mesma regra do skip) |

## 3. OPK (FASE2)

`build-opk.ps1` com `mksquashfs` vendored no toolchain
(`toolchain/squashfs-package`, já que MSYS2/C:\msys64 ausentes):
**exit 0** → `dist/minenano.opk` (172.032 B, SquashFS gzip, 4 arquivos, ids
root, `minenano` modo 0755) + `SHA256SUMS.txt`
(`65f5c4eb…d92f`). `verify-opk.ps1`: **exit 0** ("Valid OPK contents and ARM
ELF"). Conteúdo: `minenano` 206.764 B, `minenano-atlas.ppm` 131.141 B,
`minenano.funkey-s.desktop` 134 B, `minenano.png` 157 B. Nada na arquitetura
foi mudado para empacotar.

## 4. Instalação / boot / input / save (FASE3)

**UNAVAILABLE — sem dispositivo.** Procedimento pronto (de
`tests/benchmark-device.md`, inalterado): copiar `.opk` por SD/USB, boot,
tempo até menu/jogo, crashes, tela preta, assets, input, save/load, saída —
todos **não executados**.

## 5. FPS / frametime (FASE4)

**UNAVAILABLE.** Prontos: `build/tests/benchmark_renderer_arm` (136.856 B) e
`build/tests/profile_stages_device_arm` (159.144 B), ambos ARM estáticos,
exit 0, 0 warnings (desvio doc: lista de fontes agora inclui
`world/region_store/worldgen/lod.c`; sem `-std=c11` no target Linux).
Matriz a rodar no aparelho: 300 frames × {240,200,176,160} × day
{0,00/0,25/0,50/0,75} (média/mediana/p95/FPS), mais `profile_stages` com
`present source: real /dev/fb0` obrigatório. Nenhum timer por pixel/raio/
célula no jogo; overlay do jogo (`PERF OVERLAY`: FPS/MS/RAM/STALL) é o
instrumento sem-shell.

## 6. Cenas / presets / resoluções (FASE5–7)

**UNAVAILABLE no hardware.** Equivalentes host (referência, não substituto):
entry A/B lean 240² 3 runs (water −15,6 %, sky −13 %, region −12,8 %,
border −11,4 %, down +5,7 %, far +1,4 %); 176²/160² mesmos sinais; SHORT/
NORMAL com entry forçado ON dão +38…+71 % com diffs massivos (gate FAR-only
justificado); visual OFF/ON/DIFF 0 px nas 5 cenas (`build/qprev-*`).
Matriz on-device a preencher: 8 cenas × SHORT/NORMAL/FAR × 4 resoluções,
overlay (pior/típico FPS, MS, RAM, STALL), escada AUTO e `FPS LIMIT: 30`.

## 7. Memória (FASE8)

Orçamento de fonte (`docs/MEMORY.md`): ~3,08 MB reservados (~2,85 MB ativos:
cache 25 colunas + LOD1 805.984 B + framebuffer + atlas) — **nunca confirmado
em RSS real**. Protocolo pronto (§5 benchmark-device.md: `/proc/meminfo` antes/
depois, `VmPeak/VmHWM/VmRSS` durante run de 1000 frames, overlay RAM).
**UNAVAILABLE.**

## 8. Estabilidade / thermal / visual (FASE9–11)

Sessão contínua (movimento/giro/mineração/água/streaming/save/load/regiões),
throttling (início vs prolongado — sem confundir com renderer), screenshots
reais (céu/horizonte/LOD/água/seams/HUD/clipping): **UNAVAILABLE**, protocolo
nas seções 6–8 de `benchmark-device.md` (overlay + controle físico L em 6
passos). Host: suíte verde (abaixo), que não substitui nada disso.

## 9. Host vs device (FASE12)

| Cena | Host ms (ship lean 240²) | Device ms | Device FPS | Observação |
|------|---------|-----------|------------|------------|
| todas | §6 do relatório release (ex. water 31,5) | UNAVAILABLE | UNAVAILABLE | sem conversão host→ARM alegada |

## 10. Gargalo real (FASE13)

Sem medição no dispositivo, nenhuma opção A–I pode ser marcada.
**NOT PROVEN.** Não otimizar.

## 11. Regressão (FASE15)

- `tests/run.ps1`: **exit 0** (game/world/region/persistência 3 sessões,
  worldgen 54 seeds, LOD/invalidação/streaming-order 6×0 px, temporal 8/8,
  sky, calib, smoke 210.943 px 0, post-fog 12 cenas).
- `build.ps1`: **exit 0**, 0 errors, 0 warnings.

## 12. Arquivos desta fase (só medida/preparação)

`tests/feature_gross_ab.c`, `tests/render_preview.c` (`argv[18]`),
`tests/lod0_audit.c` (colunas de água no `waterab`), `tests/water_coherence.c`,
`build/tests/{benchmark_renderer_arm,profile_stages_device_arm}`,
`dist/minenano.opk` + `SHA256SUMS.txt`, este relatório.

## 13. Próximo passo (quando houver hardware)

Copiar `.opk` + 2 harnesses ARM + atlas; rodar §§5–8 de
`tests/benchmark-device.md`; preencher a matriz do §6 aqui. Só então nomear
gargalo (CPU traversal / present / shade / água / RAM / I/O / thermal) —
com número do aparelho, nunca projeção.

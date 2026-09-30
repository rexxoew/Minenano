# Auditoria técnica recebida — verificação independente

Documento de resposta à **ANÁLISE TÉCNICA 100% — MINENANO** de 30/09/2026
(`HEAD dde94e7`, branch `main`). O método aqui é o oposto do de uma leitura: cada
afirmação verificável foi **checada contra o repositório**, e o resultado é
registrado com o comando ou o número. Onde a auditoria está certa, está dito;
onde está desatualizada, está corrigido.

> **Ponto de partida.** O `HEAD` e a branch conferem
> (`dde94e711e7aece863e98034af8d090ff88159b1`, `main`). A árvore de trabalho
> suja também: **12** arquivos modificados (a auditoria diz 9) e 24 *untracked*.

---

## 1. O que a auditoria acertou, verificado

| afirmação | verificação | resultado |
|---|---|---|
| Zero áudio no código | `grep -rniE "snd_\|pcm\|alsa\|/dev/dsp\|audio" src/` | **vazio** — 0 linhas |
| LOC ~20.4k | `wc -l` em `src/` + `include/` | **20.526** |
| `src/game/calib.c` fora do ARM | `build.ps1` lista de fontes | ausente, com comentário explicando |
| Truncamento RGB565 sem dither | `src/platform/rg_nano/fbdev.c:95-97` | confirmado: `(rgb>>16)&0xf8)<<8 \| …` sem dithering |
| `hit_shape_box` vivo no DDA | `voxel_renderer.c:2299`, chamado em `:5045` | confirmado |
| Worldgen v4 | `MINENANO_WORLDGEN_VERSION 4u` (`worldgen.h:18`) | confirmado |
| 49 receitas | `MINENANO_CRAFT_RECIPE_COUNT` + `_Static_assert` | confirmado: `recipe catalog: 49 recipes … 3782 checks, 0 failures` |
| Atlas 8×16 tiles | payload 131.072 B ÷ 4 ÷ 256 | **128 tiles** em 8×16 |
| Dispositivo não testado | `README.md:74`, `ROADMAP.md:24`, `RG_NANO_VALIDATION_REPORT.md:13` | confirmado — `DEVICE NOT TESTED` / `NOT PROVEN / STOP` |
| Números de perf 57,8/89,3/67,0/95,7 ms | `docs/CHANGELOG.md:1269-1274` | confirmado |
| Sem CI | `.github/` ausente | confirmado |
| Sem `toolchain/` versionada | `toolchain/` ausente, dependência externa | confirmado |
| Opção de build sem `-O3`/`-flto` | `build.ps1` → `-O2` | confirmado |
| `run.sh` sem cache de libraria | difere de `run.ps1`, que tem archives | confirmado (ver §3) |
| Divergência ROADMAP vs README | `ROADMAP.md:12` dizia `128x48x128` + saves v10/v11; `README.md:12` diz `864x864x128` + MNR2 | **confirmado — corrigido neste turno** |
| `dist/minenano.opk` 188.416 B | `sha256sum` vs `dist/SHA256SUMS.txt` | **hash bate exatamente** |

A auditoria é precisa. Onde ela erra é em detalhe de contagem e em uma inversão
de fato sobre os arquivos da raiz (§2).

---

## 2. Correções à auditoria

### 2.1 Contagem de arquivos modificados — 12, não 9

`git diff --name-only | wc -l` → **12**. A auditoria reporta 9. A diferença são
as edições de BETA173 (renderer, atlas, testes, `run.ps1`).

### 2.2 Os `lodtemp-*.ppm` da raiz NÃO têm duplicata versionada útil

A auditoria chama os 26 `.ppm` da raiz de "duplicata em `docs/images/lodtemp/`".
**Não são duplicatas e a caracterização está invertida:**

- `docs/images/lodtemp/` tem **52 arquivos `.png` versionados** — são os
  artefactos referenciados por `docs/CHANGELOG.md:1108` e
  `docs/PHASE_REPORT_PERSISTENCE_LOD1.md:229-232`. **Não devem ser apagados.**
- Os 26 `.ppm` da raiz são **scratch de build**, já cobertos por
  `.gitignore:12` (`lodtemp-*.ppm`). `md5sum` confirma que não são cópias dos
  `.png`.

**Ação tomada:** os 26 `.ppm` foram movidos para `build/lodtemp/` (destino de
scratch, como manda a convenção do projeto). A raiz está limpa e nada versionado
foi tocado.

### 2.3 A divergência do ROADMAP era real — corrigida

`ROADMAP.md:12` descrevia o mundo como `128x48x128` e os saves como "version-10
com migração v5–v9", enquanto o envio é `864x864x128` com MNR2. Corrigido para
o estado real, com uma precisão que a auditoria também não tinha:

> MNR2 é o formato **de envio** (`MNR2_FORMAT_VERSION 2u`, `world.dat` +
> `r.<rx>.<rz>.mnr`). O "v12" é o **formato legado de mapa completo**, que o
> MNR2 **nunca lê, escreve ou apaga** (`src/game/save.c:31`, `:289-294`). Dizer
> "MNR2 saves (version 12)" — como eu tinha escrito primeiro e a auditoria
> sugere — mistura os dois. A versão correta do manifesto MNR2 é **2**.

### 2.4 `run.sh` não é um gate válido nesta máquina

Rodar `bash tests/run.sh` no host Windows falha com
`cannot execute binary file: Exec format error` (rc=126). Não é defeito: o
`run.sh` compila **ELF64 x86-64 Linux** (`7f 45 4c 46 02 01 … 02 00 3e 00`), que
o Windows não executa. O gate desta máquina é **`tests\run.ps1`**. Isto é uma
nota de ambiente, não uma lacuna do projeto — mas vale registrar, porque um
leitor do port pode tentar `run.sh` e concluir que a suíte está quebrada.

---

## 3. Estado da árvore depois destas correções

```
suite (fast) passed in 70,3 s        RC=0     DURATION_S=71.5
```

Log: `build/verify-after-audit-ps.txt`. A suíte continua verde depois da
limpeza da raiz e da correção do ROADMAP.

**Arquivos tocados neste turno:**

| arquivo | mudança |
|---|---|
| `ROADMAP.md` | mundo e persistência sincronizados com o envio (§2.3) |
| `build/lodtemp/*.ppm` | 26 scratch movidos da raiz (não apagados) |

**Não tocado:** nenhum fonte de `src/`, nenhum teste, nenhum outro documento.

---

## 4. Sobre o veredito da auditoria

Concordo com a substância e as notas, com uma ressalva de leitura:

- **"REPROVADO como produto shippable hoje"** está certo pelo critério que a
  própria auditoria fixa (teste físico + FPS + áudio + limpeza). Nenhum desses
  quatro está fechado.
- Mas o item de **FPS** merece a nuance que o próprio `ROADMAP.md:98-99` e o
  `PORT_AUDIT_2026-09-29.md:243-249` já registram: em SHORT e NORMAL o LOD1
  **custa zero** porque o orçamento de passos nunca alcança a borda da janela
  detalhada (medido: +0,14% / −0,09% / +0,05% em SHORT; −0,21% / +0,02% / −0,20%
  em NORMAL). O custo de horizonte (+12,3% / +24,8% / +42,3%) é **exclusivo do
  FAR**. O bloqueante é, portanto, "o preset FAR e a distância de fuga", não "o
  LOD1" — e essa distinção importa para escolher a próxima alavanca.
- **A nota de higiene (5.0) é a mais justa do relatório** e era a mais barata de
  subir. Duas das suas causas foram removidas neste turno.

## 5. Ordem de trabalho que proponho

A auditoria propõe limpar → commitar → sincronizar docs → CI → medir → discutir
LOD2. Concordo com a ordem, com uma emenda: **medir no dispositivo vem antes de
commitar o beta173**, porque o teste físico é o que decide se o fog 24 e a
paleta congelada são o baseline certo — e commitar depois disso evita um commit
"baseline" seguido de um revert.

Os itens que **este turno** já fechou da lista são: raiz limpa (26 scratch
movidos) e ROADMAP sincronizado. Os que ficam abertos, na ordem: commit do
beta173 (quando o usuário pedir), CI mínimo, medição no device com
p50/p95/max + `fbdev_present` separado.

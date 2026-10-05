# OPK — regeneração e verificação de payload (FASE 7)

Data: 2026-10-03. Evidência HOST. O OPK anterior em `dist/` estava
**desatualizado** (diagnóstico inicial): `dist/minenano.opk` =
`e7fc99b5…` continha payload `1a933b6d…` igual a `build/armv7/minenano`
compilado às **08:02**, enquanto `src/game/lod2.c` mudou às 08:08 — ELF
velho dentro do pacote.

## 1. Comando de regeneração

```bash
export PATH="$PWD/build/squashfs-4.3.1/tools/squashfs-tools:$PATH"
powershell.exe -NoProfile -ExecutionPolicy Bypass -File build-opk.ps1
```

Pipeline (`build-opk.ps1`): `build.ps1` (ELF ARMv7) →
`scripts/generate_texture_atlas.py` → `scripts/generate_visual_catalog.py` →
`tests/test_visual_catalog.py` → stage em `build/opk/` → `scripts/write_icon.py`
→ `mksquashfs` (gzip, bloco 131072) → move atômico para `dist/minenano.opk` →
`dist/SHA256SUMS.txt`.

## 2. Ocorrências resolvidas durante a regeneração

1. **`mksquashfs not found` (1ª tentativa, exit 1).** O script procura o
   packer em `toolchain\squashfs-package\…` — `toolchain/` **não existe** no
   repositório; o binário real é `build/squashfs-4.3.1/tools/squashfs-tools/`
   (**não rastreado** pelo git). O script já prevê fallback via PATH
   (`Get-Command mksquashfs`), então a correção foi ambiental (PATH), sem
   alterar o script. LIMITATION: em outra máquina sem esse diretório de
   `build/`, o script continuaria falhando nesse fallback.
2. **Payload com `visual_catalog/visual_catalog/` duplicado (2ª tentativa).**
   Defeito introduzido nesta própria sessão: `Copy-Item -Recurse` de
   `assets\visual_catalog` para um staging **já existente** copia a origem
   *para dentro* do destino, dobando o payload a cada rebuild. Corrigido em
   `build-opk.ps1`: staging limpo antes da cópia (idempotente), comentário no
   local. Reconstruído — payload agora tem 13 arquivos, sem aninhamento.

## 3. Verificação de payload (3ª execução, exit 0)

| Artefato | SHA-256 |
| --- | --- |
| `dist/minenano.opk` | `01908a6db74bf16ba14f30d507ee801899edaf9c3f8330aabf5db8916283f176` |
| `build/armv7/minenano` (recém-compilado) | `5a158f1a4066bdee67c5ad5413e9c5154d297e1585ed9d653289a7af6f761bd8` |
| `minenano` extraído do OPK | `5a158f1a4066bdee67c5ad5413e9c5154d297e1585ed9d653289a7af6f761bd8` |
| `dist/SHA256SUMS.txt` | `01908a6d… minenano.opk` (bate) |

- **Payload ELF == ELF recém-compilado: hash idêntico.**
- Cadeia temporal: fontes editadas 12:06–12:09 (`lod2.c`, `voxel_renderer.c`,
  `tests/lod2_image.c`) → ELF 14:52 → OPK **14:56** (re-embalagem final). O
  payload é posterior a **todas** as edições de produção da sessão; o
  conteúdo do ELF é byte-idêntico ao da 3ª execução (`5a158f1a…`) — só o
  empacotamento foi refeito para o artefato em `dist/` não datar de meio-dia
  (o superblock do mksquashfs grava o tempo do pack, por isso o hash do OPK
  mudou de `e7969e36…` para `01908a6d…` com payload idêntico).
- Extração: `unsquashfs -d build/opk-verify dist/minenano.opk` (exit 0);
  manifesto de 13 arquivos, sem aninhamento; paridade de catálogo `89f4723e…`
  verificada na 3ª execução e inalterada (geração determinística).

### Manifesto do payload (13 arquivos)

```
minenano
minenano-atlas.ppm
minenano.funkey-s.desktop
minenano.png
visual_catalog/catalog.json
visual_catalog/minenano-{armor,entities,environment,font,items,paintings,particles,ui}.pam
```

- Paridade `catalog.json`: `89f4723e…` idêntico em `assets/visual_catalog/`
  (fonte) e no extraído (geração determinística confirmada pelo próprio
  `test_visual_catalog.py` no build: "472 records, 9 families, … deterministic").
- Superblock: SquashFS gzip verificado pelo `unsquashfs -s` dentro do próprio
  script (exit 0).

## 4. LIMITATION

- O OPK **não foi executado no RG Nano** nesta sessão (sem device acessível):
  payload verificado por hash e manifesto em HOST; boot/emulador/device =
  pendência declarada.
- `tools/` e `build/squashfs-4.3.1/` não são rastreados — reprodução do build
  em outra máquina depende de reobter essa toolchain.

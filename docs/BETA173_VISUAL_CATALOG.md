# Catálogo visual original inspirado na Beta 1.7.3

O catálogo cobre nove famílias em 472 recursos com arte original de pixel art.
“Cobertura completa” aqui significa inventário visual; não adiciona mecânicas
nem promete identidade pixel a pixel. Nenhum arquivo do Minecraft, JAR ou
imagem externa é lido ou incluído.

## Famílias e estado

| Família | Recursos | Folha | Ligação ao jogo |
|---|---:|---|---|
| Blocos, faces, máscaras, cracks e sprites existentes | 136 | atlas atual, 128×256 | Já renderizado pelo atlas fixo |
| Itens | 96 | 256×96 | 8 ícones de materiais no inventário/crafting, opt-in |
| UI | 32 | 128×64 | Painéis, slots e realce de seleção, opt-in |
| Fonte | 95 | 128×48 | 66 glifos ligados ao texto 3×5, opt-in |
| Partículas | 24 | 128×48 | 6 tipos de fragmento de mineração, opt-in |
| Ambiente | 24 | 128×48 | Sprite do sol, opt-in; lua e demais efeitos continuam no caminho existente |
| Criaturas | 20 | 256×160 | Catalogadas; sem entidade/mecânica no jogo |
| Armaduras | 20 | 256×160 | Catalogadas; sem equipamento/personagem renderizado |
| Pinturas | 25 | 160×160 | Catalogadas; sem bloco/entidade de pintura |

O manifesto `assets/visual_catalog/catalog.json` nomeia família, folha, região,
status e política de carregamento de cada recurso. Os registros de blocos
incluem todos os IDs do enum do jogo, faces próprias, máscaras de alpha,
estágios de quebra, ferramentas e fumaça já desenhadas no atlas.

## Geração e validação

`scripts/generate_visual_catalog.py` gera as folhas RGBA PAM e o manifesto com
receitas determinísticas locais. Não modifica `assets/minenano-atlas.ppm`.

`tests/test_visual_catalog.py` verifica reprodução byte a byte em duas
gerações, cobertura das famílias e IDs de blocos, dimensões, limites dos
recortes, dados PAM, transparência binária e status dos recursos ligados. O
teste roda em `tests/run.ps1`, `tests/run.sh` e durante `scripts/build-opk.sh`.

Para gerar as folhas e montar o pacote, `scripts/build-opk.sh` copia o diretório
`assets/visual_catalog` para `visual_catalog` no OPK. Empacotar uma folha não a
carrega na RAM.

## Carregamento do renderer

O caminho permanece desativado por padrão. O build do RG Nano pode ser ativado
com `MINENANO_ENABLE_VISUAL_CATALOG=1`. `main.c` localiza a pasta
`visual_catalog` ao lado do executável; o renderer carrega cada folha apenas
quando o recurso é usado e libera tudo no shutdown. Se um arquivo não existir,
estiver inválido ou não couber em memória, o erro é registrado e o renderer
usa o caminho existente.

Medições de buffers RGBA no host, sem contar heap da aplicação ou custo de
frame:

- UI + fonte em menus/HUD: 57.344 bytes.
- Ambiente ao renderizar o mundo: +24.576 bytes.
- Inventário/crafting com ícones de materiais: +98.304 bytes.
- Mineração com fragmentos: +24.576 bytes.
- Maior conjunto que uma sessão pode acumular: 204.800 bytes.

Esses números são somente os buffers de textura, não RSS nem benchmark. O
opt-in continua desligado no padrão até medir memória e frame pacing no RG
Nano. Criaturas, armaduras, pinturas e sprites sem render hook ficam apenas no
catálogo e não são carregados.

## Revisão visual

As cenas representativas em 240×240 são geradas pelo `tests/render-preview.ps1`
com `MINENANO_VISUAL_CATALOG` apontando para `assets/visual_catalog`. Foram
inspecionadas cenas de mundo, inventário/crafting, HUD, pausa e menu inicial;
`mining` exercita o carregamento dos fragmentos. Essa captura de mineração
ficou escura por causa da iluminação da cena de teste, portanto ela confirma o
caminho de carregamento, mas não a legibilidade visual dos fragmentos. As
capturas de trabalho ficam em `build/visual-catalog-final-*.png`.

Não há medição de RG Nano nesta etapa. A aprovação das texturas no caminho
default depende dessa medição; a arte permanece opcional enquanto isso.

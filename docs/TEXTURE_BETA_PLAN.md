# Próxima leva de tiles, na direção do Beta 1.7.3

Registro de 2026-09-27. Não é um pedido de cópia: o objetivo é **recriar no
estilo da época** — `docs/LEGAL.md` continua valendo, nenhum asset original
entra no repositório. O que se copia é a *gramática*: 16×16, poucos tons por
material, sombreamento chapado sem gradiente, bordas duras, sem
anti-aliasing, e os materiais que a época tingia por colormap desenhados
neutros.

## O que já está na gramática da época

Fechado na Iteração 37 e verificado por medição, não por olho:

- **Grama** (tiles 0/1): camada de detalhe neutra e o tint do bioma
  multiplicando (`tint_neutral`), com o topo tingido inteiro e o lado só onde
  existe overhang (tile 126 é a máscara). A terra sob a franja fica marrom.
- **Grama alta (31), cana (83), cogumelos (39/40), flores (37/38),
  sapling/dead bush**: silhuetas redesenhadas, aferidas por conectividade
  (0 pixels flutuantes na componente que toca a base do tile).
- **Folhas (6/18)**: já são camada neutra multiplicada pelo tint de folhagem —
  o mecanismo certo.

## A próxima leva, em ordem de impacto visual

Cada item diz o tile, o que o recipe faz hoje (arquivo
`scripts/generate_texture_atlas.py`, função `special_color`) e o alvo.

1. **Tábuas (7)** — hoje `plank_pixel()` com `x % 4 == 0` faz *tábuas
   verticais*. Na época as tábuas de carvalho são **horizontais**, quatro
   réguas com o veio correndo ao longo delas e um nó ocre. Trocar o eixo da
   emenda e adicionar um nó resolve mais leitura de "madeira" do que qualquer
   ajuste de cor.
2. **Areia (8)** — o comentário do recipe diz "golden"; hoje ela tem manchas
   minerais a cada 13/19 pixels. Na época a areia é **pálida e chapada**, com
   pouquíssima variação. Alvo: base mais clara, metade das manchas.
3. **Cascalho (13?) e pedregulho (10)** — `cobble_pixel()` usa uma grade de
   4×4 células com juntas retas: lê como ladrilho. O pedregulho da época tem
   **5–6 pedras irregulares**. Alvo: contorno por pedra via `variation()`,
   mantendo a argamassa escura.
4. **Minérios (11/14/15/19/…)** — três blobs circulares (`d1/d2/d3` por
   distância ao quadrado). Na época as pepitas são **irregulares e com borda
   clara** em um lado. Alvo: crescer por hash, não por círculo.
5. **Água (13)** — `water_pixel()` monta bandas sobre (46,98,208), saturado e
   escuro para o padrão da época. Alvo: base mais clara, menos contraste entre
   bandas; o resto (transparência, re-cast) é renderer e não muda.
6. **Lã (16 cores)** — hoje uma base por cor. Falta a **trama**: dois tons
   alternados em xadrez de 2 px dão a textura de lã sem sair da paleta.
7. **Blocos-objeto (bau, forno, bancada, TNT, estante, abóbora, tocha,
   escada, trilho)** — conferir gradiente: onde houver rampa suave, trocar por
   2–3 tons chapados. É o desvio mais comum em relação à época.
8. **Folhas (6/18)** — o padrão de furos é periódico (`(x + y) % 3`), então lê
   como uma tela diagonal. Trocar por agrupamento por hash: mesma cobertura,
   sem periodicidade visível.
9. **Gelo/neve/obsidiana/argila/bedrock** — ruído uniforme; a época usa saltos
   de tom maiores e menos frequentes.

## Como cada item é verificado

Nenhum item entra sem os três:

- **Olho medido**: `python build/preview/atlas_probe.py assets/minenano-atlas.ppm <tiles>`
  para estatística por tile (média, opacos, extremos) e o dump de tile para
  PNG/ASCII usado na Iteração 37 (conectividade, silhueta).
- **Guarda automática**: `python tests/test_texture_atlas.py` (máscaras de
  crack e golden de cobertura) e a suíte, que usa o atlas em 20+ binários.
- **Material renderizado**: `tests/render-preview.ps1 -Scene grass` (a cena de
  material isola o que está sob teste em um quadro) e uma captura de playtest
  para o que aparece em mundo.

## Ordem sugerida

Tábuas → pedregulho → areia → minérios → lã → água → folhas → objetos. As
cinco primeiras são as que mais aparecem em um quadro de jogo; as duas últimas
são acabamento.

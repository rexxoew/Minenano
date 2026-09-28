# Próxima leva de tiles, na direção do Beta 1.7.3

Registro de 2026-09-27. Não é um pedido de cópia: o objetivo é **recriar no
estilo da época** — `docs/LEGAL.md` continua valendo, nenhum asset original
entra no repositório. O que se copia é a *gramática*: 16×16, poucos tons por
material, sombreamento chapado sem gradiente, bordas duras, sem
anti-aliasing, e os materiais que a época tingia por colormap desenhados
neutros.

**Estado (Iteração 42, mesma data):** itens 1–6 e 8–9 executados e medidos
(ver `docs/CHANGELOG.md`). Restam o 7 (auditoria de gradiente dos
blocos-objeto) e a re-afinação de qualquer tile que o playtest em mundo
desafiar. Correções de leitura que a execução revelou: cascalho é o tile 16
(o 13 é água corrente) e o bedrock não tem tile próprio — o renderer reusa o
tile 10 escurecido, então ele seguiu o pedregulho de graça.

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

1. **Tábuas (7)** — ✅ *Iteração 42.* Emenda horizontal (`y % 4`), veio ao
   longo da régua, nó ocre em (6,2); oito usuários de `plank_pixel` herdam.
2. **Areia (8)** — ✅ *Iteração 42.* Base mais clara (231,219,167) e metade
   das manchas; quase chapada.
3. **Cascalho (16) e pedregulho (10)** — ✅ *Iteração 42.* Pedregulho: flood
   fill de 6 sementes em células de 2 px, 5–7 pedras irregulares por salt,
   borda com wrap; salts próprios para dispenser/mossy/forno/escada. Cascalho:
   aglomerados de 2 px inteiros. (Correção: cascalho é o tile 16; o 13 é
   água corrente. Bedrock não tem tile — reusa o 10 escurecido e seguiu junto.)
4. **Minérios (11/17/18/21/56/73/74)** — ✅ *Iteração 42.* Pepitas sólidas com
   borda irregular por hash em blocos de 2 px, três sementes por quadrante,
   borda acesa a NW e sombreada a SE; cobertura medida 19–34% por minério.
   A primeira versão (mordida em toda a borda) virou renda e foi reprovada no
   olho medido antes de sair do generator.
5. **Água (9 e 13)** — ✅ *Iteração 42.* Base (52,110,220), contraste de
   bandas +8/−7, período 7 (ímpar). Transparência e re-cast intocados.
   (Correção: o tile parado é o 9; o 13 é o fluxo — ambos usam `water_pixel`.)
6. **Lã (35, 16 cores)** — ✅ *Iteração 42.* Trama em xadrez de 2 px (±6) com
   ruído pela metade. (Correção: a lã de 16 cores é uma tile só, tingida;
   aqui o tint é o próprio `base` do tile 35.)
7. **Blocos-objeto (bau, forno, bancada, TNT, estante, abóbora, tocha,
   escada, trilho)** — ⬜ em aberto. Os que compartilham plank/cobble já
   herdaram a gramática nova (pistão, bancada, estante, escada, sign,
   forno); faltam as faces próprias (crafting, TNT, abóbora, tocha).
8. **Folhas (6/124/125)** — ✅ *Iteração 42.* Furos por hash em blocos de 2 px
   (`leaf_hole`), mesmo predicado no alpha e no RGB, cobertura ~6% mantida.
   (Correção: a segunda folha da época é a 18 — aqui os tiles de folha são
   6/124/125.)
9. **Gelo (79)/neve (78, 80)/obsidiana (49)/argila (82)/bedrock** — ✅
   *Iteração 42*, com ressalva: gelo/neve/argila/soul sand passaram a saltos
   de tom em blocos de 2 px; a obsidiana já era aglomerada e não mudou; o
   bedrock seguiu o pedregulho (ver item 3).

## Como cada item é verificado

Nenhum item entra sem os três:

- **Olho medido**: `python build/preview/atlas_probe.py assets/minenano-atlas.ppm <tiles>`
  para estatística por tile (média, opacos, extremos) e o dump de tile para
  PNG/ASCII usado na Iteração 37 (conectividade, silhueta). Recriado na
  Iteração 42 (havia saído do tree); o ramp começa em `_` para um texel
  preto opaco nunca ler como furo. Novo na 42:
  `python build/preview/atlas_tile_diff.py build/atlas-before.ppm
  assets/minenano-atlas.ppm` prova por tile que a leva tocou só o pretendido
  (guarde o atlas anterior antes de regenerar).
- **Guarda automática**: `python tests/test_texture_atlas.py` (máscaras de
  crack e golden de cobertura) e a suíte, que usa o atlas em 20+ binários.
- **Material renderizado**: `tests/render-preview.ps1` nas cenas `grass`,
  `beach`, `forest` e `mining`, antes e depois, com `scripts/ppm_diff.py`
  entre elas — na 42, `mining` diferiu só na hotbar (mundo de pedra
  byte-idêntico), o que é exatamente o que uma leva de texturas deve fazer.

## Ordem sugerida

Tábuas → pedregulho → areia → minérios → lã → água → folhas → objetos. As
cinco primeiras são as que mais aparecem em um quadro de jogo; as duas últimas
são acabamento. **Executado até folhas na Iteração 42, nesta ordem**; objetos
(item 7) é o que falta para fechar o plano.

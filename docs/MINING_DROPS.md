# Mineração e drops Beta

Esta página separa **ferramenta necessária para obter o drop** de velocidade de
quebra. No Beta 1.7.3, uma ferramenta poder quebrar um bloco não significa que
ela possa recuperar seu drop.

## Regras implementadas

| Bloco | Ferramenta mínima para o drop | Resultado atual |
|---|---|---|
| Stone | Picareta de madeira | 1 cobblestone; a mão quebra sem drop |
| Coal ore | Picareta de madeira | 1 coal |
| Iron ore | Picareta de pedra | 1 bloco de minério |
| Gold ore | Picareta de ferro | 1 bloco de minério |
| Lapis ore | Picareta de pedra | 4–8 lapis lazuli |
| Redstone ore aceso/apagado | Picareta de ferro | 4–5 redstone dust; colhido, mas a picareta não acelera (4,5 s) |
| Diamond ore | Picareta de ferro | 1 diamond |
| Obsidian | Picareta de diamante | 1 obsidian; colhida sem bônus de picareta (15 s) |
| Grass block | Mão | 1 dirt |
| Gravel | Mão | 90% gravel, 10% flint |
| Leaves (carvalho) | Mão | 1 sapling em 1/16; maçã 1/24 só do carvalho; tesoura corta a folha |
| Glass | Mão | Nenhum item |
| Clay | Mão | 4 clay balls (viram tijolo no forno) |
| Snow layer | Mão | 1 snowball |
| Snow block | Mão | 4 snowballs |
| Ice | Mão | Derrete em água, sem drop |
| Cobweb | Espada | 1 string; à mão, nada |
| Tall grass | Mão | 1 semente em 1/8; senão, nada |
| Dead bush | Mão | 0–2 sticks |

Os drops probabilísticos são determinísticos por mundo, posição e estado do
mundo para manter o jogo reproduzível e evitar estado de RNG adicional no save.
O inventário cheio ainda impede uma quebra que exigiria guardar um drop; blocos
sem drop podem ser removidos mesmo sem espaço.

Ferramentas de ouro (12x, 33 usos) completam os cinco tiers, mas **colhem
como madeira**: picareta de ouro não tira ferro, ouro, diamante, redstone nem
obsidiana. Pá acelera soul sand (não arenito, que é de picareta). Só uma
picareta colhe a família da pedra; machado ou pá quebram pedra no ritmo sem
colheita (x5) e não deixam pedregulho.

A velocidade segue a dureza do Beta (`game_block_hardness`) e a lista de
eficácia da picareta da era: pedra, pedregulho (e musgoso), lajes, arenito,
minérios de carvão/ferro/ouro/diamante/lápis, blocos de ferro/ouro/diamante/
lápis, gelo e netherrack ganham o divisor do tier (madeira 2, pedra 4, ferro
6, diamante 8, ouro 12); o resto quebra a `dureza x 1,5` com a ferramenta que
colhe e `dureza x 5` sem ela.

## Lacunas

A mineração é progressiva (`dureza × 1,5 / velocidade` com a ferramenta
certa, `×5` sem ela, overlay de 10 cracks), mas sem variação de ritmo por
golpe além do tick de cavar. Gravel e leaves não são
entidades de item no chão; seus resultados entram diretamente no inventário.
Flint está armazenado e visível como material, e flint-and-steel existe como
item (1 silex + 1 ferro): acende fogo no bloco mirado e portais do Nether,
e detona TNT com pavio de 4 s (prova em `tests/test_tnt.c`).

## Referências históricas e confiança

- [`ItemPickaxe.java` no mc-dev](https://github.com/MadMockers/mc-dev/blob/master/net/minecraft/server/ItemPickaxe.java)
  contém a checagem de nível de colheita separada da lista de blocos acelerados.
- [`BlockRedstoneOre.java`](https://github.com/MadMockers/mc-dev/blob/master/net/minecraft/server/BlockRedstoneOre.java)
  define o drop de 4–5 dust e os estados aceso/apagado.
- [`BlockGravel.java`](https://github.com/MadMockers/mc-dev/blob/master/net/minecraft/server/BlockGravel.java)
  usa chance de 1 em 10 para flint.
- [`BlockLeaves.java`](https://github.com/MadMockers/mc-dev/blob/master/net/minecraft/server/BlockLeaves.java)
  usa chance de 1 em 16 para uma muda.
- [Histórico de versões Beta — Lapis](https://jumpacraft.wordpress.com/beta-version-history/)
  registra a quantidade de 4–8 lapis desde Beta 1.2_02.

O código consultado é uma árvore antiga de fonte decompilada e não está fixado
por tag na Beta 1.7.3. Estas regras coincidem com a era, mas a confirmação
forense exata requer executar ou inspecionar um cliente Beta 1.7.3 específico.

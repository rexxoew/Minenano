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
| Redstone ore aceso/apagado | Picareta de ferro | 4–5 redstone dust |
| Diamond ore | Picareta de ferro | 1 diamond |
| Obsidian | Picareta de diamante | 1 obsidian |
| Grass block | Mão | 1 dirt |
| Gravel | Mão | 90% gravel, 10% flint |
| Leaves | Mão | 1 sapling em 1/16 das quebras; caso contrário, nenhum item |
| Glass | Mão | Nenhum item |

Os drops probabilísticos são determinísticos por mundo, posição e estado do
mundo para manter o jogo reproduzível e evitar estado de RNG adicional no save.
O inventário cheio ainda impede uma quebra que exigiria guardar um drop; blocos
sem drop podem ser removidos mesmo sem espaço.

## Lacunas

A mineração ainda é instantânea com repetição do gatilho, sem tempos Beta por
material/ferramenta. Picaretas têm durabilidade e elegibilidade de drop, mas
machados, pás, enxadas, espadas, tesouras e seus bônus ainda faltam. Redstone
não reproduz a quebra anomalamente lenta da Beta. Gravel e leaves não são
entidades de item no chão; seus resultados entram diretamente no inventário.
Flint está armazenado e visível como material, mas flint-and-steel e crafting
de ignição ainda não existem.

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

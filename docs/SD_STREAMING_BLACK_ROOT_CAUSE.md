# SD streaming: causa raiz do pixel preto

Status: **reproduzido, explicado e corrigido no host; aguardando recaptura no RG Nano.**

## Reprodução e A/B

`tests/streaming_black_ab.c` roda a mesma rota determinística na seed
`0x51ed2701`, começando em `(432.50, 68.62, 432.50)`, com yaw `0`, pitch
`-0.18`, quatro direções e 1.300 frames por direção. Os dois braços partem do
mesmo estado; a única diferença é scheduler OFF/ON.

Antes da correção, o frame 272 mostrou 9 pixels pretos, bbox `(89,11)..(99,17)`.
Os mapas de fonte/landing registraram os nove como `LOD_SOURCE_LOD1`, bloco 5
(`BLOCK_LEAVES`), seção 4, chunk `(31,26)`, em LOD1 `COMPLETE` com cursor
`256/16`. A coluna LOD0 estava `OUTSIDE`, que é o handoff esperado nessa
distância. O modo magenta para `BLOCK_UNLOADED` não marcou nenhum dos pixels; a
variante sem void darkening também não mudou nenhum. Portanto, nem chunk LOD1
desconhecido, nem haze, nem void fog produziram o preto deste reproducer.

## Cadeia causal confirmada

O pixel `(93,11)` atingiu o coarse cell `(496,78,418)`, face `0/+1`, a distância
`36.8114`. `tile_for_block()` selecionou o tile 6 de folhas e a UV `(8,1)`.
Nesse texel o PAM contém RGB preto com alpha `0`. O caminho de ray casting do
LOD1 parava no primeiro ID diferente de ar, sem ler alpha; `shade_hit()` então
usava o RGB preto. A medição de shading registrou `void=0`, cor antes/depois
`#000000` e haze preta contada como zero.

Isso distingue o evento de um buraco de residency: o chunk LOD1 estava completo
e o bloco era uma folha válida, mas o texel exato visto pelo ray era
transparente.

## Correção

O DDA LOD1 agora calcula UV da face de entrada no mesmo ponto de ray usado para
shading. Para blocos cutout em um atlas RGBA, alpha menor que 128 deixa a célula
transparente e a caminhada continua para a próxima célula. Texels opacos e
atlases RGB mantêm o comportamento anterior. O oráculo da geometria do teste
agora compara contra o primeiro texel opaco, em vez de tratar qualquer ID de
cutout como uma superfície sólida.

## Resultado depois do fix

- Scheduler OFF: 5.200 frames, 0 frames pretos, 0 no máximo, 7 shifts, 162
  frames de loading.
- Scheduler ON: 5.200 frames, 0 frames pretos, 0 no máximo, 7 shifts, 162
  frames de loading.
- 8/8 capturas correspondentes entre scheduler OFF/ON byte-idênticas.
- No pixel de prova, a caminhada atravessou a folha e terminou depois em
  `BLOCK_UNLOADED` a 43.4591 blocos; a cor ficou `#e5ecef`, sem preto.
- `tests/run.ps1` fast gate: PASS, incluindo smoke do renderer 240×240,
  equivalência da banda LOD0 e sweep de 6.007 hits sólidos do LOD1.
- O reproducer virou gate permanente: `tests/streaming_black_ab.c` roda no
  `run.ps1` fast (canário de 400 frames/leg, que inclui o frame 272), no
  `-Deep` (rota completa de 1.300 frames/leg) e no `run.sh`; sai com código 1
  se qualquer braço renderizar pixel preto.

O primeiro reproducer existia com scheduler OFF e ON, então o scheduler não é a
origem. O fix removeu os pixels pretos nos dois braços. Não houve nova captura
do hardware depois do fix; o histórico do RG Nano continua sendo o relato do
usuário (12 FPS, frame ~81 ms, RAM ~4668 KB, stall 193, máximo READ 13 ms).
Essa limitação permanece aberta para a decisão final de adoção.

Logs de diagnóstico host: `build/tests/streaming-black-root.log` (antes) e
`build/tests/streaming-black-afterfix.log` (depois). As capturas de rota ficam
em `build/tests/streaming-black-ab/`.

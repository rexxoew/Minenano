# SD streaming: investigação das áreas pretas

Status: **causa confirmada no reproducer host e corrigida.** O detalhe causal,
o fix e o A/B posterior estão em
[`SD_STREAMING_BLACK_ROOT_CAUSE.md`](SD_STREAMING_BLACK_ROOT_CAUSE.md). Ainda
falta recapturar o mesmo cenário no RG Nano; o relato do device não veio com
frame ou mapa por pixel.

## Resultado posterior à auditoria inicial

A rota fixa encontrou 9 pixels pretos no frame 272 com scheduler OFF e ON. O
pixel veio de um texel transparente da folha de folhas do atlas, retornado como
hit opaco pelo DDA LOD1; não veio de `BLOCK_UNLOADED` nem do escurecimento da
haze. O mesmo caminho foi corrigido para atravessar texels alpha-zero. Depois
do fix, a rota teve **0 frames pretos em 5.200 frames por braço**, e as oito
capturas em comum ficaram byte-idênticas entre scheduler OFF e ON.

O restante deste arquivo registra a auditoria inicial, anterior à reprodução
determinística; suas conclusões provisórias foram substituídas pelo relatório
de causa raiz acima.

## Relato e limites da evidência

No teste relatado no RG Nano, o scheduler reduziu bastante as pausas durante a
exploração. Também foram vistas áreas pretas temporárias à frente. Os dados
informados foram FPS 12, frame médio de 81 ms, RAM 4668 KB, contador de stalls
193, I/O da janela em 0.0/0.0/0.0 ms e máximo acumulado de READ em 13 ms.
O zero da janela não significa que não houve I/O: o máximo é acumulado.

Não há screenshot, vídeo nem mapa por pixel desse evento nesta árvore. Assim,
não é possível afirmar que a mancha observada veio do renderer, do LOD ou do
framebuffer; também não há uma comparação visual scheduler ON/OFF da mesma
rota. O texto colado informa o resultado do device, não inclui a captura.

## Caminho auditado

### Colunas LOD0 e leituras de região

- `world_stream_step()` só muda uma coluna para `WORLD_CHUNK_READY` depois de
  carregar/gerar as oito seções. A chamada de leitura com erro marca erro; não
  converte falha em AIR (`src/game/world.c`, `load_one_section()` e
  `world_stream_step()`).
- `world_get_block()` e `world_resolve_column()` aceitam apenas colunas
  `WORLD_CHUNK_READY` (`src/game/world.c`, perto das linhas 936 e 1064).
  Portanto, uma coluna `LOADING` ou uma seção parcialmente carregada não é
  publicada ao DDA do renderer.
- Um shift limpa/reclassifica os slots fora do novo window e reinicia o cursor
  ativo (`src/game/world.c`, `world_request_window()`). A preempção do
  scheduler abandona escrita parcial, não leitura. As escritas parciais não
  atualizam o índice publicado do MNR2; uma leitura posterior continua vendo
  a versão indexada anterior ou uma coluna ausente.
- Não encontrei caminho que trate `WORLD_ACCESS_UNLOADED` como um ID de bloco
  AIR no acesso LOD0. O renderer entrega a fronteira ao LOD1.

### LOD1 e cor preta

- LOD1 também não publica geração parcial. `lod1_probe()` devolve
  `LOD1_UNKNOWN` para chunks `REQUESTED` ou `GENERATING`; o comentário do
  contrato está em `src/game/lod.h` e a verificação em `src/game/lod.c`, linha
  aproximada 519.
- O renderer traduz `LOD1_UNKNOWN` para `BLOCK_UNLOADED`/haze, não para um
  bloco preto (`src/renderer/voxel_renderer.c`, perto das linhas 2705–2726).
- O caminho `shade_hit()` para `BLOCK_UNLOADED` usa céu acima do horizonte e
  haze abaixo dele. Depois aplica `void_factor(hit_by)`, que mistura a cor em
  direção a preto quando `hit_by < 16` (`src/renderer/voxel_renderer.c`, perto
  das linhas 4785 e 5208–5256). Portanto, um **cache miss LOD1 em baixa altura**
  pode produzir uma região quase preta ou preta sem expor uma seção LOD0
  parcial.
- Há um mecanismo que pode deixar essa fronteira crescer durante exploração:
  `game_load_progress()` retorna logo que o world streamer tem trabalho; quando
  o mundo está idle, só chama `game_step_lod()` se `!game->moving` e
  `!game->stream_conserve` (`src/game/game.c`, perto das linhas 1259–1300).
  `game_update()` marca movimento quando há input de translação, inclusive
  durante frames bloqueados na borda (`src/game/game.c`, perto das linhas
  3368–3396). O próprio comentário do código diz que o jogador pode ultrapassar
  o preenchimento LOD.

## Hipótese da auditoria inicial, superada pela rota host

A melhor hipótese sustentada pelo código é uma **lacuna temporária de LOD1** na
fronteira que o movimento alcança antes do cache terminar. O scheduler reduziu
os bloqueios reportados pelo usuário; isso pode permitir que a mesma duração de
exploração alcance mais fronteira enquanto o preenchimento LOD1 está suspenso.
Quando um ray encontra um chunk LOD1 não publicado, recebe haze; rays abaixo de
Y=16 têm essa haze escurecida em direção a preto pelo void fog.

Essa hipótese explica como estado desconhecido pode desenhar pixels escuros,
mas não prova que foi o estado observado. Em particular, o render só fica
totalmente preto quando a contribuição de `void_factor()` chega a 1 (Y=0); em
alturas maiores que 0 e menores que 16 ele apenas escurece. Se a captura mostrar
áreas pretas em outra altura, este mecanismo não basta e a investigação deve
seguir a origem do pixel.

## Evidência disponível na auditoria inicial

- Os executáveis host já presentes `build/tests/test_world.exe` e
  `build/tests/test_region_store.exe` passaram. Como os executáveis já estavam
  compilados, isso não equivale a recompilar o estado atual das fontes.
- `build/tests/test_streaming_order.exe` passou: seis ordens de streaming
  produziram hashes iguais e 0 pixels diferentes no frame final. Esse teste
  verifica estado final, não os frames transitórios durante a caminhada.
- `tests/run.ps1` não pôde executar seu gate/rebuild: falhou na linha 13 porque
  `zig` não está disponível no PATH deste ambiente.
- Nenhuma captura frame-a-frame, pixel diff transitório ou A/B visual
  scheduler OFF/ON foi obtido nesta sessão. Nenhum fix visual foi feito.

## Instrumentação necessária para fechar a causa

Na primeira frame com pixels escuros, ativar os mapas existentes
`voxel_renderer_set_source_map(1)` e
`voxel_renderer_set_landing_map(1)`. Para cada pixel escuro e seus vizinhos,
salvar:

- frame e coordenada de tela;
- cor RGB final, `LOD_SOURCE_HAZE`/`LOD_SOURCE_LOD0`/`LOD_SOURCE_LOD1`;
- bloco, distância e coordenada de célula do landing map;
- estado e cursor do chunk LOD1 que contém a célula;
- coordenadas de mundo, chunk e seção;
- estado/residência da coluna LOD0;
- fase do scheduler e contagens de leitura pendente.

Executar uma rota fixa com caminhada rápida, reversões e cruzamentos de chunk e
região em ambas as configurações. Salvar frames em toda transição de window e
quando o contador de pixels escuros aumentar. Comparar black/dark pixel count,
bounding boxes, duração em frames e imagens completas. O teste deve classificar
se o pixel vem de LOD UNKNOWN abaixo de Y=16; só então essa hipótese fica
confirmada. Se o pixel vier de LOD0 sólido, repetir a análise com o bloco,
material, iluminação e coordenada do landing map.

## Decisão de correção da auditoria inicial

Não apliquei fade, fog ou cor temporária para mascarar o resultado. Também não
alterei o scheduler: falta a captura que liga o scheduler à origem visual. Se a
telemetria confirmar LOD UNKNOWN/void fog, a correção deve atacar a publicação
ou prioridade do dado LOD que falta, com medição de custo no RG Nano. Se a
origem apontar LOD0, framebuffer ou outro fallback, corrigir somente esse
caminho e preservar a comparação de pixels antes/depois.

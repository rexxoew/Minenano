# Minenano: mundo Legacy em chunks e atualização visual

**Status:** desenho aprovado para planejamento em 2026-09-24; implementação aguarda revisão e escolha do método de execução dos planos.

## Objetivo

Corrigir a recuperação do jogador quando um save o deixa preso no terreno,
melhorar o feedback de mineração e preparar o Minenano para um mundo finito de
864×864×128 blocos. O mundo deve caber na memória do RG Nano carregando somente
chunks próximos, enquanto regiões no microSD guardam o progresso persistente.
Depois que essa base estiver estável, acrescentar biomas, relevo, cavernas e
estruturas geradas deterministicamente.

O visual deve continuar sendo uma interpretação original da estética voxel da
Beta 1.7.3. As referências servem para composição e paleta; nenhum asset ou
textura proprietária será copiado.

## Estado atual observado

- `game.h` define um mundo fixo 128×48×128. `game_alloc` reserva um array de
  blocos e outro de metadados, e game/render acessam esses arrays diretamente.
- O save v12 já codifica os dados em unidades 16×16×16 com RLE, mas serializa o
  mundo inteiro; isso não é streaming.
- Mundo novo usa `find_spawn` para procurar uma coluna seca e aberta. No início
  do programa, porém, um save existente é carregado primeiro. `game_load`
  valida limites numéricos da posição, mas não verifica colisão nem suporte do
  jogador. Um save com posição presa pode, portanto, reabrir preso.
- A mineração já tem dez estágios de rachaduras no atlas (tiles 112–121), mas
  ainda não há partículas cosméticas de quebra.
- O renderer atual é um raycaster DDA de software, não um renderer de meshes.
  O código já tem alpha cutout para folhas/plantas, AO barato por face, mistura
  de água, atlas RGBA e o ciclo céu/sol/lua/nuvens. A nova fase deve aperfeiçoar
  esses recursos onde a captura mostrar necessidade, sem criar cópias paralelas
  deles.
- `MEMORY.md` contabiliza o array de blocos, mas o código atual também reserva
  um array de metadados de 768 KiB; o orçamento deve ser recalculado a partir
  das duas alocações antes de escolher o cache final.
- Manter um mundo inteiro 864×128×864 exigiria cerca de 182 MiB só para esses
  dois arrays, antes do processo, renderer e sistema operacional; streaming é
  requisito, não uma otimização opcional.

## Decisões aprovadas

1. Mundo finito com dimensões horizontais 864×864 e altura 128.
2. Chunks horizontais de 16×16 colunas, cada um com oito seções verticais de
   16×16×16. São 54×54, ou 2.916 colunas de chunk.
3. Regiões de 16×16 colunas de chunk. O mapa ocupa até 4×4 arquivos de região;
   as posições fora da borda nas regiões finais ficam inválidas.
4. Novo formato de save **MNR2**, sem migração automática dos saves v12.
   Arquivos antigos permanecem intactos; a primeira inicialização sem MNR2
   cria um mundo novo e informa que o save legado não foi importado.
5. Não ampliar o catálogo de receitas antes de provar o ciclo essencial de
   mineração, coleta, ferramenta, crafting e sobrevivência. Reutilizar os
   sistemas que já existem e completar suas lacunas.
6. Streaming e persistência vêm antes de preencher o mapa com novas estruturas.

## Arquitetura de mundo e cache

Adicionar uma camada de mundo/chunks entre jogo, renderer e armazenamento. A
simulação e o raycaster consultam blocos por coordenadas globais por meio de
acessores de mundo; nenhum deles indexa um array do mapa inteiro. Escritas de
bloco marcam o chunk correspondente como `DIRTY`.

Cada coluna de chunk carregada contém 32.768 IDs de bloco e 32.768 bytes de
metadados, cerca de 64 KiB antes dos cabeçalhos. O cache começa com janela 5×5
(cerca de 1,56 MiB de dados) e tem teto 7×7 (cerca de 3,06 MiB), além de um
buffer temporário de carga/salvamento. O limite é fixo e verificável; a
distância de renderização pode escolher a janela menor ou maior. Não aumentar
para 7×7 apenas com base em FPS de desktop: medir no RG Nano quando disponível.
O cache nunca materializa o mapa todo.

Chunks que saem da janela só podem ter seu slot reutilizado depois que suas
alterações forem gravadas com sucesso. Se a gravação falhar, o chunk permanece
residente, continua `DIRTY` e o jogo mostra um erro de armazenamento. Uma borda
ainda não carregada não pode ser minerada, atravessada ou confundida com ar.

O cache usa um pool contíguo de slots de tamanho escolhido no startup: 25 colunas
para 5×5 ou 49 para 7×7. Isso evita `malloc/free` por movimento e fragmentação;
um slot só representa um chunk enquanto está atribuído, e pode ser reutilizado
após flush bem-sucedido. O default é 5×5. A configuração 7×7 fica experimental
e desativada até passar benchmark no RG Nano; depois, a distância de render pode
solicitá-la dentro do teto de 4 MiB para pool mais scratch. AUTO não amplia o
cache com medições de desktop.

O primeiro conjunto de chunks é carregado sob a tela de inicialização. Durante
a exploração, uma fila de streaming prioriza os chunks da próxima direção de
movimento e executa trabalho incremental no loop principal. A janela ativa não
avança até os chunks necessários estarem prontos; se o jogador alcançar uma
borda ainda em carregamento, o movimento espera e a tela mostra um indicador de
carregamento. Não usar uma thread concorrente nesta fase.

Leituras, geração, compressão e gravação de seções usam a mesma fila incremental.
Uma chamada do loop principal lê, gera ou grava no máximo uma seção 16³; a
publicação do índice e a compactação também avançam em passos separados. Save
manual e autosave exibem estado de progresso enquanto o jogo continua
renderizando; no pedido de saída, o programa drena a fila antes de encerrar.

O renderer continua consultando blocos pelo raycaster. Não implementar mesh
cache nesta etapa: não existe pipeline de mesh no código atual, e um novo cache
visual só entra se o perfil no aparelho provar que o DDA precisa dele.

## Arquivos MNR2

Usar o diretório configurado por `MINENANO_SAVE_DIR` e separar os dados globais
dos blocos. `world.dat` começa com magic/version MNR2; cada região usa seu
próprio magic/version e coordenadas:

```text
world.dat
r.0.0.mnr
r.0.1.mnr
...
```

`world.dat` registra formato, dimensões, seed, versão do gerador, posição e
estado do jogador, tempo do mundo, inventário, ferramentas e o pool limitado de
drops que já existe no jogo. Preferências continuam no arquivo separado atual.
Dados de fornalhas ficam nos registros dos chunks onde estão localizadas;
referências a blocos guardam coordenadas globais, não índices do array antigo.

Cada `r.<x>.<z>.mnr` cobre 16×16 colunas de chunk e possui cabeçalho e índice
compacto. Cada entrada tem dois slots alternados com geração, offset de 64 bits,
tamanho, flags, checksum do registro e checksum da entrada. O leitor usa o slot
válido de maior geração; assim, uma escrita interrompida no índice deixa a
entrada anterior disponível. Os dados de bloco/metadados usam o RLE atual por
seção, com fallback para conteúdo bruto quando a compressão aumenta o tamanho.

Atualização de chunk não reescreve a região inteira: anexar o novo registro,
sincronizar os dados e então escrever/sincronizar o slot inativo do índice.
Regiões acumulam registros antigos; compactá-las por arquivo temporário e
substituição atômica quando registros obsoletos ocuparem mais da metade do
arquivo. Validar e sincronizar arquivos antes da substituição, seguindo as
rotinas duráveis já usadas pelo projeto.

Autosave grava somente chunks `DIRTY` e depois o estado global. Save manual e
saída normal flusham todos os chunks modificados antes de atualizar `world.dat`.
Quebrar/colocar um bloco só altera RAM e a marca `DIRTY`, nunca dispara escrita
imediata no microSD. Falha de leitura/checksum não substitui silenciosamente um
chunk corrompido por terreno gerado.

Toda gravação ocorre pela fila incremental: o estado global só é publicado
depois de todos os chunks solicitados ficarem duráveis. Falha mantém os chunks
residentes e `DIRTY`; saída normal aguarda o resultado ou mostra erro em vez de
descartar alterações.

Fornalhas e outras entidades ligadas a blocos deixam de depender de índice em
um array global; devem guardar coordenadas globais e persistir junto do chunk.
O pool limitado de drops permanece no `world.dat`, com coordenadas globais; a
física de um drop fica suspensa enquanto sua coluna está descarregada e retoma
quando ela volta ao cache.

## Geração determinística, biomas e estruturas

Gerar cada coluna de chunk sob demanda a partir da seed, versão do gerador e
coordenadas globais. A função de altura/noise precisa receber coordenadas
globais para que bordas entre chunks sejam contínuas. O primeiro conjunto de
biomas deve ser pequeno e legível na tela 240×240 (por exemplo: planície,
floresta, deserto e taiga), com paleta, cobertura vegetal e distribuição de
árvores coerentes. Montanhas, vales, praias e cavernas precisam respeitar a
altura 128 sem criar costuras na borda dos chunks.

Torres e pequenas vilas são originais e determinísticas por seed. Um chunk
gerado consulta candidatos próximos para estruturas que cruzam sua borda; um
chunk salvo com edições do jogador prevalece sobre a geração. Começar por
estruturas pequenas e raras. Só ampliar tamanho/quantidade depois de medir tempo
de geração e navegação.

## Spawn e mineração

Após gerar ou carregar o mundo, validar o corpo inteiro do jogador contra os
blocos sólidos e verificar o suporte dos pés. Posição salva válida é mantida.
Se estiver presa ou sem suporte seguro, procurar uma coluna livre perto da
posição anterior; se não houver, usar a busca determinística de spawn. A
recuperação preserva seed, blocos, inventário e entidades. A mesma validação
serve para respawn.

Redesenhar os estágios existentes de rachadura para formar fissuras pixeladas
progressivas, de leitura clara na textura 16×16 e com cobertura que aumenta
até o estágio final. Ao completar uma quebra válida, criar uma pequena rajada
de fragmentos quadrados com cores amostradas da textura original do bloco. Usar
pool fixo, sem heap, duração curta e oclusão pelo mundo; partículas não afetam
colisão, drops nem saves. O pool/quantidade deve ter teto explícito e custo
medido no renderer a 240×240.

## Sequência de entrega

1. **Correção e feedback:** spawn pós-load/respawn; rachaduras e partículas;
   inspeção de captura 240×240 e build ARM/OPK.
2. **Fundação MNR2:** API de mundo, cache limitado, regiões, flush de dirty,
   encerramento seguro, criação de mundo e travessia entre chunks; preservar
   arquivos v12 sem importá-los.
3. **Conteúdo:** gerador de terreno com 128 de altura, biomas, cavernas/montanhas
   e árvores determinísticas; depois torres e vilas pequenas.
4. **Ajuste visual/performance:** rever texturas originais, folhas/água/AO
   existentes, iluminação/fog/sky e limites de cache após screenshots e perfil.

## Não objetivos desta fase

- Mundo infinito; o limite horizontal é 864×864.
- Carregar todos os chunks ou gerar o mundo inteiro no início.
- Mesh cache, GPU/OpenGL, novos requisitos de SDL ou outra biblioteca pesada.
- Importar os saves antigos, copiar assets/texturas do Minecraft ou implementar
  dezenas de receitas antes do loop principal.
- Alegar FPS/RAM reais no RG Nano sem medição no aparelho.

## Critérios de aceitação

- Spawn novo, save carregado válido e save carregado com jogador preso resultam
  em corpo livre, pés apoiados e preservação do progresso salvo.
- Rachaduras progridem sem cobrir a face cedo demais; a quebra bem-sucedida
  gera fragmentos com aparência do bloco, enquanto tentativa inválida não gera
  drops ou partículas de quebra.
- Um mundo novo registra 864×864×128 e seed/versionamento do gerador sem
  alocar arrays para o mapa inteiro. A memória de chunks respeita o teto
  configurado para 5×5/7×7.
- Caminhar em ambas direções através de bordas de chunk/região, salvar, fechar
  e voltar preserva blocos editados, metadados, fornalhas e drops persistentes;
  drops em colunas descarregadas não atualizam a física até serem recarregados.
- Chunks não editados são reproduzíveis pela mesma seed e versão do gerador;
  bordas de terreno, árvores e estruturas não apresentam costuras nem duplicatas.
- Gravação incompleta/corrompida não apaga a última entrada íntegra, e uma
  falha do microSD não limpa a flag `DIRTY` nem descarta o chunk da RAM.
- Capturas determinísticas validam blocos/texturas/efeitos em 240×240; perfil
  host acompanha o tempo de geração, leitura/gravação e custo de frame. O
  resultado do RG Nano permanece pendente até execução no aparelho.

## Inicialização sem MNR2

Se existir somente um save v12, não tentar carregá-lo nem removê-lo. Criar um
novo `world.dat`/conjunto de regiões MNR2 e mostrar uma mensagem breve que o
save antigo foi mantido, mas não é importado. Uma ferramenta de importação de
save antigo fica fora desta fase.

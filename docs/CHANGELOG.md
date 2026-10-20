# Changelog

## Tabela de conformidade Beta automatizada — F-14 (2026-10-20)

`tests/test_beta_compliance.c` (tier fast, sem hooks) imprime a cada execução o
ledger de conformidade contra a Beta 1.7.3: 14 linhas que travam **os dois**
números por linha — a referência Beta do estudo (§6 do `FEEL_OPPORTUNITIES.md`:
validar contra um cliente 1.7.3 exato, não o wiki moderno) e o valor Minenano
registrado quando a linha foi escrita. Qualquer deriva falha **nos dois
sentidos**: uma deviação nova quebra, e uma "correção" silenciosa também — a
linha precisa ser promovida a OK na tabela, que é a revisão que o ledger
força. O cluster +1 das cinco durabilidades e o baú 18/27 aparecem como
`DEVIATION (locked)`; raio do corpo e comida máxima ficam como `TRACK` (sem
referência Beta no estudo), e as linhas `OK` cobrem tesoura, vida, altura e
nível dos olhos.

Duas linhas são **medidas** em vez de lidas: `food` sobrevive a 4000 ticks de
sobrevivência sem drenar (a fome é da Beta 1.8), e seis zumbis mortos pelo
caminho real de swing (noite para o despawn diurno não reciclar o corpo,
criativo para um golpe por pressão) deixam penas — e só penas — no caminho de
loot de despacho (`game_update` → `mobs_player_attack` → `game_mob_drop`),
com snapshot por id de item antes e depois. A tabela sai com 6 conformes, 6
desvios aceitos, 2 sem referência e 0 falhas.

Registrado em `tests/run.ps1` e no espelho Linux `tests/run.sh` — que também
recebeu o `test_spawn_bias` da F-11 que não estava lá. Fast **59/59**, exit 0
via pipefail (40 s, `build/agent/test-fast-f14.log`).

## Frente 1 do relatório de feel: primeiro minuto, voz das ações e knockback (2026-10-20)

O lote de risco baixo do `docs/FEEL_OPPORTUNITIES.md` entrou inteiro, sem tocar
layout congelado:

- **Kit inicial 8 → 9 tábuas** (`game_new_world`): bancada (4) + gravetos (2)
  + picareta de madeira (3) fecham exatamente a cadeia, então a primeira árvore
  é escolha de onde construir e não passo obrigatório.
- **Quatro vozes novas** (`MINENANO_SOUND_EAT`, `DRINK`, `CHEST`, `DOOR`,
  anexadas ao enum, ids anteriores intactos): comer, beber (inclusive leite),
  abrir/fechar baú e porta deixam de reutilizar `PLACE`; baú e porta são
  posicionais, com atenuação por distância. Vocabulário: 30 → 34 eventos.
- **Knockback do jogador** (`game_damage_from_mob_at` + `knockback_x/z`
  aplicados em `game_update_movement`): ~0,5 bloco na direção oposta à fonte,
  mais um hop quando no chão, com a mesma colisão por eixo do andar. A fonte é
  o corpo hostil mais próximo para o caminho de contato e a posição do projétil
  para flechas e blast de ghast. Dano ambiental continua sem impulso, e o
  respawn limpa o que estiver em voo.
- **Dicas dos primeiros 60 s** (`game_update_hints`): quatro verbos na barra de
  toast existente, o primeiro a 3 s e depois um a cada 15 s (3/18/33/48 s), cada
  um pulado se o verbo já foi usado, e a turnê se aposenta ao fim da janela.
  Nenhum elemento novo de HUD; a captura 240×240 da dica mais longa está em
  `docs/images/feel-front1/hint-toast.png`.
- **O mundo agora abre ao lado de uma árvore, na grama** (`find_spawn`): a
  busca em anel passou a ter três respostas, nesta ordem — ao lado de um tronco
  (2..5 blocos, grama primeiro, areia depois), a grama mais próxima, e o antigo
  "grama ou areia". O rastreio de tronco para em 32 anéis
  (`SPAWN_SCAN_RINGS`), então um mundo que só oferece praia mantém a resposta
  da era em vez de varrer o mapa inteiro. Como a pose pode assentar longe do
  centro provisório, a janela de streaming passou a seguir a pose assentada
  antes de a jogabilidade começar (`settle_pose_after_window` devolve
  "mudou"), e o LOD2 — que nunca é salvo e poda contra a janela detalhada — é
  reancorado nesse ponto em vez de ficar centrado no palpite inicial.

Testes de host: `test_feel_pass` ganhou blocos de knockback (deslocamento,
direção, colisão, dano ambiental e respawn) e de dicas (ordem, skip por verbo,
janela); `test_audio` fixa contagem, ids e durações das quatro vozes;
`playtest_session` acompanha o kit de 9 tábuas e a cadeia de craft até a
picareta; `test_spawn_bias` é novo — três cenários construídos (árvore vence
areia próxima, grama vence areia, areia ainda é o fallback) mais um censo de
contrato sobre quatro seeds geradas. Três fixtures que assumiam "a pose fica
no centro do mapa" foram corrigidas para pedir a janela em que trabalham
(`test_survival_pass` limpa o bolsão em volta da pose, `test_lod_temporal`
pede o centro 26 antes de ler o terreno e `test_streaming_order` leva o braço
"radial" ao mesmo destino final dos outros). Fast 58/58 e Deep 77/77, ambos
exit 0 via pipefail (35 s e 158 s nesta máquina; logs
`build/agent/test-fast-f1e.log` e `build/agent/test-deep-f1e.log`). O aparelho RG Nano segue NOT VERIFIED — o custo das
quatro vozes extras no mixer não foi medido em hardware.

## Masmorras, mecânicas da era e OPK final do dia (2026-10-16)

Mescladas as sessões paralelas: **masmorras** com spawner, mobs e baú de loot
(gerador v11, `docs/DUNGEONS.md`) e **mecânicas** mais próximas do Beta
(pistão em cadeia, fogo, cama obstruída, esmagamento; o baú de 27 slots ficou
de fora com o motivo em `docs/MECHANICS_PASS.md`). `dist/minenano.opk` foi
reconstruído com tudo; mundos v10 salvos são recusados. Fast e deep passam na
árvore mesclada (76 execuções, 224 s no deep). O aparelho RG Nano segue NOT
VERIFIED.

## Masmorras com spawner, mobs e baú de loot (2026-10-16)

Masmorras da era no subsolo: sala de pedregulho (5x5 a 7x7 por dentro, com
manto de musgo no piso), spawner no centro e 1 ou 2 baús nas paredes, cavadas
na rocha junto de cavernas. O spawner gera zumbi, esqueleto ou aranha (um tipo
por spawner) em até 4 por vez, a cada 10–30 s, só com o jogador a até 16
blocos. O baú tem 8 rolagens de loot da era e persiste como os outros baús.
Gerador **v10 → v11**: mundos v10 salvos são recusados, como em todo bump.
Detalhes e números em `docs/DUNGEONS.md`.

## Mais sprites de item, botões unificados e OPK atualizado (2026-10-16)

59 sprites de item originais (armaduras, arco, isqueiro, carrinho, barco, maçã
dourada, corantes), ícones na fornalha e um único estilo de botão em todas as
telas de título. `dist/minenano.opk` foi reconstruído com a UI nova, as
texturas, os rostos dos mobs e o gerador de mundo v10 (mundos v9 salvos são
recusados, como em todo bump de terreno).

## UI estilo Xbox 360, texturas, ícones de item e rostos de mobs (2026-10-16)

**UI:** dicas de controle desenhadas como os botões (A verde, B vermelho,
X azul, Y amarelo, L/R/SEL e D-pad) em todas as telas. O craft foi refeito
com abas de categoria em ícone, lista rolável com ícones e ✓ de "dá para
fazer", e um cartão de detalhe com grade 3x3, slot de resultado, linhas
`tem/precisa` e o botão `A CRAFT`; o mapa de entrada não mudou. Inventário,
catálogo, hotbar, baú e dispensador ganharam ícones de 16 px (blocos como
cubos isométricos), contagem branca com sombra e barra de desgaste nas
ferramentas. A pausa e o menu principal ganharam destaques de alto contraste.

**Texturas:** novo `scripts/texture_painter.py` com painters no estilo
clássico para cerca de 50 tiles opacos (terra, pedra, pedregulho, cascalho,
minérios, troncos, tábuas, tijolo, blocos metálicos etc.). A bedrock ganhou
tile próprio.

**Itens:** 35 sprites 16x16 originais (`scripts/generate_item_sprites.py` →
`src/renderer/item_sprites.h`) para lingotes, gemas, pós, bolas, baldes,
comida e materiais.

**Mobs:** corrigido o mapeamento baricêntrico do rasterizador texturizado, que
cisalhava toda pele em diagonal. Os mobs ganharam rostos pintados (porco,
ovelha, zumbi, creeper, esqueleto, vaca, galinha, aranha e pigman), e as
cores ficaram mais fiéis: zumbi de camisa ciano e calça azul, vaca com
manchas e pigman rosado. Detalhes e a lista do que ainda falta estão em
`docs/UI_VISUAL_PASS.md`.

## Suíte de testes paralela + cama recusa com monstros perto (2026-10-16)

**Testes:** `tests/run.ps1` deixou de compilar e rodar o tier rápido um teste
por vez. Todo teste é declarado antes (`Add-Test`), e a suíte roda em fases:
objetos compartilhados em paralelo, arquivos `.a`, binários de teste em
paralelo (pulando os que já estão em dia) e execuções em paralelo — cada uma
na própria pasta `build/tests/par/<nome>` com um `MINENANO_SAVE_DIR` vazio
e próprio. A ordem segue as durações da execução anterior
(`build/tests/timings.json`, o mais longo primeiro), e os dois testes com
porteira de relógio (`mob3d_bench`, `test_calib`) rodam sozinhos no fim.
Medido neste host (12 núcleos): **fast 355 s → 60 s** (quente; ~93 s com
rebuild completo) e **deep ~580 s → 233–293 s**, com as mesmas checagens.
`-Jobs N` limita a concorrência.

**Cama:** como no Beta 1.7.3, dormir à noite é recusado com um hostil a até
8 blocos (5 acima/abaixo) — toast `MONSTERS NEARBY`; o spawn ainda vai para a
cama, só a noite não pula. Pigman (neutro) não conta. Novo
`mobs_hostile_near` em `mobs.c`; caso em `test_survival_pass`.

## Mobs vivos — temperamento, vozes, ovelhas tosquiáveis (2026-10-15)

Os mobs deixaram de ser um corpo genérico por espécie. **Comportamento:** cada
espécie tem ritmo próprio (passo, pausas, velocidade de giro — a vaca se
demora, a galinha dispara), o corpo vira suavemente em vez de estalar para a
nova direção, e um animal atingido **entra em pânico em zigue-zague** (não mais
em linha reta) levando junto os da mesma espécie a até 8 blocos. Mobs calmos
**viram a cabeça para o jogador** a até 6 blocos; porcos, vacas e ovelhas
**pastam** (cabeça baixa); a **galinha plana** ao cair e nunca se machuca; o
**slime anda pulando**. **Visual:** todo mob pisca **vermelho** ao levar dano
(passivos também), as pernas andam no ritmo da distância percorrida, cada
indivíduo tem um leve tom próprio e as ovelhas nascem com lã natural (branca,
cinzas, preta, marrom e, rara, rosa). **Tosquia:** tesoura numa ovelha dá 1-3
lãs (gasta a tesoura); a ovelha tosquiada mostra a pele e recupera a lã ao
pastar num bloco de grama (que vira terra). **Som:** dez vozes sintetizadas
novas — oinc, mugido, balido, cacarejo, gemido de zumbi, chocalho de esqueleto,
chiado de aranha, lamento de ghast, grunhido de pigman e o "plof" do slime ao
cair — usadas nas falas ociosas (cada corpo no seu ritmo, só a até 24 blocos,
creeper calado), no grito de dano e na morte, que agora solta uma nuvem cinza;
o antigo "o mob mais próximo geme a cada 7 s" saiu. Tudo é estado de sessão
(o formato de save não muda) e sem alocação por frame. Novo
`tests/test_mob_life.c` (tier rápido) cobre lãs, pânico/manada, flash, vozes,
giro, olhar, pastar/recrescer, planar, pulo do slime e passo por distância;
`test_survival_pass` ganhou a tosquia completa; `mob3d_scene` ganhou os shots
`herd`, `graze-look` e `hurt-flash`.

## Seleção de mundos — até 5 mundos, estilo Minecraft clássico (2026-10-15)

A tela inicial agora é **CONTINUE / SELECT WORLD / SETTINGS / QUIT**. CONTINUE
retoma o mundo jogado por último; SELECT WORLD abre a lista clássica com cinco
slots (nome e seed de cada mundo em texto escala 2, legível em 240x240):
**A** joga o mundo ou, num slot vazio, abre **CREATE WORLD**; **Y** apaga (com
tela de confirmação que começa em CANCEL); **B** volta. Na criação, a seed já
aparece antes de criar (A sorteia outra), o nome vem de uma lista de sugestões
(esquerda/direita) ou é digitado letra a letra no D-pad (cima/baixo troca a
letra, esquerda/direita move o cursor), e o **modo de jogo é escolhido por
mundo** (saiu do menu inicial). Cada mundo vive em `worldN/` dentro da pasta de
save com o par MNR2 intacto (`world.dat` + `r.*.mnr`, formato inalterado) e um
`slot.txt` pequeno (nome, seed, modo, ordem de último jogo); `minenano.cfg`
continua na raiz. **Migração sem perda:** um mundo antigo na raiz é movido para
o slot 1 no boot — regiões primeiro, `world.dat` por último, nunca
sobrescrevendo um arquivo — e uma migração interrompida retoma no mesmo slot.
Um slot criado e nunca salvo regenera pela seed; um `world.dat` corrompido
aparece como DAMAGED, recusa carregar e ainda pode ser apagado. Nenhuma
alocação por frame: a lista é um cache fixo em `Game`, atualizado só ao entrar
na tela ou depois de uma ação. Novo `tests/test_world_slots.c` (tier rápido do
`run.ps1`/`run.sh`, `MINENANO_SAVE_DIR` privado): criar/listar/selecionar/
apagar, migração completa e interrompida, e as telas dirigidas por
`game_update`; overlays `worlds`, `world-create`, `world-edit` e
`world-delete` no `render-preview.ps1`. `*.desktop` fixado em LF no
`.gitattributes` (um checkout com `autocrlf` empacotava CRLF e o launcher
recusava a entrada).

## Passe de mundo vivo — plantas, tempestades e mineração (2026-10-15)

- **Plantas crescem.** A muda caía das folhas mas nunca virava árvore, e a
  cana e o cacto nunca subiam: num mapa finito, a madeira acabava. Agora a
  muda (luz 9+, duas etapas na meta como na era) vira o carvalho do Beta —
  tronco 4–6, duas camadas largas com cantos no cara-ou-coroa, topo em cruz,
  e a grama sob o tronco vira terra; cana e cacto sobem um bloco por vez até
  3. A amostragem é por **segundo de jogo** (120 amostras/s no anel de 49×49
  em volta do jogador, ≈ uma visita por coluna a cada 20 s, o período do
  random tick da era), não por frame, então o ritmo no aparelho a 15 FPS é o
  mesmo do host a 60. **Farinha de osso** agora aduba: muda vira árvore na
  hora (gasta mesmo bloqueada, como na era), trigo amadurece e grama brota
  capim e flores em volta. Bug junto: com a opção LIGHTING desligada não
  havia volume de luz para ler e **o trigo nunca crescia**; plantas agora
  contam como iluminadas nesse caso. Prova: `tests/test_plant_growth.c`.
- **Tempestades de verdade (bug).** O raio rodava em um a cada três lotes
  adiados de **qualquer** chuva — ~6–7 raios por segundo a 60 FPS dentro de
  24 blocos —, então toda floresta em volta pegava fogo a cada garoa, e o
  trovão era um relógio fixo de 13 s sem raio nenhum. Agora cerca de um
  terço das chuvas é **tempestade** (estado próprio, como na era); só ela
  troveja, com um raio a cada 6–21 s, e cada raio **clareia o céu e o
  terreno** por 0,3 s (`voxel_sky_set_flash`, de noite ou de dia) com o
  estrondo vindo da direção do raio. Fogo de raio só em NORMAL/HARD, como o
  portão de dificuldade da era. Prova: `tests/test_storms.c`.
- **Mineração no ritmo do Beta.** Três erros que o jogador sente na mão:
  (1) a picareta só acelerava blocos com tier exigido, então
  **pedregulho, tijolo, laje, gelo, netherrack e blocos de minério levavam
  3,75 s com qualquer picareta** — agora vale a lista de eficácia da
  `ItemPickaxe` da era (pedregulho com picareta de pedra: 0,75 s);
  (2) a **picareta de ouro** (tier 5 no enum, acima do diamante) colhia
  obsidiana e diamante — agora colhe como madeira, e só uma picareta colhe a
  família da pedra (machado em pedra quebra devagar e não dá pedregulho);
  (3) a tabela de dureza voltou aos valores do Beta: netherrack 0,4,
  pedra luminosa 0,3, lã 0,8, bloco de neve 0,2, cacto 0,4, minérios 3,0,
  blocos de ferro/diamante e porta de ferro 5,0, pedregulho 2,0, TNT 0.
  Minério de redstone e obsidiana são colhidos mas sem bônus de picareta,
  como na era: 4,5 s com ferro (antes 17,5 s) e 15 s com diamante (antes
  1,9 s). Prova: `tests/test_mining_feel.c` e `tests/test_era_rules.c`.

## Passe de sensação clássica — som, câmera, física, dificuldade e voo (2026-10-15)

Primeiro lote da direção de produto "sentir como Minecraft clássico", atacando
o que o jogador percebe no primeiro minuto em vez de mais um subsistema.

- **Áudio de verdade (bug + mixer).** O driver abria `/dev/dsp` sem nenhum
  `ioctl`: o OSS assume 8 kHz, então toda voz de 16 kHz tocava **uma oitava
  abaixo e com o dobro da duração**. Agora o formato, os canais e a taxa são
  negociados (U8 ou S16, mono ou estéreo; qualquer taxa que o aparelho
  responda é honrada por um passo 16.16), os eventos alimentam um **mixer de
  8 vozes** (sobreposição em vez de fila; roubo da voz mais perto do fim;
  joelho suave acima de 96 contra clipping) e `minenano_audio_pump()` mantém
  ~100 ms na fila uma vez por frame. Passos e quebras por material viraram
  **ruído texturizado** (pedra = estalo granulado, madeira = baque oco, areia =
  chiado, folhagem = farfalhar) em vez de bipes tonais. **SOUND sai ON** (cfg
  v7; arquivos anteriores voltam ON porque o bit gravado descrevia o driver
  quebrado e o padrão desligado).
- **Aceleração de câmera.** A câmera vive em quatro botões digitais: uma taxa
  fixa era lenta para virar e grossa para mirar. Toque curto gira a 0,45×
  (~1,5° por frame, mira de bloco), segurar sobe em curva suave até 1,45× em
  0,45 s; inverter ou soltar recomeça. A média do primeiro meio segundo é a
  taxa antiga.
- **Física no ritmo do Beta.** Gravidade 13 / impulso 5,6 davam 0,88 s no ar e
  1,25 s para cair 10 blocos (flutuante). Agora gravidade 29, arrasto 0,4/s e
  impulso 8,6 reproduzem os três números da era a 60 Hz: pico 1,26 bloco,
  0,6 s no ar, 10 blocos em 0,9 s. O chão é procurado a partir do maior dos
  dois pés do passo, então uma queda perto da velocidade terminal (~1
  bloco/passo) nunca atravessa a laje ou o pilar que cruzou.
- **Dificuldade (Peaceful/Easy/Normal/Hard).** Opção global como na era, nos
  dois menus de configuração (cfg v7). PEACEFUL não gera hostis, apaga os
  vivos sem loot e regenera 1 de vida por segundo; EASY aplica `dano/3+1` e
  HARD `dano×3/2` a golpes, flechas, explosões de creeper e bolas de fogo
  (`game_damage_from_mob`); queda, lava, fogo, afogamento e TNT do próprio
  jogador nunca escalam.
- **Voo no Criativo.** Duplo toque de pulo (0,3 s) liga/desliga; pulo sobe e
  sneak desce a 6 blocos/s; cruzeiro 7,0 (9,0 correndo) — abaixo dos 10,9 da
  era de propósito, porque a janela 5×5 transmite uma seção por frame e um
  corpo mais rápido passaria o voo parado na borda de carregamento. Descer
  até o chão pousa; trocar para SURVIVAL derruba o corpo.
- **Tela de configurações inicial** ganhou cabeçalho próprio e linhas que se
  ajustam à altura, porque a décima linha (DIFFICULTY) subia o painel por
  cima do subtítulo.

Prova: `tests/test_feel_pass.c` (novo, tier rápido: pulo, queda com dano
exato, queda terminal sobre pilar, rampa da câmera, escala das quatro
dificuldades, regeneração/despawn do Peaceful, menu, voo completo) e o mixer
em `tests/test_audio.c` (voz única idêntica ao bake, volume, liberação de
voz, roubo com 3× o limite, faixa de 8 bits). Aparelho: **NOT VERIFIED** —
em especial se o firmware do RG Nano expõe `/dev/dsp` e quais ioctls aceita.

## MineNano Auto Debug Version — build autônoma de diagnóstico (2026-10-13, pré-release)

Build separada e OPK próprio (`dist/minenano-autodebug.opk`, entrada
`MineNano Auto Debug Version` no launcher, `Exec=minenano-autodebug`, ícone com
moldura âmbar): ao ser iniciada ela roda sozinha uma bateria de 13 cenários pelo
**caminho real do jogo** — `game_new_world`, `game_update` com palavras de
input, o streaming do `main.c` (1 seção + catch-up de 2 andando), inventário e
persistência via `game_save`/`game_load`/`game_set_block` —, mede ambiente,
frame time (intervalo real medido na fronteira do frame, com sim/stream/render
separados), holds, fila, idade, RSS e bytes residentes, tira screenshots em
marcos (≤24 cena + ≤6 evento, 1 por tag, PNG truecolour de blocos deflate
armazenados, ~173 KiB), escreve `REPORT.txt`/`SUMMARY.txt`/`summary.json`/
`environment.json`/`scenarios.csv`/`frames.csv`/`streaming.csv`/`memory.csv`/
`events.csv`/`traversals.csv`/`progress.txt`/`MANIFEST.txt` e termina sozinha.
**Isolamento provado, não prometido:** o sandbox é criado antes da primeira
resolução de `game_save_dir()` (que é lazy), `MINENANO_SAVE_DIR` aponta para
`<base>/MINENANO_AUTO_DEBUG/runs/<id>/world`, e uma guarda de caminho (namespace
+ prefixo da execução) é reavaliada a cada passo destrutivo — o
`tests/test_autodebug.c` planta um save de isca byte a byte e exige que ele
continue idêntico depois da bateria. Cenário 09 roda no root da própria
execução e em **cópias** em `fixtures/`: round trip real (esperando a coluna do
jogador ficar READY), 8/8 seções legíveis no arquivo que o jogo escreveu,
header corrompido→`CORRUPT`, registro ausente→`MISSING`, raiz impossível→
`IO_ERROR`, e o que um host não injeta (cartão cheio, montagem RO) como
`NOT VERIFIED`. Correções de instrumentação achadas por essa bateria: frame time
publicava o passo nominal (16,67 ms em todo frame), `UNEXPECTED ERRORS` contava
fixtures (532 → 0 reais), delta de telemetria estourava 2³² após um reload
(agora piso + `telemetry_resets`), orçamento contado só em ticks deixava o
cenário 09 girar, a fixture da volta de soak reaplicava a cada quadro, e as
capturas repetiam a mesma cena até esgotar os 24 espaços (agora 1 por tag e ≤6
por cenário). Gate de host em `tests/test_autodebug.c` (headless ~8 s, 51
checks; `--render` ~3 min) no tier Deep do `run.ps1`/`run.sh`. Build:
`build-autodebug.ps1`/`scripts/build-autodebug.sh`, empacote
`build-opk-autodebug.*`/`scripts/build-opk-autodebug.sh`, verificação
`verify-opk-autodebug.*`/`scripts/verify-opk-autodebug.sh` (que também falha se
`dist/minenano.opk` mudar de hash). Tudo atrás de `#ifdef MINENANO_AUTO_DEBUG`:
o binário ARM shipping reconstruído é **byte a byte idêntico** ao de antes das
mudanças (`7e8686f9…`) e não contém nenhum marcador de diagnóstico. Aparelho:
**NOT VERIFIED** (nenhuma medição física; inicialização do OPK, FPS, RSS, térmica
e extração do cartão seguem sem prova).

## Instrumentação, slide direcional e save de drops (2026-10-13, instrumentação)

Telemetria de baixo custo (contadores inteiros no mundo: passos, seções,
publicações, relights, erros por causa, latência pedido→pronto em passos,
idade da fila; holds/blocos do gate; anel p95 de 128 frames + linha de
streaming `LD/AGE/ERR` no overlay; overhead zero mensurável). Corpus
`tests/traverse_bench.c` (boot, eixos, diagonal, strafe, revisita, pressão,
entidades, inventário, combinado, soak, armazenamento) com CSV/JSON,
invariantes de segurança por frame e `scripts/compare_bench.py`
(PASS→FAIL com pisos anti-jitter). Achados com prova: slide destruía o
lado −x/−z (janela zerada + dirty perdido; agora 1 coluna em toda direção),
prefetch com viés travava a cauda (183 holds com janela cheia; agora
centrado no jogador, 0 holds), save recusava load com drop morto abaixo do
high-water (manifesto compacta vivos). Prova: benches A/B, `test_world`
direcional, `test_persistence` D/E, `test_fall_death_respawn`, fast/deep
verdes, ARM/OPK. Aparelho e QEMU: NOT VERIFIED.

## Recuperação de falha de streaming + pausas por fase (2026-10-13, P1)

Falha definitiva não cunha mais a janela: causa explícita (`GENERATE` /
`STORAGE_READ` / `STORAGE_WRITE`), coluna estacionada pulada pelo picker,
janela completa com buracos segurados pelo gate, `LOAD FAILED` distinto de
`LOADING`, retries limitados (3, mesmos buffers), `world_clear_error` e
despejo-e-retorno como recuperação, saída andando sem teleporte, save
honesto com dirty preservado. Pausas dissecadas por fase no host
(seção 0,26 ms sendo 96% geração; publicação 0,18; relight 0,08 em fase 2;
slice LOD ~6 ms já fora dos frames com movimento): holds são vazão, não
soluço — nenhuma mudança arquitetural sem número do aparelho (streaming
congelado por recomendação). Prova: `tests/test_stream_recovery.c` (6/6,
incluindo `r.0.1.mnr` corrompido de verdade) + fast/deep verdes + ARM/OPK.
Aparelho: NOT VERIFIED (procedimento em `docs/CHUNK_STREAMING_AUDIT.md`
§11).

## Contrato da transição de chunks — holds, sufocamento residente, Beta 1.7.3 (2026-10-13)

Caminhar para chunk não-pronto já segurava na borda (gate `loading_window`);
a auditoria P0 reproduziu os dois furos laterais e fechou ambos sem mudar o
streaming (1 seção 16³ por passo, janela 5×5, sem threads): o gate a pé agora
checa a pegada 2×2 atual + 2×2 de destino (diagonal nunca arrasta um canto
para o desconhecido); carrinho e barco seguram na borda não-pronta em vez de
avançar — barco rápido estourava (`shatter`) na parede fantasma; sufocamento
exige célula residente (olho no desconhecido não sangra mais). Queda segue
`ceil(fall - 3)` como a era; sem invencibilidade paliativa (precipício real
ainda cobra `ceil(6-3) = 3`). Prova: `tests/test_chunk_crossing.c` (17
verificações: eixos, diagonal, caindo, precipício, espera indefinida, falha
de geração, ida-e-volta, persistência da edição, bordas, sufocamento ±,
barco/carrinho) — falha sem cada guarda, verde com elas — mais fast (299 s)
e deep (593 s) inteiros verdes, ARMv7 e OPK verificados. Divergências
deliberadas vs Beta 1.7.3 (ausente = parede, não ar; sem void; `READY` único):
`docs/CHUNK_STREAMING_AUDIT.md`. Aparelho: NOT VERIFIED.

## Paridade Beta — 105 receitas, mobs, redstone e veículos (2026-10-09)

O maior lote de fidelidade desde a fundação: 25 receitas novas (ouro em
ferramentas, tijolo, neve, papel/açúcar/livro/tigela/ensopado/bolo/maçã
dourada, tintas, lã de corda, estante, tábuas de bétula/pinheiro, pistão e
pistão grudento, carrinho e barco), dano de espada/mão da era (2/5/7/9/11),
pão 5, porco cru 3 + cozido 8 no forno (mais argila→tijolo, tora→carvão,
cacto→corante, carvão vegetal como combustível), argila→4 bolas, neve→bolas,
gelo derrete, teia→cordão, grama→semente, arbusto→gravetos, maçã só de
carvalho, muda 1/16, queda com `ceil`, andar 4,3, respawn no spawn mundial,
porta de ferro que fecha, placas que sentem, repetidor clicável 1-4, fio com
níveis 0-15, bloco musical na borda, lava/fogo/cacto/sufocamento queimando,
nado segurado, escada, sneak (L+baixo), bolo por fatia, lã tingível,
bola de neve que empurra, aranha neutra de dia, spawn em anel 24-128 com
packs, creeper com defuse e perseguição acesa, fireball defletível, pigman
que perdoa, slimes de pântano que dividem, danos de contato da era, mobs que
flutuam, agricultura com luz/hidratação/pisoteio, chuva que apaga e trovoada
que incendeia, neve que acumula e congela, fonte 2x2, carrinhos e barcos
dirigíveis com trilho detector e casco que quebra. A mira voltou ao alcance
cheio na diagonal (o DDA quebrava antes de testar a célula de entrada).
Prova: suíte fast
inteira verde (catálogo 105, fundição, veículos e mobs novos). Aparelho: NOT
VERIFIED. Divergências deliberadas: sprint mantido, drops de ghast mantidos,
sem pesca/moedas de masmorra, lã tingida perde a cor ao quebrar (como lajes).

## Sensação Beta — dig-tick, splash, knockback, ambiente, HUD de ar/armadura (2026-10-09)

Lote de feel sem custo de frame e sem mecânica nova: cavar dureza agora
bate som a cada quatro lascas (a voz do material, na célula); entrar e sair
da água chapinha uma vez por borda; golpe desloca o sobrevivente 0,45 bloco
com pulinho (o morto fica onde caiu, o loot não anda); chuva chia a cada
0,9 s, o trovão ronca a cada 13 s e o mob mais próximo a até 12 blocos rosna
a cada 7 s — tudo com vozes existentes atenuadas por distância, nenhum
sample e nenhum enum novo; cabeça submersa mostra 10 bolhas drenando com
`air_timer`, armadura vestida mostra 4 placas douradas sobre os corações, e
a mão aprofunda o golpe com o `mining_progress`. Metais do atlas viraram
cubos com bevel e rebites e o TNT ganhou mottle (só bytes do atlas, 0 CPU
de frame). Prova: `test_mobs` (recuo + pulo no sobrevivente), probe
descartável (tick 0..3, bordas de splash, timers), gate fast inteiro verde.
Aparelho: NOT VERIFIED.

## TNT aceso + ouro fechando o catálogo — 80 receitas (2026-10-09)

O catálogo passou de 75 para 80 sem inserir nada no meio: as cinco linhas
entraram no fim da tabela e no fim do enum (as checagens de contagem do
build continuam valendo). O ouro fecha os quatro materiais de armadura da
era — elmo 5, peitoral 8, perneiras 7, botas 4, com defesa 2/5/3/1 e
durabilidade 77/112/105/91 — e o TNT traz o bloco que estava
colocável-mas-inerte desde o catálogo: pederneira acende o pavio de 4 s, a
explosão esburaca como a do creeper e encadeia o TNT vizinho em vez de
apagá-lo (a detonação removia o próprio bloco antes da varredura, sem o que
o chain reacendia o centro em loop). Prova: `test_recipe_catalog` (80
linhas) + `tests/test_tnt.c` (pavio, buraco, recusa sem segundo gasto,
cancelamento ao minerar e chain) — 42 verificações, 0 falhas — mais o gate
fast inteiro verde. Aparelho: NOT VERIFIED.

## Receitas de conclusão — armaduras, redstone e abóbora-lanterna (2026-10-09)

O catálogo passou de 65 para 75 receitas sem inserir nada no meio: as dez
linhas entraram no fim da tabela e no fim do enum (as duas checagens de
contagem do build continuam valendo). Couro e diamante ganharam o resto do
conjunto — elmo 5, perneiras 7, botas 4, a mesma geometria que o ferro já
usava — e os seis itens já existiam no rol com defesa e durabilidade
próprias, então receita e item fecharam juntos. Entraram mais quatro blocos
que o programa já implementa: dispensador (7 pedregulho + arco + pó),
repetidor (3 pedra + 2 tocha de redstone + pó, com o pó entre as tochas e a
pedra embaixo), trilho detector (6 ferro + placa de pedra + pó, ×6) e
abóbora-lanterna (abóbora sobre tocha); nada inerte, nada de bloco novo.
Toda a cadeia de ingredientes já era obtível no jogo (couro de vaca,
diamante de minério, arco, placa de pedra, tocha de redstone, abóbora do
mundo). Padrões e quantidades conferidos em referências publicadas
(DigMinecraft; Wiki Beta 1.5 para o trilho detector, onde a receita entrou).
Item 5 do roadmap — receitas restantes: fechado. Segue aberto, por depender
de item/valor novo: armadura de ouro (4 itens + durabilidade Beta),
TNT (bloco existe e não acende), bolo/livro/pintura (sem açúcar, papel ou
item). Prova: `test_recipe_catalog` — 75 linhas contra o snapshot, 7495
verificações, 0 falhas — mais o gate fast inteiro verde. Aparelho: NOT
VERIFIED.

## LOD2 ligado + LOD3/LOD4 derivadas + janela 7x7 (2026-10-09)

O fallback distante saiu do protótipo: streaming fatiado (16 fatias de
512 células por chunk), supressão da janela detalhada (prune, como o LOD1),
e LOD2 só no tempo ocioso do LOD1 (nunca mais de 1 fatia/frame — sem
regressão de streaming por construção). Derivação rápida só-alturas
(pedra/ar/água, sem oráculo): fatia indetectável no host (era 20 ms),
bytes provados idênticos ao caminho direto em 401408 células, silhueta
inalterada (só o que o fog satura). LOD3 (densa) e LOD4 (cantos) como
derivação pura + walker com orçamentos 64/16 atrás de switch default OFF
(medido 79,5k células/~350 ms na cena `far` por pixels que o fog satura —
vira reserva testada, não custo). Renderer default ON (harnesses sem cache
seguem byte-idênticos). Prova: `test_lod2` (fatia/prune/oráculo),
`test_lod34`, equivalência restart/early em 777600 raios, 0 mismatch,
`lod2_image` sem violações. Janela 7x7 como switch de compilação
(`MINENANO_WIDE_WINDOW`) + A/B em `docs/WINDOW77_AB_REPORT.md`: 49/49
residente, saves idênticos, prune 40/9; default segue 5x5 (o flip espera o
aparelho). Aparelho: NOT VERIFIED (frame +2 ms host na pior cena).

## Nether ligado — rede de portais, lágrima, barganha, fortalezas (2026-10-09)

Travessia virou rede: `PortalLink[16]` emparelha cada portal do overworld
com seu gêmeo (dedupe por célula, farthest-replace cheio, cauda
append-only no manifesto — sem bump de versão), a chegada adota um frame
aceso num raio de 16 antes de construir, e o pouso conta portal como
respirável (antes subia para o telhado do frame e a volta nunca
reacendia). Ghast larga 0-2 sulphur + 0-1 `ITEM_GHAST_TEAR` (nomeado,
estocável, come 6); pigman calmo troca 1 ouro em mão por 6 linhas de
pagamento (nunca ouro; irado não troca; `STATUS_BARTERED`); ouro entrou em
`game_item_is_hand_item`. `BLOCK_NETHER_BRICK` (Beta 112, tile 45, dureza
2.5, picareta de madeira) + ruínas de fortaleza em 1/8 dos chunks (deck,
muralhas, lampiões, pilares, pátio — só sobrescreve ar); geração v109→v110.
Prova: `tests/test_nether.c` (link registra/atualiza/reutiliza/adota/duplica,
barganha calma/irada, lágrima, ruína determinística, cauda com 2 links).
Aparelho: NOT VERIFIED.

## Áudio 16 kHz — vozes harmônicas + 3 eventos (2026-10-09)

`MINENANO_AUDIO_RATE` 8→16 kHz; o beeper quadrado virou síntese
determinística (tom harmônico com glide + ruído filtrado de seed fixo,
envelope sem clique), mesmos call sites e mesmo orçamento de vozes.
Vocabulário 17→20, pinado no `test_audio`: `SPLASH` (balde enche/derrama
água), `PORTAL` (chegada da travessia) e `FUSE` (pavio do creeper via
`MobFuseFn` novo no observer, posicional como `SHOOT`). Fills
compartilhados entre plataformas e verificados no host
(`MINENANO_TESTING`: durações, determinismo, bordas em 128, sem clip,
nunca silêncio). `.bss` ~46 KiB. `run.sh`: `test_audio`/`test_mobs`/
`test_farming` voltaram a linkar só o que exercem (`world_sim.c` chama
`game.c` e quebrava o link direto). Amostras gravadas seguem abertas;
aparelho: NOT VERIFIED.

## Lote catálogo — FUTURE_ADDITIONS zerado menos fora-de-escopo (2026-10-08)

Tudo do catalogo que nao era explicitamente fora de escopo (fome 1.8,
multiplayer, renderer GPU/SIMD, bebe/estacao, bau em donkey) foi feito,
medido ou avaliado com numero. Suite fast + Deep verdes, ARM + OPK
verificados (`4181a3cc`).

**Sobrevivencia (A)**
- **Bau duplo.** Dois baus lado a lado abrem 36 slots (18+18) + pool, mesmo
  cursor e mesmos verbos; cada metade persiste no proprio registro, quebrar
  uma metade guarda a outra.
- **Durabilidade de armadura.** Peca gasta 1 por golpe (tabela da era),
  quebra com aviso, troca preserva o restante sem fundir, persiste no save
  (append sem bump de versao).
- **Pederneira (flint-and-steel).** Item novo + receita (silex + ferro);
  acende fogo na mira (consome 1) e o gancho do portal (`try_portal_ignite`)
  para a etapa do Nether.
- **Repetidor como atraso.** 2 batches de atraso nas duas bordas, com
  contagem no meta; entrada le fontes e fios sustentados por outrem (sem
  latch), repetidores vizinhos nao contam.
- **Porta/pistao/dispenser.** Porta de madeira alterna na mao, ambas no fio
  (ferro so no fio); pistao empurra 1 bloco (grudento puxa de volta, sem
  corrente); dispenser com 9 slots, UI propria, dispara flecha/balde/item na
  borda de subida, persiste e derrama ao quebrar.
- **Balde de lava na fornalha.** 20000 ticks, o balde vazio volta ao pool.
- **Flecha cravada volta.** O teste do arco agora prova a coleta (a
  conversao em item ja existia; faltava a prova).

**Desempenho (B).** Corte vertical: prototipo medido e recusado (+15-23%
mais lento, 4760 px de divergencia, zero skips); pool esgotado per
reprofile (99,3% outband) — direcao e baratear inspecoes. Hitch: streaming
limitado no host (p95 8 ms, max 28 ms em 1 chamada) com o desenho atual
(1+2 catch-up + conserve); corte por wall-clock estacionado sem numero do
Nano.

**Visual (C).** Formas parciais ja desenhavam certo (FASE shapes) — linha
aposentada e blindada com `shapes_image_gate` na suite. Mobs com textura:
hide procedural 8x8 por parte (gate de grao, raster ~15-35 us). Post-fog
cap decidido e embarcado (ON). Agua/LONG: sem referencia/aparelho, nada a
codificar — registrado.

**Audio (D).** `EXPLODE` (creeper), `SHOOT` (arco/esqueleto/dispenser),
`MOB_HURT` (corpo-a-corpo + flechada); distancia por volume (cheio ate 8,
mudo alem de 24); vocabulario pinado em 17. Amostras reais seguem
pendentes (precisam de gravacao).

**Entidades (E).** BFS limitado para CHASE cego (grade 21x21, 12 waypoints,
teste do bolso-U); spawn por luz (hostis <=7, animais >=9) e pasto (sem
deserto/oceano/gelo/montanha) + queima solar por skylight; areia/cascalho
caem como entidade animada (mini-cubo com oclusao, pousa ou dropa, flush no
save); dano de queda em mobs (graca de 3, com loot na morte).

**Infra (F).** Hitch edit→commit revalidado (edit ~= controle). `run.sh`
com tiers (default fast, `DEEP=1`/`AUDIT=1`) + job Deep no CI (semanal +
manual); PR segue so fast.

**Nether.** Moldura 4x5 + pederneira acende 2x3; travessia de 4 s a 8:1 com
plataforma de chegada; geracao propria (bedrock/lagos de lava/areia das
almas/glowstone, versao 109); Ghast voador com fireball + Pigman neutro com
alerta em bando; ceu/nevoeiro vermelhos; save com dimensao + retorno.
Prova: `tests/test_nether.c`. Aparelho: NOT VERIFIED (tudo aqui e host).

## Mob 3D — correção de projeção, contato com o chão, oclusão e partículas (2026-10-08)

Fechamento do pipeline 3D (Etapas 5–8): sem billboard, sem redesenho, sem
sistema gráfico novo. O que mudou, com prova:

- **Escala de projeção corrigida** (`src/renderer/mob_model.c`: `MOB_FOV_TAN`,
  `MOB_FOCAL_SCALE`). A base rt/up da câmera já carrega o fator 0.68, então a
  focal correta é `half/(0.68²)`; o modelo usava `half` direto e desenhava
  todo mob a 0.46 do tamanho real, puxado para o centro do quadro (sprite
  flutuante: pés da ovelha 92 linhas acima do chão). Mesmo fator aplicado em
  `draw_break_particles` — o entulho agora sai do bloco minerado, não de um
  ponto puxado ao centro.
- **Contato com o chão com gate** (`tests/mob3d_scene.c`:
  `ground_contact_ok()`): o pé projetado é comparado com a projeção do mundo
  (±1 px). O bug acima falharia aqui em vez de embarcar.
- **Oclusão por 5 amostras** (`draw_mobs` em `src/renderer/voxel_renderer.c`):
  pés/meio/cabeça no centro + um ombro de cada lado, com altura em fração do
  corpo (nunca offset fixo) e largura dos ombros vinda de
  `mob_model_bounds`. Qualquer amostra livre desenha o mob. Trade explícito e
  documentado: sem depth buffer, um mob meio atrás do muro desenha inteiro —
  por isso o modelo fica ancorado onde está em vez de deslizar para os pixels
  do muro.
- **Testes de oclusão corrigidos** (`tests/test_mob_render.c`,
  `tests/mob3d_scene.c`, `tests/mob3d_bench.c`). O rescale da projeção moveu
  as silhuetas e dois gates ficaram vazios: o caso 6 comparava fundo com fundo
  (ovelha a 14.5 não encostava mais no porco na coluna 120) e o bench media
  23 mobs visíveis alegando 24 (1 fora do frustum). Ovelha aproximada para
  12.5 (sobreposição real 171–181, filete da ovelha em 158, margem ≥5 px),
  probes com pin anti-fundo, grid do bench dentro do frustum em todas as
  profundidades. Parcial (muro 2 blocos da plataforma: pés bloqueados, cabeça
  livre, pixels > 0) vs completo (pixels == 0) distinguidos com traço de raio.
- **Custo real medido no host** (`docs/MOB3D_COST_REPORT.md` §2 re-medido):
  ~17–23 µs/mob total (transform ~0.2 + projeção ~2 + rasterização ~15–21 µs),
  raster-dominado, dentro da referência 11–25 µs. Deltas de frame seguem no
  ruído (±0.4 ms num frame de ~20 ms). Gargalo por estágio no relatório.
- **ARM + OPK refeitos**: `build\armv7\minenano` (ARM ELF válido),
  `dist\minenano.opk` íntegro verificado (`verify-opk.ps1`),
  SHA256 `7600b6df…` (282.624 B). Números de aparelho continuam
  **NOT VERIFIED** — host não é Nano.

## Lote sobrevivência — o que faltava do Beta, ponto a ponto (2026-10-08)

O levantamento do usuário (LIMITATIONS + IMPROVEMENT_PLAN + SWEDENMC_AUDIT +
PORT_AUDIT + BETA173_VISUAL_AUDIT) virou uma lista de 25 pontos. Todos menos o
Nether entraram neste lote; o Nether segue **pendência documentada**
(`docs/NETHER_ROADMAP.md`, LIMITATIONS).

**Itens e armazenamento**
- **Baú funcional.** `BLOCK_CHEST` deixa de ser inerte: interface de
  armazenamento com 18 slots (`ChestEntity`, até 16 baús persistidos no save),
  cursor combinado de 54 posições (18 baú + 36 pool), com mover/merge/split/
  quick-transfer/drop iguais aos do inventário. Teste: `test_survival_pass`
  caso 10 (round-trip pelo mesmo caminho público).
- **Slots de armadura.** Quatro slots (capacete, peitoral, calças, botas) em
  couro/ferro/diamante, vestidos pelo verbo de uso do pool (a peça antiga volta
  para o pool, ou cai no chão se o pool estiver cheio — nunca some). Pontos de
defesa por peça (couro 1/3/2/1, ferro 2/6/5/2, diamante 3/8/6/3) reduzem o
golpe em `amount * def / 25` com mínimo de 1, então nem o conjunto completo de
diamante deixa o dano grátis. **A peça ainda não gasta durabilidade** — é o que
falta da mecânica. O dano é reduzido *antes* do flash, então um golpe absorvido
ainda pisca, que é o que o jogador precisa ver.
- **Baldes.** Balde vazio, de água, de lava e de leite: enche na célula mirada,
  esvazia no chão (água/lava colocam o fluido, leite cura), e o balde volta
  vazio. `ITEM_LAVA_BUCKET` entrou no catálogo, no save e no ícone.
- **Perda de itens na morte.** Morrer em Survival espalha o pool inteiro no
  chão (ferramenta cai gasta, `game_spawn_item_worn`) e o respawn volta à cama
  se existir uma.

**Mobs e combate**
- **Cinco mobs clássicos.** Aranha (escala e salta), esqueleto (flechas),
  creeper (aproximação + explosão), vaca (couro/leite, ordenha com balde) e
  galinha (penas, postura e arremesso de ovo). `mob_model.c` ganhou os modelos e
  `mobs.c` o AI por espécie.
- **Combate à distância.** Arco com flechas balísticas (pool fixo, gravidade,
  para em terreno ou mob, sobra como item no chão), flechas de esqueleto no
  mesmo pool, e recusa de arco sem flecha com aviso.
- **Fuga de animais feridos.** `MOB_AI_FLEE`: animal ferido corre para longe do
  jogador em vez de ficar parado em HURT.

**Mundo e física**
- **Gravidade de areia e cascalho.** Bloco sem apoio cai (`trigger_sand_gravel_fall`,
  dono do caminho de escrita), uma célula por vez.
- **Fluidos.** Nascente só cai; fluxo cai, esparrama em diagonal sobre solo
  firme e evapora sem nascente em 3 blocos; água encontra lava → **obsidiana**
  (nascente) ou **pedra** (fluxo), e a lava acende inflamável vizinho.
- **Redstone condutivo.** Fio pega o bit de qualquer vizinho alimentado, tocha
  de redstone inverte o suporte (o NOT clássico), botões/alavancas ligam de
  verdade. Sweep em caixa ao redor do jogador, porque circuito precisa ser visto
  inteiro para convergir.
- **Folhas decaem** quando o tronco cai (canopy órfã, `trigger_leaf_decay_around`).
- **Fogo se espalha** para inflamáveis, morre sem comida e apaga com água ao lado.
- **Grama cresce** de volta sobre terra ao lado de grama.
- **Cama dorme e ancora o spawn:** à noite passa para o amanhecer e acorda
  curado; de dia ainda fixa o ponto de respawn.

**Aparelho e feedback**
- **Flash vermelho de dano.** `hurt_flash_timer` (0,35 s) pintado na borda da
  tela: uma queda ou um zumbi agora se anuncia mesmo na tela de 1,54".
- **Ícones 16×16 completos.** `draw_item_icon` abandonou o crop central 8×8 e
  faz subamostra 2×2 do tile inteiro (mesmo custo, 64 leituras): tocha, ferramenta
  e flor mantêm a silhueta em vez de virar borrão (auditoria 5.19/5.23).
- **Fog de SHORT 9 → 12** com o passo 18 → 22 em passo: nove blocos dissolviam
  o relevo antes de o jogador ler o desenho (auditoria 5.10).

**Arquitetura**
- **`game.c` deixou de ser monólito para o mundo.** As regras lentas saíram para
  `src/game/world_sim.c` (`world_sim_tick`: grama, fluido, fogo, redstone), com os
  predicados de classe de bloco em `game.h` (`block_is_leaf/wood/fluid/lava/water`,
  uma definição só) e `game_mark_persistent_change` público. `game.c` foi de
  6765 para 6450 linhas sem mudar comportamento: a suíte fast e a Deep seguem
  verdes e as capturas de gate saem idênticas.

**Pendência, por ordem do usuário: o Nether continua fora.** Geração, portal de
obsidiana (`BLOCK_NETHER_PORTAL`), transição de dimensão, Ghasts e Zombie Pigmen
seguem em `docs/NETHER_ROADMAP.md`, marcados como pendentes na LIMITATIONS e no
ROADMAP.

Prova: suíte fast verde (ver `tests/run.ps1`), `test_survival_pass` com os dez
casos na ordem em que roda — gravidade, decaimento de folha, cama, armadura,
balde, arco, leite, ovo, baú e (por último, porque reescreve o chão em ±16
colunas) a simulação de mundo com fluido, obsidiana, fogo, tocha invertida e
grama. Capturas de gate 240×240 refeitas para `cave`, `cave-torch`, `village`,
`inventory` e `items`; folha de contato com a fotometria de cada uma em
`build/gate-sheet.html`.

**Catálogo do que não entrou** (`docs/FUTURE_ADDITIONS.md`): o teto honesto
do lote (double chest, durabilidade de armadura, pederneira, repetidor com
atraso, porta/piston acionados), o gargalo de 70–88% do DDA marchando vazio e
a peça que falta (corte vertical de coluna), a geometria desenhada das formas
parciais, mobs sem textura, áudio de 8 kHz sem amostras, o hitch de streaming
e o teste no aparelho. O Nether continua em `docs/NETHER_ROADMAP.md`.

## Ferramentas nos slots + contraste do inventário (2026-10-08)

Três pedidos, um lote:
- Ferramenta mora no slot (Minecraft): `InvSlot` ganha `durability`, kind
  `RECIPE_TOOL` com packing `TOOL_OUTPUT`, limite 1, desgaste por slot. A mão
  (`tool_kind` + `selected_block`) é derivada via `game_sync_hand()` do
  atalho focado — ferramenta na mão trabalha e não coloca (`NO BLOCK IN
  HAND`), bloco na mão coloca e minera à mão, quebra avisa `TOOL BROKE`.
  Craft não equipa sozinho (cópias coexistem), split de ferramenta recusa,
  drop de gasta sai gasto (`ItemEntity.durability` + pickup que não conserta).
  Catálogo no survival não arma mais a mão. Save MNR2 v5→v6 (v5 recusa como
  toda mudança de layout).
- Contraste: todo texto de painel claro virou tinta escura (`TEXT_DARK`
  0x1f1f1f, vereditos `PANEL_GOOD/BAD`); zero texto claro dentro do painel
  (varredura por pixel nas 3 capturas). `X<qtd>` e `HAVE` em corpo 2, linha
  `HAND …` e `DUR` no detalhe, fornalha nas mesmas tintas.
- Hotbar mostra ferramenta (ícone + borda de foco no atalho, não mais no
  bloco) no HUD e na tira do inventário; popup do HUD só anuncia a mão.
Suíte fast + Deep verdes (slots/hotbar/flow/craft/game/controls/playtest
atualizados; oclusão/anim de mobs intactos), 11 capturas refeitas
(`crafting` segue byte-idêntica a `craft`), gate de aparelho reaberto em
`docs/DEVICE_UX_GATE.md`.

## Mob 3D low-poly — cubos articulados (2026-10-08)

Fim do billboard: porco (11 caixas), ovelha (9) e zumbi (8) viram modelos
3D articulados (`src/renderer/mob_model.c`: hierarquia Mob→Body→membros,
1 yaw + LUT de walk ±20°, projeção na base da câmera, backface culling,
painter local, sombreado por face 1.00/0.85/0.60/0.45, sem depth buffer
global, sem texturas). `draw_mobs` mantém ordenação + 2 raios de oclusão.
Prova: suíte fast verde (oclusão reescrita agnóstica a cor, `test_mob_anim`
novo, bench 0–24 mobs), 12 screenshots avaliadas uma a uma
(`docs/images/mob3d-*.png`, veredito CORRETAS E BOAS O SUFICIENTE em
`docs/MOB3D_COST_REPORT.md` — incluiu achar e corrigir olhos de 0.06 que
sumiam a 5 blocos). Custo host ~11–25 µs/mob (só referência); Nano
pendente com protocolo no relatório. OPK `35CEB055…` verificado.

## Lote vista Beta — grama, nuvens, view distance (2026-10-06)

Quatro frentes pedidas pelos prints, da barata à medida:
- Grama `GRASS_DETAIL` 148→**160** (`scripts/generate_texture_atlas.py`,
  atlas regenerado): +7% de luz no topo com hue intacto (sem lima); de
  perto a conta já era fiel (detalhe×tint exato) — o lavado de longe era
  fog curto, resolvido abaixo.
- Nuvens (`src/renderer/sky.c`): cobertura 5/8→**6/8**, célula 6→**7**:
  lajes grandes como as da Beta; `test_sky` (limiares) verde.
- Copas: **sem mudança** — presença 88% na floresta, carvalho 5×5 com
  tronco 4–6 já é o tuning Beta v5 (`worldgen.c:1468`); adensar exigiria
  bump de versão de worldgen (saves recusados) sem defeito real.
- NORMAL {30,24,24}→**{34,28,28}** (`voxel_renderer.c`): fog 28 mantém 5
  blocos à borda da janela (33 medidos; 30 rejeitado tinha 3); medido no
  `fog_distance_ab` par `ship24_vs_n28` (novo no instrumento): contagens
  idênticas nas 9 cenas, deltas no ruído. Horizonte fino, costa derrete
  com textura (`build/beach-f28.png`, `build/water-f28.png`).
Suíte fast verde; shade gate com land/src/sky idênticos; post-fog cap
idêntico. Confirmação no aparelho (RG Nano) pendente como manda o
contrato de hot path.

## Passe água + luz do meio-dia (2026-10-06)

Pontos 2 e 3 do retorno dos prints (praia/oceano): a água lavava para o
ciano claro no horizonte e a costa/areia estourava no branco do meio-dia,
recortada contra o mar (`src/renderer/voxel_renderer.c`, só sombreamento —
sem DDA/LOD/atlas/céu):
- `WATER_BLEND` 64 → **48**: mais azul da superfície, menos fundo leitoso;
  só pixels de água movem.
- Rasos aqua `0x8fd4e8/110` → **`0x63bce4/72`**: menos leitoso, areia segue
  visível; os 4 gates do tint intactos (superfície não saturada, back
  detalhado, manhattan ≤ 3, dia).
- Teto da luz do céu em 1.0 no `shade_hit`: topo ao meio-dia batia 1.16 e o
  `shade()` clipava por canal (areia 254 branca, água glare). Tocha
  (block_term, pode passar de 1) e noite (<1) intactas; topo distante do
  LOD1 acalma junto.
- Curva do fog e `ray_fog_distance` intocados de propósito: fim em 24 mantém
  a borda do cache invisível por construção; a faixa de fog puro no
  horizonte só estreita de verdade com view-distance maior (passe próprio,
  com custo de walk medido).
Evidência: `build/water-before/after.png`, `build/beach-before/after.png`
(água 56,7% dos pixels, R−5,5 G−3,5 B+2,9 rumo ao azul; praia 40,9% com
Δmáx 5); suíte fast verde (198 s), shade gate com land/src/sky idênticos.

## Lote Mundo Beta — relevo v8, cachoeiras, rasos, clima (2026-10-05)

Mundo rumo à Beta 1.7.3 (`MINENANO_WORLDGEN_VERSION` 7→8; saves antigos
recusados como manda o contrato): faces íngremes viram pedra (slope ≥ 3
via alturas memorizadas), crags com V-valleys + terraceamento 3 blocos só
acima de ridge 0,5 (baixadas ficam byte-idênticas à v7), 19 cachoeiras de
água corrente em penhascos (1/32 colunas, queda ≥ 5, âncora por coluna —
oráculo e stamp concordam por construção), e cabanas toleram encosta 6
para não sumirem no relevo novo. Água rasa ganha tom aqua perto do fundo
(tint com 4 gates: superfície não saturada, back detalhado, manhattan ≤ 3,
dia — preserva a identidade do post-fog cap, provada pelo gate).
Clima Beta só-visual e determinístico por hash: chuva/neve por bioma do
jogador, overcast que escala o daylight do céu inteiro, streaks em
screen-space sem estado; harnesses nunca veem (timer inicial 20 s) e o
preview aceita `weather` em argv[22]. Cenas novas `falls`/`shallows`.
Evidência: suíte fast verde + `test_worldgen` (cobertura de biomas) +
`test_worldgen_integrity` (0 divergências, 54 seeds) verdes; renders
`build/beta3-{falls,overlook,water,beach,shallows,rain2,snow2}.png`.
Achaque de percurso: `tests/run.ps1` só rebuildava `.c` modificado e
ignorava headers — bump de versão gerava árvore mista (manifesto v7 com
geração v8) e falhas fantasma em persistência/hotbar; agora headers disparam
rebuild. Detalhes de cada sub-decisão nos comentários do código.

## Passe Beta 2 — HUD limpo, nuvens em laje, title de terra, mão menor (2026-10-05)

Segunda leva da aproximação Beta 1.7.3, sobre o passe de textura anterior:
faixa de ajuda do topo removida (`SEL USE/CRAFT`, `R MINE L PLACE START` —
só o marcador `[L]` + acordes aparece, e só com o modificador segurado);
nome da ferramenta/bloco vira popup de 2,5 s após trocar de seleção
(`Game.label_timer/label_block` em `src/game/game.h`, armado em
`game_update`, lido em `draw_hotbar` — transiente, fora do save);
nuvens em laje (`CLOUD_CELL_SIZE` 4→6, cobertura 4/8→5/8 em
`src/renderer/sky.c`); mão 32→26 px; title com panorama de terra
escurecida + botões de pedra (`draw_dirt_backdrop`, `draw_main_menu`);
casca do carvalho (114,82,48)→(122,88,52), sulcos −38→−32
(`scripts/generate_texture_atlas.py`, atlas regenerado).
Estado de luz/névoa/paleta do M1 intocado de propósito: o tronco sob a copa
segue escuro porque o multiplicador de sombra (~0,1) engole +8 de base —
o fix real é um piso de luz ambiente, que é fase formal com relatório, não
ajuste de textura (medido: zona do tronco (44,47,46) antes e depois).
Frames 240×240 meio-dia: forest 10%, water 13%, beach 12%, overlook 51% de
pixels movidos vs o passe anterior (céu + HUD); suíte fast verde (200 s).

## Passe de ícones Beta 1.7.3 (2026-10-05)

Item 5.19 da auditoria visual (P1): `draw_item_icon` lia o recorte central
8×8 do tile — tiles esparsos (20 e 126) rendiam ícones **invisíveis**.
Recorte escolhido pelo conteúdo em runtime: centro com <16/64 texels opacos
usa o tile inteiro em nearest 2×2, o resto mantém os pixels antigos byte a
byte (mesmas 64 leituras, sem blur da era). Blast radius: 20 cenas
idênticas, só 17 px numa célula do inventário (o vidro vira moldura).
Custo analiticamente nulo; suíte fast verde. `docs/BETA173_ICONS_PASS.md`.

## Passe da água Beta 1.7.3 (2026-10-05)

Item 5.9 da auditoria visual (P0): `WATER_BLEND` 96 (37,5%) → **64 (25%)**
(`src/renderer/voxel_renderer.c`) — a superfície mostra mais do azul do tile
e menos do fundo; rio 04 #4464b8 → **#3b61c4**, contra a referência medida
#162297 (`build/refs`). Uma constante, custo zero, atlas intacto (hash do M1
preservado). Só pixels de água moveram (04: 45%, 20: 10%, 03/21: ~2%; 17
cenas byte-idênticas, contraprovas 07/12 intactas — a 07 é só névoa pós-fog,
fora do alcance do blend). Gates: renderer, shade (só `frame` move),
post-fog, streaming-black; suíte fast verde. Detalhes e tabela por cena em
`docs/BETA173_WATER_PASS.md`.

## Poda E.1 — desenho final: self-sync + Deep verde (2026-10-05, continuação)

Correção de desenho antes de fechar: a primeira versão exigia sync explícito
da janela no game, e harnesses que recentram as janelas sem passar por ele
(`recenter_caches` de `lod2_image.c`, ~20 sítios no total) suprimiam chunks
do frame velho — 1–2 px de early-vs-restart no LOD2. Causalidade provada por
sombra (prune default OFF × ON, resto idêntico): OFF passa, ON falha; e os
dois braços A/B compartilham o cache, então só o conteúdo suprimido podia
dividi-los. Fix: `lod_attach_world` uma vez em `game_alloc`; cada
`lod_stream_step`/`lod_request_window` re-lê a origem do próprio mundo
(no-op até mover) — nenhum chamador precisa lembrar de sincronizar;
`lod_set_world_window` fica como override explícito (gate e censo usam).
Origem negativa = sem janela (nunca suprime). `lod2_image` verde sem tocar
em nenhum harness.

Ajustes colaterais: `test_persistence` (a sonda re-key lê o interior —
roda com prune OFF e religa), `test_game` (pending 49−4 com poda armada).
`tests/run.ps1` ganhou `Invoke-Zig` (retry ×5 com backoff no `zig cc`: o
driver Windows falha TUs saudáveis com "error: Unexpected" em rajadas,
ambiental, e quebrava o Deep aleatoriamente — execução de testes nunca tem
retry).

Verificação: fast verde (172 s) e Deep verde (2.563 s, census + gate
inclusos), ARM + OPK reempacotado e verificado, `run.sh` com sintaxe válida
e os alvos novos compilando para linux-gnu (execução no CI), `run.ps1` sem
erro de parse.

## Poda interior LOD1 E.1 — adotada (2026-10-05)

O streamer suprime os 4 chunks (2×2) totalmente dentro da janela residente:
nunca gerados, células liberadas (45 residentes típicos, −65.536 bytes
exatos em `lod_bytes`), regenerados sob demanda com edits reaplicados
(`src/game/lod.c`: `lod_set_world_window` + `lod_set_prune_enabled`, default
ON; fiação em `game_new_world` e no sync de janela do update). Zero mudança
de imagem por construção (censo prova 0 probes no interior) e por gate:
`tests/lod1_prune_gate.c` (tier rápido: 0 raios diferentes OFF-vs-ON em 3
poses, −65.536 bytes, shift +64 regenera) e `tests/lod1_reach_census.c`
(tier Deep: re-mede o invariante em 152 posições). Verdes: gate novo,
`test_game` (asserts de pending cientes da poda), transição, completeness,
renderer, shade, post-fog, streaming/LOD unitários, streaming-black e substep
(via suíte). Docs: E.1 adotado em `FPS_OPPORTUNITIES.md`/`LOD1_OPTIMIZATION.md`
§6/`LOD1_CODE_AUDIT.md` fileira 13/§13; `MEMORY.md`, `NANO_MEMORY.md` e
`ARCHITECTURE.md` com a residência 45 típica.

## Censo de alcance LOD1 — alvo de poda 51% → 8,2% (2026-10-05)

Re-medição do conjunto realmente alcançável dos chunks LOD1
(`docs/LOD1_REACH_CENSUS.md`, instrumento só em `build/lod1-reach/`,
`src/` intacto): 152 posições × cap de fog ON (shipping) e OFF, ~2,56 M de
raios no preset FAR com janelas cheias — **4 chunks interiores (2×2) em
todas as posições e 0 probes neles em ambos os modos**. A cifra de 51%
(`LOD1_OPTIMIZATION.md` §6, `LOD1_CODE_AUDIT.md` fileira 13/§13) não vale
para chunks de 32 blocos contra janela de 80: o alvo real de poda é
**4/49 = 8,2% (~64 KiB)**, ~6× menor. Nota E.1 de `FPS_OPPORTUNITIES.md`
dada como medida; continua ganho de memória/geração, não de FPS.

## Passe de nuvens Beta 1.7.3 + re-profile do frame (2026-10-04)

Nuvens (item 5.16 da auditoria visual): `cloud_opacity` de `0,32+0,58·dl`
(0,90 ao meio-dia) para `0,32+0,48·dl` (**0,80**; piso noturno 0,32 intacto)
e as 8 silhuetas 8×8 de `cloud_pixel` com a largura mantida por 2 linhas
(trocas de contorno 89% → 50%, duração média do contorno 1,10 → 1,82
linhas, preenchimento 52,0% → 55,1%) — borda dura e opacidade de Beta sem
tocar no resto do céu (`src/renderer/sky.c`; mudança sem custo por
construção: mesmo número de amostras). Evidência de 21 cenas antes/depois
(`12-sky-noon` 23,43% do frame alterado; cenas sem céu **0 px**; noite 573
px com Δ máx 8) e gates em `docs/BETA173_CLOUDS_PASS.md`. Verificação:
`test_sky` standalone verde; suíte fast verde em 160,8 s
(`build/fast-run8.log`, markers idênticos ao run7 — nada pulado;
streaming-black e substep PASS; shade gate PASS); `sky_probe` standalone
verde (103 views, `plate=0`, `all sky integrity checks passed`).

Re-profile do frame completo (harness `tests/frame_profile.c`, mesmo método
de `docs/FULL_FRAME_PROFILE.md`, duas corridas consecutivas): a **forma do
frame não mudou** — jogo estável continua render puro (99,4–100%), sim e
stream ~0, e só eventos de refill tiram fatia (`recenter` stream 22,9–26,2%,
`postload` 33,4–37,7%). Os absolutos estavam **+17…48% acima do baseline de
30/09**; atribuição concluída no mesmo dia com A/B intercalado contra a
árvore baseline reconstruída pinada (`fc29f7e`, harness versionado): as
linhas short/normal **eram artefato de baseline** (hoje é mais rápido ali),
enquanto **far (+10–16%) e recenter-stream (×2,1–2,5) são regressões
reais** — método e cadeia de bisect em `docs/FRAME_PROFILE_AB_INVESTIGATION.md`
e `FULL_FRAME_PROFILE` §11.
`FPS_OPPORTUNITIES.md` recebeu o status datado das alavancas: B adotada, C
superseded pela medição, F rejeitada, G medido; nota nova: a cifra de 51%
da poda LOD1 não reproduz com `LOD1_CHUNK_BLOCKS=32` (alvo real ≤8% —
re-medir antes de tentar). Alavancas restantes são de aparelho.

## Night readability + decoration grounds v7 (2026-10-02)

Noite legível sem tocar no dia: lua direcional 0.30 → 0.50 e piso
noturno 0.26 → 0.32 (ambos inativos com sol a pino por construção);
grama-meia-noite 66 → 84 de luminância, céu cravado, dia 0 px em 4
cenas × 3 fases (detalhes e gates em `docs/NIGHT_READABILITY_PASS.md`).

Bleed de decoração corrigido na regra (`worldgen` v6 → v7): argila só
submersa (cana na areia da praia não nasce mais sobre argila carimbada)
e anel de pedra/cascalho do lago cede à âncora de planta; censo amplo
46 → 0 violações, teste de compatibilidade em `test_worldgen.c`.
Layout de árvores/estruturas congelado no hash v6
(`WORLDGEN_LAYOUT_VERSION`): bump algum nunca mais reloca conteúdo —
sem isso o v7 zerava pirâmides e movia uma dead tree para cima do
próprio teste de invasão. Saves antigos regeneram pela chave de versão.

## Iteration 54 — desempenho em exploração + fidelidade Beta 1.7.3 (2026-10-01)

Desempenho (frame loop e streaming): o loop só streamea quando o render do
frame anterior coube no orçamento (force-stream a cada 4º frame atrasado para
a janela nunca morrer de fome) e capa os substeps em 2 nesses frames
(`src/main.c`); forage diferido — `furnace_tick`, `autosave_update` e
`break_particles_update` rodam a cada 3º frame com dt×3, resto por frame
(`src/game/game.c`); column-range skip re-gateado para FAR-only (tinha vazado
para SHORT/NORMAL com o skip global: +58–125%/+16–49% host; 0 px no gate);
pulos de AO/tint/fetch com fog saturado e early-out do re-cast da água além
do fog (0 px por construção, gates verdes).

Beta visual: metadata passa a ser escrita no place (laje top/bottom pela
face, escada facing pelo yaw, tocha chão/parede, snow empilhável até 7,
porta par inferior+superior, lã pronta p/ 16 cores); tocha inclina na parede,
cerca conecta com vizinhos, lã tinge por meta, água/lava/fogo/portal com
scroll por `anim_time`, void fog abaixo de y=16, `RENDER_DIST_TINY` (12/6/6),
sprites de ferramenta na mão (picareta/machado/pá/espada; tesoura sem célula
livre) e fumaça de tocha/lava; paleta do atlas refeita (grama/terra/pedra/
minérios chunky com rim-light/água) com `block_color` sincronizado. Fora do
escopo (exigem ticks/entidades): redstone, clima, crescimento, iluminação
suave por vértice, itens de armadura.

## Iteration 53 — worldgen v6 "full country", LOD1 visível e higiene de saves (2026-09-30)

Três biomas Beta (shrubland, seasonal forest, ice plains) com superfície,
árvores, cobertura e tints próprios; três estruturas determinísticas
(stone circle, dead tree, ice spike); camada bônus de estruturas que estende
o jogo sem reembaralhar a tabela legada. `MINENANO_WORLDGEN_VERSION 5 → 6`.

Junto: costa suave v5 commitada (fim do desfiladeiro de 5 blocos, praia
SEA+3 com feather 82/55/25), picos ≥96 de volta (bioma mountains existia no
código mas não no mapa), dominância LOD1 por superfície visível (neve/areia/
folhas vencem empates em vez do menor ID), paridade oráculo/stamp de dungeon
corrigida (overlap somava diferente: 2 células em 54 seeds), cena `descending`
com margem real (1 → 3021 stops) e cena `grass` em site fixo no spawn.

Higiene: `render-preview.ps1`, shade gate e suite ganharam save dir hermético
por run — edits de uma cena sombreavam a geração da seguinte com a mesma
chave (câmera do mar dentro de grama de capture antigo). Capturas v6 em
`build/v5-*.png`, `build/see-*.png`.

Suíte rápida verde; deep verde menos `test_lod2` (protótipo, falha igual no
v5: seção superior nunca vazia com o mar em 64).

## Iteration 52 — FASE tint/AO: `face_ao` e `biome_tint` reusam a coluna do hit (2026-09-29)

`shade_hit` resolve a coluna do hit uma vez, em `hit_view`. `face_ao` resolvia
a coluna da célula adjacente à face **de novo**, e `biome_tint` chamava
`world_get_biome` para o próprio pixel e para os quatro vizinhos a ±2 blocos —
que resolve a coluna por dentro. O acessador vizinho `face_light_level` já
reusava a view sob a guarda `(px >> 4) == view.chunk_x`; os outros dois não.

`world_get_biome` e `world_resolve_column` fazem as mesmas checagens (bounds,
slot, READY, chunk) e `world_get_biome` termina lendo **o mesmo array** que a
view aponta, no mesmo índice — então, sob a guarda de mesmo chunk, a leitura
direta é o mesmo byte. `face_ao` é o caso análogo: a célula adjacente está a
±1 bloco do hit e só sai da coluna cruzando a borda do chunk.

**Medido, com atribuição fechada.** Gate de 13 cenas, FAR 240, HUD off:
**0 px divergentes, delta máximo de canal 0, landing map idêntico, source map
idêntico**. Dois contadores novos (`colreuse_ao`, `colreuse_biome`) contam
onde o reuso dispara, e
`Δworld_lookups − (colreuse_ao + colreuse_biome) = 0` em **todas as 13 cenas** —
a queda do contador é atribuída, não assumida.

| | |
|---|---|
| `world_lookups` por pixel residente | −4,60 (`grass`) a −1,00 (`beach`, sem pixel de grama) |
| mediana das deltas de draw, 13 cenas | **−1,58%** |
| pior cena | **−6,43%** (`grass`) |
| cenas mais rápidas | **11/13**; as duas restantes têm 0 pixel residente e ficam em ±0,05% |

O que sai é a **resolução duplicada**; as quatro sondas de AO e a matemática do
tint continuam — por isso o shade cai ~10% na cena de grama, e não os ~12% que
a região AO+tint custa.

Suíte rápida **75,4 s, zero falhas**; ARMv7 rebuilda. Relatório completo, CSVs,
diff visual e contadores em `docs/BIOME_TINT_FACE_AO_REPORT.md`.

## Iteration 51 — auditoria do port + dois glifos que faltavam e o retículo (2026-09-29)

`docs/PORT_AUDIT_2026-09-29.md` é a auditoria completa (usabilidade num painel
de 1,54", FPS, gráficos), com tudo marcado MEDIDO ou PROJEÇÃO. Quatro coisas
saíram dela como correção imediata:

**1. Faltavam os glifos `/` e `+`.** `glyph_for` cobre dígitos, A–Z e
`[ ] > < - .`; qualquer outro caractere devolve `NULL` e **desenha nada mas
avança o cursor 4 px** — um buraco silencioso. Uma varredura de todas as
strings do renderizador achou `/` em quatro lugares visíveis e `+` em um:

| string | o que aparecia |
|---|---|
| `"%s %s %u/%u"` (durabilidade, HUD scale 2, sempre visível) | `DIA PICK 1562 1562` |
| `"%s %02u/%02u"` e `"%u/%u"` (ingredientes do craft) | `PLANKS 02 03` |
| `"%d/%d COLUMNS"` (carregamento) | `12 25 COLUMNS` |
| `"UPDN ITEMS L+R SLOT A PIN B CLOSE"` | `L R` |

`glyph_for` agora também dobra minúsculas para maiúsculas antes do lookup: a
fonte não tem minúsculas e nenhuma string de UI usa, mas uma que usasse perderia
a letra em silêncio — uma classe inteira de defeito por uma linha.

**2. O retículo sumia em terreno claro.** Era o único elemento do HUD sobre o
mundo sem fundo, contra a regra que o próprio arquivo declara para todo rótulo.
Uma cruz de 13 px, 1 px de espessura, sem contraste garantido: sobre neve,
areia ou céu claro ela some — e é a mira da ação principal. Agora cada braço
leva uma borda escura de 1 px (117 pixels escuros), em duas passadas para as
bordas não comerem os pixels claros vizinhos.

**3. Três achados medidos que ficam registrados como próximos passos.** O
column-range skip já era preset-gated desde a Iteration 50; aqui ficaram
medidos os outros:

- **`biome_tint` + `face_ao` são ~12% do draw** numa cena de grama (AO 2,18 ms e
  tint 1,42 ms de um shade de 5,69 ms; `sh_tint_eval` 37.576, `sh_ao` 37.480 com
  149.920 sondas). A revisão paralela marcou isto como "não medido".
- **A escada de resolução é a alavanca mais previsível:** 240→24,2 ms,
  200→17,4, 176→13,3, 160→11,2, 144→9,5 (host, FAR, cena flat), quase linear em
  pixels (0,360 de pixels → 0,39 de tempo). PROJEÇÃO para o aparelho a partir
  dos 95,65 ms medidos a 240: ~37 ms ≈ 27 FPS a 144 — o FAR provavelmente não
  fecha 30 FPS nem no fundo da escada.
- **O LOD1 custa zero em SHORT e NORMAL** (A/B intercalado: −0,2% a +0,1%) e
  +12% a +42% no FAR, porque o orçamento de 18/30 passos nunca alcança a borda
  da janela detalhada. Fecha a hipótese "desligar o LOD1 nos presets curtos".

Suíte rápida: **75,7 s, zero falhas**. ARMv7 rebuilda.

## Iteration 50 — a regressão de FPS em SHORT/NORMAL, o horizonte e as estrelas (2026-09-29)

Três correções, todas com medição antes/depois no host. Nenhuma toca worldgen,
save, formato de arquivo ou controles.

**1. O column-range skip era uma regressão grande em SHORT e NORMAL.**
Ele foi embarcado ligado para todos os presets, mas só compensa onde o
orçamento de raio é longo. Uma célula pulada não é de graça — a simulação a
percorre passo a passo, e continua percorrendo além do fog, onde o pixel já é a
cor do fog. A/B intercalado, 15 repetições, mediana, 5 cenas:

| preset | antes (OFF) | depois (ON) | delta |
|---|---:|---:|---:|
| SHORT (18/9) | 14–16 ms | 24–38 ms | **+58% a +125%** |
| NORMAL (30/15) | 18–25 ms | 25–38 ms | **+16% a +49%** |
| FAR (240/96) | 16–27 ms | 15–25 ms | −0,1% a −11% |

O ramo agora exige também `section_skip`, ou seja, roda só onde o preset o liga
(FAR) e onde o setter de teste o liga. Depois: SHORT −1,2% a +0,1%, NORMAL
−0,1% a +0,4%, FAR inalterado. `docs/COLUMN_RANGE_SKIP_REPORT.md`.

**2. A geração de um chunk LOD1 recalculava as quatro alturas de superfície 64
vezes.** Elas dependem só de `(x, z)`, mas o laço tinha `y` por fora e as
recomputava para as 64 células empilhadas de cada coluna: 65.536 chamadas a
`worldgen_surface_height` por chunk onde a derivação precisa de 1.024. O laço
passou a `(x, z)` por fora. A/B intercalado, 3 rodadas, janela de 49 chunks:

| | melhor | por chunk | média |
|---|---:|---:|---:|
| antes | 754 / 784 / 760 ms | 15,4–16,0 ms | 1312–1321 ms |
| depois | 447 / 450 / 451 ms | 9,1–9,2 ms | 1028–1033 ms |

**−40% no melhor, −22% na média**, e o hash do cache é idêntico. É esse burst
que congela o frame por 3–5 frames seguidos a cada ~64 blocos andados — o
"fica recarregando o chunk" da caminhada. O que **não** foi feito: baratear
`worldgen_block_at` em si, que segue sendo a causa raiz do custo restante
(`docs/LOD1_STREAM_AUDIT.md` §3.3).

**3. As estrelas eram blocos de 6–10 px, e pioravam no zênite.** O hash era
chaveado nos componentes crus da direção, escalados de forma independente. Perto
do centro da vista uma "célula" cobria 6–10 px, e como o componente vertical
para de variar perto do zênite, lá as células esticavam sem limite — o céu
noturno enchia de lascas brancas do tamanho da lua. Agora o céu é cortado numa
grade tipo cube-map (o eixo dominante escolhe a face, os outros dois componentes
normalizados são as coordenadas de face) com ~0,29° por célula, ou seja **um
pixel** a 240 px e 68° de FOV. `docs/images` intocado; captura em
`build/night-sky-ab.png`.

**Correção de instrumento.** O `hash_cache` do `tests/bench_lod.c` chamava
`lod1_cell` com coordenadas locais da janela, mas a função recebe coordenadas
globais — toda célula resolvia para `LOD1_UNKNOWN` e o hash era constante. A
prova de byte-identidade que a revisão paralela citava (`8656b1d0…`) não provava
nada: o mesmo valor sai para worldgen v3 e v4, que geram terreno diferente. O
bench foi corrigido e a prova refeita (`cdcf9941a91d3a7a` antes e depois).

Suíte rápida: **80,5 s, zero falhas**. ARMv7 rebuilda.

## Iteration 49 — suíte rápida: 24 min → 76 s (2026-09-29)

`tests/run.ps1` agora tem dois níveis. O padrão é o portão que se roda a cada
mudança; `-Deep` acrescenta os instrumentos. Medido nesta máquina: **padrão
75,7 s**, `-Deep` ~25 min. Detalhes e a justificativa em `docs/TESTING.md`.

**Duas causas, ambas medidas, nenhuma delas "os testes são lentos".**

**1. A suíte recompilava as mesmas fontes 31 vezes.** Cada bloco de teste
passava a lista completa de fontes para o `zig cc`, então numa execução o
`game.c` era compilado **19 vezes**, o `worldgen.c` **22** e o
`voxel_renderer.c` **10** — cerca de 200 compilações de unidade onde 14
bastavam. As onze fontes compartilhadas agora são compiladas uma vez em
`build/tests/libminenano.a` (e `libminenano_testing.a` para os blocos que
definem `MINENANO_TESTING`; só `sky.c` e `voxel_renderer.c` leem esse macro), e
cada teste linka o arquivo de que precisa. Objetos são reaproveitados quando
são mais novos que a fonte. Medido: os arquivos custam **8,7 s frios e 0,2 s
quentes**, contra os ~5 min de compilação redundante que substituem.

**2. Dois testes eram 138 dos 183 segundos de execução.** `test_craft_recipe`
chama `new_game()` **14 vezes** e `test_game` **30 vezes**, e cada chamada faz
`game_new_world()` mais a drenagem completa da janela 5x5 — de 1,7 s (craft) a
6,3 s por chamada, porque o gerador real é transmitido toda vez. O
`tests/test_world.c` roda um mundo inteiro em **0,8 s** porque instala um
gerador determinístico barato via `WorldConfig.generate_section`. Dar o mesmo
tratamento a esses dois é o próximo ganho, e é por isso que eles ficam no nível
profundo por enquanto: são testes de correção, não instrumentos, e pertencem ao
portão rápido assim que o setup de mundo deles parar de custar segundos por
chamada.

**Correções de harness que apareceram no caminho.** `$env:HOME = $testDir`
estava dentro do bloco do `test_game`; ao mover esse bloco para trás do
`-Deep`, todo teste posterior que grava save passou a usar o HOME real e o
`test_hotbar` falhou. A variável agora é definida uma vez para a suíte inteira.
E o `Step` escreve com `Write-Output`, não `Write-Host`, porque a suíte é
normalmente rodada com stdout redirecionado para arquivo e o `Write-Host` vai
para o information stream, que esse redirect não captura.

## Iteration 48 — UX/gameplay: HUD de vida, avisos em painel, labels da fornalha, face lighting (2026-09-29)

Relatório completo, com as medições e a lista de arquivos:
`docs/UX_GAMEPLAY_REVIEW_APPLIED.md`. Resumo:

**HUD de vida (só vida).** `draw_heart`/`draw_health` em
`voxel_renderer.c`: dez corações 7×6 com 1 px de intervalo, centrados acima da
hotbar, meio coração para valores ímpares, refletindo `game->health`. **Sem
barra de fome, stamina ou sede** — o campo `food` continua controlando a
regeneração e continua não sendo desenhado. Nenhuma regra de vida mudou. A
ferramenta equipada e o nome do bloco subiram 16 px para abrir espaço.

**Avisos de recusa com painel aberto.** A mensagem era desenhada só pelo HUD do
mundo, que o painel cobre: uma recusa levantada de dentro do inventário, do craft
ou da fornalha expirava sem nunca ser vista. Agora ela toma a linha de dica do
próprio painel (`draw_inventory_screen`, `draw_furnace`) enquanto está viva. A
geometria dos painéis não mudou e nenhum conteúdo é coberto. Semântica das ações
intacta.

**Labels da fornalha.** O painel resolvia o id do slot por uma lista curta de
blocos e caía numa cadeia de ternários cujo `else` final era `"GOLD"`, então
areia, pedregulho, vidro e pedra apareciam como `GOLD`. O label passou para
`game.c` (`game_furnace_slot_label`/`game_item_name`) porque **não pode** ser
função só do id: os três slots leem vocabulários que se sobrepõem
(`BLOCK_PLANKS` e `ITEM_STICK` valem 6; `BLOCK_WOOD` e `ITEM_IRON_INGOT` valem
4). Um id que o slot não aceita não recebe nome nenhum. Receita, combustível e
lógica da fornalha intocados. Regressão: `tests/test_furnace_labels.c`.

**Fonte e layout.** A fonte é **3×5** (célula 4×5), não 5×7 — corrigido em
`game.h`, `worldgen.h` e dois comentários do renderer, e documentado em
CONTROLS.md com a aritmética (0,49 mm em `scale 1`). O menu de pausa media
**250 px de altura num ecrã de 240** e desenhava as bordas de fora; o passo das
linhas agora é derivado da altura da tela (222 px, 14 linhas). O corpo da
fornalha subiu para `scale 2`; abas e dicas ficaram em `scale 1` com a razão
medida (a dica mais longa tem 360 px em `scale 2` contra 240 px de tela).

**Face lighting.** `shade_hit` multiplica a tabela de luz por face já calculada
uma vez por frame por um fator fixo de orientação — topo 1,00, norte/sul 0,84,
leste/oeste 0,68, baixo 0,52. Antes o ambiente era o mesmo número para uma face
de topo e para uma face de baixo, e ao meio-dia o topo estourava 1,0 e virava
branco chapado. O fator é aplicado no renderer, não em `sky.c`. Gate:
`tests/shade_gate.c` prova, em 14 poses, que `land` (bloco, célula, distância e
face), `src` (caminho por pixel), `sky` e `haze` ficam idênticos e só o frame
muda.

**`CALIBRATE` não é funcionalidade do jogo.** Removidos a tela
(`draw_calibration`), o despacho `game->calibrating`, os campos `Game.calibrating`
e `Game.calib`, o `#include "calib.h"` de `game.h` e o macro morto
`CALIB_FRAME_BUDGET_NS`. `src/game/calib.c` continua como código de harness
(fora da lista de fontes ARM — medido: com e sem ele o binário é byte-idêntico,
o linker já o descarta) e `tests/test_calib.c` continua na suíte.

**FPS por substep: diagnosticado, não alterado.** `tests/substep_stream_ab.c`
compara a política atual (uma unidade de streaming por substep) com uma por
frame, sem tocar em `src/main.c`. Resultado: a segunda **não** elimina stall
nenhum (0,0% de frames bloqueados nas duas, em custos de render de 33 a 100 ms) e
torna a janela 2,0× a 4,0× mais lenta para ficar residente (boot de ~6 s vira
~12-24 s). A mudança foi recusada com a medição em mãos. O diagnóstico virou
gate permanente: `tests/run.ps1` (nos dois tiers) e `tests/run.sh` executam
`tests/substep_stream_ab.c` e falham a suíte se a recusa deixar de valer — a
política B não pode bloquear menos o jogador na caminhada, e a política de
envio tem que deixar a janela residente em menos frames. Veredito atual:
A=46, B=226 frames; bloqueios A=0, B=0.

**Correções de harness pré-existentes, necessárias para a suíte rodar.**

- `tests/run.ps1`: a limpeza do diretório de rascunho usava
  `Remove-Item -Recurse -Force ... -ErrorAction SilentlyContinue`, que suprime
  um erro do PowerShell mas **não** um erro terminante levantado por um guard de
  exclusão do host. A suíte morria no teste de iluminação de caverna e tudo
  depois dele nunca rodava. As duas chamadas agora estão em `try { } catch { }`,
  que é o que o `-ErrorAction SilentlyContinue` já tentava dizer.
- `tests/test_worldgen.c:232` afirmava `a[i].type <= FEATURE_RUIN`, mas
  `FEATURE_RUIN` só era o último membro do enum `FEATURE_*` quando a linha foi
  escrita: todas as espécies acrescentadas depois (`WELL`, `DOCK`, `CAIRN`,
  `CAMP`, `SWAMP_HUT`, `ARCH`, `STALL`, `LIGHTHOUSE`, `OASIS`) falham a
  checagem. **Pré-existente** — falha igual no `HEAD`, com `worldgen.c` e
  `test_worldgen.c` byte-idênticos entre as duas árvores. O limite agora é
  `FEATURE_OASIS` e o comentário diz que a linha tem de acompanhar o enum.

**Segunda revisão, por categoria:** `docs/REVIEW_2_2026-09-29.md` (desempenho,
gráficos, acessibilidade, diversão). Nada aplicado; o maior achado é um erro de
ordem de laço em `generate_chunk` (`src/game/lod.c:247-268`) que recalcula as
mesmas quatro alturas de superfície **64×** por coluna — 65.536 buscas de altura
por chunk onde 1.024 bastariam.

## Iteration 47 — remoção total dos mobs (2026-09-28)

**Mobs removidos 100%.** A simulação (`mobs.c`) estava correta e coberta por
testes; o desenho não estava. `draw_mobs()` pintava um billboard 2D chapado,
sempre de frente para a câmera, com **um único raio de oclusão** disparado no
peito do mob. Dois defeitos visíveis no aparelho: a 20 blocos o sprite colapsa
em 3x2 pixels (sem cabeça, sem pernas — o "quadrado flutuante"), e todo pixel
fora do raio central era pintado por cima do terreno sem teste, então um mob com
o peito visível por cima de um muro aparecia inteiro, inclusive atrás do muro.

Removido em vez de reescrito, por decisão do usuário: um corpo 3D de verdade
exige interseção raio-vs-caixa dentro do DDA do renderer, que é uma fase de
render própria (e precisa de medição no Nano) — não uma mudança de dados.

Apagados: `src/game/mobs.c`, `src/game/mobs.h`, `tests/test_mobs.c`,
`draw_mobs()` e sua chamada em `voxel_renderer.c`, todo o wiring em `game.c`
(callbacks de mundo, `mobs_update_game`, `mob_melee_damage`, `mob_is_night` e o
golpe antes da escavação), os campos `MobPool mobs` / `mob_spawn_timer` /
`mobs_enabled` em `game.h`, a linha `game.mobs_enabled = 1` em `main.c`, o
cenário `mobs` do playtest, os dois helpers que só existiam para mobs
(`ground_support_y`, `game_line_of_sight`) e `mobs.c` de todos os scripts de
build. Docs atualizados: README, ARCHITECTURE, LIMITATIONS, ROADMAP, CONTROLS,
TESTING e PLAYTEST_SESSION. Suíte host verde; nenhum símbolo de mob restante em
`src/` ou `tests/`.

**Efeito no jogo:** o mundo fica silencioso e a pressão de sobrevivência passa a
ser só ambiental (queda, afogamento) — comer nunca drenou, a vida regenera e não
há áudio, então a noite nunca teve feedback além dos pixels.

## Iteration 46 — plant break fix, sliding windows, biome tint blend (2026-09-27)

**Bug (regressão do commit shapes): grama/cogumelos não quebravam.** A mira
(`game_ray_target`) passava por blocos `SHAPE_KIND_NONE`: `ray_stops_at`
parava neles mas o teste de geometria (0 caixas) mandava marchar. Fix:
NONE mantém a mira na célula (comportamento pré-shapes); slabs/portas/
escadas seguem exigindo geometria. Guarda: `tests/test_target_plants.c`
(registrado em `run.ps1`/`run.sh`), verificado no host.

**Loading (transição de chunks).** A janela reciclava TUDO a cada shift:
medido 225 steps/29 ms por coluna deslocada (1,36 s num salto longo).
Janela deslizante em `world.c`/`lod.c`/`lod2.c` (slots posicionais com
remap + varredura — a primeira versão sem remap teria furado a janela e
foi corrigida antes de compilar): shift de 1 coluna 225→45 steps
(29→9 ms); salto longo idêntico (sem sobreposição, esperado). Mesma
memória. Testes de streaming/persistência verdes; ARM exit 0. Janela 7x7
NÃO autorizada sem medida no aparelho: +2,4 MiB projetados (RSS 3,6→~6
de 64 MiB) mais o dobro do custo por shift — medir no Nano primeiro.

**Biomas.** Blend de tint em cruz ±2 nas bordas (`biome_blend_enabled`,
default ON, só visual, sem tocar worldgen/versão/LOD): 553/61/158 px em
cenas de borda (Δ máx 5–7, gradiente), interiores byte-idênticos, custo
zero no host. Regras de geração congeladas (qualquer mudança de
`biome_classify`/thresholds exige bump de versão + invalida saves/LOD —
proposta de rios registrada como futura, não implementada).

**Crash do Nano (chunk cross, tela congelada, andando).** NÃO reproduzido
no host: 4.000 frames com render, mineração real, teleporte, queda,
saves e mobs — 27 crossings, 9 shifts, 0 erros. Descartados por inspeção:
ciclo de vida de colunas/luz (sem leak), loops de marching do renderer
(limitados), compactação do region store (1 registro/chamada), tabelas
shapes (sem índice por meta). Suspeitas restantes no aparelho: "_sd I/O
lento vs streaming"_, conteúdo específico (seed/bioma do jogador) ou
OOM em sessão longa. Precisa de reteste com versão/seed/local.

Investigation only: no `src/` change. Freeze formalized (LOD1 FROZEN,
early-handoff internal, shipping NOT ADOPTED, R=64 reference only, no more
R attempts). `tests/lod2_census.c` (ad-hoc, unregistered) measured:
38.9% above-max sky, 98.2% of solid cells fully solid (sub-cell mask DEAD),
empty sections 16³ ~0–2.6% / 8³ 25.6% / 4³ 31.9% (aligned), voxel truth
82% solid. Options: 8³ flags (+294 B) and column-max probe-skip (+12.5 KiB)
combine to ≈ −30–40% LOD2 walk ceiling — real but marginal vs the +0…+4 ms
gap, with texel re-validation risk (LOD0's plane-jump killer cited and
avoided: probe skips / box jumps only, certificates immutable so no
never-shrink decay). Recommendation: END LOD2 here; redirect to game/Nano
validation; A+B specified as the reopen starting point with thresholds.
Details: `docs/LOD2_CENSUS_REPORT.md`.

Tested whether LOD2 can SUBSTITUTE LOD1 range instead of running after it:
flag-gated early exit in the LOD1 loop (cap-first ordering, climbing
exempt, live travelled distance into the adopted early continuation;
LOD1 algorithm otherwise untouched, OFF path identical).

**Result: no replacement distance wins net — LOD2 = NOT ADOPTED, PARAR.**
`tests/lod2_replace.c` (new, registered): R = 32/48/64 over 7 scenes —
in-band bit-exact everywhere, 0 miss flips, **0 holes** in all 21 rows,
kept terrain re-shaded (2–12k px, mean Δ 5–22, shrinking with larger R).
Benchmark OFF/FB/RP round-robin: RP−FB ∈ [−2,+2] ms (noise), RP−OFF ∈
[0,+4] ms (never negative). Total cells fall 2–12% but frames don't:
**an LOD2 cell costs more than the LOD1 cell it replaces** — LOD1's
16³ occupancy skip makes sky nearly free while 2.6% of LOD2's 64-block
sections are ever empty, plus fresh-eval multiplies per step. Least-bad
band R=64 documented but not adopted. ARM exit 0; subset green
(`test_renderer` 0 changed, transition 467/0, all LOD2 tests);
full suite quiet-window pending. Details:
`docs/LOD2_REPLACEMENT_REPORT.md`.

The Fase 1 verdict ("restart is expensive") is resolved: continuing the ray
from the LOD1 giveup is better than restarting it, with identical pictures.

**Change (LOD2-only, test-flagged, now default ON):** `cast_lod2_early` —
travelled rewinds to the continuation cell's entry plane (argMIN back-plane,
mirror tie-break), `tx/ty/tz` use fresh per-cell evaluation in BOTH LOD2
walks (bit-identical shared cells, ties broken identically), budget =
384 minus camera-to-giveup Manhattan cells. `lod2_enabled` (default OFF)
still gates everything: shipping frames unchanged; LOD1 untouched
(`test_renderer` 0 changed, transition 467/0, post-fog status as baselined).

**Gates.** `tests/lod2_early.c` (new, registered): 777,600 rays over 12
scenes × 6 direction variants × 3 presets — 0 mismatches, 0 structural,
entry-estimate ulp ≤ 34, 0 LOD2 rays off-FAR. `lod2_image` third mode: 0 px
restart-vs-early on all 12 scenes. Benchmark (64 pairs, C/A/B round-robin):
LOD2 cells 3–28x fewer (far 917k→77k, water 1.35M→361k), frames −5..−8 ms
vs restart, +1..+5 ms vs OFF, identical hits/rays per mode. Two genuine
early-code bugs found by the gates and fixed (inverted entry argMAX,
negative-direction back-distance sign).

**Decision.** Early-handoff ADOPTED (replaces restart; OFF kept for A/B).
LOD2 shipping stays NOT ADOPTED (net cost vs OFF, 0 LOD1 removed — fallback
scope by design). Next measurable prototype: interior handoff. ARM exit 0;
full suite quiet-window pending. Details:
`docs/LOD2_EARLY_HANDOFF_REPORT.md`.

## Iteration 42 — a próxima leva de texturas da época (2026-09-27)

Execução dos itens 1–6 e 8–9 de `docs/TEXTURE_BETA_PLAN.md`. Nada de asset
de terceiros: a gramática da época (16×16, tons chapados, borda dura, sem
gradiente) aplicada aos materiais que faltavam.

**Instrumentos recriados.** O plano exigia `build/preview/atlas_probe.py`
(estatística por tile + dump ASCII, o ritual da Iteração 37) e ele não
existia mais no tree — refeito, com o ramp começando em `_` para que um
texel preto opaco nunca leia como furo. Novo `build/preview/atlas_tile_diff.py`:
diff por tile entre dois atlas, a prova de que uma leva tocou exatamente os
tiles pretendidos.

**Tábuas (7) horizontais.** Quatro réguas com o veio correndo ao longo
(junta escura em `y%4==0`, aresta acesa abaixo, sombra acima) e um nó ocre
em (6,2) com sombra própria. Oito usuários de `plank_pixel` herdam
(pistão, bancada, estante, escada, sign, placa, placa de pressão).

**Pedregulho (10) irregular.** Flood fill em grade 8×8 de células de 2 px:
seis sementes, duas por faixa horizontal, disputam células; colisão elimina
semente, então cada salt assenta 5–7 pedras. Borda com wrap deixa pedras
atravessarem o limite do tile — nenhuma linha reta de grade sobrevive.
Argamassa escura e três tons chapados (canto NW aceso, SE sombreado).
Salts próprios para dispenser (23), mossy (48), forno (61), escada (67).
O bedrock, que reusa o tile do pedregulho escurecido no renderer, herda o
novo padrão sem tocar em linha de C.

**Areia (8) pálida.** Base (218,204,142) → (231,219,167) e metade das
manchas minerais — o comentário antigo dizia "golden"; a época dizia pálido.

**Minérios por hash, não por círculo.** Nuggets sólidos com borda irregular
decidida em blocos de 2 px (o reach oscila por bloco), três sementes
espalhadas por quadrante, borda acesa a NW e sombreada a SE. A primeira
tentativa, com mordida de bloco em *toda* a borda, virou renda — 84/256
texels de borda no carvão, quase sem interior — e foi reprovada no olho
medido antes de sair do generator. Cobertura final medida: 19–34% nos sete
minérios (11/17/18/21/56/73/74), cada um com shape próprio.

**Lã (35) com trama.** Xadrez de 2 px em ±6, ruído pela metade — a trama é
o que faz tecido, não a base.

**Água (9/13) mais clara.** Base (46,98,208) → (52,110,220); contraste de
bandas +12/−16 → +8/−7 e período 6 → 7 (ímpar, para não ler como tela).
Transparência e re-cast são renderer e não mudaram.

**Folhas (6/124/125) sem periodicidade.** Furos por hash em blocos de 2 px
(`leaf_hole`), o mesmo predicado no alpha e no RGB, mesma cobertura de ~6%:
acaba a tela diagonal do `(x + y) % 3`.

**Saltos de tom, não ruído.** Gelo (79), neve (78/80), argila (82) e soul
sand (88) passam a variar em blocos de 2 px inteiros; o metal (22/41/42/57)
perde o brilho diagonal em gradiente (uma vinheta é gradiente, e gradiente
não é a época). Obsidiana (49) já era aglomerada e ficou como estava.

**Medido, não olhado.** `atlas_tile_diff` contra o atlas anterior: 39 tiles
mudados, exatamente o conjunto pretendido — grama, pedra, troncos, plantas e
as máscaras de crack da Iteração 37 intocados. `ppm_diff` nas cenas da
época renderizadas A/B na mesma pose: `mining` muda **só a linha da hotbar**
(260 px, mundo de pedra byte-idêntico), `beach` 6,8% (areia + água),
`forest` 4,2% (furos de folha), `grass` 0,9% (lago distante). Guardas
Python e suíte completa em verde.

**Pendência declarada.** Item 7 do plano (auditoria de gradiente nos
blocos-objeto) segue em aberto; esta leva melhorou os que compartilham
plank/cobble, mas as faces próprias (crafting, forno, TNT, abóbora, tocha)
ainda precisam da passada dedicada.

## Iteration 41 — LOD2 first functional prototype (2026-09-27)

First functional distant LOD2: `PROTOTYPE` (gated, **NOT ADOPTED**).
Shapes/audio/gameplay/UI ignored; LOD1 mechanisms untouched (OFF-default
flag; `test_renderer` 0 changed, transition and post-fog status identical
to the frozen baseline; 1 px debt not reopened).

**New code (separate module):** `src/game/lod2.[ch]` — 1 byte/cell dominant
material (representation B, water as material), derivation A (`LOD2 <- LOD1`
pure, 9,072 cells consistent, 1,073 seed-sensitive), 7x7 cache of 64-block
chunks (401,408 cell bytes, 448-block horizon). `Game` owns `lod2`
(streamed/re-keyed with LOD1, never saved); `cast_lod2_impl` + gap-fallback
handoff in the renderer (LOD1 gaps only, near hits ignored, fog-cap
mirrored); `Lod2Stats` separate from frozen `LodStats`. Build lines gained
`lod2.c` in `build.ps1`/`scripts/build.sh` (coordinated with the second
agent) and every game-linking test script.

**Gates measured.** `test_lod2`: 3 window paths one hash, 401,408 cells ==
oracle, evict/reload equal, occupancy both directions. `lod2_image`: 0
classification violations in 12 steady + 12 starved scenes (terrain/misses
pinned exactly; only gap haze becomes terrain — e.g. `low` sky→hillside at
169 blocks past a 136-block LOD1 gap); starved 24,317 hits, 0 gaps.
`test_lod2_save`: rebuild hash `6b9a511f` equal. Memory 404,576 B (+0.8%
over estimate). Presets: SHORT/NORMAL 0 participation, FAR only.
Resolutions: overhead halves at 160².

**Census (why not adopted).** Fallback removes 0 LOD1 cells by design and
adds ~0.9–1.3M LOD2 cells (+8.5–13.5 ms host): it re-walks the near field
from the camera. Adoption needs the early-handoff variant. Full
`tests/run.ps1` deferred to a quiet window (registered: `test_lod2`,
`test_lod2_save`, `lod2_image`, `lod2_benchmark`); ARM exit 0, device
measurement unavailable. Details: `docs/LOD2_IMPLEMENTATION_REPORT.md`.

LOD1 closed as `FROZEN BASELINE` (`docs/LOD1_FINAL_BASELINE.md`); LOD2 opened
as `PROTOTYPE / NOT PROVEN / NOT ADOPTED` (`docs/LOD2_FOUNDATION_REPORT.md`).
No `src/` change in this iteration — docs only, on purpose (two agents
active; renderer lock held for `build.ps1`, then released).

**Regression triage (dirty tree, renderer stable).** `build.ps1` exit 0.
Green: `test_lod`, `test_lod_invalidation`, `test_lod_worldgen`,
`test_lod_streaming`, `test_worldgen_integrity`, `test_renderer` (189,493
detail-band px, 0 changed), `test_lod_transition` (467 extended, 0 shortened).
Two failures triaged as **falha de concorrência, not nova regressão LOD1**:
`lod_post_fog_cap` `flat` vacuous (481506→481506, 0 stops; all 12 scenes
still identical) and `test_lod_complete` `water_on > 0` — the same binary on
a clean HEAD worktree (`c1086fb`) passes (797 water hits). Renderer SHA256
unchanged across the build. Full `tests/run.ps1` deferred to a quiet window;
it may add rows, it may not unfreeze §2/§10 of the baseline.

**Known debt frozen.** The 1 px occupancy-skip (Iteration 39: same cell/face/
distance, texel neighbour, delta 3; replay fix 12,235 px worse) stays
`KNOWN LOD1 DEBT`, not reopened.

**LOD2 minimum specified, not built.** 4x4x4 cell (64 voxels / 8 LOD1 cells),
material-only prototype, derivation A (LOD2 ← LOD1) provisionally, 64-block
chunks 7x7 (~392 KiB, 448-block horizon), no cross-fade yet, determinism /
streaming / benchmark plans in the report. Stop rules: LOD1 identity failure,
need-LOD1-change, no traversal removed, or unexplained visual diff.

## Iteration 39 — o 1 px do occupancy-skip: diagnóstico fechado (2026-09-27)

A dívida registrada na Iteração 33 (§10.6) — o A/B do occupancy-skip do LOD1
diferindo por 1 pixel em `high`/`far` — deixou de ser um "bug desconhecido" e
virou um resultado explicado. Reproduzida em `far`: pixel (134,160), delta 3,
skip off `#72946d` vs skip on `#74976f`.

**O que não é.** Não é orçamento de passos (`lod1_budget` é 0 nos dois lados,
contra 384 passos disponíveis e um walk que termina por volta de 62 células),
não é a célula de aterrissagem e não é a iluminação. Para provar isso foi
preciso uma ferramenta nova: um **mapa de aterrissagem por pixel** (bloco,
distância, célula e face, sob `MINENANO_TESTING`, desligado por padrão e
publicado em `voxel_renderer_get_landing_map`). Com ele o A/B imprime as duas
aterrissagens e elas são **idênticas**: bloco 1, 122,7487 blocos, célula
(263,43,220), face 1/-1 — com `daylight` e `face_light` também idênticos.

**O que é.** O ponto de entrada dentro do bloco, nos últimos bits. O walk por
passo chega a um plano acumulando (`tx += ddx`, uma soma arredondada por plano);
o salto chega ao mesmo plano dividindo (`((sec_x + 16) - ox) / rx`). Mesma
célula, mesma face, posição de fragmento marginalmente diferente — e é a posição
do fragmento que escolhe o texel: um texel vizinho do mesmo tile, um tom
vizinho, os 3/255.

**O conserto tentado e medido, e por que não foi adotado.** Replicar a
acumulação dentro do salto (uma soma por plano atravessado) é o reparo óbvio, e
foi medido: **12.235 pixels diferentes, delta máximo 140** — quatro ordens de
grandeza pior, porque os planos replicados e as células de aterrissagem passam a
descrever travessias diferentes. Um walk que continua em números inconsistentes
é pior que um pixel documentado; o salto ficou como estava. O que falta para o
conserto ser real está escrito no doc: derivar as *contagens* de travessia do
mesmo predicado que o walk por passo usa, eixo a eixo, dentro da seção.

**Escopo do que não muda.** 0 pixels de faixa detalhada, 0 discordâncias de
faixa, e as 12 cenas do cap pós-fog continuam **0 pixels** — o diagnóstico não é
uma regressão, é um limite conhecido e agora medido do nível distante.

## Iteration 38 — o LOD far para de recalcular invariantes por célula (2026-09-27)

Alvo: o custo restante do nível distante. O documento do LOD1 já dizia onde ele
está — proporcional ao número de células, no mesmo custo por passo do walk
próximo — então a pergunta passou a ser onde esse custo por célula é gasto.
A resposta estava no assembly: **uma divisão de ponto flutuante por célula
distante**.

**Por que ela estava lá.** O predicado do cap é a expressão que o `shade_hit`
clampa, `d_blocks * (1.0f / ray_fog_distance) >= MAX_FOG`, e
`ray_fog_distance` é uma variável de arquivo. O walk chama funções dentro do
laço (`lod1_probe`, `lod1_chunk_view`, `minenano_floorf`), então o compilador
não pode assumir que ela não mudou: `divss ray_fog_distance(%rip)` fica dentro
do laço — cerca de 800.000 divisões por frame na vista `water`, e no VFP do
alvo uma divisão sem pipeline.

**O que mudou.** As invariantes sobem para locais na entrada do walk
(`inv_fog`, `fog_cap_blocks`, `lod1_cell_f`, `post_fog_cap`, `section_skip`).
Cada expressão é a mesma aritmética de operandos que o laço recalculava, então
os valores — e o frame — são idênticos por construção. O mesmo padrão apareceu
em outros dois lugares e recebeu o mesmo tratamento: o walk detalhado relia
`section_skip_enabled` a cada voxel (`cast_impl`), e o `shade_hit`, uma vez por
pixel, calculava `distance * (1.0f / ray_fog_distance)` — 57.600 divisões por
frame em 240². O recíproco agora mora ao lado da distância que o define
(`ray_inv_fog`), escrito só pelos dois escritores de `ray_fog_distance`, e é
publicado para o teste (`voxel_renderer_get_inv_fog_distance`).

**Identidade antes de número.** `tests/lod_post_fog_cap.c`: **0 pixels
diferentes nas 12 cenas**; `tests/test_renderer.c`: **189.493 pixels de faixa
detalhada, 0 alterados**, 0 discordâncias de faixa. E uma guarda nova no
`test_renderer.c` para o invariante que torna o recíproco seguro: a distância
tem exatamente dois escritores — orçamento de teste e preset de distância — e
os dois são exercitados (quatro fogs + todos os presets) exigindo
`inv * fog == 1`. Um escritor que mova um sem o outro deixaria os pixels
sombreados sob uma fog enquanto o cap classifica contra outra, falha que
nenhum A/B dentro de uma configuração enxerga.

**O que foi removido** (A/B intercalado no mesmo binário, 9 repetições × 12
frames, mediana do custo próprio do nível distante): `flat` **+4,345 →
+4,074 ms** (−6,2%), `relief` **+5,619 → +5,248 ms** (−6,6%), `water`
**+7,419 → +7,265 ms** (−2,1%). Detalhes, caveats e a leitura de disassembly
que é a parte durável da prova estão em `docs/LOD1_PERFORMANCE.md` §11. Nenhum
número de RG Nano é alegado.

## Iteration 37 — materiais da época: grama, grama alta, cana e cogumelos (2026-09-27)

O alvo era visual e veio das próprias texturas da era: a **grama** lia azulada
("mint"), a **grama alta** era indistinguível da **cana**, a cana mostrava
**pixels voando** ao lado do talo e os **cogumelos** tinham a calota ao
contrário — larga em cima, afinando para o chão.

**A grama virou colormap, não tinta.** No Beta 1.7.3 o `grass_top` é uma
camada de detalhe em escala de cinza e o colormap multiplica por cima; aqui o
tile agora é neutro e `tint_neutral` multiplica o tint do bioma, então a
mottle continua visível em vez de ser lavada por um blend. O topo da grama leva
o tint inteiro e o **lado** leva só onde o overhang existe: o tile 126 é uma
máscara de alpha com o desenho da franja, e `tint_covers(id, axis, step, tx,
ty, textured)` decide texel a texel. Resultado direto: a terra sob a franja
continua marrom, e o item na mão e o ícone da hotbar mostram o **lado** da
grama (antes amostravam o tile de baixo, a terra) com o tint só na franja.

**Grama alta em leque.** Sete folhas, cada uma uma linha **conectada** que
sobe da borda inferior do tile e se inclina para fora (`variation` decide
base, altura da ponta e inclinação); não há coluna central nem pixels soltos.
Medido: **0 pixels flutuantes** na componente conexa que toca o chão, contra
o caule reto que antes era o mesmo desenho da cana.

**Cana com talos sólidos.** Um talo principal largo e dois brotos
deslocados, cada um correndo até a base do tile — um bloco sozinho nunca
mostra pedaços pairando — com os anéis de nó a cada 4 linhas no RGB.
Outra vez: **0 pixels flutuantes**.

**Cogumelo de chapéu para cima.** A calota agora **alarga para baixo**
(domo de verdade, com saia mais escura onde encontra o talo) e o talo desce
até a borda inferior, então o corpo se assenta no chão em vez de flutuar.

**A cana só nasce na praia.** `plant_for_column` ganhou a regra da época: o
bloco de superfície tem de ser **areia** e alguma coluna vizinha tem de estar
abaixo do nível do mar. Antes bastava estar na faixa logo acima da água em
qualquer solo, e a cana aparecia em barranco de terra no meio do continente.
`test_worldgen` continua contando cana no mundo de teste (49 colunas) com as
demais verificações passando.

**Os probes de playtest olham como um jogador.** Duas falhas dependentes de
seed: o cenário `build` pressava TR sem mirar nada (num spawn plano não havia
bloco ao alcance e a suite lia isso como defeito) e o `craft` varria o pitch
só para baixo, marchando por cima do ângulo que funcionava. Agora os dois
mirem — o `build` segura o olhar para baixo até o raio achar algo, e o `craft`
varre para baixo e de volta para cima, pulando o próprio bloco sob a mira
(o `TOO CLOSE` legítimo). Ambos rodam com **0 defeitos** em execução isolada.

## Iteration 36 — mobs: o mundo ganha vida (2026-09-27)

O trabalho pendente era o **B5**: o módulo de mobs estava escrito, testado e
**desligado**. `mobs_enabled` valia 0 em todo lugar, `mobs.c` não estava em
nenhuma linha de build — então **todo binário que linka `game.c` deixou de
linkar** — e `tests/test_mobs.c` não era chamado por ninguém. Esta passagem
termina o que faltava, liga a frente no jogo real e prova o caminho do jogador.

**B5 — simulação determinística de mobs (`src/game/mobs.[ch]`).** Um pool fixo
de 24 corpos, sem alocação, sem `rand()` e sem `time()`: o mesmo seed e a mesma
sequência de updates produzem bytes idênticos. O módulo não conhece o mundo —
recebe callbacks (`solid_at`, `free_at`, `light_at`, `ground_y`, `damage_player`,
`on_death`) — então ele linka sozinho no `test_mobs.c`. Quatro passivos (porco,
vaca, ovelha, galinha) e quatro hostis (zumbi, esqueleto, creeper, aranha); os
passivos vagueiam e pastam, os hostis perseguem e batem a cada 1 s de contato.
O spawn é um anel de 10–17 blocos ao redor do jogador, uma checagem a cada 20 s
com três tentativas, e a luz decide a família: passivo com luz ≥ 8, hostil no
escuro ou à noite (`is_night` afrouxa a regra da luz, como na época). Despawna
em 300 s ou quando o mundo deixa de sustentar o corpo.

**O golpe contra a escavação.** O botão de minerar ganhou uma pergunta antes: *tem
corpo vivo ao alcance?* O alcance é do módulo (`mobs_nearest_within`) e a linha
de visão é desta camada (`game_line_of_sight`, uma marcha de 0,25 bloco);
consulta e efeito ficaram separados (`mobs_damage_slot`) justamente para que o
jogo decida antes de acertar. A consequência que importa: **um mob atrás de uma
parede não toma o golpe nem rouba a pressão do bloco**, e a mão vazia continua
valendo 1 de dano, com a espada escalando 2/3/3/4 pelo tier
(madeira/pedra/ferro/diamante). `game_ray_target` e a visão agora compartilham
`ray_stops_at`, uma lista só do que termina o raio de mira.

**Desenho.** `draw_mobs` no renderer: billboard de dois blocos projetado na
mesma base da câmera, paleta fixa por família (porco rosa, vaca escura, ovelha
branca, galinha branca, zumbi verde, esqueleto cinza, creeper verde-escuro,
aranha preta), flash de dano de um frame e **uma** oclusão por corpo (o mesmo
raio DDA dos fragmentos de partícula). Medido no playtest: um corpo em pé a 1,5
bloco ocupa **2.184 pixels** de um quadro 240×240.

**Ligado no programa, quieto nos testes.** `src/main.c` faz a única coisa que
faltava: `game.mobs_enabled = 1`, na sessão de embarque. O campo continua 0 em
toda a suíte de host que linka `game.c`, porque entidades que entram na mira
mudariam resultados antigos (mineração, drops, saves) — o motivo está escrito no
campo, e o playtest tem um cenário próprio para ligá-lo.

**Nada disso vai para o save.** O pool não é serializado: o formato MNR2 não
mudou um byte, e um mundo recarregado nasce sem mobs — vivos dispersam no
carregamento, como decidido (e como o item de drop também faz).

**Playtest: cenário `mobs` (sexto).** Prova o que só o caminho do jogador pode
provar: vida ambiente (um mob apareceu depois de 40 s de jogo, com o timer de
20 s), o corpo chegando à tela (o mesmo quadro desenhado com e sem o pool,
comparado pixel a pixel), **oito pressões de `R`** matando uma ovelha sem editar
bloco nenhum, a lã dropando e sendo apanhada ao andar, e um zumbi a 2,8 blocos
tirando 1 de vida depois de 85 frames. Zero defeitos.

**Um defeito de harness que estava escondido.** `find_solid_ground` (a sonda que
escolhe uma coluna seca pelo oráculo) testava `if (!worldgen_block_at(...))` —
mas `WORLDGEN_OK` é 0, então **todo sucesso era lido como recusa** e a busca
nunca encontrava nada. As sondas de queda e de mesa caíam caladas no ramo "sem
terreno seco": a queda de 20 blocos não era exercitada e a mesa era colocada
onde o jogador estava. Agora o teste é `!= WORLDGEN_OK`, a queda é medida de
verdade (17 de dano), e a mesa é colocada numa coluna seca com os pés em
`gy + 1` — com os pés dentro do bloco, a mira cai na própria célula e o jogo
recusa com `TOO CLOSE`, que foi como o defeito apareceu.

**Build.** `mobs.c` entrou em **todas** as linhas que linkam `game.c`:
`tests/run.ps1` (11 compilações), `tests/run.sh` (11), os scripts de preview e
benchmark (`render-preview`, `render-demo`, `profile-stages`,
`benchmark-renderer`, `lod-benchmark`, `lod0-audit`, `post-fog-quantify`) e a
suíte de performance (`run-performance-suite.sh/.ps1`). `tests/test_mobs.c`
virou um passo da suíte host, ao lado de `test_shapes.c`; e `shapes.c` — que
estava no HEAD sem estar em `build.ps1`/`scripts/build.sh` — passou a ser
compilado no binário ARM.

## Iteration 35 — ferramentas completas, receitas e o hitch do fsync (2026-09-26)

Pedido do jogador desta rodada: **A1** (hitch de edição), **A2** (orçamento de
frame no aparelho), **B4** (ferramentas), **B7** (receitas escolhíveis, sem
grade manual porque a tela é 240×240), partículas saindo do bloco ao minerar, e
remover o botão `CALIBRATE` do menu de pause.

**A1 — um `fsync` por commit de coluna.** `region_store_commit_write_column`
fazia dois: um depois do payload e outro depois do índice. O `fsync` descarrega
todas as páginas sujas do mesmo arquivo, então o segundo já tornava durável o
payload escrito antes; um crash entre os dois deixava *nem* payload *nem* índice
duráveis, e o slot de índice anterior continuava válido. O sync redundante caiu
e o contrato de durabilidade é o mesmo: ou os dois são duráveis, ou a coluna
recarrega como estava. Medição aberta que isto ataca: **94–125 ms num único
frame** para editar um bloco.

**A2 — um degrau abaixo de 160.** Mesmo a 160×160 o modelo calibrado dá ~27 ms,
que já é o orçamento de 30 FPS inteiro. `RENDER_144` entrou na escada `AUTO` e no
menu (`AUTO / 240 / 200 / 176 / 160 / 144`); o valor é **anexado** ao enum, então
todo `render_size` já gravado continua significando o mesmo.

**B7 — receitas escolhíveis: 19 → 45.** Treze receitas de bloco/itens que o
mundo realmente entrega: sandstone, três lajes (`BLOCK_SLAB` de tábuas, pedregulho
e arenito), porta de ferro, placa, alavanca, botão, duas placas de pressão,
tocha de redstone, trilho e trilho energizado. O navegador ganhou **paginação**:
esquerda/direita pula 5 receitas (`CRAFT_PAGE_STEP`), porque 45 entradas a uma
por vez é inutilizável num painel de 240 px. O painel cresceu de 142 para 152 px
para caber o rodapé em duas linhas (`UP DOWN RECIPE   LEFT RIGHT PAGE` /
`A MAKE   B CLOSE`).

**B4 — o conjunto clássico de ferramentas.** O slot equipado passou a ter
**tipo** (`tool_kind`: picareta, machado, pá, espada, tesoura) além do tier de
material, que agora é compartilhado por todas: `tool_durability_for()` dá a
durabilidade (60/132/251/1562 e 238 para a tesoura) e a curva de velocidade é a
mesma. O que muda é para que bloco cada uma serve (`mining_best_tool`): machado
em madeira, pá em terra/areia/arenito/cascalho/argila/neve, tesoura em folhas,
espada em teia.

- **Correção de regra que a generalização expôs:** `break_will_remove` comparava
  só o tier. Com um machado de diamante, minério de ferro (`required = IRON`)
  era colhido por um machado. A família de pedra passou a exigir
  `tool_kind == TOOL_PICKAXE`; sem isso o tier mais alto do jogo herdava uma
  regra de picareta.
- **Tesoura funcional:** com tesoura equipada, folhas dropam folhas em vez de
  1-em-16 muda. O drop de folhas agora cobre as três espécies
  (`BLOCK_LEAVES`, `BLOCK_BIRCH_LEAVES`, `BLOCK_SPRUCE_LEAVES`), não só a
  original.
- **HUD:** `pickaxe_label` virou `tool_label` com nomes curtos
  (`DIA SHOV 1562/1562`, `SHEAR 238/238`, `NO TOOL`), dimensionado para o pior
  caso na fonte scale 2.
- **Save:** `tool_kind` foi **anexado ao fim do manifesto**, depois da versão do
  gerador, seguindo o mesmo padrão de `game_mode`. Um manifesto antigo termina
  antes e é lido de volta como a picareta que o tier já descrevia — sem bump de
  versão e sem perder mundo.
- **Um slot, documentado:** craftar outra ferramenta substitui a equipada;
  recraftar a mesma em tier igual ou pior é recusado. Ver `docs/LIMITATIONS.md`.

**Mineração mostra o bloco se desfazendo.** O burst de quebra continua, e agora
`emit_break_particles` recebe uma contagem: com o botão de minerar segurado num
bloco de dureza, sai **uma lasca a cada 0,11 s** (`MINING_PARTICLE_INTERVAL`)
da célula mirada, então o progresso é visível antes da rachadura ficar densa. O
teste de partículas do `test_game.c` foi endurecido no caminho: ele capturava
**uma** idade e comparava todas as partículas vivas com ela, o que só valia
enquanto todas nasciam no mesmo frame; agora compara **por slot**.

**`CALIBRATE` saiu do menu de pause**, a pedido. O módulo (`src/game/calib.c`),
os estágios do renderer e o auto-teste de host (`tests/test_calib.c`)
permanecem e continuam rodando na suíte, então o instrumento pode ser religado a
um build de depuração sem redescobrir nada.

**B2 — módulo de geometria de bloco (novo, testado).** `src/game/shapes.[ch]`
descreve as caixas de colisão célula-local de lajes, escadas, cercas, portas,
camas, camadas de neve, bolo e tocha, mais a classificação sólido/passável, com
`SHAPE_MAX_BOXES` para o chamador dimensionar buffer sem alocar. `tests/test_shapes.c`
passa. **Ainda não está ligado** ao raycaster nem à colisão: fazer isso exige
interseção raio-caixa por célula no DDA e é a próxima fase (lajes e escadas hoje
colidem e são desenhadas como cubos cheios).

> **Superado por `0df21c4`.** O módulo foi ligado ao raycaster, à mira e à
> colisão nesse commit; o que continua ausente é apenas a geometria *desenhada*
> (a face atingida é texturizada na fronteira da célula). Estado atual e
> referências de linha: `docs/LIMITATIONS.md`. O parágrafo acima descreve o
> estado no momento em que foi escrito, não o de hoje.

## Iteration 34 — Sessão de playtest sem dispositivo: o que o jogador vê (2026-09-26)

Sessão roteirizada nova (`tests/playtest_session.c`, ligada em `tests/run.ps1`
e `tests/run.sh`): dirige a cadeia de produção por **pressões de botão reais**
— evdev → `input_events` (L toque/acorde) → `input_map` → `game_update` →
streaming → renderer — e escreve uma captura PPM por ponto de checagem. Cinco
cenários: instalação limpa (título → novo mundo → andar → minerar → craftar →
salvar), segunda abertura, sobrevivência (queda, afogamento, morte), build
criativo, mesa de craft. Nada nele chama função de jogo direto: só botão.

**Defeitos encontrados e corrigidos**

- **Criar mundo travava o frame loop.** `game_new_world` drenava a janela 5x5
  inteira e buscava o spawn por conta própria: 1 frame, 0 frames de renderização
  de progresso (medido: 109–187 ms num só frame no host; no aparelho, segundos)
  enquanto a tela do título ficava congelada. Agora ele **pede** o mundo
  (`needs_spawn_search`) e `game_load_progress` faz o streaming, 1 unidade por
  frame, exatamente como um load. A decisão de pose (busca de spawn ou
  recuperação de pose) tem um dono só: `settle_pose_after_window`.
- **A tela não dizia que estava carregando.** Enquanto `world_ready == 0` o
  renderer desenhava o mundo (célula não carregada lê como bedrock ⇒ névoa) e
  nada mais. Agora desenha `draw_loading_screen`: GENERATING/LOADING WORLD e o
  progresso real (`world_ready_count`/`WORLD_CACHE_COLUMNS`).
- **Morrer mostrava "NEW WORLD".** `game_damage` reusava o status de criação de
  mundo no respawn. Agora é `STATUS_RESPAWNED`.
- **Colocar bloco em silêncio.** `interact` falhava em cinco caminhos sem dizer
  nada (sem alvo, corpo no caminho, pilha vazia, célula ocupada, borda do
  mundo). Agora `place_target` devolve `InteractResult` e o HUD mostra NOTHING
  TO BUILD ON / TOO CLOSE / NO BLOCKS LEFT / CANNOT PLACE, **uma vez por
  pressão** (o botão segurado repete a cada 0,22 s). Minerar sem picareta
  suficiente passou a avisar NEEDS A PICKAXE na pressão, em vez de 15 s de
  silêncio.
- **Duas APIs de streaming com significados diferentes.**
  `game_world_stream_step` avançava a fila sem nunca terminar a transição de
  carga (pose não resolvida, `world_ready` intacto); quem a usasse ficava com o
  jogador na pose provisória. Removida: `game_load_progress` é a única entrada
  (o teste de jogo falhava exatamente por essa diferença latente).
- **Um dono para o toast de status**: `game_notify` / `game_notify_for`
  substituem 20 atribuições duplicadas de `status_message`/`status_timer`
  (`src/game/game.c`, `src/main.c`); `game_status_is_bad` é a única lista de
  mensagens de falha, lida pelo HUD e pela tela de título.

**Medições novas (host, sinais de regressão)**

- Novo mundo: 354 unidades de streaming = 5,90 s de tela de carregamento, com
  o frame mais lento em 109 ms (antes: 1 frame bloqueado de 109–187 ms).
- Editar um bloco custa **94–125 ms num único frame** (commit da coluna: dois
  `fsync`); é o item de performance aberto que sobrou deste passe.
- **Robustez contra sementes novas**: cada NEW WORLD usa `fresh_seed()`
  (tempo), então cada execução da sessão anda em terreno diferente. As sondas
  foram endurecidas para isso: a caminhada tem até 3 pernas com virada entre
  elas (spawn bloqueado é fato da seed, não defeito), stall ignora frames sob
  o banner LOADING (segurar na borda de streaming é comportamento anunciado,
  não parede silenciosa), a queda pousa em coluna seca achada pelo oráculo do
  gerador (água cancela dano de queda), o afogamento entra no mar do oráculo
  quando a chegada é rasa, e a mesa de craft quebra a planta que rouba a mira
  (TALL GRASS/DEAD BUSH pegam o raio antes da mesa). O guard de colocação usa
  `changed_blocks` (em criativo a pilha não diminui por design). Três
  execuções seguidas do `all` com 0 defeitos.

## Iteration 33 — LOD0 conditional section-entry vertical occupancy **ADOPTED (FAR-only)** (2026-09-27)

Reuso do metadado `section_min/max` (Iteração 32, NOT ADOPTED por custo
por-voxel +0,40…+1,16 ms): a decisão passa a **uma vez por entrada de seção**
— intervalo `Y(t_enter)→Y(t_exit)` (mults com `ddd` pré-computado, zero
divisões) vs `[min,max]`; sem interseção ⇒ simulação DDA bit-exata até a saída
(sem loads); com interseção ⇒ DDA normal com zero verificações verticais
(`ent_valid`, invalidação em passo-Y/chunk/jumps).

- **Gate:** 0 px em 12×240²/176²/160² + 112 raios sintéticos; `tests==entries
  << cells` (sky 297 k vs 1.328 k); `section_skips` idênticos (complementar).
- **Células:** sky −882 k, water −1.573 k, region −988 k, border −706 k,
  low −525 k, flat −382 k, seam −251 k, descending −206 k, worldgen −184 k,
  high −90 k; down/far 0.
- **Frame lean (64 pares, 3 runs):** sky −16 %, water −21 %, region −18 %,
  border −15 %, flat −9 %, low −10 %, seam/high/worldgen/descending −1…−5 %;
  só down +2,2 % (+0,25 ms) e far +1,4 % (+0,20 ms, sem oportunidade).
- **Shipping:** default ON + preset FAR-only (SHORT/NORMAL preservam budget).
- Relatório (16 seções): `docs/LOD0_SECTION_ENTRY_VERTICAL_REPORT.md`.

## Iteration 32 — LOD0 vertical empty-space skip medido e **NOT ADOPTED** (2026-09-26)

Fase do AR dentro de seção não-vazia (raio em Y alto, terreno em Y baixo da
mesma seção): metadado mínimo `section_min/max` por seção 16³ (conservativo,
expand sem shrink, 16 B/coluna, derivado no load), salto bit-exato por
**simulação** do DDA (mesmas ops/tie-break, sem divisão/floor — 0 px por
construção; protótipo por divisão morto no código após 1 px estável em water
por 1 ulp no texel 6→7).

- **Gate:** 0 px em 12 cenas × 240²/176²/160² (64 pares cada) + 72 raios
  sintéticos + 200 seções de metadados; `section_skips` idênticos (complementar
  ao section skip, nunca rouba).
- **Células:** sky −1,27 M (−57 %), water −1,79 M (−59 %), region −1,30 M,
  border −0,92 M, low −0,61 M, flat −0,44 M, seam −0,37 M, descending −0,38 M,
  worldgen −0,23 M, high −0,13 M; down/far +0.
- **Frame lean (contadores off, 64 pares, 3 runs 240²):** sky −1,53, water
  −3,51, region −2,22, border −1,67, high −0,23 — mas down **+1,16 (+12 %)**,
  flat +0,77, worldgen +1,11, seam +0,67, low +0,40, descending +0,41 (estáveis
  nas 3 runs; 176²/160² repetem os sinais). Média −0,39 ms com 6 perdas.
- **Decisão: NOT ADOPTED** (benefício inconsistente nas abertas + custo em
  densas). Default `0`, switch de teste, release dobra para nada; sem tocar
  section skip, LOD1, post-fog, cache, water resume.
- Relatório (17 seções + tabelas): `docs/LOD0_VERTICAL_SKIP_REPORT.md`.

## Iteration 31 — Cast LOD0 primário: índice incremental medido e **NOT ADOPTED** (2026-09-25)

Fase do cast primário: medir o custo real, escolher **uma** otimização, gater
0 px e decidir. A auditoria mostrou que a bookkeeping por iteração é o que
sobrou depois de o skip de seção já remover o ar de seções vazias, e a única
candidata puramente aritmética era o **rebuild absoluto do índice de bloco a
cada iteração** (`(y&15)*256 + (z&15)*16 + (x&15) + (y>>4)*4096`).

- **Mudança única:** o índice passa a ser carregado no passo simples
  (+1 x, +16 z, +256 y — e o ±256 vale atravessando seção, `15→16`); jump e
  re-resolve de chunk mantêm o rebuild absoluto. É **bit-exato por
  construção**: nenhum t é recalculado, então a célula, a face e o hit são os
  mesmos.
- **Gate de imagem:** **0 px** em 12 cenas × 240²/176²/160² × contadores
  on/off (72 comparações de frame, 64 pares cada), com `cells0`, `skips_lod0`
  e `rays` idênticos entre braços.
- **A/B interleaved (64 pares, 240², shipping-equivalente = contadores off,
  3 execuções):** média **−0,118 ms** (0,4 % do frame), 29/36 negativas, mas
  4 cenas **trocam de sinal** entre execuções e o spread por cena chega a
  **1,75 ms**. Com contadores ligados, duas execuções do mesmo A/B dão
  **sinais opostos** (+0,5 ms médio vs −0,19 ms médio). O relógio cast-only
  sugere −0,02…−0,48 ms em 10 de 12 cenas, mas o frame não reproduz.
- **Decisão: NOT ADOPTED** (regra de parada: ganho dentro do ruído). O código
  fica com `index_incremental_enabled = 0` + switch de teste, precedente do
  probe cache LOD1, para o A/B ser reproduzível; no release o compilador
  elimina o switch (asm sem nenhuma referência de código ao símbolo).
- **Achado extra (Fase 5, `skipab`):** o skip de seção mede **−15,9 ms** em
  `far`, **−18,1 ms** em `high`, **−10,0 ms** em `border`, **−8,4 ms** em
  `sky` — e **custa** onde não dispara: `down` **+0,71 ms** com as células
  idênticas, `water` +2,13 ms, `region` +0,80 ms. `skip_pool = cells0` em
  todas as cenas. O salto calcula o t da face por divisão, então o skip
  **não** é byte-idêntico em ângulo rasante (1 px/par em `descending`,
  70 comparações acumuladas) — não veio desta fase.
- **Regressão:** `tests/run.ps1` exit 0; `build.ps1` (ARM) exit 0, 0 erros,
  0 warnings. `ARM/DEVICE MEASUREMENT UNAVAILABLE`.
- Relatório completo (16 seções + tabela obrigatória):
  `docs/LOD0_PRIMARY_CAST_REPORT.md`.

## Iteration 30 — Água: o re-cast continua o walk em vez de recomeçar (2026-09-25)

Primeira otimização da fase de água/transparência, escolhida depois da
auditoria do segundo cast. O caminho antigo fazia `cast(game, rx, ry, rz, 1,
…)` **do zero**, com a mesma origem da câmera, re-caminhando todas as células
anteriores à superfície que o cast primário acabara de caminhar.

- **Instrumentado antes de decidir:** `water_recast_empty_cells`,
  `water_back_near`, `water_back_deep` (test build) e `AB_PAIRS` 40 → 64 com
  gate de pixels por par. O `water_recast_skips = 0` ficou explicado: o pool de
  células em seção all-air dentro do re-cast é **0** — não era buraco de
  instrumentação.
- **Baseline (cena `water`, 64 pares interleaved):** água ON vs passthrough
  **+10,34 ms (+21,2 %)**; re-cast com **1.425.475** células, das quais
  **339.452 (23,8 %)** eram prefixo.
- **Otimização única:** `CastLanding` guarda o **estado vivo** do walk no hit
  (célula, `tx/ty/tz`, `travelled`, face, `index`, coluna resolvida, iterações
  gastas) e o re-cast **continua** a partir dele (`cast_resume`). Como o estado
  é transportado, não reconstruído, a igualdade é estrutural. Hit de água vindo
  do nível distante não tem célula detalhada para continuar e mantém o caminho
  antigo, byte a byte.
- **Orçamento herdado:** a continuação roda `ray_max_steps − steps_used`
  iterações. Sem isso, sob os presets SHORT/NORMAL o re-cast alcançava um fundo
  que o caminho antigo não tinha passos para ver — **1.992 px** diferentes em
  SHORT e **6.255 px** em NORMAL (0 px em FAR). Com o orçamento herdado:
  **0 px nos três presets**. Achado registrado em §7 do relatório.
- **Resultado (mesmo binário, 64 pares, cena `water`):** **−1,79 ms (−8,6 %)**
  em SHORT, **−2,09 ms (−7,7 %)** em NORMAL, **−2,75 a −2,89 ms (−5,8 % a
  −6,1 %)** em FAR. Trabalho removido: **325.010 células LOD0** por frame
  (−9,6 % do total, −22,8 % do re-cast, −95,7 % do prefixo), **38.132
  `world_lookups`**; o bloco de água cai de 17,77 ms para 14,84 ms no relógio
  de teste. Custo da água na cena: **+10,34 → +7,48 ms** (−28 %).
- **Gate visual:** 0 px em 12 cenas (240²), em 176²/160², e nos 3 presets de
  render distance via `render_preview` (`-WaterResume` novo, argv[17]);
  classificação por pixel idêntica (213 raso-imediato / 540 raso / 33.300
  profundo / 0 céu) e contadores do LOD1 bit a bit iguais.
- **Regressão:** `tests/run.ps1` exit 0; `build.ps1` (ARM release) 0 errors,
  0 warnings. `ARM/DEVICE MEASUREMENT UNAVAILABLE` — projeção, não medição.
- Relatório completo (16 seções): `docs/WATER_RENDER_REPORT.md`.

## Iteration 29 — L deixa de ser toque×tempo: soltar coloca, parceiro faz o acorde (2026-09-25)

Sintoma no aparelho: um clique rápido em `L` não colocava bloco e, ao segurar,
o HUD abria o leque de ações. Investigação dirigindo o parser de eventos real e
o mapper real (`build/l_probe.c`, gitignored) mostrou duas causas:

- **Conflito por tempo.** `L` só colocava se fosse solto **antes de 200 ms**; a
  partir daí virava o modificador. Um toque de ombro real dura 180–300 ms, então
  boa parte dos toques caía no lado do modificador e não colocava nada.
- **Conflito por parceiro.** `chord_partner_down` incluía `A`/`B`/`X`/`Y` (a
  câmera) e `←`/`→` (o strafe). Girar a câmera ou dar strafe e então tocar `L`
  era reclassificado como acorde → nenhuma colocação; andar para a frente
  (D-pad ↑, não-parceiro) colocava. Inconsistente.

**Correção (chord-first, sem limiar de tempo).** `resolve_modifier` agora decide
por **borda de descida de um parceiro durante a pressão de `L`**
(`chord_partner_pressed`):

```text
  IDLE --L down--> PENDING --released, no partner--> IDLE + PLACE
                       |
                       +--partner PRESSED while L down--> CHORD (modifier)
```

- Soltar `L` coloca, **qualquer que seja a duração**.
- Um parceiro **já segurado** quando `L` desce (câmera/strafe) **não** é acorde:
  a colocação continua.
- Removidos `RG_L_HELD`, `RG_NANO_L_TAP_THRESHOLD`, os campos `l_timer`/
  `l_threshold` e `rg_nano_input_set_tap_threshold`; `rg_nano_input_modifier_active`
  agora é `CHORD` apenas.
- Testes reescritos para a nova spec (`test_input_tap_hold.c`,
  `test_lod_input.c`, bloco fim-a-fim de `test_controls_integration.c`),
  cobrindo: hold longo coloca; parceiro pré-segurado não consome a colocação;
  acorde com `L`+parceiro não coloca no release; invariante de 1 colocação/frame.
- Docs: `docs/CONTROLS.md` (§3, §4, §5.2, §5.2.1, §5.3, §6.5),
  `docs/LIMITATIONS.md`, `tests/benchmark-device.md` §7 (procedimento físico
  atualizado para o comportamento chord-first).
- Verificado: `tests/run.ps1` exit 0 e `build.ps1` (ARM release) 0 errors/0
  warnings.

## Iteration 28 — Frame-column cache do cast LOD0: build release corrigido e A/B medido (2026-09-25)

A fase corrige primeiro o estado quebrado e só então mede a otimização já
implementada — sem abrir uma segunda otimização.

- **Bug de release (CORRIGIDO).** As `static frame_col_*` do frame-column
  cache estavam dentro de `#ifdef MINENANO_TESTING`, mas os usos no caminho
  shipping ficam fora; o build release (que não define a macro) falhava com
  ~12 `use of undeclared identifier`. As statics foram movidas para fora do
  bloco (precedente de `hud_enabled`); dentro do bloco ficou só o setter de
  teste. Verificado: `build.ps1` (ARM release) e a linha `-DMINENANO_TESTING`
  do `tests/lod0-audit.ps1` compilam com **0 errors / 0 warnings**.
- **A/B interleaved (`cacheab`) das 12 cenas, 3 execuções.** Convenção do
  CSV: **A = cache ON, B = cache OFF** (delta negativo ⇒ cache mais rápido).
  Média **−0,106 ms/frame @240²** (sd 0,092), sinal consistente em 11/12
  cenas (`high`/`worldgen` ruído). Escala com o número de raios: −0,056 @176²,
  −0,053 @160².
- **Gate visual:** **0 pixels** de diferença em 36 comparações de frame
  inteiro + sweep de resolução + evidência `render_preview` (`far`/`water`
  BEFORE/AFTER idênticas, DIFF preto). Controle de método: `far` vs `water`
  difere 49.460 px.
- **Regressão:** `tests/run.ps1` exit 0 (suíte completa verde, incl.
  post-fog cap) e `build.ps1` exit 0.
- **Decisão: ADOPTED** (`frame_col_cache_enabled = 1`). Próximo gargalo:
  volume de iterações de célula do LOD0 e o overlap cast⇄shade.
- Detalhes e a tabela por cena em `docs/LOD0_CAST_REPORT.md`.

## Iteration 27 — Colunas deslocadas e árvores cortadas: reuso de região entre seeds, regra árvore×feature, lábio FAR medido (2026-09-26)

Sintoma: colunas de terreno como se um chunk tivesse gerado mais acima e
árvores incompletas — no primeiro mundo e, mais frequente, após NEW WORLD.

- **Causa nº1 (NEW WORLD): reuso de região entre seeds (CONFIRMADO e
  CORRIGIDO).** `game_new_world` trocava a seed sem invalidar os
  `r.<x>.<z>.mnr`, e os registros não guardavam seed nem versão do gerador:
  colunas da seed antiga carregavam como `OK` sob a seed nova. Agora cada
  record é carimbado com `(seed, generator_version)` no prefixo
  (`region_store.c`, bytes 112/119, cobertos pelo `record_crc`); mismatch lê
   `REGION_MISSING` e regenera em silêncio. `world.dat` grava a versão do
   gerador após `game_mode` e o load recusa manifesto de gerador
   irreproduzível; manifestos antigos continuam válidos. NEW WORLD e LOAD
   fixam a chave da sessão; arquivos NÃO são apagados (só colunas editadas
   são persistidas, então o peso morto é pequeno) e um load posterior na
   mesma sessão reencontra as edições do mundo anterior — propriedade
   coberta pelo teste cross-chunk de `test_game.c`. Teste novo em
   `tests/test_region_store.c`: mesma chave lê OK, outra chave dá MISSING
   (seções e fornalhas), chave sobrevive ao reopen, registro legado (pad
   zerado) regenera.
- **Causa nº2 (árvores): feature sobrescrevia árvore (CORRIGIDO).**
  Structures carimbam por último e sempre vencem, então um anchor dentro de
  torre/vila virava tronco cortado. `tree_for_chunk` agora rejeita anchors
  com a coluna do tronco dentro do bbox de feature (`worldgen.c`), sem
  circularidade (features só leem altura/bioma); LOD1 herda via
  `worldgen_block_at`. Teste novo em `tests/test_worldgen.c`: zero runs de
  WOOD ≥4 enraizados na superfície dentro de bboxes em 2 seeds (postes de
  torre isentos).
- **Causa nº3 (FAR): lábio de handoff MEDIDO, sem defeito.** Mesma pose
  (`far`, FAR): LOD OFF×ON difere 20.812/57.600 px (36%), todos nas linhas
  116–239 (faixa do horizonte, delta máx 44 em cor com fog) — extensão
  pretendida de horizonte, campo próximo idêntico. Em NORMAL: 0 px. Sem
  coluna deslocada vinda do handoff.

## Iteration 26 — Persistência provada, 2 bugs de load corrigidos, streaming/temporal medidos, gargalo LOD1 atribuído (2026-09-25)

A fase fechou as provas que faltavam com testes novos (4 na suíte) e dois
bugs reais de LOAD corrigidos. Relatório completo com evidências em
`docs/PHASE_REPORT_PERSISTENCE_LOD1.md`.

- **Persistência real (PASS).** `tests/test_persistence.c` executa o caminho
de jogo inteiro: WRITE (game_save → region files no disco) → CLOSE →
REOPEN (game_alloc novo) → READ (game_load), 3 sessões, 2 saves, edições
múltiplas na mesma célula e na costura de região, hash byte-a-byte de 11
colunas — **0 divergências**, `r.0.0.mnr`/`r.1.1.mnr` verificados no disco.
- **Bug 1 (load perdia a pose).** `game_load` chamava a recuperação de pose
ANTES de qualquer coluna existir: game_block lia BEDROCK em toda parte, a
pose salva era declarada insegura e o jogador caía no fallback do centro do
mundo em TODO load. Corrigido em `save.c` (a recuperação diferida em
game_load_progress já era o caminho certo); teste prova pose bit-idêntica.
- **Bug 2 (LOD sem re-key no load).** O horizonte distante continuava
derivado da seed antiga depois de LOAD. `lod_set_seed` agora é chamado no
carregar; sonda de 75 células vs oráculo = 0 divergências.
- **Detector A–E (PASS).** `tests/test_floating_structures.c`: 100 seeds,
componentes 6-conectados com âncora no fundo do mundo. **E (acima da
superfície) = 0**; 32 achados subterrâneos classificados (carve × minério,
decisão de gameplay); 37 "acima" são categoria D — copas cortadas pela borda
do box, provado por slice.
- **Streaming (PASS).** 6 ordens (radial, 4 caminhadas, eviction) até a
mesma janela: hash idêntico e **0 pixels diferentes** na imagem final
(`tests/test_streaming_order.c`; PPMs/PNGs em `docs/images/streaming/`).
- **LOD temporal (PASS com número).** Câmera fixa, fronteira móvel:
troca = **2.997 px** (12,5% da tela), 8/8 frames transientes idênticos a um
dos dois estados (não existe terceira imagem), fill do horizonte completo
no frame 48, pior passo = 76% do próprio pop → **acceptable**
(`tests/test_lod_temporal.c`; imagens em `docs/images/lodtemp/`).
- **Auditoria LOD1 (gargalo = probes).** `tests/lod_cost_audit.c` + contador
novo `section_skips_lod1`: o delta de ~5,1 ms é **~83% probes** (4,2 ms),
não DDA (1,5 ms) nem saltos (0,26 ms); modelo aditivo fecha com −0,99 ms
(~5%). O estágio LOD PROBE isolado superestima o custo in-frame.
- **Otimização NÃO adotada (regra de parada).** A view direta do chunk
(`lod1_chunk_view` + fast path no renderer) é byte-idêntica (20 poses) mas o
A/B interleaved de 80 poses deu **mediana +0,002 ms — sem ganho
mensurável**. Shipping continua no probe plain; switch fica default OFF e
re-executável.
- **Evidência visual surfada.** 35 PNGs novos (worldgen nas costuras de
chunk/região, 6 trajetórias de streaming, refA/refB + rampa de fill) em
`docs/images/{phase-evidence,streaming,lodtemp}/`, com metadados no
relatório da fase.

## Iteration 25 — BENCHMARK BEFORE do LOD1, e o A/B que derruba a conclusão antiga do skip (2026-09-25)

Antes de otimizar, medir. E antes de medir, corrigir o instrumento: a linha do CSV
tinha **cinco `%llu` onde os seis contadores de trabalho pedem seis**, então
`lod1_fog_steps` era lido como `double` e **todas as colunas seguintes andavam uma
casa** — `cells_per_ray`, a fração de fog, as contagens de sonda, o split de
wall-clock e as colunas de memória de todo CSV publicado antes disto. Corrigido,
um especificador por coluna na ordem do cabeçalho; build sem avisos.

- **Matriz ortogonal.** A matriz alternava só o skip detalhado, e por isso
  `cells_lod1` era idêntico nas quatro linhas: os dois skips eram
  indistinguíveis. Agora são seis modos com **uma variável por par adjacente**
  (skip distante com o detalhado ligado, skip distante com o detalhado desligado,
  skip detalhado) e a linha ganhou `world_lookups`, `lod_lookups`,
  `section_skips`, `lod_cache_hits`, `lod_cache_misses` — sem isso uma mudança de
  tempo não se atribui a mecanismo nenhum.
- **O skip distante é ganho, não perda.** A/B pareado, uma variável por vez, host,
  40 frames, mediana, preset FAR fixado: **240² 27,094 → 23,209 ms (−3,885 ms,
  −14,3%)**, 176² −2,334 (−15,4%), 160² −1,686 (−13,7%). Com o skip detalhado
  ligado (o envio): **25,547 → 21,718 ms (−3,829 ms, −15,0%)**. Confirmação
  interleaved (9 reps × 12 frames, configurações alternadas): **−3,915 ms
  (−15,5%)** a 240², −1,903 (−13,9%) a 176², −1,596 (−13,9%) a 160². E o skip
  remove **827.595 de 1.690.474 células distantes (−49%)** com
  `max_terrain_distance` idêntico — as células que ele tira não podem mudar pixel.
  Portanto a conclusão anterior de "net loss de ~10,5 ms", tirada de
  `section_skip_ns ≈ 569`, **não vale para a implementação atual**: aquele valor é
  do perfil v1, contaminado pelo setup dentro do relógio, e o v2 já o substituiu
  por 239,75 ns. Nada no renderer foi alterado por causa dele.
- **Custo do LOD1 no host:** +5,350 ms (+32,7%) sobre a mesma cena com o nível
  distante desligado, para um horizonte de 166 blocos contra 53.
- **Cache do LOD1 é ~99% residente:** `lod_cache_misses` = 16.887 de 1.690.474
  sondas, e não se move com nenhum switch. `LOD1_UNKNOWN` é desprezível nesta
  cena.
- **Resolução é linear em pixels:** 176² (53,8% dos pixels) dá 54,6% do tempo;
  160² (44,4%) dá 45,6%. É a rota mais barata conhecida até os 33,3 ms, e é troca
  de qualidade.
- **Dois números que NÃO são ganho grátis:** 31,2% das células distantes
  (269.055 de 862.880) são percorridas **depois** de o fog saturar — provadamente
  incapazes de mudar a cor de um *acerto*, mas um teto de distância também termina
  o raio onde ele não acharia nada, o que troca cor de fog por céu: o mesmo modo de
  falha que a trilha do céu acabou de corrigir. Fica medido, não proposto.
- **Prints do jogo** (240×240, com HUD, `render_preview`):
  `docs/images/minenano-horizon-far-lod-on.png`, `-lod-off.png`, `-far-dusk.png`,
  e `minenano-short-void-below-horizon.png`, que mostra o segundo achado do céu
  (vazio abaixo do horizonte em SHORT).
- **Doc:** `docs/LOD1_OPTIMIZATION.md` (BEFORE completo, os dois vereditos de A/B,
  o defeito do instrumento, e os candidatos com a grandeza que cada um deve
  mover). `src/` inalterado: o OPK da Iteração 23 continua corrente.

## Iteration 24 — integridade do worldgen: os contratos passam, e o sintoma relatado não se reproduz (2026-09-25)

A fase pede prova de que a geração é função pura de `(seed, versão, coordenadas)`,
de que fronteiras de chunk são costuras e não paredes, de que negativos são
recusados, e de que não existe material flutuante. Tudo isso passou a ser medido
por `tests/test_worldgen_integrity.c`, que roda na suíte.

- **Oráculo = gerador, célula por célula.** `worldgen_block_at` é documentado como
  "sempre corresponde a `worldgen_generate_section`", e o LOD1 é derivado dele.
  Comparados **todos** os blocos de todas as seções de 8 chunks:
  **262.144 células, 0 divergências**. Não é amostra.
- **Ordem de geração.** O mesmo chunk gerado depois dos vizinhos em **5 ordens
  diferentes** dá **5 hashes iguais** (`2322543cc6123781`), e regerar é idempotente.
- **Negativos.** 864 coordenadas aceitas, **160 recusadas**, todo round-trip exato;
  o gerador e o campo de altura recusam chunk/coluna negativos com
  `WORLDGEN_INVALID_COORD` em vez de dobrá-los no chunk 0.
- **Costuras.** O maior degrau de altura em qualquer fronteira de chunk é **17**
  contra **20** no interior do mundo (região: 7) — a fronteira não é uma parede;
  e 2.048 blocos dos dois lados da costura x=431/432 conferem com o oráculo.
- **Unload/reload.** Coluna carregada, **despejo comprovado** (janela movida 20
  chunks), recarregada: os 32.768 blocos idênticos.
- **54 seeds**, 0 divergências, com regeração e detector em cada uma.
- **Detector de material flutuante**, em dois níveis: bloco sólido com ar abaixo e
  sem vizinho lateral, e célula distante com os seis vizinhos em ar.
  **O sintoma relatado não se reproduz**: no mundo, 1 bloco destacado em 48×48
  (seed 1374496513, `(412,74,425)`, superfície em y=78) e **0 acima da
  superfície**; nas 54 seeds, 4 blocos, **0 acima da superfície**; e **0 células
  distantes** destacadas. O teste exige que ambos continuem zero.
- **Um defeito real, localizado e NÃO corrigido.** Em `terrain_cell` o teste de
  caverna é avaliado **só na célula que está sendo escrita**, e o minério (carvão
  por célula, e patches 3×2×3 via `ore_at`) é estampado logo depois sem consultar
  o campo de escavação dos vizinhos. O resultado é minério pendurado dentro de uma
  caverna — invisível de fora (é sempre abaixo da faixa da superfície), e não o
  sintoma relatado. Fica registrado com a causa em vez de removido: corrigir é uma
  decisão de abundância de minério, não uma passagem de integridade.
- **Onde o sintoma deve ser procurado agora.** A evidência aponta para fora do
  gerador: o round-trip do region store, a entrega da janela de streaming, ou o
  handoff do LOD1. O próximo passo é capturar a pose de onde foi visto.
- **Doc:** `docs/WORLDGEN_INTEGRITY.md` (pipeline real, contratos, números, o que
  não está provado). Inalterado em `src/`: o OPK da Iteração 23 continua corrente.

## Iteration 23 — o corte do céu: uma placa reta na cor do horizonte, medida e corrigida (2026-09-25)

O céu parecia cortado no preset FAR. Não era falta de pixel nem o fog: era a
resposta do renderer para "a marcha acabou os dados", que pintava **exatamente a
cor do céu no horizonte** em todo pixel sem terreno, inclusive acima dele.

- **Causa medida, não suposta.** `handoff_haze` / `LOD1_UNKNOWN` devolvem
  `BLOCK_UNLOADED`, e `shade_hit` pintava isso com
  `shade(base = fog_color, 1.0f, MAX_FOG, fog_color)` — que é `fog_color` bit a
  bit — enquanto `sky.c` define `fog_color = sky_horizon`. O céu acima do
  horizonte é `lerp(horizonte, zênite, ray_y/|r|·3)`, que satura a ~19,5°: a
  placa era exata no horizonte e errada por até **229 de 765** (L1, RGB) mais
  acima. A borda superior da faixa fica na elevação em que "subir até o teto do
  mundo" deixa de caber no raio dos dados — daí a aresta reta.
- **Só o FAR.** Janela residente `WORLD_CACHE_SIDE 5` = ±32 blocos, cache LOD1
  `LOD1_CACHE_SIDE 7` = ±112 blocos, fog do FAR = 96 blocos contra 15 no NORMAL
  e 9 no SHORT. Em NORMAL e SHORT o fog satura **dentro** da janela e a placa é
  invisível. O defeito é a interação entre distância de fog e raio de dados, e
  FAR é o preset padrão.
- **Correção.** Em `shade_hit`, uma parada sem dados acima do horizonte (`ry > 0`)
  passa a devolver **o céu daquele raio**, que é o que o pixel pergunta
  ("terreno ou céu") e o que a fase exige: o céu é função da direção do raio, não
  de onde o cache termina. Em/abaixo do horizonte o preenchimento continua — ali
  a pergunta é "terreno ou nada", e a cor do fog lê como distância em vez de
  buraco — agora esmaecido por `distance / ray_fog_distance` em vez de forçado a
  fog cheio. A mudança é contínua no horizonte por construção, porque
  `sky_horizon == fog_color`.
- **Instrumento novo, `tests/sky_probe.c`.** 103 vistas (yaw × pitch × preset ×
  LOD × cinco câmeras) renderizadas pelo `voxel_renderer_draw` real e medidas
  contra o source map do próprio renderer. Antes: **35.563 px** no pior caso
  (62% do frame) acima do horizonte com ≥16 de diferença para o céu, **82 linhas
  de largura total** de cor plana. Depois: **0** e **0**, com o pior delta em 1.
  Zero pixels não escritos em todas as vistas, zero paradas por orçamento no FAR.
- **Segundo achado, medido e NÃO alterado.** Em SHORT/NORMAL uma parada por
  **passos** abaixo do horizonte é pintada com o gradiente de vazio em vez da cor
  do fog (9.819 px no NORMAL, 6.006 no SHORT; **0 no FAR**), embora o fog já
  tivesse saturado antes de a marcha desistir. O ramo é compartilhado com
  `miss_world`, o vazio deliberado da borda do mundo finito; separar os dois é
  uma decisão de desenho visual, não uma correção de bug, e por isso está
  relatado com magnitude em vez de alterado.
- **Evidência visual.** `docs/images/minenano-sky-cut-{far-lod-on,far-lod-off,cam-high}-{before,after}.png`,
  onde `-before` é a regra antiga reaplicada ao **mesmo** frame (o código antigo
  devolvia a cor do fog bit a bit, então a reconstrução é exata).
- **Suíte:** `sky_probe` ligado em `tests/run.sh` e `tests/run.ps1`
  (103 vistas, verde). `test_lod_complete` e `test_lod_transition` passam sem
  alteração, porque a correção muda a **cor** de um pixel sem dados, não a
  resolução: `cast()` continua devolvendo `BLOCK_UNLOADED`. OPK reconstruído e
  verificado; nenhum símbolo de teste no binário ARMv7.
- **Doc:** `docs/SKY_INTEGRITY.md`.

## Iteration 22 — segunda sessão no aparelho: perfil v2, e onde o frame realmente está (2026-09-25)

O `profile_version 2` chegou do aparelho. Com custos limpos o modelo deixa de ser
um estimador sobrevalorizado e passa a ser limite inferior também no aparelho — e a
análise de otimização pedida passa a ter números. Nenhuma mudança em `src/`.

- **Segunda sessão, outra pose.** `FRAME LOD OFF` **67,04 ms (14,9 FPS)** e
  `FRAME LOD ON` **95,65 ms (10,5 FPS)**: LOD1 custa **+28,61 ms (+42,7%)**. A
  primeira sessão deu 57,82 / 89,30 (+31,48 ms, +54%). As poses são diferentes,
  então a diferença entre as sessões é a cena e não uma regressão; o que as duas
  concordam é a forma: **+29 a +31 ms de LOD1 e o aparelho abaixo de 30 FPS com o
  LOD desligado** (57,8–67,0 ms contra os 33,3 ms da meta).
- **O modelo agora cai na mesma faixa do host.** Com o perfil v1 (custos
  contaminados) a faixa era **0,82–1,66, mediana 1,38**; com o v2 é **0,56–1,21,
  mediana 0,84**, contra 0,51–0,79 / 0,63 do host. O custo por célula mudou só
  8,7% (31,06 → 28,37 ns/cell) e a mediana do modelo mudou de 1,38 para 0,84 —
  que é a demonstração de que nada devia ter sido afirmado sobre o número antigo.
- **Um achado que o §2.3 não explicava: os custos das etapas de caminhada dependem
  da pose.** `cast_ns` não mudou entre as sessões (+1,3%) enquanto
  `section_skip_ns` caiu 58%, e uma fração de 1/512 do chunk não explica isso.
  Medido no host em 96 poses, duas vezes: **DDA 1,57–1,78×**, **CAST RAY
  8,05–10,10×**, **SECTION SKIP 2,04–2,23×**. O contador dessas etapas conta
  voltas do laço, não o trabalho feito; a ferramenta é `tests/pose_sweep.c` e o
  ratio se move um terço entre execuções, então o achado é "as etapas de caminhada
  variam de uma a duas ordens de grandeza com a pose", não três números exatos. O
  perfil v2 registra a pose, o que fixa o ponto em vez de esconder a dispersão.
- **Onde o frame está** (custos do aparelho aplicados aos frames medidos no
  aparelho): travessia de células **~73%** (no mínimo ~46%, pela dispersão acima),
  aritmética de shading ~6,7%, textura ~2,6%, escrita no framebuffer ~1,3%, não
  explicado ~16%. **Consequência para o plano: shading + framebuffer somam ~8% do
  frame; zerar os dois economiza ~5 ms de 67.** Os passos 3 e 4 do plano de
  otimização têm um teto que não chega à meta.
- **A alavanca que escala a travessia, medida.** Há exatamente um raio por pixel,
  então a travessia escala com a contagem de pixels — e escala de verdade (53,8%
  dos pixels deu 53,8% das células). Modelo com custos do aparelho, LOD
  desligado: 240² = 51,7 ms, 176² = **27,8 ms**, 160² = **23,0 ms**. Dividindo
  pela mediana de viés (0,84), isso põe o aparelho em ~33 ms a 176² e ~27 ms a
  160². É o caminho mais curto conhecido até 30 FPS, e custa resolução.
- **O skip de seção vazio, medido com os custos v2:** no `idle` com LOD desligado,
  51,71 ms ligado contra 70,80 ms desligado — **19,09 ms, 27% do frame**. É o maior
  ganho conhecido neste renderer, já embarcado, e é a régua que qualquer trabalho
  novo de travessia precisa bater.
- **LOD1 no FAR é custo de horizonte, não economia.** A janela detalhada (80
  blocos) é fixa e o nível distante estende a vista além dela: +28,6 ms medidos.
  Em SHORT e NORMAL o modelo mostra +0,3 e +0,8 ms, porque a névoa termina antes
  do handoff.
- **O benchmark passou a imprimir os quatro termos**, no CSV
  (`model_pixel_ms`, `model_shade_ms`, `model_traversal_ms`, `model_texture_ms`) e
  no resumo: o total sozinho não diz onde otimizar.
- **Os dois perfis do aparelho estão versionados** (`docs/nano_profile-rg_nano-2026-09-25.txt`
  e `-v2.txt`), porque `build/` é ignorado e a única medição de hardware do projeto
  não pode viver fora do repositório.

## Iteration 21 — o setup sai da região cronometrada: `profile_version 2` (2026-09-25)

O pedido: **corrigir o instrumento antes de qualquer decisão de otimização.** O
perfil da Iteração 20 tem dois números de frame confiáveis e três `ns/unit` de
caminhada que não são.

- **`dda_ns`, `cast_ns` e `section_skip_ns` passam a ser tratados como
  inválidos** — não "inflados": inválidos. O perfil foi gravado com o setup
  *dentro* da região cronometrada. A Iteração 20 moveu o leque de direções para o
  topo do chunk e chamou isso de correção; não era. O cronômetro é do chamador,
  então o que o estágio faz primeiro continua contado como o estágio — a mudança
  só diluiu o erro de uma vez por raio para uma vez por 32 raios, e por uma
  fração pequena o bastante para ser invisível no PC (CAST RAY de 87,2 para 88,4
  ns, DDA STEP de 1,889 para 1,884 ns/célula).
- **A correção que vale é estrutural.** `voxel_renderer_calibrate_prepare` roda a
  preparação (leque de direções, cópia do `Game` para o estágio de frame,
  enchimento do buffer dos estágios puros) e o **chamador o invoca antes de ler o
  relógio**; `voxel_renderer_calibrate` devolve 0 para um estágio não preparado,
  de modo que um estágio sem setup vira **unavailable** em vez de virar um número
  errado. `tests/test_calib.c` afirma a recusa.
- **Nenhuma otimização será decidida com o perfil atual.** O termo por célula é o
  maior termo do modelo (93% nas linhas com LOD ligado) e é justamente o termo
  sem valor. DDA, skip de seção e LOD1 esperam o perfil v2.
- **O setup que *não* era defeito.** A cópia de `Game` no estágio de frame
  (4.208 bytes) também estava dentro do relógio. Custa ~2,9 µs no aparelho
  (0,005% de um frame de 57,8 ms), então os dois números de frame da Iteração 20
  continuam de pé — e o documento passa a dizer isso, em vez de sugerir que
  estavam contaminados.
- **`profile_version 2`** grava, além do que a v1 gravava, `steps`, `fog`,
  `lod_distance` e `section_skip` ao lado de `render_dist` e da pose. Um tempo de
  frame sem a configuração em que foi medido não é comparável com nada, e o
  benchmark compara os números concretos, não só o nome do preset.
  `tests/automated_benchmark.c` avisa em voz alta quando recebe um arquivo v1.
- **OPK reconstruído** (agora `src/` mudou): SHA-256
  `74fb919a6bbc041801be6c8ea40d611b6c305818c170cf509301fa9d4ec151e6`, verificado
  com `profile_version 2` e `lod_distance` presentes no ELF ARM e sem
  instrumentação de teste.
- **Meta numérica registrada.** 30 FPS = 33,3 ms; o aparelho faz 57,8 ms **com o
  LOD desligado**, então faltam **24,5 ms (42% do frame)** antes de ligar o LOD1.
  Ordem de ataque: renderer base → LOD1 → LOD2, e os dois primeiros passos não
  podem ser decididos sem o perfil v2.

## Iteration 20 — a primeira medição real do aparelho, e o que ela derrubou (2026-09-25)

O `nano_profile.txt` do RG Nano chegou. Esta iteração registra o que ele mede,
encontra dois defeitos de método ao usá-lo, e corrige as afirmações que ele
derrubou. Relatório: `LOD1_FINAL_REPORT.md` §2, §11 a §13;
`NANO_PERFORMANCE_PROFILE.md` §2 e §4.

- **Primeiros números de hardware do projeto.** `FRAME LOD OFF` **57,82 ms
  (17,3 FPS)** e `FRAME LOD ON` **89,30 ms (11,2 FPS)**, 240×240, `resident_kib`
  **3.568 KiB**. Os dois são chamadas inteiras de `voxel_renderer_draw` no
  aparelho: **medição, não modelo.** O LOD1 custa **+31,48 ms por frame, +54%**,
  e o aparelho já está abaixo de 30 FPS **com o LOD desligado** — a taxa de
  quadros não é um problema só do LOD1.
- **O modelo calibrado não estava validado, e a documentação dizia que estava.**
  Duas causas. Primeira: o aparelho mediu os frames em **um mundo específico**
  (seed 3209048611) e o benchmark rodava em outro (0x51ed2701) — comparar os dois
  não testa coisa nenhuma. `tests/automated_benchmark.c` ganhou **`--seed=N` e
  `--seed=profile`**, e `run-performance-suite.sh`/`.ps1` agora leem `seed` do
  perfil e prendem **a execução do host e a do modelo** nele sempre que um perfil
  é aplicado; o benchmark avisa e chama a comparação de inválida quando os seeds
  diferem. Segunda: a revisão anterior citava **duas linhas escolhidas entre
  vinte** que caiam em 0,99 e 1,00. Avaliado na suíte inteira, no mundo do
  aparelho, o modelo fica em **0,82–1,66 do frame medido (mediana 1,38)**; com o
  termo por célula escalado pela fração que a trigonometria representava no PC
  (0,515), a mesma suíte vai para **0,46–0,90 (mediana 0,73)** — a faixa do PC,
  calculada com números do aparelho. Isso é **previsão, não resultado**, e é o que
  a próxima medição testa.
- **Defeito de instrumentação achado ao comparar os números do aparelho entre
  si.** `dda_ns`, `cast_ns` e `section_skip_ns` do perfil real estão inflados
  porque a trigonometria rodava *dentro* da região cronometrada. No PC, corrigir
  isso levou DDA de 3,90 para 1,89 ns/célula, CAST de 154,2 para 87,2 ns/raio e
  SECTION SKIP de 25,9 para 8,61 ns/salto. **Os dois estágios de frame não são
  afetados** — medem o caminho real de desenho —, então 57,8/89,3 ms continuam de
  pé; o que muda é o modelo, onde o termo por célula é 93% do total nos frames
  com LOD ligado.
- **Nenhuma mudança em `src/` nesta iteração.** O OPK em `dist/` é o build atual:
  re-medição é rodar `START` → `CALIBRATE` no mesmo OPK, não reconstruir nada. O
  `CALIBRATE` atual já grava `render_dist` e a pose, que o perfil antigo não tem.
- **Documentos corrigidos, não apagados.** `LOD1_FINAL_REPORT.md` §11 ("nenhum
  número de RG Nano existe neste repositório") e §12 (fórmula com o termo de
  lookup, 0,51–0,84/0,68), `NANO_PERFORMANCE_PROFILE.md` §4.1–§4.2, `README.md` e
  `ROADMAP.md` passam a trazer a medição e o estado honesto do modelo; a
  `build/model-dev-far.csv` estável (29 colunas contra um cabeçalho de 30) foi
  identificada como artefato de um build intermediário e substituída pela
  `model-dev2-far.csv`.

## Iteration 19 — instrumento de medição no aparelho, modelo calibrado e auditoria do LOD1 (2026-09-25)

O pedido era parar de depender de “joguei dez minutos e pareceu 15 FPS”. Esta
iteração constrói o instrumento, prova que ele mede o que diz medir, e separa
explicitamente três níveis de evidência: **PC**, **modelo calibrado** e
**aparelho**. Relatórios: `LOD1_FINAL_AUDIT.md`, `NANO_PERFORMANCE_PROFILE.md`,
`NANO_MEMORY.md`, `LOD1_FINAL_REPORT.md`.

- **`START` → `CALIBRATE` (tela PERFORMANCE CALIBRATION).** O aparelho não tem
  shell, então a única forma de saber quanto custa uma primitiva no Cortex-A7 é
  medi-la dentro do jogo. Quatorze estágios — **INT/FLOAT MATH, MEMCPY,
  MEM SCAN, PIXEL FILL, SHADE PIXEL, TEXTURE, WORLD LOOKUP, LOD PROBE, DDA STEP,
  CAST RAY, SECTION SKIP, FRAME LOD OFF, FRAME LOD ON** — cada um medido por um
  **orçamento de tempo fixo (400 ms)**, não por contagem fixa de iterações: o
  desempenho do aparelho é justamente a incógnita, então uma carga dimensionada
  no PC seria instantânea lá ou demoraria um minuto. Servido em fatias de 12 ms
  por frame (a tela continua redesenhando e `B` cancela) e gravado em
  **`nano_profile.txt`** no diretório do save: **nanossegundos do aparelho por
  unidade**, mais `resident_kib`. **Nenhum número do PC entra no arquivo**, e um
  estágio que não pode rodar é escrito como **unavailable**, nunca como zero —
  zero viraria uma primitiva gratuita no modelo.
- **`tests/automated_benchmark.c` foi ligado ao build e ganhou um runner.**
  Dez cenários determinísticos (idle, turn, forward, air, sky, horizon, terrain,
  water, transition, stress) × cinco configurações (LOD off/on, cada um com o
  salto de seção ligado e desligado), sem nenhum input do jogador, com mediana,
  p95, p99, pior frame, FPS médio e mínimo, frames acima do orçamento e — por
  linha — rays, células LOD0/LOD1, consultas de mundo, sondas distantes, saltos
  de seção, acertos e falhas de cache, passos desperdiçados depois da névoa,
  `lod_bytes`, chunks distantes residentes e colunas detalhadas. `./run-performance-suite.sh`
  (e `.ps1`) constrói, roda, aplica `--target=nano` quando existe perfil, e
  cross-compila ARMv7 `cortex-a7` para `qemu-arm` quando houver. **O `qemu-arm`
  não está instalado nesta máquina**, e o script degrada imprimindo o comando
  exato em vez de fingir que rodou.
- **Modelo calibrado reescrito: sem parâmetro ajustado.** A versão anterior
  aplicava proporções inventadas (0,55/0,15/0,25) ao frame do PC. Agora:
  `pixels × (pixel_ns + shade_ns) + células × dda_ns + texels × texture_ns`, onde
  os **custos** vêm do aparelho e as **contagens** vêm da execução no PC. (Um
  termo de lookup chegou a existir e foi removido ainda nesta iteração: ele junta
  leituras de array em cache com a resolução de coluna por chunk, que custa umas
  trinta vezes mais, e superestimava os frames do aparelho em ~1,9×.) Chave
  ausente no perfil = termo ausente e reportado, nunca zero silencioso.
  **Validado no host com um perfil do host** (ou seja, contra o próprio objeto
  que ele prevê): **0,51–0,79 do frame medido, mediana 0,63 em 50 linhas.** É um
  **limite inferior**, e o documento diz isso em vez de apresentá-lo como
  estimativa do aparelho; o perfil carrega também os dois frames medidos no
  aparelho, então a correção de viés sai de uma divisão — no aparelho. A
  Iteração 20 mostra que essa divisão não era o resultado que parecia.
- **A etapa que faltava era o *shading*.** A primeira versão do modelo errava
  ~40% para baixo porque `shade()` acontece por pixel e não aparece em contagem
  de célula nenhuma. Medida em separado, o erro caiu para ~26% e o que sobra
  está atribuído: pressão de cache e de registradores quando os laços se
  intercalam, extras por acerto (UV de face, tinta de bioma, partículas, HUD) e
  o caminho do céu.
- **`docs/NANO_MEMORY.md`.** Orçamento de fonte: 361.472 B de estáticos no
  binário, ≈1.645.500 B de colunas detalhadas (25), **810.088 B de cache LOD1**
  (49 chunks) e 0 colunas detalhadas extras para o horizonte. Deixa explícito
  que “tamanho dos arrays” não é RSS: libc, alocador, framebuffer mapeado, region
  store e picos de save não estão contados, e o número real sai do
  `PERF OVERLAY` / do `resident_kib` do perfil.
- **Três documentos de auditoria novos**: `LOD1_FINAL_AUDIT.md` (o que existe,
  o que os testes provam, o que é parcial, o que falta, riscos nomeados),
  `LOD1_FINAL_REPORT.md` (as treze perguntas da fase, cada resposta com a
  evidência, e o portão final com duas linhas abertas) e
  `NANO_PERFORMANCE_PROFILE.md` (os três níveis de evidência e como cada um pode
  e não pode ser usado).
- **Paridade de build corrigida.** O `tests/run.sh` (Linux) não construía os
  testes LOD mais novos que o `run.ps1` já construía; agora constrói os mesmos, e
  `test_calib` entrou nos dois. `src/game/calib.c` entrou no build ARMv7 de
  Windows e Linux.
- **`calib.h` não arrasta mais o `include/` para dentro da suíte**: `Fbdev`
  ganhou tag e o módulo usa declaração antecipada, então nenhuma linha de build
  que só compila lógica de jogo precisa de `-I include`.
- **Validação:** suíte completa verde — **18 binários de teste mais a checagem do
  atlas** — sem avisos, build ARMv7 e `dist/minenano.opk` regerados e verificados
  (ELF ARM estático, SquashFS gzip, SHA-256 conferido). **Nenhum FPS nem RSS de
  RG Nano foi medido**; a janela 7×7 continua desabilitada; **LOD2 não começou**,
  e o portão agora diz explicitamente por quê.

## Iteration 18 — recuperação da regressão LOD1, a "barreira" do horizonte e `L` toque/segurar (2026-09-25)

Relato do aparelho: queda grande de FPS depois do LOD1 e um limite retangular
no horizonte. **A regressão era real; o limite não era um limite de cache, LOD
ou névoa.** Relatórios completos: `LOD1_PERFORMANCE.md` e `LOD1_DEBUG.md`.

- **Causa da regressão, medida e não deduzida.** Dois contadores novos em
  `LodStats` (`lod1_fog_steps`, `lod1_hit_max_blocks`) e a matriz 2×2 (nível
  distante × salto de seção vazia) mostraram que (a) **46% do percurso
  distante acontecia depois de a névoa já ter saturado o pixel** — 783.149 de
  1.690.475 passos em `relief` — e (b) **o percurso distante era quase todo
  céu aberto, célula 2×2×2 por célula 2×2×2**: o salto de ocupação existia no
  caminho detalhado desde a Iteração 16 e **nunca foi dado ao caminho
  distante**.
- **Correção: salto de ocupação no LOD1.** Cada `LodChunk` ganha quatro bytes
  de ocupação, um por seção de 16³ células, limpos no instante em que
  `generate_chunk` escreve uma célula não-ar. O DDA distante pula direto para
  o plano de saída da seção, com a mesma guarda de progresso estrito do salto
  detalhado. **Byte-idêntico: 0 de 57.600 pixels diferem** em três cenas no
  benchmark e em sete vistas em `tests/test_renderer.c`.
  `lod1_probe` devolve valor e flag numa única resolução de chunk — perguntar
  separado custava uma segunda resolução por passo.
- **Ganho medido com método robusto.** O A/B sequencial não resolve a diferença
  nesta máquina (o mesmo modo mediu entre 11,0 e 21,2 ms entre execuções), então
  o benchmark passou a rodar também um **A/B intercalado**: alterna os dois
  estados bloco a bloco nove vezes e reporta a mediana das nove diferenças, com
  todas impressas. Config que embarca (240/96/96), 240×240:
  custo do nível distante **+5,41 ms** em `relief` (+35,1% de 15,42),
  **+2,32 ms** em `flat`, **+1,86 ms** em `water`; economia do salto de
  ocupação **−3,46 ms** em `relief` (−14,3%), **−2,66 ms** em `flat`, ~0 em
  `water`. **Verificação cruzada:** custo antes = custo depois + economia →
  `relief` 8,62 ≈ 5,41 + 3,46 = 8,87 ms (dentro de 3%). Passos LOD1:
  1.690.475 → **862.880** em `relief` (−49%) e 935.887 → **324.513** em `flat`
  (−65%). Colunas detalhadas residentes continuam **25** e `lod_bytes`
  **805.984** em todas as linhas.
- **Equivalência visual da faixa detalhada, provada e não afirmada.** O
  renderizador agora reporta, por pixel, **qual caminho produziu aquele pixel**
  (`voxel_renderer_set_source_map`). Com isso a comparação LOD ON/OFF deixa de
  ser visual: os dois frames têm de concordar sobre *quais* pixels são
  detalhados e todos eles têm de ser byte-idênticos. Resultado em três cenas:
  **28.380 / 43.800 / 238 pixels de faixa detalhada, 0 alterados, 0
  discordâncias**; em `tests/test_renderer.c`, sete vistas: **210.943 pixels,
  0 alterados, 0 discordâncias**. Imagens por cena:
  `build/lod-<cena>-lod0-band.png` (a faixa em verde) e
  `build/lod-<cena>-lod0-diff.png` (preto onde a afirmação vale). A única
  exceção é água translúcida — o pixel é uma mistura com o que está atrás, e o
  nível distante deve mudar isso — e ela é **limitada pelo peso da mistura**
  (96/256 = 95 de 255) e verificada, não assumida: máximos observados 67 / 0 /
  90, com o harness imprimindo `OUT OF BOUNDS` se algum dia exceder.
- **Medição no aparelho sem shell: overlay de desempenho.** `START` →
  `PERF OVERLAY` desenha no painel **FPS**, **ms por frame**, **RAM residente**
  (de `/proc/self/statm`) e um contador de **STALL** (frames em que o laço de
  passo fixo teve de descartar trabalho). É o instrumento que faltava para os
  pontos 2 e 3 do pedido. Só em tempo de execução, nunca gravado em
  `minenano.cfg`. **Não foi executado em hardware** — não existe nenhum número
  de RG Nano neste repositório.
- **Procedimento de medição no aparelho reescrito.** `tests/benchmark-device.md`
  §6 traz a matriz pedida (LOD ON/OFF × NORMAL/FAR × parado/andando/girando/
  céu/chão/água), a folha de registro, e §7 o teste físico do `L` toque/segurar
  em seis passos.
- **Causa visual: `ao_probe` contava vizinho `UNLOADED` como sólido.** Correto
  numa borda de streaming, errado para um horizonte inteiro, onde *todo*
  vizinho está fora da janela: o campo distante saía **28% mais escuro** que o
  campo à frente. `shade_hit` agora resolve a coluna do próprio acerto uma vez
  — um acerto do caminho detalhado sempre resolve, um acerto do LOD1 nunca
  resolve — e onde não há coluna não há sombreamento de contato nem consulta de
  bioma. Medido: os pixels distantes ficavam 47 unidades de luminância abaixo
  do campo à frente; a parte devida ao defeito é 3,2 unidades, o resto é o
  terreno substituindo a névoa, que é o objetivo.
- **`MAX_FOG` 0,90 → 1,00.** O terreno na distância de névoa passa a ser
  exatamente a cor da névoa, que é também a cor do céu no horizonte e também
  exatamente o que o caminho de névoa devolve para dado não carregado. **A
  borda do cache distante fica invisível por construção**, não por
  coincidência. A distância de textura sobe até a distância de névoa: um corte
  de textura antes de a névoa engolir o detalhe é, ele mesmo, uma linha
  horizontal reta em terreno plano.
- **A "barreira" não era um bug de geometria.** A sonda do gerador ao longo da
  direção da câmera `relief` devolve um platô de altura **74–81 ao longo de
  mais de 200 blocos** — variação de ±3 blocos, que se silhueta como uma aresta
  superior reta. É terreno, não renderizador. O que o fazia parecer um muro
  eram os três defeitos de sombreamento acima, todos corrigidos.
- **Experimento medido e descartado: teto de névoa no percurso distante.**
  Removia 22% mais do percurso e puxava o horizonte de 166 para 86 blocos,
  mudando 5,32% dos pixels na faixa do horizonte (delta máximo 20) — e, com o
  salto de ocupação no lugar, **não comprou tempo mensurável** (21,425 vs
  21,484 ms). Removido; o contador `lod1_fog_steps` fica para a medição seguir
  reproduzível.
- **Controles: `L` toque = colocar, `L` segurado = modificador.** Máquina de
  estados explícita `L_IDLE → L_PENDING_TAP → L_HELD | L_CHORD`, limiar padrão
  **160 ms** configurável em tempo de execução, parceiros de acorde
  `A/B/X/Y/←/→` decidindo antes ou depois do limiar. **Uma pressão, uma
  interpretação** — nunca toque e modificador na mesma pressão. Toque dentro de
  um único frame ainda coloca; `Select + L` (acorde de firmware) suprime o
  toque; `SYN_DROPPED`/resync/desconexão reiniciam a máquina. O HUD passou a
  dizer `R MINE  L PLACE  START` e `[L]` só aparece com o modificador ativo.
- **Um bug encontrado pelo próprio teste de integração:** o mapeador limpa
  `select_chorded` ao soltar o acorde, então julgar o toque *depois* dele
  deixava um `Select + L` vazar uma colocação. O estado agora é lido antes.
- **Testes novos:** `tests/test_input_tap_hold.c` (toque, toque sub-frame,
  hold, varredura 120/160/200 ms, acordes nas duas ordens, acorde após o hold,
  dois toques, spam de 40 toques, acorde de sistema), invariante de ocupação
  em `tests/test_lod.c`, byte-identidade do salto LOD1 **e equivalência da
  faixa detalhada** em `tests/test_renderer.c`, e colocação ponta-a-ponta em
  `tests/test_controls_integration.c`.
- **Validação:** suíte completa verde (11 binários de teste), build ARMv7 e
  `dist/minenano.opk` regerados e verificados. **FPS e RAM no RG Nano
  continuam não medidos**; a janela 7×7 continua desabilitada.
- **LOD2, LOD3 e LOD4 não começaram.** O portão continua de pé.

## Iteration 17 — LOD1 hierárquico (2×2×2) e a correção do salto travado (2026-09-24)

- **Handoff detalhe→LOD1.** Quando o DDA detalhado alcança uma coluna que não
  está residente (fora da janela 5×5), o **mesmo raio** continua em espaço
  LOD1 — em unidades LOD (posição ÷ 2, `t` de 1 unidade LOD = 2 blocos),
  célula de chegada derivada do crossing exato. Com LOD OFF, ou sem dados
  distantes, o horizonte vira **névoa** (`BLOCK_UNLOADED`), nunca céu; céu
  acontece só ao sair do mundo finito.
- **Cache LOD1 derivado direto da seed.** `lod1_derive_cell` gera a célula
  2×2×2 sob demanda (abaixo de `hmin` → pedra; superfície/árvore; caves não
  resolvidas nesse nível), puro e sem estado — nada além do registro lazy do
  cache. **805.200 bytes** residentes, e o número de colunas detalhadas
  continua **exatamente 25** (o horizonte distante não custa nenhuma coluna
  adicional). `LOD1_MAX_STEPS = 384`: a caixa do cache tem 112 células por
  eixo, logo ≤336 cruzamentos — abaixo disso o raio terminava em névoa sobre
  célula conhecida.
- **Bug corrigido: o salto de seção vazia travava quando a origem da câmera
  está sobre um limite de seção.** 1.197 de 4.760 raios do teste de névoa
  esgotavam o orçamento inteiro **sem avançar uma célula** e apareciam como
  céu aberto. A causa raiz foi provada com rastro monótono por iteração
  (`voxel_renderer_trace_cast`), não deduzida: o `exit_t` do salto é medido
  **desde a origem da câmera**, e com a origem exatamente na face (x e z
  múltiplos de 16, aqui 432 = 27·16) o empate `bx = bz = -0.0` produzia
  `travelled = -0.0` — o salto pousava na célula forçada e o `floor` das
  outras coordenadas devolvia a célula da própria câmera, num **ciclo de duas
  células** `(432,126,431) ↔ (431,126,432)` para sempre. Correção: saltar só
  quando `exit_t > travelled` (progresso estrito de `t`); caso contrário,
  cair no passo de célula única, que sempre avança e não pula nada (a seção é
  toda ar de qualquer modo). Célula e `t` nunca mais retrocedem.
- **Teste permanente de regressão.** Câmera no canto de seção (x = z = 432),
  alta no ar, 9.800 raios: com o salto ligado e desligado o resultado tem de
  ser o mesmo (hit, bloco, distância e célula) e **nenhum raio pode morrer de
  orçamento**. Também prova a regressão de 2,38%→0.
- **Instrumentação só de teste.** `LodStats` com `miss_init/miss_world/
  miss_budget/miss_lod1` e a célula final do orçamento, mais
  `voxel_renderer_trace_cast(n)` que rastreia n iterações de um raio (t,
  célula, seção, ramo, e os marcadores `!! STALLED` / `!! BACKWARDS`). Nada
  disso chega ao binário do aparelho: verificado por busca de strings no
  build ARMv7 (`debug_cast`, `trace_cast`, `get_lod_stats` → ausentes).
- **Capturas A/B (mesma vista, só o LOD muda).** `build/lod-off.png`,
  `build/lod-on.png` e `build/lod-ab-diff.png` (diferença ×8). Mudam 2,38%
  dos pixels, **todos na faixa do horizonte** (linhas 73–85): a silhueta em
  degraus do terreno além da janela e árvores distantes. As 218 linhas
  restantes — primeiro plano, céu e HUD — são idênticas byte a byte.
- **Benchmarks (DESKTOP BENCHMARK, não são números do RG Nano).** Relief:
  52,9 → **166,5 blocos** de horizonte a 18,16 → 27,30 ms. Flat: 44,9 →
  **98,8** a 14,29 → 18,95 ms. Water: 36,4 → **55,0** a 22,26 → 24,26 ms. O
  frame cresce ~50% para 2–3× a distância — não proporcional. `lod_bytes`
  constante em 805.200, `world_ready_columns = 25` em todas as cenas.
- **Portão respeitado: LOD2, LOD3 e LOD4 não começaram.** O plano para no
  Step 8 ("Report and wait"), como acordado.
- **Validação**: suíte completa verde sem avisos, build ARMv7 e
  `dist/minenano.opk` regerados e verificados (`verify-opk.ps1`).
  **FPS, RAM e latência de microSD no RG Nano continuam não medidos.**

## Iteration 16 — salto de seção vazia e preset FAR longo (2026-09-24)

- **Otimização: salto de seção vazia.** O world layer agora deriva uma flag de
  ocupação por seção 16³, marcada só quando a seção é **inteiramente** de ar e
  limpa no instante em que qualquer bloco não-ar é escrito nela. O raycaster,
  ao estar numa seção vazia, pula direto para o plano onde o raio **sai** da
  seção — calculando a fronteira real, não contando passos fixos.
- **Correção provada, não assumida.** Dois guardas no host:
  - `tests/test_world.c` verifica o invariante em que a otimização se apoia:
    toda seção marcada vazia é realmente toda de ar, e escrever um bloco numa
    seção vazia limpa a flag na hora.
  - `tests/test_renderer.c` renderiza cinco vistas bem diferentes (céu aberto,
    muito para baixo, três ângulos oblíquos) com e sem o salto, num orçamento
    de raio muito além de qualquer raio real, e exige **frames byte a byte
    idênticos**. Passa exatamente.
- **Ganho medido:** 1,28–1,29× a partir de ~75 passos; **é perda** abaixo disso
  (0,88× a 30 passos — as divisões da fronteira custam mais do que economizam).
  Por isso o salto é um flag de preset, ligado só no FAR.
- **Preset FAR retunado** de 45/24/20 para **90/48/40**: 3,2× a distância de
  visão por ~1,3× o tempo de frame a 240p — e a 192p o modo longo fica **mais
  barato** que o NORMAL antigo a 240p (5,94 ms contra 6,97 ms).
- **Bug registrado:** a primeira versão avançava só o eixo cruzado ao
  aterrissar, mas o raio sobe até 16 blocos dentro da seção e deriva
  horizontalmente — aterrissava na coluna errada (~1,5% dos pixels em vistas
  para cima). A célula de chegada precisa ser calculada por eixo. Usar um
  epsilon em `t` e re-floor **não** é robusto: em coordenadas de mundo o
  epsilon cai abaixo da resolução do float e o raio nunca sai da seção.
- **Harness**: `voxel_renderer_set_ray_budget(steps, fog, lod)` e
  `voxel_renderer_set_section_skip(enabled)` para varredura e A/B sem rebuild;
  o benchmark aceita os dois como argumentos opcionais.
- **Validação**: suíte completa verde sem avisos, build ARMv7 e OPK regerados.
  **FPS, RAM e latência de microSD no RG Nano continuam não medidos** — e é o
  gate que decide se o FAR é utilizável no aparelho.

## Iteration 15 — item na mão e limpeza das constantes legadas (2026-09-24)

- **Item segurado na primeira pessoa.** O bloco selecionado agora aparece em
  tamanho grande no canto inferior direito, com faces sombreadas para parecer
  um cubo (topo iluminado, lateral direita escurecida) e recorte alpha
  respeitado — o mundo atrás dos texels transparentes não é tocado.
- **Bob ao andar e balanço ao minerar/colocar.** `walk_phase` avança só
  enquanto o jogador anda no chão (parado, caindo ou nadando a mão fica
  imóvel); `held_swing` é uma serra enquanto o botão de mineração está
  pressionado sobre um alvo, um pulso a cada colocação, e volta suavemente ao
  repouso. Estado puramente cosmético, nunca serializado.
- **HUD reorganizado** para o canto inferior direito pertencer ao view model:
  os rótulos de ferramenta e bloco passaram a ser alinhados à esquerda.
- **Constantes legadas `WORLD_X/WORLD_Y/WORLD_Z/WORLD_VOLUME` deletadas.**
  Nada mais as referenciava, e o `WORLD_Y = 48` já tinha causado o bug de
  movimento congelado da Iteration 14. Um comentário no lugar explica o
  histórico para que ninguém as reintroduza.
- **Novo teste host**: o bob avança ao andar e não avança parado; a colocação
  gera o pulso de balanço e ele volta a zero depois.
- **Validação**: suíte completa verde sem avisos, build ARMv7 e OPK regerados.
  Capturas do view model em `build/hand2.png`. **FPS, RAM e latência de
  microSD no RG Nano continuam não medidos.**

## Iteration 14 — correção de movimento, menu inicial, modos de jogo e legibilidade (2026-09-24)

- **Corrigido: o jogador não andava nem pulava logo após o spawn.** O
  `clear_player_at` ainda limitava o corpo pela **altura antiga de 48 blocos**
  (`WORLD_Y`) em vez dos 128 atuais (`WORLD_HEIGHT`). Qualquer pose acima de
  y≈46 era considerada fora dos limites, então toda checagem de colisão
  falhava e o movimento e o pulo eram rejeitados em qualquer spawn normal. Um
  teste de regressão reproduz a falha com o clamp antigo e passa com a
  correção.
- **Outras constantes legadas corrigidas** na mesma varredura: a validação de
  drops no save usava 128×48×128 (drops fora dessa caixa eram descartados ao
  salvar); a altitude das nuvens ficava em y=66, dentro das montanhas novas;
  e a pose inicial/padrão de recuperação usava as dimensões antigas.
- **Menu principal ao iniciar.** O jogo não cai mais direto no gameplay:
  uma tela de título oferece **CONTINUE** (só habilita com um `world.dat`
  válido; sem save mostra "NO SAVE"), **NEW WORLD**, **GAME MODE**,
  **SETTINGS** e **QUIT**. O submenu de configurações reúne inverter eixos,
  sensibilidade, tamanho de render, limite de FPS e distância de render.
  Nada é gerado nem lido antes da escolha, então um `minenano-save.dat`
  legado nunca é tocado só por abrir o jogo.
- **Modos de jogo Survival e Criativo.** O modo é escolhido no menu inicial,
  pode ser trocado no menu de pausa e fica salvo no `world.dat`. No
  **Criativo** o jogador é invencível (queda e afogamento não causam dano),
  quebra qualquer bloco em um único toque independente de ferramenta, coloca
  blocos sem consumir o inventário e alcança todo o catálogo na seleção; no
  **Survival** tudo segue como antes (dano, drops, desgaste de picareta e
  estoque finito).
- **Legibilidade e acessibilidade dos menus em 240×240.** Revisão de todas as
  telas:
  - Todo texto do HUD que fica sobre o mundo agora tem **fundo escuro**
    (dicas de controle, avisos de status, nome do bloco e ferramenta
    equipada). Antes o texto 5×7 sumia contra grama, areia ou neve.
  - O **aviso de status** (SAVED, SAVE FAILED, INVENTORY FULL, LOADING…) e o
    **nome do bloco/ferramenta** subiram para o dobro do tamanho.
  - O **inventário** ganhou um separador e o nome do bloco selecionado em
    corpo maior; o item em foco continua com moldura dourada.
  - O menu inicial e o de pausa usam o painel escuro com linhas em 2× e
    marcador `>` no item selecionado, que já era o padrão legível.
- **Novos testes host**: andar e pular imediatamente após o spawn; modo
  criativo (quebra instantânea, invencibilidade, blocos ilimitados) contra o
  comportamento survival; persistência do modo no save; e navegação do menu
  inicial (continuar sem save, troca de modo, novo mundo, página de
  configurações e sair).
- **Validação host**: suíte completa verde sem avisos, build ARMv7 e OPK
  regerados com checksum conferido. Capturas determinísticas novas do menu
  inicial, da página de configurações e do HUD ficam em `build/`.
  **FPS, RAM e latência de microSD no RG Nano continuam não medidos.**

## Iteration 13 — mundo finito MNR2, streaming por chunks e worldgen (2026-09-24)

- **Mundo finito 864×864×128**: o mundo deixou de ser um array fixo
  128×48×128. Agora são 54×54 colunas de chunk (16×16), oito seções 16³ por
  coluna, agrupadas em arquivos de região de 16×16 colunas (4×4 regiões). O
  mapa completo nunca é alocado.
- **Cache limitado de 25 colunas (5×5)**: pool contíguo de slots criado no
  startup (cerca de 1,56 MiB de dados de bloco/metadados). A configuração 7×7
  continua desativada até haver benchmark físico no RG Nano; não há expansão
  automática baseada em FPS de desktop.
- **Streaming incremental**: `world_stream_step` executa no máximo uma seção
  16³ (leitura, geração, escrita ou publicação de índice) por chamada. Não há
  thread nem mesh cache nesta fase. Chunk não carregado nunca é tratado como
  ar: leituras devolvem `BLOCK_BEDROCK`, escritas são rejeitadas e o raio para
  na névoa.
- **Deslocamento de janela não descarta edições**: `world_request_window`
  adia a troca de janela enquanto houver colunas `DIRTY`, e o flush
  incremental conclui antes de reciclar o slot. Sem isso, uma edição ainda só
  em RAM podia ser perdida ao atravessar a borda da janela.
- **Saves MNR2**: `world.dat` (magic/versão, dimensões, seed, versão do
  gerador, jogador, inventário, ferramentas, drops e tempo) mais um arquivo
  `r.<x>.<z>.mnr` por região, com índice de dois slots alternados e checksums
  por seção. O save v12 antigo (`minenano-save.dat`) é preservado, nunca lido
  nem importado; a primeira inicialização cria um mundo novo e avisa que o
  save legado foi mantido.
- **Recuperação de spawn**: `game_recover_player_pose` valida o corpo inteiro
  (pés a cabeça, quatro cantos da pegada) e realoca uma pose presa ou sem
  apoio para a superfície livre mais próxima, preservando seed, blocos,
  inventário, drops e tempo. Vale para load e para respawn.
- **Rachaduras e partículas**: os dez estágios de rachadura agora vêm de uma
  topologia ramificada compartilhada, com cobertura monotônica; quebra
  bem-sucedida emite um pool fixo de 16 fragmentos com cor amostrada do
  tile do bloco, ocluídos pelo mundo e sem efeito em colisão/drops/saves.
- **Gerador determinístico** (`src/game/worldgen.c`): relevo de 128 blocos,
  praias, cavernas, veios de minério por profundidade, quatro biomas
  (planície, floresta, deserto, taiga), árvores determinísticas com copa que
  atravessa bordas de chunk, e estruturas raras (torre de madeira e vila de
  até quatro casas) ancoradas em células de 128 blocos. `worldgen_block_at` é
  o oráculo completo (terreno + árvores + estruturas) e bate byte a byte com
  a geração por seção, garantindo bordas sem costura.
- **Tinta de bioma no renderer**: cada coluna carregada deriva um mapa 16×16
  de bioma; grama e folhas são tingidas por consulta O(1) a esse mapa, sem
  ruído no laço por pixel. A leitura de AO passou a resolver a coluna uma vez
  por face em vez de quatro `world_get_block` fora de linha.
- **Limpeza**: removidos os helpers v12 mortos (`surface_height`, `ore_at`,
  ruído de mundo fixo em `game.c`; RLE de chunk completo, varints e
  `chunk_buffer` em `save.c`; leitores/escritores LE não usados em
  `region_store.c`). Compilação sem avisos.
- **Validação host**: suíte completa verde, incluindo o novo
  `tests/test_worldgen.c` (determinismo, versão não suportada, bedrock,
  relevo, cavernas, continuidade de borda contra o oráculo, biomas e
  estruturas). Build ARMv7 e `dist/minenano.opk` gerados e o SHA-256
  conferido. **FPS, RAM e latência de microSD no RG Nano continuam não
  medidos.**

## Iteration 12 — atlas RGBA, cutout e rachaduras de mineração (2026-09-24)

- **Atlas PAM P7 RGBA 128×256**: o gerador agora emite `TUPLTYPE RGB_ALPHA`
  com 16 linhas de tiles (128 células). Folhas, vidro, plantas, tocha, trilhos,
  teias, fogo e redstone usam alpha 0 nos buracos.
- **Cutout no raycaster**: ao entrar num bloco cutout, o cast amostra um único
  alpha na UV da face; se < 128 o raio continua (sem segundo DDA completo).
  Ícones da hotbar pulam pixels transparentes.
- **Rachaduras de mineração**: tiles 112–121 (10 estágios) sobrepõem o alvo em
  `mining_progress`, escurecendo a textura da face.
- **Texturas Beta redesenhadas**: o agente de texturas refez dezenas de tiles
  (minérios, TNT, fornalha, baú, cogumelos, etc.) mantendo o pipeline P7.
- **Verificadores OPK** (`verify-opk.sh` / `verify-opk.ps1`) agora exigem o
  header P7 e 131.141 bytes (69 de header + 128·256·4).
- Suíte host completa verde (lógica, céu, renderer smoke, input/evdev/menu).

## Iteration 11 — física Beta 1.7.3, câmera de 2 blocos e ciclo dia/noite vertical (2026-09-24)

- **Ciclo Dia/Noite e Trajetória Celeste**: O sol agora viaja em um arco perfeitamente vertical no plano X-Y ($X = \cos(\theta)$, $Y = \sin(\theta)$), nascendo no horizonte leste (+X), atingindo o zênite a pino ao meio-dia (+Y) e se pondo no oeste (-X). A lua segue a trajetória oposta (180°). A base ortonormal foi fixada com `right = (0, 0, 1)` e `up = (-dir_y, dir_x, 0)`, eliminando qualquer descontinuidade no zênite e o movimento lateral indesejado.
- **Altura do Personagem e Nível dos Olhos (Fidelidade Beta 1.7.3)**: Definidos `PLAYER_HEIGHT = 1.80f`, `PLAYER_EYE_HEIGHT = 1.62f` e `PLAYER_RADIUS = 0.22f`. Corrigida a altura da superfície dos blocos sólidos para `y + 1.0f` (anteriormente o personagem ficava com os pés no nível $y+0$ e câmera colada a 0.65 blocos do chão). O jogador agora tem 2 blocos reais de altura, cabe exatamente em passagens de 2 blocos de altura, não entra em fendas de 1 bloco e colide com tetos baixos ao pular.
- **Mecânica de Borda de Bloco e Descida Suave**: Resolvido o problema de ficar travado na borda do bloco sem conseguir descer sem pular. O movimento horizontal agora verifica colisão na altura atual dos pés (`current_feet_y`) com suporte dos 4 cantos da caixa de colisão (`player_support_surface`). Degraus de 1 bloco para baixo são descidos suavemente, e quedas/penhascos liberam o jogador no ar (`grounded = 0`), deixando a gravidade atuar naturalmente sem travar na quina.
- **Suíte de Testes e Empacotamento**: Adicionados testes para conferência de descida de bordas sem pulo, altura dos olhos e órbita vertical do sol. Suíte host completa passando 100%, binário ARMv7 compilado e pacote `dist/minenano.opk` gerado e verificado com integridade SquashFS gzip.

## Iteration 10 — detalhes visuais e release reproduzível (2026-09-23)

- Acrescentei tiles direcionais para arenito, estante, bancada, fornalha,
  dispenser e abóboras. O atlas passou a 128×224; os IDs base 0–96 mantêm
  seus slots e os tiles de detalhes usam a linha adicional.
- Incluí um smoke test do renderer 240×240 na suíte host. Ele valida carga do
  atlas, quadro não vazio e determinismo; não substitui inspeção no dispositivo.
- O empacotador agora monta o OPK temporariamente, confere SquashFS gzip antes
  de substituir o pacote anterior e atualiza o manifesto SHA-256. O verificador
  confirma a compressão, conteúdo, permissões e ELF ARM.
- `build-release.ps1` passou com a suíte inteira, build ARMv7 e extração/verificação
  do OPK. O console RG Nano ainda não foi usado para validar framebuffer ou input.

## Iteration 9 — menu/inventory integration and navigation (2026-09-23)

- Added an end-to-end test of BTN → evdev → mapper → `game_update` for opening,
  navigating, and confirming the pause menu, then opening/navigating/closing
  the inventory.
- The test reproduced the inventory selection getting stuck when moving down:
  after wrapping, the search found the selected block before another stocked
  item. The search now skips the current selection and reaches the next stocked
  block.
- The integration check now verifies the exact next stocked block and the
  single-stock-item case. It also reproduced L+Y toggling aim inversion while
  paused; Y now triggers inversion only without the L modifier.
- The full host suite passed. Physical button codes and driver behavior still
  need validation on the RG Nano. The ARM build and OPK were rebuilt and
  verified.

## Iteration 8 — host-testable evdev controls (2026-09-23)

- Extracted evdev key aggregation, press/release edges, autorepeat, firmware
  chords, disconnect handling and `SYN_DROPPED` recovery to
  `src/platform/rg_nano/input_events.c`; `main.c` now only polls Linux and reads
  the device key snapshot.
- A failed `EVIOCGKEY` snapshot now leaves the device desynchronized so a later
  `SYN_REPORT` can retry instead of silently resuming with stale input state.
- Select aliases now wait for both sources to release before crafting; a
  `SYN_DROPPED` event clears pending edges from the untrusted frame.
- Added event-layer coverage for duplicate keys across devices, Select tap vs.
  Select+K/shoulders, autorepeat, disconnect, and loss/retry/resync. Host suite,
  ARM build, and OPK content/ELF verification passed; RG Nano hardware remains
  untested.

## Iteration 7 — mining drops and save v11 (2026-09-23)

- Added Beta-era drops for grass, glass, gravel and leaves: grass drops dirt,
  glass drops nothing, gravel has a 10% flint chance, and leaves have a 1/16
  sapling chance. Random outcomes are deterministic from world state.
- Added flint as a separately saved and displayed material; save v11 migrates
  older v5–v10 worlds with an empty flint counter. Added tests for v9/v10
  payloads and the new mining/drop rules.
- Save loading now validates blocks in a temporary buffer and commits only
  after all checks pass; rejected saves leave the active world unchanged.
- Extracted the pure RG Nano key-to-game-action mapper and added host coverage
  for fkgpiod letter aliases, BTN aliases, L+face actions, Select release and
  firmware-chord suppression.
- See `MINING_DROPS.md` for the current rules, missing tools/mining times and
  historical source caveats.

## Iteration 6 — contextual crafting recipe browser (2026-09-23)

- Added a contextual recipe browser for a targeted crafting table. The panel
  shows a 3x3 recipe preview and output; D-pad moves through recipes, A crafts
  once and B closes it.
- Added recipe entries for furnaces, chests, torches, wood/cobblestone stairs,
  fences, ladders, trapdoors, wooden doors, and wooden/stone/iron/diamond
  pickaxes.
- Limited quick crafting outside the table to 2x2 recipes for planks, sticks,
  the crafting table and sandstone. Tools and furnaces now require the 3x3
  table browser. The browser is recipe-first and does not let players
  manually move items into a 2x2 or 3x3 grid; full Beta crafting remains open.
- Added delayed D-pad repeat to the pause menu, inventory, furnace and recipe
  browser, so longer lists can be navigated while holding a direction.
- Historical recipe comparison used a 2011 forum guide for Beta 1.7.2 as a
  nearby reference, not definitive proof for 1.7.3. The trapdoor output count
  still needs confirmation against the exact Beta 1.7.3 client; see
  `CRAFTING_RECIPES.md`.

## Iteration 5 — contextual furnace and higher pickaxe tiers (2026-09-23)

- Added a compact furnace interface opened with Select while aiming at a furnace;
  the same tap keeps quick-craft behavior elsewhere. D-pad selects input, fuel
  and output; A transfers contents and B closes the interface.
- Added iron/gold ore smelting into ingots, one item per 200 game ticks (10 s at
  20 ticks/s). Coal burns for 1600 ticks, planks/logs for 300 and sticks for 100.
- Added iron and diamond pickaxe upgrades, extending the tier progression and
  enabling higher-tier mining. Durability is wood 60, stone 132, iron 251 and
  diamond 1562 uses.
- Save format v10 stores up to 16 sparse furnace records. Formats v5–v9 migrate
  with empty furnace state; older material/tool migration remains supported.
- Autosave dirty tracking now includes crafting and furnace timers/slots. Mining
  a furnace returns its remaining contents atomically and refuses if inventory
  capacity is insufficient; under-tier ores remain in the world.
- Automated local game/world/collision and sky suites passed, including current
  furnace and v10 persistence checks. No physical RG Nano test was performed.

## Iteration 4 — expanded catalog and input recovery (2026-09-23)

- Track held keys independently per evdev device, merge duplicate physical and
  keyboard aliases, resynchronize after `SYN_DROPPED`, and clear a disconnected
  device so lost key-up events do not leave movement or mining stuck.
- Map the documented desktop `P` placement and `E` inventory shortcuts.
- Keep a mined block in the world if its resulting drop cannot fit in inventory.
- Continue cycling the default quickbar coherently after selecting a catalog
  entry that is displayed in its temporary ninth slot.
- Generate deterministic depth-based patches for coal, iron, gold, lapis,
  redstone and diamond ores, with sandstone layers below beach sand.
- Separate material IDs/counts from placeable block IDs, add sticks and
  wooden/stone pickaxes with durability, and gate mining drops by tier. Save v9
  persists seven material counts plus pickaxe state; v5-v8 worlds migrate with
  newly introduced item/tool fields empty.
- Keep Beta block ID 95 documented as the legacy locked chest, outside the
  normal placeable inventory.
- Craft sticks and auto-equip wooden/stone pickaxes with Beta durability; gate
  stone, coal, lapis and iron drops by tier, and persist pickaxe state in save v9
  while retaining v5-v8 migration.
- Keep R/Z mining from cancelling the pause menu, let B cancel a destructive
  confirmation in place, and constrain inventory selection to stocked blocks.
- Rebuilt the ARMv7 executable with Zig 0.13 and the SquashFS OPK; verified
  package contents, atlas, ELF32 EABI5 hard-float and no dynamic interpreter.
  The checksum was refreshed. Game/world/collision and sky suites passed; no
  RG Nano device run was possible.

## Iteration 3 — sky, day/night and texture orientation (2026-09-23)

- Added a 20-minute world clock. New worlds and migrated version 5 saves start
  at sunrise; version 6 saves preserve the time of day.
- Added a phase-driven sky palette and fog, moving original pixel clouds, a
  square sun, a crescent moon, night stars, and directional light for all six
  block-face orientations. The clock advances in the inventory and stops in the
  pause menu; sky objects remain behind terrain.
- Reworked the cloud field with eight asymmetric silhouettes, per-patch
  rotations/reflections and a distance cutoff that reduces horizon aliasing.
- Corrected face-axis selection for grass top/bottom and wood end-grain, so log
  rings appear on the Y faces and bark remains vertical on the sides.
- Added tests for clock pause/inventory behavior, version 5 migration, celestial
  directions, clouds, stars, and phase lighting. Host preview captures cover all
  four phases.

## Iteration 2 — world, persistence, menus and renderer (2026-09-23)

Everything below was driven by a full pass over the code, the docs and the
benchmarks. All items were verified with the host test suite, the ARM build and
the host benchmarks.

### World

- World size grew from 64x16x64 to **128x48x128** (768 KB), which is what makes
  hills, caves, mining depth and trees possible; the previous 16-block height
  already clipped tree canopies.
- The block array moved from a fixed member to the **heap** (`game_alloc`), so a
  larger world cannot overflow the stack.
- Terrain is now generated from a **32-bit seed** with fbm value noise, a shaped
  continental ramp (sea floor and hills share one slope, so shorelines are
  walkable instead of cliff-edged), sandy beaches, **3D noise caves**, **coal ore
  veins** and jittered tree scatter.
- Spawn search walks outwards from the map centre until it finds a dry, open,
  supported column, so the player never starts inside water or a tree.
- `target_x/y/z` widened from `int8_t` to `int16_t`: a 128-wide world would have
  wrapped the block highlight onto the wrong cell.

### Blocks and play

- Added `BLOCK_COBBLESTONE` and `BLOCK_COAL_ORE`. Both tiles already existed in
  the generated atlas and were dead bytes in the binary; bedrock was also
  borrowing the cobblestone tile.
- Mining now yields **cobblestone from stone**.
- Fixed the hotbar: the cycle loop stopped at planks, so **sand was displayed but
  unreachable**. The hotbar is now a single shared table (`MINENANO_HOTBAR`)
  used by the simulation, the inventory overlay and the strip, with 9 slots.
- **Hold to mine and hold to place** with auto-repeat, instead of one block per
  button tap.
- Water now tracks the eye level as well as feet and waist, driving an
  **underwater screen tint**.
- Pitch range widened from +-51 to +-75 degrees, and the sky/ground fallback is
  chosen from the ray direction instead of a fixed screen row.

### Menus and persistence

- The pause menu became a **navigable list**: resume, save game, load game, new
  world (with confirmation), invert Y, invert X, camera sensitivity, internal
  render size, FPS limit and quit (with confirmation). Load and new world were
  previously impossible on the handheld at all.
- The inventory overlay now selects the active block with the D-pad.
- Settings are stored in their own `minenano.cfg`, so **new world no longer resets
  preferences**, and every change is written immediately.
- Saves moved to **version 5**: chunked RLE blocks (about 7x smaller than the raw
  768 KB array), world seed, plus the same atomic temp-file replacement and
  FNV-1a integrity check. Loading no longer allocates a second full world copy.
- The save location is resolved by probing a ladder of candidates
  (`MINENANO_SAVE_DIR`, the executable directory, `$HOME`, `$USERPROFILE`,
  `$XDG_DATA_HOME/minenano`, the working directory, `/tmp`) for writability. The
  OPK itself is a read-only SquashFS mount, so the executable directory is only
  used when the game was unpacked to writable storage. Failures are reported on
  screen instead of only on stderr.
- **Autosave** every 90 seconds of play, plus saves on the menu quit, on
  `SIGTERM`/`SIGINT`, and when the launcher closes the process.
- The game **resumes from the last save on boot** instead of regenerating.

### Frame loop

- Physics runs on a **fixed 1/60 s step** with an accumulator, so a slow frame
  loses frames instead of dropping into slow motion (the old `dt` clamp).
- A **frame limiter** (30 / 60 / uncapped, default 30) reduces battery drain.
- Optional **adaptive internal resolution** (`RENDER SIZE: AUTO`) measures the
  render time and steps the resolution along 240 / 200 / 176 / 160.
- A missing input device now shows a message on the panel for four seconds
  instead of exiting into a black screen.

### Renderer

- Internal resolution is a **runtime setting** (`voxel_renderer_set_size`); the
  release build defaults to **native 240x240**, and the scaling lookup tables
  are allocated for the actual framebuffer geometry. The old fixed 240-entry
  tables read out of bounds on any wider display.
- At native resolution the frame is rendered **straight into the framebuffer
  back buffer**, removing a full-screen copy per frame.
- DDA rays advance a precomputed **incremental cell index** (-15% frame time on
  its own) and the traversal budget dropped from 40 to 30 steps.
- `floorf()` was compiling to an **out-of-line libm call three times per ray** on
  ARMv7 (172,800 calls per frame at 240x240). Replaced with an inline integer
  conversion (`minenano_floorf`), which is bit-exact for these coordinate ranges.
- Sky and ground haze colours are computed **once per row** instead of per pixel,
  with a shift-based blend instead of per-channel integer division.
- Face lighting is a **table lookup** and distant blocks skip the texture fetch
  (distance LOD).
- The haze colour is shared by the distance fog, the sky and the ground fallback,
  so cutting the traversal budget does not open a seam at the horizon; the
  measured adjacent-row jump at the horizon is now *lower* than before.
- ARM build flags gained `-fno-math-errno -ffp-contract=fast`.

### Tests

- Rewrote the suite around a **deterministic flat arena** and an explicit seed.
- Added: spawn sanity (dry, supported, not inside a tree), world ingredient
  counts (water, sand, grass, stone, wood, leaves, coal, bedrock floor), **seed
  determinism**, hotbar reachability (the sand regression), held-input repeat,
  stone-to-cobblestone drops, menu navigation and menu actions, new-world
  confirmation, the version 5 save round trip including a scattered RLE worst
  case, and settings persistence surviving a new world.

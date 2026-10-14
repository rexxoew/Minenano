# Plano de Melhorias Priorizado — Minenano

Este documento estabelece as prioridades de intervenção no código do Minenano, organizadas de **P0** (quebra de jogabilidade/estabilidade) até **P4** (polimento opcional), detalhando custo técnico, impacto em CPU/RAM e riscos.

---

## Matriz Resumida de Prioridades

> Atualização: os itens IMP-01 a IMP-13 foram implementados e verificados na
> iteração 2. Consulte [CHANGELOG.md](CHANGELOG.md) para a lista completa do que
> mudou; a coluna **Status** abaixo indica o estado de cada item original.

| ID | Prioridade | Componente | Descrição Resumida | Status |
|---|---|---|---|---|
| IMP-01 | **P0** | Física | Correção de detecção de solo sob árvores e tetos (`surface_y`) | **FEITO** |
| IMP-02 | **P0** | Renderer/FB | Eliminação de 172.800 divisões inteiras/frame no `fbdev_present` | **FEITO** |
| IMP-03 | **P0** | UX/Save | Opção de Salvar o Jogo diretamente no Menu de Pausa | **FEITO** (+ Load, New World, autosave) |
| IMP-04 | **P1** | Gráficos/Texturas | Refinamento do atlas base (`grass`, `dirt`, `stone`, `wood`, `leaves`) com UVs exatas | **FEITO** |
| IMP-05 | **P1** | Gameplay/HUD | Destaque visual do bloco mirado (Target Block Highlight) | **FEITO** |
| IMP-06 | **P1** | Controles/HUD | Indicador visual de modificador `[L]` ativo e documentação de layout | **FEITO** |
| IMP-07 | **P1** | Câmera | Correção de projeção de pitch (eliminar distorção de cisalhamento) | **FEITO** (+ faixa de pitch ampliada p/ ±75°) |
| IMP-08 | **P2** | Renderer | Otimização do reescalonamento para 240×240 (lookup table) e teste 240p nativo | **FEITO** (resolução em runtime, 240 nativo por padrão, tabelas dimensionadas ao fb real) |
| IMP-09 | **P2** | Mundo/Blocos | Adição de `BLOCK_SAND` e `BLOCK_WATER` (fluido com física e render próprio) | **FEITO** (+ areia selecionável e tint subaquático) |
| IMP-10 | **P2** | UI/Hotbar | Ícones texturizados na hotbar em vez de cores sólidas monocromáticas | **FEITO** |
| IMP-11 | **P2** | Física | Suíte com os 6 testes obrigatórios de colisão (árvore, teto, degrau, desnível, água) | **FEITO** (+ arena determinística e sanidade do mundo) |
| IMP-12 | **P3** | Mundo | Melhoria na variação procedural do relevo (praias, elevações naturais) | **FEITO** (mundo 864×864×128 em 54×54 colunas de 16×16, seed de 32 bits, streaming MNR2, cavernas, minérios, biomas, árvores e estruturas) |
| IMP-13 | **P3** | UX | Opções de Inverter Eixo Y e sensibilidade no menu de pausa | **FEITO** (+ Inverter X, RENDER SIZE, FPS LIMIT) |
| IMP-14 | **P4** | Áudio/Mobs | Sons e entidades dinâmicas (postergados para preservar CPU/RAM) | **PARCIAL** (mobs + 20 vozes a 16 kHz implementados; amostras gravadas e números de aparelho seguem pendentes) |

### Novos itens abertos nesta iteração

| ID | Prioridade | Componente | Descrição |
|---|---|---|---|
| IMP-15 | **P1** | Persistência | Validar no aparelho qual diretório é realmente gravável (SD card) e fixar `MINENANO_SAVE_DIR` no launcher |
| IMP-16 | **P2** | Mundo | Chunk streaming para mundos ilimitados, reaproveitando o save em chunks |
| IMP-17 | **P3** | Renderer | Água translúcida (folhas/plantas cutout no atlas RGBA já feitos) | **PARCIAL** (cutout + rachaduras; água ainda opaca) |
| IMP-18 | **P3** | Progressão | Drops como itens, ferramentas e tela de crafting real |
| IMP-19 | **P4** | Áudio | Passos e mineração via `/dev/dsp` ou PCM bruto, sem SDL |

---

## Detalhamento dos Itens de Melhoria

### IMP-01: Correção do Suporte Vertical e Colisão de Teto
- **PROBLEMA:** `surface_y` varre a coluna inteira do topo do mapa até embaixo. Sob árvores ou tetos de caverna, o jogador é teleportado para o topo da copa ou fica preso.
- **IMPACTO:** Impede navegação sob árvores e em qualquer estrutura com cobertura.
- **SOLUÇÃO:** Avaliar o suporte do solo a partir da posição atual dos pés do jogador para baixo, respeitando blocos sólidos imediatamente abaixo e verificando folga superior para cabeça.
- **CUSTO:** Médio (refatoração de rotinas de colisão em `game.c`).
- **RAM:** 0 bytes adicionais.
- **CPU:** Redução de ciclos (interrompe a busca assim que acha o piso local).
- **RISCO:** Baixo se coberto por testes unitários estritos.
- **PRIORIDADE:** **P0**

---

### IMP-02: Fast-Path no Blitter do Framebuffer (`fbdev_present`)
- **PROBLEMA:** O laço de apresentação executa 3 divisões inteiras por pixel para mapear canais de cores, somando 172.800 divisões inteiras de 32 bits a cada frame.
- **IMPACTO:** Destrói a taxa de quadros no ARM Cortex-A7 (desperdício de milhões de ciclos por segundo).
- **SOLUÇÃO:** Detectar formatos padrão na inicialização (RGB565 a 16-bit e XRGB8888 a 32-bit) e utilizar rotinas dedicadas com bit-shifts (`(r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)`).
- **CUSTO:** Baixo (cerca de 40 linhas em `fbdev.c`).
- **RAM:** 0 bytes.
- **CPU:** Economia massiva (reduz o tempo de blit de ~15 ms para < 0.3 ms na CPU).
- **RISCO:** Muito baixo (fallback genérico preservado).
- **PRIORIDADE:** **P0**

---

### IMP-03: Salvamento Integrado no Menu de Pausa
- **PROBLEMA:** O jogador só consegue salvar via tecla `F5` ou `BTN_MODE`. O RG Nano não tem teclado nem botão MODE acessível em jogos.
- **IMPACTO:** Impossível salvar o progresso jogando diretamente no console.
- **SOLUÇÃO:** Adicionar opção interativa "SAVE GAME" no menu de pausa acionado por `Start`, permitindo salvar usando os botões de ação normais.
- **CUSTO:** Baixo.
- **RAM:** Desprezível.
- **CPU:** Zero em gameplay normal (apenas sob demanda de salvamento).
- **RISCO:** Mínimo.
- **PRIORIDADE:** **P0**

---

### IMP-04: Refinamento de Texturas Base e Validação de UVs
- **PROBLEMA:** O atlas original possui estética simples com contraste baixo na pedra e terra uniforme.
- **IMPACTO:** O mundo parece visualmente desbotado e pouco atraente na pequena tela de 240×240.
- **SOLUÇÃO:** Aperfeiçoar o gerador procedural de textura para `grass` (topo vivo, lateral com desnível de raiz), `dirt` (ruído orgânico), `stone` (fissuras e contraste reforçado), `wood` (casca vertical e anéis de crescimento), `leaves` (folhas com densidade pixelada).
- **CUSTO:** Baixo (ajuste em `scripts/generate_texture_atlas.py`).
- **RAM:** Zero.
- **CPU:** Zero no runtime do jogo.
- **RISCO:** Nenhum.
- **PRIORIDADE:** **P1**

---

### IMP-05: Destaque Visual do Bloco Mirado (Target Highlight)
- **PROBLEMA:** O jogador não vê qual bloco será quebrado ou onde o novo bloco será colocado.
- **IMPACTO:** Mineração imprecisa e sensação de frustração mecânica.
- **SOLUÇÃO:** No raycaster, calcular a intersecção do bloco sob mira e renderizar um indicador (retículo reforçado com indicação de alcance e contorno visual da face/bloco focado).
- **CUSTO:** Baixo/Médio (renderizador de overlay simples).
- **RAM:** Zero.
- **CPU:** < 0.05 ms por frame.
- **RISCO:** Baixo.
- **PRIORIDADE:** **P1**

---

### IMP-06: Feedback Visual do Modificador `L` e Documentação de Controles
- **PROBLEMA:** O botão `L` alterna o modo das teclas de face de câmera para ações (Jump, Place, Inventory). Sem feedback no HUD, o jogador perde a noção do estado do modificador.
- **IMPACTO:** Comandos acidentais e perda de controle.
- **SOLUÇÃO:** Desenhar um pequeno indicador elegante `[L]` no canto superior do HUD quando `L` estiver pressionado, e documentar o layout completo em `docs/CONTROLS.md`.
- **CUSTO:** Muito baixo.
- **RAM:** Zero.
- **CPU:** Desprezível.
- **RISCO:** Nenhum.
- **PRIORIDADE:** **P1**

---

### IMP-07: Correção Trigonométrica do Pitch da Câmera
- **PROBLEMA:** `game->pitch` é somado diretamente a `ry` sem modular o plano horizontal por `cos(pitch)`.
- **IMPACTO:** Olhar para cima ou para baixo distorce o mundo com cisalhamento vertical (linhas verticais entortam de forma não-perspectiva).
- **SOLUÇÃO:** Corrigir os vetores de raio: multiplicar as componentes horizontais pelo cosseno do pitch e aplicar o seno no eixo vertical.
- **CUSTO:** Baixo (três linhas em `voxel_renderer_draw`).
- **RAM:** Zero.
- **CPU:** 1 chamada de `cosf` por frame (fora dos loops de pixels).
- **RISCO:** Nenhum.
- **PRIORIDADE:** **P1**

---

### IMP-08: Reescalonamento Eficiente e Avaliação de 240p Nativo
- **PROBLEMA:** O upscale 160→240 faz divisão inteira no laço interno e pode introduzir desfoque em tela pequena.
- **IMPACTO:** Perda de nitidez e ciclos de CPU.
- **SOLUÇÃO:** Pré-computar tabela de índices `source_x` e testar a viabilidade de 240×240 nativo para máxima nitidez de pixels.
- **CUSTO:** Baixo.
- **RAM:** < 1 KB (tabela de mapeamento).
- **CPU:** Reduz tempo de upscale.
- **RISCO:** Baixo.
- **PRIORIDADE:** **P2**

---

### IMP-09: Expansão do Atlas com Areia e Água (Fluido Não-Sólido)
- **PROBLEMA:** Falta de água e areia impossibilita biomas de praia e lagos. Tratar água como sólido arruína a imersão.
- **IMPACTO:** Mundo estéril e sem sensação orgânica.
- **SOLUÇÃO:** Adicionar tiles para `sand` e `water`. Implementar água como bloco com passagem física (atrito/resistência a movimento, sem barreira sólida), e renderização com tom azul translúcido/superfície distinta.
- **CUSTO:** Médio.
- **RAM:** +4 KB no atlas.
- **CPU:** < 0.1 ms.
- **RISCO:** Baixo se integrado progressivamente.
- **PRIORIDADE:** **P2**

---

### IMP-10: Miniaturas Texturizadas na Hotbar
- **PROBLEMA:** Os blocos na barra de itens são quadrados monocromáticos planos.
- **IMPACTO:** Dificuldade em distinguir itens parecidos (ex.: terra e madeira) e acabamento visual pobre.
- **SOLUÇÃO:** Desenhar miniaturas 8×8 amostrando as texturas reais do atlas para cada item da hotbar.
- **CUSTO:** Baixo.
- **RAM:** Zero.
- **CPU:** Desprezível (desenhado apenas na hotbar).
- **RISCO:** Nenhum.
- **PRIORIDADE:** **P2**

---

### IMP-11: Suíte Completa de Testes de Colisão
- **PROBLEMA:** Apenas colisão básica em chão plano era testada.
- **IMPACTO:** Regressões físicas passam despercebidas.
- **SOLUÇÃO:** Adicionar testes automatizados em `test_game.c` para: árvore, teto baixo, caverna/saliência, degrau de 1 bloco, desnível de 2 blocos e água.
- **CUSTO:** Baixo.
- **RAM:** Zero.
- **CPU:** Zero em release (somente testes de host).
- **RISCO:** Nenhum.
- **PRIORIDADE:** **P2**

---

### IMP-12: Variedade no Terreno Procedural
- **PROBLEMA:** Terreno uniforme em senoide única.
- **IMPACTO:** Exploração monótona.
- **SOLUÇÃO:** Gerar relevo com múltiplos harmônicos leves, leitos de lagos de água com praias de areia ao redor e distribuição natural de árvores.
- **CUSTO:** Baixo.
- **RAM:** Zero.
- **CPU:** Executado apenas na geração inicial do mundo.
- **RISCO:** Nenhum.
- **PRIORIDADE:** **P3**

---

### IMP-13: Opções de Acessibilidade no Menu de Pausa
- **PROBLEMA:** Usuários que preferem câmera vertical invertida (Invert Y) não têm como configurar.
- **IMPACTO:** Acessibilidade prejudicada.
- **SOLUÇÃO:** Adicionar alternador "INVERT Y: ON/OFF" no menu de pausa.
- **CUSTO:** Baixo.
- **RAM:** Zero.
- **CPU:** Zero.
- **RISCO:** Nenhum.
- **PRIORIDADE:** **P3**

---

### IMP-14: Áudio e Mobs Dinâmicos
- **PROBLEMA:** Sem som e sem entidades vivas.
- **IMPACTO:** Mundo silencioso.
- **DECISÃO TÉCNICA:** Manter desativado nesta versão para garantir a meta de 30 FPS na CPU monocore de 1.2 GHz sem carregar bibliotecas dinâmicas pesadas. Reavaliar em marcos futuros.
- **PRIORIDADE:** **P4**

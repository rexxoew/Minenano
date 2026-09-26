# Relatório de Auditoria Completa e Profunda — Projeto Minenano

> **Relatório histórico desatualizado.** O inventário abaixo descreve uma versão
> anterior do projeto (por exemplo, mundo 64×16×64, atlas 64×32 e menus sem
> save/load). Não use seus números ou conclusões como estado atual. Consulte
> `docs/PERFORMANCE.md`, `docs/MEMORY.md`, `docs/LIMITATIONS.md` e
> `docs/BETA_1_7_3_ROADMAP.md` para a situação revisada.

**Data:** 23 de setembro de 2026  
**Alvo de Hardware:** Anbernic RG Nano (Allwinner V3s, ARM Cortex-A7 @ 1.2 GHz, 64 MB DDR2 RAM, Tela 240×240 IPS, Linux / FunKey OS)  
**Objetivo do Projeto:** Experiência voxel retro independente e nativa inspirada na era clássica de Minecraft (Beta 1.7.3/1.8), sem dependência de GPU 3D moderna ou bibliotecas pesadas.

---

## 1. Mapeamento Geral do Código e Estado Inicial

O repositório atual consiste em uma implementação em C99/C11 extremamente enxuta, sem dependência de bibliotecas de terceiros (sem SDL, sem OpenGL, sem libc pesada — usando apenas interfaces Linux diretas `/dev/fb0` e `/dev/input/event*`, e libc padrão/musl).

### Inventário de Arquivos do Projeto
- `src/main.c` (223 linhas): Loop principal de jogo, pooling evdev (`/dev/input/event*`), decodificação de botões e acordes do RG Nano/FunKey OS.
- `src/game/game.h` (70 linhas): Definições de constantes do mundo (`64x16x64`), enums de blocos e flags de entrada (`INPUT_*`), e struct principal `Game`.
- `src/game/game.c` (295 linhas): Geração de terreno baseada em senoide, detecção de colisão simplificada (`surface_y`), raycast de interação (14 passos) para quebra e colocação de blocos, movimentação com gravidade e salto.
- `src/game/save.c` (135 linhas): Persistência atômica via arquivo temporário com checksum FNV-1a, validação estrita de campos, formato binário versão 3.
- `src/renderer/voxel_renderer.h` (11 linhas): Declaração de carregamento de atlas PPM e desenho no framebuffer.
- `src/renderer/voxel_renderer.c` (357 linhas): Renderizador por raycasting de software (DDA 3D) a 160×160, amostragem de textura 16×16 do atlas 64×32 PPM, reescalonamento por vizinho mais próximo para o framebuffer (240×240), desenho de mira e hotbar.
- `src/platform/rg_nano/fbdev.c` (112 linhas): Mapeamento de memória do framebuffer Linux (`/dev/fb0` via `mmap`), consulta `ioctl` de `fb_var_screeninfo` / `fb_fix_screeninfo`, e rotina `fbdev_present` com conversão de canais RGB.
- `include/fbdev.h` (25 linhas): Estrutura de contexto do framebuffer.
- `tests/test_game.c` (98 linhas): Testes unitários de lógica de jogo, colisão inicial, salto, save/load.
- `tests/render_preview.c` (39 linhas): Ferramenta CLI de geração de preview PPM 240×240 no host.
- `tests/benchmark_renderer.c` (89 linhas): Ferramenta de benchmark de tempos de quadro em diferentes resoluções.
- `scripts/generate_texture_atlas.py` (84 linhas): Gerador procedural em Python do atlas de texturas 64×32 PPM contendo 8 tiles originais de 16×16.
- `build-release.ps1` / `build-opk.ps1` / `verify-opk.ps1`: Pipeline de compilação cruzada ARMv7 musl estático via Zig e empacotamento SquashFS OPK com validações estritas de ELF e metadados.

---

## 2. Auditoria dos 23 Eixos do Projeto

### 2.1 Arquitetura e Engenharia de Software
- **Separação de Camadas:** A separação conceitual entre simulação (`game/`), renderização (`renderer/`) e plataforma (`platform/`) é limpa.
- **Acoplamento e Globais:** Existem variáveis estáticas globais de renderização em `voxel_renderer.c` (`internal_pixels`, `texture_atlas`, `atlas_loaded`). Embora simples, impede múltiplas instâncias ou renderização paralela.
- **Tratamento de Erros:** O carregamento do atlas e a abertura de `/dev/fb0` têm fallbacks e mensagens claras para `stderr`. O salvamento de jogo é atômico via arquivo temporário, prevenindo corrupção em caso de queda de energia ou desligamento repentino.
- **Hacks e Inconsistências:** O tamanho do mundo está rigidamente fixado em 64×16×64 blocos através de macros de pré-processador.

### 2.2 Desempenho e Profiling
- **Gargalo Crítico no Framebuffer (`fbdev_present`):**  
  A cada quadro, para cada pixel em 240×240 (57.600 pixels), a função `channel()` efetua:
  `((uint32_t)value * max_value / 255u) << offset;`  
  Com 3 canais por pixel, são **172.800 divisões inteiras de 32 bits por frame**. Em uma CPU ARM Cortex-A7 (onde a divisão por hardware consome múltiplos ciclos), isso representa milhões de ciclos da CPU desperdiçados exclusivamente na apresentação do framebuffer.  
  *Solução:* Implementar fast-path com bit-shifts para os modos de vídeo padrão (RGB565 e XRGB8888).
- **Gargalo no Reescalonamento (`voxel_renderer_draw`):**  
  O laço interno calcula `x * RENDER_WIDTH / fb->width` 57.600 vezes por quadro com divisão inteira.  
  *Solução:* Tabela pré-computada de mapeamento de coordenadas X/Y ou incremento fix-point.
- **Software Raycaster (Custo de DDA):**  
  Com 160×160 = 25.600 raios, com até 40 passos por raio, o pior caso executa até 1 milhão de passos de DDA. No desktop Ryzen 5, o tempo de render é de 1.9 ms (160×160) e 4.1 ms (240×240). No ARM Cortex-A7, 240×240 nativo pode atingir a faixa de 20–30 FPS com as otimizações corretas.

### 2.3 Memória (Budget de 64 MB do RG Nano)
- **Consumo Real de Memória do Minenano:**
  - Mundo (64×16×64 bytes): **65.536 bytes (~64 KB)**
  - Backbuffer interno (160×160 × 4 bytes): **102.400 bytes (~100 KB)** ou 240×240: **230.400 bytes (~225 KB)**
  - Framebuffer backbuffer (240×240 × 4 bytes): **230.400 bytes (~225 KB)**
  - Atlas de textura (64×32 × 3 bytes ou 64×64 × 3 bytes): **6.144 a 12.288 bytes (~6 a 12 KB)**
  - Estrutura `Game` e inventário: **~66 KB**
  - **Total de dados estáticos do jogo:** **~630 KB!**
- **Avaliação do Limite:** O jogo utiliza menos de **1 MB de memória RAM**, deixando mais de 98% dos 64 MB livres para o Linux do console, buffers de entrada e memória de vídeo mapeada. É um dos pontos mais fortes do projeto.

### 2.4 Gráficos e Estética Voxel Retro
- **Paleta e Iluminação:** O shader atual aplica apenas iluminação direcional plana em 3 eixos (`light = 1.12f, 0.62f, 0.88f...`) e neblina por distância.
- **Falta de Profundidade:** Ausência de oclusão de ambiente (AO) ou sombra nos cantos.
- **Distorção no Pitch da Câmera:** Ao olhar para cima ou para baixo, `game->pitch` é somado diretamente a `ry` sem compensar `rx` e `rz` com `cos(pitch)`. Isso causa uma distorção de cisalhamento vertical (shear) em vez de rotação 3D real de câmera.

### 2.5 Texture Atlas (Fases 6 e 7)
- **Estado Atual:** Atlas PPM 64×32 com 8 tiles de 16×16 (`grass top`, `grass side`, `dirt`, `stone`, `wood side`, `wood end`, `leaves`, `planks`).
- **Deficiências:** Faltam `sand` e `water`. O formato está acoplado de forma rígida ao tamanho 64×32 no carregador e no validador OPK.
- **Qualidade Visual:** As texturas geradas proceduralmente são boas bases, mas o contraste do bloco de pedra é baixo e o topo da grama precisa de maior vivacidade e ruído característico da era clássica.

### 2.6 Iluminação
- **Estado Atual:** Shading direcional baseado na normal da face e neblina linear para o horizonte.
- **Oportunidade:** Manter o custo ultrabaixo adicionando um gradiente de céu mais coerente e sombreamento diferenciado entre faces norte/sul/leste/oeste.

### 2.7 Mundo Procedural
- **Estado Atual:** Uma fórmula senoidal rasa (`sin(x * 0.18) + cos(z * 0.16)`), com altura de 2 a 8 blocos em um mundo de altura 16.
- **Falta de Variedade:** Não há praias, corpos de água, cavernas ou minérios. As árvores estão dispostas em um padrão fixo em grade.

### 2.8 Física e Colisão
- **Falha Crítica na Detecção de Solo (`surface_y`):**  
  A função `surface_y` varre de cima para baixo (`y = WORLD_Y - 2` até 0) para encontrar o primeiro bloco não-ar em toda a coluna horizontal.  
  *Impacto:* Se o jogador caminha embaixo de folhas de árvore ou de um beiral de caverna, o jogo acha que o solo é a copa da árvore, bloqueando a passagem ou teleportando o jogador instantaneamente para cima das folhas.
- **Testes Obrigatórios Ausentes:** Não havia testes para teto baixo, degraus de 1 bloco e desníveis intransponíveis de 2 blocos.

### 2.9 Mineração e Colocação
- **Ausência de Target Block Highlight:** O jogador não tem nenhum feedback visual indicando qual bloco está sendo mirado pelo retículo central. Minerar ou construir é um jogo de adivinhação.
- **Instant Break:** Blocos quebram instantaneamente em 1 frame ao pressionar o botão de quebra. Falta feedback visual/temporização mínima ou animação de golpe.

### 2.10 Controles no RG Nano (Layout e Usabilidade)
- **Mapeamento:**
  - D-pad: Movimento horizontal (frente/trás/strafe).
  - A/B/X/Y: Câmera (Look Up = X, Look Down = B, Look Left = Y, Look Right = A) no formato diamante Nintendo.
  - Modificador `L`:
    - `L + A` = Pulo
    - `L + B` = Sprint
    - `L + X` = Colocar bloco
    - `L + Y` = Inventário
    - `L + D-pad Esq/Dir` = Trocar slot da hotbar
  - Botão `R`: Quebrar bloco.
  - Botão `Select`: Fabricar tábuas (crafting).
  - Botão `Start`: Menu de Pausa.
- **Problema de UX:** Pressionar `L` desativa o controle de câmera e transforma os botões de face em ações. Se o jogador solta `L` uma fração de segundo antes de apertar `X`, ele olha para cima em vez de colocar o bloco. Não há indicador visual no HUD de quando `L` está engatado.
- **Isolamento de Firmware:** O código respeita `Select + L/R` (atalhos do firmware FunKey para volume/brilho) ignorando a ação quando esses botões estão combinados.

### 2.11 Acessibilidade e Tela 240×240
- **Tamanho dos Textos:** Fonte 3×5 para números e textos de menu. No painel de 1,54" (240×240), caracteres 3×5 com escala 1x são difíceis de ler; escala 2x é muito mais confortável.
- **Falta de Opções:** Não há opção para inversão do eixo Y da câmera (Invert Y) nem ajuste de sensibilidade de rotação.

### 2.12 Inventário e Hotbar
- **Hotbar Atual:** 6 slots fixos no rodapé da tela. Os ícones dos blocos são meros quadrados com cor lisa preenchida, sem textura.
- **Inventário:** Tela estática simples listando os blocos e suas quantidades.

### 2.13 Crafting
- **Mecanismo:** Apenas 1 receita hardcoded (1 madeira -> 4 tábuas) disparada por um toque no botão Select. Não há feedback visual do que foi fabricado nem suporte a receitas adicionais.

### 2.14 Combate e Entidades
- **Estado Atual:** Ausentes. Não há mobs, entidades ou drops dinâmicos.
- **Decisão:** A ausência de entidades é justificada nesta fase inicial para manter estabilidade e 30 FPS na CPU monocore sem GPU. O foco prioritário deve ser solidez de mundo e controle.

### 2.15 Save / Load
- **Estado Atual:** Implementado com checksum FNV-1a e arquivo temporário atômico.
- **Problema Crítico de UX:** O salvamento só é acionado via tecla `F5` ou `BTN_MODE`. O RG Nano não possui botão `MODE` dedicado no layout de jogos. O jogador fica sem como salvar pelo console!  
  *Solução:* Integrar a opção "SAVE GAME" diretamente no Menu de Pausa (Start).

### 2.16 Áudio
- **Estado Atual:** Sem áudio. A arquitetura atual evita SDL_mixer / ALSA para evitar dependências dinâmicas no binário estático.
- **Decisão:** Manter o foco na excelência da renderização e controles sem inflar o binário nesta versão.

### 2.17 Feedback Visual
- **Falta de Indicadores:** Sem contorno de bloco focado, sem indicador de `L` ativo, ícones da hotbar sem textura.

### 2.18 Progressão
- **Loop Atual:** Explorar, quebrar madeira, fabricar tábuas, terraplenar e construir. Suficiente para um sandbox voxel inicial, mas carente de minérios e água.

### 2.19 Qualidade Geral e Código Morto
- Sem memory leaks detectados (poucas alocações, todas estáticas ou liberadas no encerramento).
- Todo o código compila com `-Wall -Wextra` sem avisos em Zig/GCC.

### 2.20 Estabilidade
- Sem falhas de segmentação ou comportamento indefinido observados nos testes unitários e de integração.

### 2.21 Compatibilidade RG Nano
- O binário ELF gerado é 32-bit ARM Cortex-A7 com EABI5 hard-float e VFPv4/NEON, estaticamente ligado com musl, sem dependência de carregador dinâmico (`PT_INTERP`).
- Compatível com a especificação técnica do Allwinner V3s.

### 2.22 Experiência Específica na Tela 240×240
- A tela quadrada de 240×240 requer que cada pixel conte.
- O render a 160×160 reescalado para 240×240 gera blur e artefatos de amostragem por vizinho mais próximo. A renderização nativa 240×240 oferece nitidez cristalina ideal para a estética pixel art.

### 2.23 Pipeline de OPK
- Script `build-opk.ps1` gera `dist/minenano.opk` usando `mksquashfs` com compressão gzip, bloco de 128 KB, permissões 0755, ícone 32×32 PNG e metadata `.funkey-s.desktop`.
- Verificado com sucesso por `verify-opk.ps1`.

---

## 3. Síntese do Orçamento de Memória e CPU

| Componente | Memória Estimada | Custo de CPU Estimado |
|---|---|---|
| Mundo (64×16×64) | 64 KB | 0.05 ms (atualização) |
| Raycaster (160×160 ou 240×240) | 100 KB a 225 KB | 1.8 a 4.2 ms (Desktop) / ~18–28 ms (ARM) |
| Texture Atlas (64×32 a 64×64) | 6 KB a 12 KB | Acesso direto L1 cache |
| Framebuffer Backbuffer | 225 KB | Blit com fast-path: < 0.3 ms |
| Total Jogo | **~0.6 MB** | **Alvo: 25–30 FPS no RG Nano** |
| Limite do Dispositivo | **64 MB** | **Margem de segurança > 98%** |

---

## 4. Conclusão da Auditoria

O Minenano possui uma base técnica notavelmente limpa e concisa, mas sofria de três categorias de problemas graves:
1. **Gargalos ocultos de CPU**: 172.800 divisões inteiras por frame no framebuffer blitter e dezenas de milhares no escalonador.
2. **Falhas de jogabilidade e física**: colisão quebrada sob tetos/árvores, ausência de destaque visual do bloco mirado, salvamento inacessível no console.
3. **Qualidade gráfica e visual**: falta de blocos essenciais (areia/água), ícones monocromáticos na hotbar, distorção no pitch da câmera.

As correções estruturadas a seguir transformarão essa base em uma experiência de alta qualidade para o RG Nano.

# Pesquisa: LOD hierárquico para o Minenano

**Status:** pesquisa e enquadramento concluídos em 2026-09-24. A implementação
é uma fase futura; o plano está em
[`superpowers/plans/2026-09-24-minenano-hierarchical-lod.md`](superpowers/plans/2026-09-24-minenano-hierarchical-lod.md).

**Referências conceituais:** Distant Horizons e Voxy. Nenhum código foi lido,
copiado ou portado; ambos são projetos Java/OpenGL e o Minenano é C11 com
renderização por software.

---

## 1. Por que este documento existe

A pergunta original era: *"como os mods do Minecraft conseguem renderizar
milhares de blocos de forma leve, e o que dá para transplantar?"*

A resposta curta é: **quase nada do que eles fazem se aplica diretamente**, e a
razão é que o gargalo deles e o nosso são diferentes. Mas há **um princípio
arquitetural** que se aplica, e uma medição recente mudou *por que* ele se
aplica. As duas seções centrais são a 4 (o que medimos) e a 5 (o que adaptar).

---

## 2. O que o Distant Horizons faz

Conceito central: **distância e resolução são duas variáveis independentes**.

- O terreno próximo continua com fidelidade total, renderizado pelo pipeline
  normal do jogo.
- O terreno distante é renderizado a partir de representações
  progressivamente mais grosseiras. Os níveis de detalhe que a configuração
  expõe são de resolução espacial decrescente (CHUNK → HALF_CHUNK →
  FOUR_BLOCKS → TWO_BLOCKS → BLOCK).
- Os LODs distantes são **persistidos em disco** em vez de mantidos todos em
  RAM. A própria equipe justifica isso: manter todos os LODs residentes foi
  considerado desperdício, então passaram a carregar sob demanda.
- Existe uma transição entre o mundo vanilla e o mundo LOD para não abrir
  costura nem pop.

**Ideia transplantável:** a hierarquia de resolução e a persistência do
distante. **Não transplantável:** malhas, shaders, culling de GPU.

---

## 3. O que o Voxy faz

O Voxy é mais interessante para nós porque é explicitamente uma hierarquia de
voxels, não uma malha distante. Pontos verificados na documentação técnica do
projeto:

| Aspecto | Como o Voxy faz |
|---|---|
| Unidade de armazenamento | `WorldSection` = **32×32×32** voxels |
| Identidade da seção | Um ID de 64 bits que codifica **o nível de LOD** + X + Y + Z |
| Empacotamento de voxel | 64 bits por voxel: bloco (20 bits) + bioma (9 bits) + luz (8 bits) |
| Luz | `sky \| (block << 4)` — 4 bits para cada, num único byte |
| Downsampling | `mipSection` gera os níveis **LOD 1 a 4** a partir da mesma seção; um utilitário escolhe o **bloco/bioma/luz dominante** de cada cubo 2×2×2 |
| Propagação | Uma mudança marca a seção como *dirty* e **sobe até `MAX_LOD_LAYER` (4)**, para o octree inteiro refletir a alteração |
| Contagem de vazio | O updater calcula um **delta de contagem de não-ar** por seção, usado para *occlusion culling* **e para otimização de armazenamento** |
| Cache | Duas camadas: um mapa de seções ativas + um cache **LRU** secundário |
| Persistência | Ordem **Z (código de Morton)** com compressão por LUT; backend RocksDB; compressão ZSTD/LZMA; gravação assíncrona com "job stealing" |
| Concorrência | Thread de ingestão dedicada com fila concorrente |

**Três observações que importam para nós:**

1. **O Voxy já usa exatamente a ideia que implementamos.** O `nonAirCountDelta`
   por seção é o mesmo conceito da nossa flag `section_empty`. Não estamos
   inventando — estamos alinhados com o estado da arte.
2. **`MAX_LOD_LAYER = 4` com downsampling 2×2×2** é exatamente a hierarquia
   LOD1..LOD4 que foi proposta. É uma escolha validada por um projeto real.
3. **O nível de LOD faz parte da identidade da seção.** Não é um detalhe: o
   mesmo espaço do mundo tem várias seções coexistindo, uma por nível.

---

## 4. O que medimos no Minenano (e por que isso muda tudo)

Antes de copiar qualquer hierarquia, medimos onde o frame realmente vai. Os
números estão em [`PERFORMANCE.md`](PERFORMANCE.md); o resumo:

| Experimento | Resultado |
|---|---|
| Orçamento de raio, 18 → 120 passos (sem salto) | 5,20 → 13,93 ms — sublinear, custo marginal caindo |
| Névoa 24 → 80 blocos (orçamento fixo) | 13,07 → 13,06 ms — **grátis** |
| LOD de textura 20 → 90 blocos | 12,44 → 12,80 ms — **grátis** |
| Salto de seção vazia, ≥45 passos | 1,28× mais rápido |
| **Névoa 48 → 256 blocos, com salto de seção** | **9,28 → 8,98 ms — grátis** |

**A conclusão é desconfortável para a hipótese original:** depois do salto de
seção vazia, **o custo do raycast deixou de ser o gargalo na distância**. Um
raio atravessa uma seção 16³ vazia em um passo, então o campo distante já é
quase gratuito. Subir a névoa de 48 para 256 blocos não custa nada mensurável.

### Então o que limita a visão agora?

**O cache de streaming.** A janela é 5×5 chunks = **80×80 blocos**. Além de
~40 blocos do jogador, a coluna está `UNLOADED` e o raio para na névoa. Foi
exatamente isso que a comparação de névoa mostrou: 96 e 256 blocos de névoa
ficam visualmente quase idênticos, porque o que acaba com a vista é a borda do
cache, não o renderer.

### E o que impediria de simplesmente aumentar o cache?

**RAM.** Para ver 512 blocos seriam precisos ~33×33 colunas de chunk. A
64 KiB por coluna (blocos + metadados), isso dá **~70 MB só de dados de
bloco** — mais que os 64 MB totais do aparelho. Não cabe, em nenhum ajuste.

**Portanto:**

> O LOD hierárquico continua sendo a resposta certa — mas **por causa da RAM,
> não da velocidade do raio**. Uma célula 4×4×4 agregada ocupa 64× menos
> memória por unidade de volume. É isso que permite manter 512 blocos de
> horizonte no mesmo orçamento de RAM que hoje segura 80 blocos de detalhe.

Isso confirma o princípio que o usuário formulou — *"mudar a quantidade de
informação que o DDA precisa processar conforme a distância"* — com uma
motivação mais precisa do que a original.

---

## 5. O que transfere e o que não transfere

| Técnica | Transfere? | Por quê |
|---|---|---|
| Malhas, greedy meshing, VBO, Sodium | ❌ | Não há pipeline de malha nem GPU |
| Frustum culling por chunk | ❌ | Cada raio já é seu próprio frustum |
| Occlusion culling | ✅ já temos | O raio para no primeiro sólido; a flag de vazio é o mesmo papel |
| Threads de ingestão | ❌ por design | O projeto é single-thread por decisão |
| **Downsampling 2×2×2 com estado dominante** | ✅ | Adaptável a células agregadas por nível |
| **Propagação dirty até o nível máximo** | ✅ | Necessário para edição do jogador aparecer no LOD |
| **Cache de duas camadas com LRU** | ✅ | Padrão direto para o cache de LOD |
| **Persistência do LOD em disco** | ✅ (opcional) | Encaixa no MNR2, mas tem custo de escrita |
| **Contagem de não-ar / vazio** | ✅ já temos | É a nossa `section_empty` |
| Código de Morton + LUT | ⚠️ opcional | Ganho de compressão, custo de complexidade |
| RocksDB, ZSTD | ❌ | Dependências pesadas, proibidas no projeto |

---

## 6. Arquitetura adaptada ao Minenano

O ponto de partida é diferente do Voxy em três aspectos, e a arquitetura
precisa respeitar isso:

1. **Somos um raycaster**, não um rasterizador. O LOD precisa ser atravessável
   por DDA, não desenhável como geometria.
2. **O LOD é para caber na RAM**, não para reduzir vértices.
3. **64 MB no total**, sem dependências externas, single-thread.

### Estrutura proposta

```text
                 CÂMERA
                   │
        ┌──────────┴──────────┐
        │                     │
   DETALHE (cache 5x5)     DISTANTE (LOD)
   blocos reais            células agregadas
   DDA célula a célula     DDA célula a célula
        │                     │
        └──────────┬──────────┘
                   │
            RENDERER 240x240
```

O raio atravessa **um nível por vez**, trocando de nível ao cruzar a fronteira
de distância — nunca refazendo o raycast inteiro por nível.

### Níveis

| Nível | Célula | Fonte | Onde vive |
|---|---|---|---|
| LOD0 | 1×1×1 | blocos reais do cache | RAM, cache 5×5 |
| LOD1 | 2×2×2 | derivado do LOD0 | RAM, cache limitado |
| LOD2 | 4×4×4 | derivado do LOD1 | RAM ou disco |
| LOD3 | 8×8×8 | derivado do LOD2 | preferir disco |
| LOD4 | 16×16×16 | derivado do LOD3 | preferir disco |

**Não assumir que todos são necessários.** O plano exige provar o LOD1 antes
de construir o LOD2.

### Representação de uma célula agregada

Uma célula grosseira não pode virar um heightmap 2D — isso destruiria
cavernas, penhascos, overhangs e estruturas. O mínimo viável a investigar:

- bloco dominante (por frequência, não por média);
- contagem de não-ar (ocupação) — reaproveita o conceito da `section_empty`;
- flag de "contém transparente" (água, folhas) para não virar parede opaca;
- bioma dominante, para a tinta de grama/folha continuar coerente;
- altura média **e** altura máxima, para preservar silhueta sem achatar.

A escolha precisa ser validada em cenas com montanha, floresta, penhasco,
caverna, água e estrutura — está no plano.

---

## 7. Distâncias independentes

O projeto hoje tem uma coisa só (`render_dist`). O plano separa quatro, como o
Distant Horizons faz:

| Conceito | Significado | Hoje |
|---|---|---|
| `INTERACTION_DISTANCE` | até onde dá para mirar/minerar/colocar | implícito no raycast (~5 blocos) |
| `SIMULATION_DISTANCE` | onde física, fornalha e entidades rodam | cache inteiro |
| `WORLD_DISTANCE` | onde existem blocos reais (LOD0) | cache 5×5 = 80 blocos |
| `LOD_DISTANCE` | até onde existe representação agregada | não existe |

O terreno distante é **somente visualização**: sem entidades, sem física, sem
interação, sem block updates. Isso é o que torna o custo aceitável.

---

## 8. Riscos identificados

1. **Custo de geração.** Derivar LODs consome CPU. Se a geração competir com o
   streaming, o ganho some. Precisa ser incremental, como o resto.
2. **RAM do próprio LOD.** Se cada nível guardar o mundo inteiro, não
   ganhamos nada. O plano exige medir bytes por nível.
3. **Costura entre níveis.** É o risco visual número um. Exige teste explícito
   de borda LOD0↔LOD1, LOD1↔LOD2, etc.
4. **Regressão no campo próximo.** O LOD não pode encarecer o jogo normal. O
   plano exige desligar o LOD abaixo do limiar onde ele não compensa — o mesmo
   padrão que já usamos para o salto de seção vazia.
5. **Tentar fazer os quatro níveis de uma vez.** É o erro mais provável. O
   plano proíbe: prova o LOD1 primeiro, com benchmark isolado.

---

## 9. Ordem de trabalho acordada

```text
pesquisa (este documento)
   ↓
benchmark isolado + prova de que o LOD1 reduz células/raio
   ↓
LOD1  →  benchmark  →  decisão
   ↓
LOD2  →  benchmark  →  decisão
   ↓
LOD3  →  benchmark  →  decisão
   ↓
LOD4  →  benchmark  →  decisão
   ↓
integração, capturas, ARM, OPK, documentação
```

**Portão de parada:** se o LOD1 não reduzir mensuravelmente as células
percorridas por raio *e* não mantiver a aparência aceitável, a hierarquia não
se paga e o trabalho para ali. O orçamento de RAM é o juiz, não a intuição.

---

## 10. O que **não** fazer

- Não importar código de Distant Horizons ou Voxy (Java, licenças, arquitetura
  incompatível).
- Não adicionar OpenGL, GPU, Java ou bibliotecas pesadas.
- Não construir um mesh renderer.
- Não manter todos os níveis de LOD permanentemente em RAM.
- Não sacrificar a fidelidade do campo próximo.
- Não subir `MAX_STEPS` indefinidamente como solução principal.
- Não implementar LOD2+ antes de o LOD1 estar provado.

---

## 11. Correção de rumo registrada

A hipótese inicial era: *"o LOD vai deixar o raycast mais barato, então
poderemos ver mais longe pelo mesmo custo"*.

A medição mostrou que **o salto de seção vazia já resolveu o custo do
raycast na distância**. O LOD passa a ser a resposta para o **limite de
RAM do cache**, que é o que de fato interrompe a vista hoje.

A conclusão prática é a mesma (fazer a hierarquia), mas o critério de sucesso
muda: o LOD será julgado por **quantos blocos de horizonte cabem no orçamento
de memória**, não por quantos milissegundos economiza no frame.

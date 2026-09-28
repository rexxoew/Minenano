# OTIMIZAÇÃO A — FEATURE FOOTPRINT

**Data:** 2026-09-28
**Status:** **OTIMIZAÇÃO A NÃO PROVADA — MANTER IMPLEMENTAÇÃO ORIGINAL.**

A footprint de `feature_for_cell` não tem redução local segura. Nenhuma
alteração foi feita por esta frente. O ganho que existia nesta área foi obtido
pela frente B (deduplicação), que remove **65,3% das entradas na footprint**
sem tocar na footprint — ver `docs/FEATURE_DEDUP_REPORT.md`.

---

## 1. Reconnaissance — a footprint exata

```c
const int span = worldgen_feature_span(type);
const int room = FEATURE_CELL_SIZE - span - 4;
const int x = ax * 96 + 2 + (h >> 12) % room;      /* canto da feature */
const int z = az * 96 + 2 + (h >> 20) % room;
if (x + span >= WORLD_WIDTH || z + span >= WORLD_DEPTH) return 0;

const int max_slope = type == VILLAGE ? 3 : type == PYRAMID ? 3
                      : type == RUIN ? 5 : 4;
const int step = span > 4 ? span / 4 : 1;
for (int dz = 0; dz < span; dz += step)
    for (int dx = 0; dx < span; dx += step) {
        hh = worldgen_surface_height(seed, version, x + dx, z + dz);
        if (hh < 0) return 0;
        if (hh < min_h) min_h = hh;
        if (hh > max_h) max_h = hh;
        if (hh <= WORLD_SEA_LEVEL + 1) return 0;   /* água */
    }
if (max_h - min_h > max_slope) return 0;            /* declive */
/* ... aceita a feature ... */
```

Respondendo às perguntas do briefing:

| pergunta | resposta medida |
|---|---|
| que posições são amostradas | grade regular `(x+dx, z+dz)` com passo `max(span/4, 1)`, ancorada no canto da feature |
| por que "~25" | depende do tipo: **tower 9, cabin 5×5=25, ruin 5×5=25, pyramid 7×7=49, village 4×4=16** |
| como o resultado é usado | `min_h`/`max_h` da grade, e um teste de água em cada amostra |
| que comparações decidem PASS/FAIL | (1) qualquer amostra `<= WORLD_SEA_LEVEL+1` → rejeita; (2) `max_h - min_h > max_slope` → rejeita |
| a geometria é fixa | sim, determinística a partir de `(seed, version, ax, az)` |
| existe repetição | **dentro de uma avaliação, não**: todos os `(dx, dz)` são distintos |

## 2. As cinco alternativas, uma a uma

### 1. Eliminar cálculos literalmente duplicados dentro da footprint
**Nada a eliminar.** As amostras são em coordenadas distintas e cada
`worldgen_surface_height` é chamado uma vez. As comparações de `min_h`/`max_h`
são duas instruções.

### 2. Reutilizar valores já calculados na mesma avaliação
**Não há interseção.** `feature_for_cell` calcula `worldgen_biome_at(centre_x,
centre_z)` antes; essa chamada usa internamente um `worldgen_surface_height` no
centro da célula de 96 blocos, que não coincide com nenhum ponto da grade da
pegada (a grade começa no canto da feature, dentro da célula).

### 3. Reutilizar resultados entre consultas idênticas
**É exatamente a frente B, e foi ela que ganhou.** 68,1% das avaliações são
repetições dentro da mesma chamada ao oráculo. Implementado lá, com prova de
pureza e equivalência.

### 4. Substituir várias amostras por uma formulação equivalente
**Não provado, e não tentado.** A grade amostra o `worldgen_surface_height` em
pontos discretos; `min_h`/`max_h` sobre essa grade **não** é o mínimo/máximo
contínuo do terreno. Substituir a grade por um cálculo analítico mudaria a
decisão de declive em qualquer terreno mais rugoso que o passo da grade. A
condição de segurança geométrica seria alterada, o que a tarefa proíbe.

### 5. Outra transformação local de baixo risco — reordenar a varredura
Reordenar as amostras é **semanticamente idêntico** (o retorno por água não
depende da ordem; `min_h`/`max_h` são comutativos). A questão é se ajuda.
Medido: as rejeições por água disparam depois de **5,1 amostras em média**, numa
grade de 9 a 49 pontos. Ou seja, a ordem atual (linha a linha, do canto) **já
encontra uma amostra rejeitada cedo**; o teto do ganho é pequeno e depende da
forma do sítio, não de uma propriedade mensurável da grade. Não foi
implementado: ganho incerto, e uma mudança de ordem em código de decisão exige
sua própria prova de equivalência.

## 3. Medições que sustentam o veredito

30 chunks, seed 0x51ed2701, sonda `MINENANO_WG_PROBE`:

| métrica | valor |
|---|---:|
| avaliações que entram na footprint | 297.473 (antes do cache) → 103.068 (com o cache de B) |
| amostras de `worldgen_surface_height` na footprint | 4.974.827 → 1.875.344 |
| amostras por avaliação que entra | 16,72 → 18,20 |
| rejeições por **água** | 97.416 → 28.680 |
| rejeições por **declive** | **0 → 0** |
| amostras até a rejeição por água | **5,1** |
| avaliações aceitas | 200.057 → 74.388 |

Duas observações que fecham a frente:

- **O teste de declive nunca disparou** em 30 chunks e ~300 mil avaliações. Ele
  é uma condição de segurança geométrica e permanece no código exatamente como
  está — removê-lo não é uma otimização, é uma mudança de decisão.
- **As rejeições por água já são encontradas cedo** (5,1 amostras). Não há
  trabalho desperdiçado numa ordem "ruim" que uma ordem "boa" fosse recuperar de
  forma confiável.

## 4. O que a frente A deveria fazer se quisesse insistir

Só restaria a alternativa 4 (substituição analítica), e ela exigiria:

1. provar que a grade amostra o suficiente para que `min_h`/`max_h` coincidam
   com o extremo contínuo — falso em qualquer terreno com declive entre dois
   pontos de amostragem;
2. ou reduzir a grade e aceitar features diferentes — o que muda o mundo.

Nenhuma das duas é aceitável sob a regra "o oracle precisa continuar
semanticamente idêntico".

## 5. Artefatos

| arquivo | conteúdo |
|---|---|
| `build/wg_audit/dedup.csv` | por chunk: avaliações, únicas, duplicadas, %, max repetições, entradas na footprint, amostras |
| `build/wg_audit/component.csv` | a decomposição por componente que originou o diagnóstico |
| `tests/wg_oracle_probe.c` | sonda (modos `dedup`, `bench`, `component`, `y`, `worst`, `neutral`) |

Nenhum arquivo alterado por esta frente.

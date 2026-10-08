# BETA173 — passe de ícones (item 5.19)

Status: **adotado nos gates de host** (verificação no RG Nano pendente).
Passe único de direção de arte sobre `draw_item_icon`
(`src/renderer/voxel_renderer.c:1725`): o recorte do tile no ícone 8×8.
Nada mais foi tocado — nem atlas, nem tiles, nem painel, nem DDA/LOD.

Irmãos: [BETA173_VISUAL_AUDIT.md](BETA173_VISUAL_AUDIT.md) (item 5.19,
DIFFERENT, P1 — "recorte central perde a silhueta: planta, tocha ou trilho
viram manchas, porque a arte deles está nas bordas do tile; ação proposta:
avaliar o tile 16×16 completo reduzido, ou um recorte escolhido por bloco").

## 1. O que mudou

Medido antes de escolher (tinta = texels opacos por mapeamento, nos 128
tiles do atlas): o recorte central 8×8 zera a tinta dos tiles 20 e 126
(ícones hoje **invisíveis**) e afina os tiles 112–114; o subamostrado
nearest 2×2 perde tinta nos tiles densos (ex.: 120: 49→10, 91: 62→18).
Nenhum mapeamento único vence em todos — então o recorte é escolhido pelo
conteúdo, em runtime: tinta do centro < 16/64 texels (um quarto) usa o tile
inteiro subamostrado nearest, o resto mantém os pixels do centro byte a
byte. Os 5 tiles esparsos se tornam legíveis (o vidro vira canto de moldura
em vez de 2 px avulsos); todo o resto é 0 px por construção.

**Custo:** no máximo 64 leituras alfa a mais por ícone (L1-hot, mesma ordem
dos 8×8 já lidos); o caminho com 64 leituras continua — nada aqui muda o
termo de frame de forma mensurável, e a suíte fast (sem asserts de tempo)
passa idêntica.

## 2. Evidência visual — 21 cenas, antes/depois

`bash scripts/beta173_gate.sh icons-after 240` contra o `after` do passe da
água (a base correta: o blend novo já está no Atlas? não — só a constante;
o atlas é o mesmo). Diferença pixel a pixel:

| cena | px alterados | % do frame |
|---|---:|---:|
| 10-inventory | 17 | 0,03 (uma célula 8×8: o vidro) |
| outras 20 cenas | 0 | 0 |

Blast radius mínimo por construção: hotbar e grade só se movem onde o tile
era esparso; 08-grass-close (sem HUD) e as contraprovas 07/12 intactas.

## 3. Gates

| gate | resultado |
|---|---|
| suíte fast | verde (175 s), incluindo prune gate e shade gate |
| `test_renderer` / `shade_gate` / `post-fog` / `streaming_black` | PASS (nenhum cobre identidade de ícone; nenhum moveu além do esperado) |

## 4. Não-escopo deste passe

- Cubo na mão (usa a face lateral inteira — outro desenho, não tocado).
- Painéis 5.22 e fonte 5.20 (próximas categorias da ordem).

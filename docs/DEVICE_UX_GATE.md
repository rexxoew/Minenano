# MINENANO — HARDWARE UX GATE (Inventory / Crafting / Hotbar)

> **AMENDMENT 2 2026-10-08 — O LOTE DE SOBREVIVÊNCIA REABRIU O CONGELAMENTO.**
> O lote em `docs/CHANGELOG.md` mexeu nos dois arquivos congelados (§1):
> `src/game/game.c` (baú, armadura, baldes, arco, flash, itens de mão) e
> `src/renderer/voxel_renderer.c` (ícone de tile inteiro, cenas, desenho da
> barra). A **arquitetura do congelamento não mudou**: pool de 36 slots com
> hotbar por referência, browser result-oriented, catálogo read-only e as
> telas 240×240 são os mesmos; o que entra é **um painel novo (BAÚ)**
> que repete os verbos do pool, e o verbo de uso de armadura e de beber leite.
> HOST re-pass verde: suíte fast (239,8 s) + Deep (17/17 em 528,6 s) com o
> build desta data, e as cenas de interior + painéis re-capturados em 240×240
> (`docs/BETA173_VISUAL_GATE.md` §7). O protocolo de aparelho abaixo está
> intacto, com três itens a mais no roteiro de teste: abrir um baú e mover um
> stack pelo cursor combinado, vestir/armazenar armadura e beber leite.
> O build do gate é o de cima (SHA em `dist/SHA256SUMS.txt`).
>
> **AMENDMENT 1 2026-10-08 — GATE REOPENED BY LAYOUT CHANGE.** The freeze
> below was lifted by an explicit order: tools moved into pool slots (hand
> follows the focused shortcut), pane text went dark-on-light with larger
> key lines, and MNR2 bumped v5 → v6. HOST re-pass is green (fast + Deep
> suites, 11 re-captured 240×240 screens with zero light text inside the
> panel, `crafting` still byte-identical to `craft`). The device protocol
> below stands unchanged — run it against the NEW build:
> `dist/minenano.opk` (rebuilt by this pass, SHA in `dist/SHA256SUMS.txt`).
> The PICK vs WOOD PICKAXE debt (§11) is partly retired by the same pass:
> slot detail lines now name tools tier + noun (`IRON PICKAXE`); the craft
> group header still reads `PICK`.

A auditoria de Inventory/Crafting está **aprovada no host**. Este documento é o
gate físico restante. Ele **congela** o layout e define o protocolo de
validação no RG Nano. Nenhuma mudança de layout, fonte ou arquitetura de
inventário/crafting/catálogo ocorre antes do veredito do aparelho.

Evidência host (base do `HOST PASS`): `docs/INVENTORY_CRAFT_UI.md` §§6–9,
capturas 240×240 em `build/` (`inventory`, `catalog`, `craft`,
`craftmissing`, `craft-multi`, `craft-multi3`, `crafting`, `inventory-refused`,
`craft-refused`, `furnace`, `health`).

Build sob teste neste gate:

- `dist/minenano.opk` (282.624 B, 2026-10-08,
  SHA-256 `f62853a807faa40428e730bfc71f302506513df018632aa0fa6e8134885d08cd`
  — ver `dist/SHA256SUMS.txt`; o binério empacotado foi conferido byte a byte
  contra `build/armv7/minenano`). O conteúdo muda com o lote de sobrevivência
  (baú, armadura, baldes, arco, mob de espécie, flash de dano, ícone de tile
  inteiro e `world_sim.c`), então o build deste gate é o de 2026-10-08, não o
  anterior — a auditoria host (suíte fast + Deep) foi re-executada com ele.
- Estado do congelamento: **o congelamento foi reaberto duas vezes** (layout de
  ferramentas, depois o lote de sobrevivência) — ver as duas emendas no topo.
  O que não pode mudar sem invalidar este gate é a arquitetura, não o número de
  arquivos tocados; a árvore está suja por alterações de gameplay e de renderer,
  todas com host-pass verde.

## 1. Congelamento

NÃO alterar antes do teste no hardware real:

- a arquitetura do inventário (pool de 36 slots + hotbar por referência),
- o crafting (browser result-oriented, sem grid manual),
- o catálogo (read-only),
- o renderer/LOD, fontes, tamanhos, posições.

Arquivos congelados na prática: `src/game/game.c` (pool, hotbar, receitas,
browser), `src/renderer/voxel_renderer.c` (telas 240×240), `docs/CONTROLS.md`
§6.2 (bindings). Mudança nestes arquivos antes do veredito **invalida** o gate
e exige re-auditoria host.

## 2. Validar no aparelho

Executar o build acima no RG Nano. Testar fisicamente, nesta ordem:

1. HUD;
2. hotbar;
3. inventory;
4. catalog;
5. crafting;
6. furnace;
7. mensagens de falta de recursos;
8. nomes dos itens;
9. quantidade dos stacks;
10. seleção;
11. comandos dos botões (bindings em `docs/CONTROLS.md` §6.2).

## 3. Distância real

Avaliar na **distância normal de utilização** do aparelho. Não aproximar
deliberadamente o rosto para validar. O objetivo é descobrir se a interface é
confortável durante uso normal — se for preciso colar o olho na tela, isso é
`FAIL`, mesmo que a captura ampliada no host esteja nítida.

## 4. Inventory — checklist

- [ ] distinção entre slot vazio e ocupado;
- [ ] leitura da quantidade (canto da célula + linha `<qty>/<cap>`);
- [ ] item selecionado (cursor + linha de detalhe nome/`X<n>`/ferramenta);
- [ ] identificação do item (nome + ícone 8×8);
- [ ] hotbar (9 wells: ícone, count, número, foco dourado);
- [ ] seleção por botões reais (D-pad move, `A` marca/move, `L+X` split,
      `L+A` drop, `R` equip, `Y` eat, `B` fecha);
- [ ] feedback das ações (toast na linha reservada — nenhuma tecla parece morta).

## 5. Crafting — checklist

- [ ] nome da receita;
- [ ] ícone (sprite do atlas ou glifo provisório — nunca só texto);
- [ ] quantidade de saída;
- [ ] ingredientes (`REQUIRED`, um por linha);
- [ ] `have/need` por ingrediente;
- [ ] ✓ e ✕ desenhados (não glifos de fonte);
- [ ] `READY` / `MISSING` (chip com borda);
- [ ] botão `[CRAFT]` (aceso só quando craftável);
- [ ] navegação entre categorias e variantes (categoria → grupo → variante).
- [ ] **Caso de estresse:** receita de três linhas de `REQUIRED`
      (`POWERED RAIL`, captura `build/craft-multi3.png` — bandas de texto em
      y=150/160/170, botão em y=198, 24 px livres). Confirmar no aparelho que
      as três linhas e o botão não colidem.

## 6. Leitura — registrar separadamente

Para cada eixo, marcar UMA opção com evidência (foto + nota). Sem "mais ou
menos" sem foto.

```text
FONT      [ ] legível  [ ] aceitável  [ ] pequeno demais
CONTRAST  [ ] adequado [ ] insuficiente
ICONS     [ ] identificáveis  [ ] pequenos demais
SELECTION [ ] óbvia  [ ] pouco evidente
CONTROLS  [ ] claros  [ ] pequenos demais
```

## 7. Não corrigir por preferência

Só alterar layout ou tamanho de fonte com **evidência observável no aparelho**
(foto + qual item do §4/§5/§6 falhou + por quê). Não re-otimizar com base
apenas no host. Opinião sem foto não abre issue de layout.

## 8. Registrar evidência

Produzir por sessão de teste:

- fotos do aparelho em **uso normal** (distância real, HUD + telas);
- fotos aproximadas **apenas para documentação** (deixar claro quais são);
- observações objetivas (o que foi lido / não foi lido, a que distância);
- resolução (`RENDER SIZE` usado: 240 nativo ou outro);
- distância aproximada (cm estimados, sem instrumento basta honestidade);
- estado da tela (brilho firmware, reflexo, luz ambiente).

Ficha mínima:

```text
firmware / OS:   ______________________
data:            ______________________
RENDER SIZE:     ______________________
FPS LIMIT:       ______________________
distância aprox: ______________________
luz ambiente:    ______________________
```

Separar sempre:

```text
HOST PASS   — auditoria pixel + suíte lógica no host (já obtido, §9).
DEVICE PASS — leitura e operação no painel de 1,54" (este gate).
```

Um nunca substitui o outro.

## 9. Critério — os 10 passos

A interface passa quando um usuário consegue, **sem esforço anormal**:

1. abrir inventory;
2. identificar seus itens;
3. selecionar um slot;
4. mover item;
5. abrir crafting;
6. localizar uma receita;
7. entender o que falta;
8. executar craft;
9. localizar o resultado;
10. equipá-lo na hotbar.

Falha em qualquer passo = `DEVICE UX FAIL` com o passo + elemento + motivo.

## 10. Não introduzir novos sistemas

Fora de escopo neste gate. Não adicionar:

- tutorial;
- descoberta de receitas;
- novos menus;
- novas categorias;
- novas mecânicas;
- mudanças de renderer/LOD.

Esta etapa é exclusivamente:

```text
VALIDAR → MEDIR → CORRIGIR SOMENTE SE NECESSÁRIO
```

## 11. Terminologia — débito menor registrado, correção adiada

Diferença conhecida, **não é bug funcional**, correção adiada para depois do
teste físico:

```text
cabeçalho do grupo: PICK
receita:            WOOD PICKAXE
```

Origem (intencional em dois vocabulários hoje):

- `game_tool_name(TOOL_PICKAXE)` → `"PICK"` (`src/game/game.c:689`;
  idem `tool_short_name`, `src/renderer/voxel_renderer.c:1907`) — nome curto
  para o cabeçalho do grupo de variantes e para a etiqueta do slot equipado
  (limite de ~19 caracteres em escala 2, comentário em
  `voxel_renderer.c:1902-1904`).
- Nomes de receita com tier: `"WOOD PICKAXE"`, `"STONE PICKAXE"`, … em
  `src/game/game.c:95-102` — o que a linha de saída do crafting exibe
  (correção anterior: antes dizia `WOOD PICK`, hoje usa o nome da receita).

Em painel de 240 px, vocabulário inconsistente custa espaço e pode confundir —
mas padronizar (ex.: grupo `PICKAXE` em vez de `PICK`, ou etiqueta equipada
por extenso) mexe em largura de header e em etiqueta medida. Só fazer **após**
a validação física, se o teste confirmar ganho de leitura. Até lá, este item
é débito documentado, não defeito do gate.

## 12. Resultado

Veredito (preencher no aparelho):

```text
[ ] DEVICE UX PASS
[ ] DEVICE UX FAIL
```

Se `FAIL`: listar exatamente quais elementos falharam e por quê (passo do §9 +
item do §4/§5/§6 + foto). Não fazer redesign genérico — corrigir só o
observado, depois re-auditar host (`docs/INVENTORY_CRAFT_UI.md` §6–§7) e
repetir este gate.

Preenchido por: ______________________ Data: __________

---

### Apêndice — HOST PASS (base já obtida, 2026-10-08, sem tocar UI)

- `test_inventory_slots` — PASS (limites do pool, merge, `inv_transfer`).
- `test_hotbar` — PASS (exige `$env:HOME` apontado p/ dir de teste; sem ele
  falha em `test_hotbar.c:188` por ambiente Windows, não por regressão).
- `test_craft_browser` — PASS.
- `test_controls_integration` — PASS (RG Nano menu/inventory por botões reais).
- `test_inventory_flow` — PASS (script §17 via `game_update`: abrir →
  equipar → marcar/mover/split/drop → craft refuse/tool/block → overflow p/
  entidade → save/load fragmentado).
- Capturas 240×240 em `build/*.png` íntegras; `crafting` byte-idêntica a
  `craft` (frame compartilhado — proposital).

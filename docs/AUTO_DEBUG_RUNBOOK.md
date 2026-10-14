# Runbook — MineNano Auto Debug Version no RG Nano

Objetivo: iniciar a build de diagnóstico no aparelho **sem apertar nada**,
deixá-la terminar sozinha, tirar a pasta de resultados do cartão e analisá-la no
computador. Sem Wi-Fi, sem rede, sem depuração remota e sem instalar nada no
aparelho.

---

## 1. Instalar

1. Copie `dist/minenano-autodebug.opk` para o cartão do RG Nano, na mesma pasta
   onde o launcher procura OPKs (a pasta usada pelo `minenano.opk` normal).
2. O OPK **normal** pode ficar no cartão: são entradas separadas e nenhum dos
   dois toca nos arquivos do outro. A entrada nova aparece como
   **`MineNano Auto Debug Version`** (ícone com moldura âmbar); a do jogo
   continua `minenano`.
3. Opcional: confira a integridade no computador antes de copiar, comparando
   com `dist/SHA256SUMS-autodebug.txt` (`sha256sum`, `sha1sum -c` não serve
   porque o arquivo usa SHA-256, ou `Get-FileHash` no PowerShell).

## 2. Rodar

1. Inicie **`MineNano Auto Debug Version`** pelo launcher.
2. Não é preciso apertar nada. O painel mostra uma faixa com
   `MINENANO AUTO DEBUG`, o cenário atual (`TEST nn/12 NOME RUNNING`), o ms do
   frame, a fila pendente e a idade da fila — é o jeito de saber, parado na
   frente do aparelho, se a bateria está andando ou travada.
3. A execução termina sozinha e o processo sai. Duração típica: alguns minutos,
   dependendo do cartão e da geração de mundo (são ~11 mil frames com
   renderização).
4. Se precisar interromper: o gesto de saída do jogo (o mesmo que fecha o jogo)
   aborta a bateria **escrevendo o relatório parcial** antes de sair. Desligar o
   aparelho no meio deixa os arquivos já escritos (as linhas do relatório são
   gravadas com flush imediato) e o `progress.txt` diz onde parou.

### Se aparecer `AUTO DEBUG: NO PERSISTENT STORAGE`

Nenhum diretório persistente e gravável foi comprovado — a bateria **não**
escreveu nada e saiu com código 2, em vez de arriscar um save real. Nada foi
perdido. Saídas:

* descubra o ponto de montagem do cartão no seu firmware e exporte
  `MINENANO_AUTO_DEBUG_DIR` antes do jogo iniciar (o launcher precisa repassar a
  variável), por exemplo `/media/sdcard` ou `/mnt/sdcard`;
* ou verifique se o cartão está cheio: a descoberta exige 8 MiB livres.

## 3. Extrair

A pasta de resultados vive no armazenamento persistente que a bateria escolheu.
A primeira linha de `REPORT.txt` — e o campo `output directory` no fim dele —
dizem o caminho exato. `environment.json` traz o mesmo em `run_dir`, `world_dir` e
`fixtures_dir`, e `MANIFEST.txt` lista o conteúdo.

Dois casos comuns:

* **A execução caiu em `HOME` ou no diretório do OPK** — copie a pasta
  `MINENANO_AUTO_DEBUG` que estiver lá:
  `/media/sdcard/MINENANO_AUTO_DEBUG`, `/mnt/sdcard/MINENANO_AUTO_DEBUG` ou
  `$HOME/MINENANO_AUTO_DEBUG`.
* **Não sabe qual foi** — procure por `MINENANO_AUTO_DEBUG` a partir da raiz do
  cartão; a pasta aparece uma única vez por base usada.

Procedimento no computador:

```bash
# Linux/macOS: cartão montado em /media/$USER/SDCARD
cp -r /media/$USER/SDCARD/MINENANO_AUTO_DEBUG ./mn-run
ls mn-run/runs/*/            # uma pasta por execução

# Windows (PowerShell)
Copy-Item -Recurse E:\MINENANO_AUTO_DEBUG .\mn-run
Get-ChildItem .\mn-run\runs
```

Cada execução é uma pasta `runs/<run_id>` independente (`run_0001-…`,
`run_0002-…`): nada é sobrescrito entre execuções, o que permite comparar
execuções sucessivas.

## 4. Analisar (na ordem)

1. **`SUMMARY.txt`** — 10 linhas. Se `OVERALL` for `PASS`, tudo o que a bateria
   podia provar passou. Qualquer outro valor tem uma seção correspondente no
   relatório.
2. **`REPORT.txt`** — leia `PREFLIGHT` (ambiente e prova de isolamento), depois
   o bloco de cada cenário (`[nn] NOME STATUS …` seguido de ms por frame,
   contadores de streaming, memória e a `note` explicando o veredito) e por fim
   `FINAL CHECKS` + `SUMMARY` + `RUN CLOSED`.
3. **`scenarios.csv`** — uma linha por cenário, para planilha, com percentis de
   frame time, as três fases (sim/stream/render), holds, gate, fila, idade,
   colunas sujas e contagem de entidades.
4. **`streaming.csv`** — quando a pergunta é "o streaming aguentou?": passos,
   seções, publicações, relights, erros definitivos, idade máxima da fila e a
   distribuição das esperas por classe.
5. **`memory.csv`** — RSS (quando o sistema informa) e bytes residentes do mundo
   por cenário, mais mobs/itens. É o arquivo para "vazou?".
6. **`frames.csv`** — os oito piores frames de cada cenário com o número do
   frame; é o substituto limitado de um trace (não há trace por frame).
7. **`events.csv`** — cronologia: fixtures registradas (`FIXTURE`), mudanças de
   estado, erros (`ERROR`). Linhas `FIXTURE` são deliberadas, não são defeitos.
8. **`MANIFEST.txt`** — prova de existência: cada arquivo com tamanho e FNV1A32.
   Serve para detectar artefato que o relatório cita e o disco não tem.
9. **`screenshots/`** — abra em qualquer visualizador. A faixa no topo de cada
   imagem diz o cenário e o estado quando ela foi tirada. Capturas de cena
   acontecem em marcos (cada perna de travessia, painéis, save/load); frames
   anormais viram `anomaly-slow-frame`.
10. **`world/`** — o mundo isolado da execução (`world.dat` + `r.<x>.<z>.mnr`).
    É o mesmo formato do jogo, útil para reproduzir um problema no host.
    `fixtures/` guarda as cópias usadas pelas provas de storage.

## 5. Como ler os vereditos

| Status | Significado |
|---|---|
| `PASS` | todas as asserções do cenário foram observadas |
| `WARNING` | tudo passou, mas há um sinal de atenção (ex.: crescimento de RSS > 10% entre voltas) |
| `FAIL` | uma asserção falhou, **ou** o orçamento de frames acabou antes de a sequência terminar (a `note` diz qual) |
| `NOT VERIFIED` | a prova não pôde ser feita **neste ambiente** (ex.: injeção de falha de escrita que o host não permite, mobs ausentes no momento da medição) |
| `INCOMPLETE` | o cenário não chegou a rodar (a execução terminou antes) |
| `ABORTED` | erro duro; o motivo está no relatório e em `events.csv` |

`OVERALL STATUS` resume: qualquer `FAIL` → `FAIL`; senão qualquer `INCOMPLETE`
→ `INCOMPLETE`; senão qualquer `NOT VERIFIED` → `WARNING`; senão `PASS`.

## 6. Comparar duas execuções

```bash
# Linux/macOS
diff -u mn-run/runs/run_0001-*/SUMMARY.txt mn-run/runs/run_0002-*/SUMMARY.txt
cut -d, -f1,3,6,7,12 mn-run/runs/run_0001-*/scenarios.csv   # id,status,mean_ms,p50,p95
```

O que olhar primeiro entre execuções:

* **frame time**: `p95`/`p99` por cenário (mude um fator por vez: brilho,
  RENDER SIZE, FPS limit — as settings do sandbox são padrão, então a
  comparação é limpa);
* **holds / queue age**: subiu? o cartão está mais lento ou o streaming ficou
  para trás;
* **RSS inicial → pico → final**: se o pico continua subindo entre execuções do
  mesmo mundo, é vazamento;
* **colunas estacionadas** em `FINAL CHECKS`: qualquer valor > 0 é um achado;
* **`ERROR` em `events.csv`**: erro de I/O real, com o caminho citado.

## 7. O que este relatório **não** responde

Ele foi produzido pela execução no aparelho e é a medição real dele — mas os
itens abaixo dependem de comparação com o host, então venha para cá sabendo o
que comparar:

* o host roda o mesmo cenário (mesma seed `0x51ed2701`, mesmos orçamentos), e
  seus números vivem em `docs/PERF_BASELINE.md` e no `REPORT.txt` de
  `build/tests/autodebug-artifacts`;
* `RSS` e a captura por `/dev/fb0` só existem no aparelho: no host aparecem como
  `UNAVAILABLE`;
* falha real de escrita (cartão cheio, montagem somente-leitura) nunca foi
  injetada — os passos correspondentes aparecem como `NOT VERIFIED`;
* a bateria não julga qualidade de jogo (gráficos, controles, diversão): julga
  contratos.

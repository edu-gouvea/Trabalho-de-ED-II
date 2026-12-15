# Trabalhos de Estrutura de Dados II

Trabalhos da disciplina de **Estrutura de Dados II**. Cada projeto fica na sua pasta e tem as próprias instruções.

| Projeto | Tema | Estruturas | Tecnologias |
|---|---|---|---|
| [Projeto 1](#projeto-1--pokédex-skip-list-vs-splay-tree) | Pokédex com visualização das buscas | Skip List, Splay Tree | Python (FastAPI), HTML/CSS/JS |
| [Projeto 2](#projeto-2--recuperação-de-vídeo-em-árvore-b) | Recuperação e reprodução de vídeo 4K guardado numa árvore B+ | Árvore B+, tabela de dispersão com LRU | C11, SDL2 |

## Projeto 1 — Pokédex: Skip List vs. Splay Tree

Pasta [`Projeto1/`](Projeto1/). O projeto implementa do zero duas estruturas de dados de busca — **Skip List** e **Splay Tree** — usando como base de dados uma Pokédex com 808 Pokémon (gerações 1 a 7). Uma interface web permite buscar um Pokémon por ID ou nome e **visualizar, passo a passo, o caminho percorrido** por cada estrutura, comparando o número de iterações.

### Funcionalidades

- Busca por **ID** ou **nome** em Skip List ou Splay Tree (seleção por radio button).
- Animação do caminho de busca:
  - Skip List: nível e nó visitado em cada passo (`right` / `down` / `found`).
  - Splay Tree: nós visitados na descida e rotações da operação *splay* (`zig`, `zag`, `zig-zig`, `zag-zag`, `zig-zag`, `zag-zig`).
- Contagem de **iterações** por busca, para comparar as estruturas.
- Exibição do Pokémon encontrado (imagem, tipos, evolução) e de seu **antecessor** e **sucessor** na ordem da Pokédex.
- Visualização do estado atual da Splay Tree (raiz e 2 níveis abaixo), que muda a cada busca.
- Sugestões aleatórias de Pokémon na tela inicial.

### Diferencial: saltos entre o primeiro Pokémon de cada geração

Em uma skip list tradicional, o nível de cada nó é sorteado aleatoriamente, e as camadas mais altas ficam com saltos "aleatórios" e longos. Aqui, aproveitamos a estrutura natural dos dados: Pokémon são numerados por geração, e cada geração ocupa um intervalo contínuo de IDs.

**Ideia:** o primeiro Pokémon de cada geração vira um **"nó hub"** e é sempre colocado no **nível máximo** da skip list. Assim, a camada mais alta contém apenas os hubs e funciona como um índice de gerações:

| Geração | Hub (primeiro Pokémon) | ID |
|---|---|---|
| 1 | Bulbasaur | 1 |
| 2 | Chikorita | 152 |
| 3 | Treecko | 252 |
| 4 | Turtwig | 387 |
| 5 | Victini | 494 |
| 6 | Chespin | 650 |
| 7 | Rowlet | 722 |
| 8 | Grookey | 810 |
| 9 | Sprigatito | 906 |

> O CSV tem 808 Pokémon, então os hubs 810 e 906 (gerações 8 e 9) estão previstos no código mas nunca são inseridos.

**Como funciona (em `Projeto1/skiplist.py`):**

1. **`SkipList.GENERATION_STARTERS`** — conjunto com os IDs dos hubs.
2. **`determine_level()`** — se `pokemon.id` está em `GENERATION_STARTERS`, retorna `max_level` de forma determinística (sem sorteio). Para os demais, o nível é sorteado com probabilidade `p`, mas **limitado a `max_level - 1`**, garantindo que só os hubs alcancem o topo.
3. **`insert()`** — nenhuma mudança no algoritmo: como o hub tem nível máximo, o laço que eleva `self.level` e liga o `header` aos nós do nível já cuida de encadear `header → 1 → 152 → 252 → …` no topo.
4. **`search()`** — também não precisa de lógica especial. Ao começar no nível mais alto, o ponteiro anda de hub em hub até o último hub com ID menor que o alvo (a geração correta) e só então desce para os níveis inferiores, onde os atalhos aleatórios refinam a busca dentro da geração.

Exemplo real (busca pelo ID 700, `max_level=10`, `p=0.5`): o caminho começa no nível 10 com `header → 1 → 152 → 252 → 387 → 494 → 650` e só então desce — ou seja, salta direto para a geração 6 antes de refinar.

### Estrutura do projeto

```
Projeto1/
├── main.py          # API FastAPI: carrega o CSV, insere nas estruturas e expõe as rotas
├── models.py        # Modelo Pydantic `Pokemon`
├── skiplist.py      # Skip List com nós hub por geração (diferencial)
├── splaytree.py     # Splay Tree com registro das rotações
├── pokemon.csv      # Base de dados (Name, Type1, Type2, Evolution)
├── images/          # Sprites .png dos Pokémon
├── index.html       # Interface web
├── script.js        # Chamadas à API e animações
└── style.css        # Estilos
```

### Detalhes das estruturas

#### Skip List (`skiplist.py`)
- `Node` guarda `key` (ID), o `pokemon` e uma lista `forward` com um ponteiro por nível.
- Parâmetros: `max_level=10` e `p=0.5` (definidos em `main.py`).
- `insert(key, pokemon)`: busca os predecessores por nível (`update`), define o nível do novo nó e religa os ponteiros. IDs duplicados são ignorados.
- `search(key)`: desce do nível mais alto ao 0, registrando em `path` cada passo e contando `iterations`; retorna também o antecessor e o sucessor do Pokémon.

#### Splay Tree (`splaytree.py`)
- Árvore binária de busca com ponteiro para o pai.
- `insert`: inserção BST seguida de *splay* do novo nó até a raiz.
- `search`: desce pela árvore registrando o caminho; ao encontrar, executa `splay` (registrando cada `zig/zag/...`), levando o nó acessado para a raiz — buscas repetidas ao mesmo Pokémon passam a custar 1 iteração.
- `predecessor` / `successor` para os vizinhos na ordem dos IDs.
- Como os IDs são inseridos em ordem crescente, a árvore inicialmente degenera em uma cadeia à esquerda. Isso torna a primeira busca por IDs baixos cara, e o *splay* vai rebalanceando a árvore de forma amortizada.

### API (FastAPI)

| Rota | Descrição |
|---|---|
| `GET /search/skiplist/{id}` | Busca na Skip List (404 se não existir) |
| `GET /search/splaytree/{id}` | Busca na Splay Tree (faz splay; 404 se não existir) |
| `GET /search/name/{nome}` | Converte nome em ID (busca linear no CSV, auxiliar do front-end) |
| `GET /random` | 5 Pokémon aleatórios para sugestões |
| `GET /splaytree/state` | Estado atual da Splay Tree (raiz + 2 níveis) |
| `/images/*` | Arquivos estáticos dos sprites |

O ID de cada Pokémon é a sua linha no CSV (1-indexado), e os dados são carregados no evento de `startup`.

### Como executar

Pré-requisitos: Python 3.9+.

```bash
# 1. instalar dependências
pip install fastapi uvicorn pydantic

# 2. iniciar o backend (dentro da pasta do projeto)
cd Projeto1
uvicorn main:app --reload
```

O backend sobe em `http://localhost:8000` (URL fixa em `API_BASE` no `script.js`).
Para o front-end, abra o `Projeto1/index.html` no navegador (ou sirva a pasta, por exemplo com `python3 -m http.server 5500`).

### Tecnologias

- **Python** + **FastAPI** / Uvicorn / Pydantic (backend)
- **HTML, CSS e JavaScript** puro (frontend)
- Sprites e lista de Pokémon em `images/` e `pokemon.csv`

## Projeto 2 — Recuperação de vídeo em árvore B+

Pasta [`Projeto2/`](Projeto2/). Documentação completa em [`Projeto2/README.md`](Projeto2/README.md), estudo
aprofundado em [`Projeto2/docs/GUIA_DE_ESTUDO.md`](Projeto2/docs/GUIA_DE_ESTUDO.md) e texto de entrega em
[`Projeto2/docs/DESCRICAO.md`](Projeto2/docs/DESCRICAO.md).

O arquivo fornecido (`arquivo.dat`, 7,6 GB) é uma **árvore B+ serializada em disco** cujas folhas guardam, em blocos de
1024 bytes com chaves sequenciais, um vídeo sem compressão (yuv420p, 3840×2160, 30 fps, 300 quadros). O trabalho tem três
fases, todas concluídas:

| Fase | Programa | O que faz |
|---|---|---|
| 1 — Recuperação | `bin/recuperar` | reconstrói o vídeo pela busca chave a chave ou percorrendo a lista encadeada das folhas (mesmo SHA-256) |
| 2 — Player | `bin/player` | toca o vídeo com SDL2 lendo cada quadro da árvore pela função de busca (12.150 buscas por quadro), a 30 fps |
| 3 — Extras e hash | `bin/player`, `bin/exportar` | controles de reprodução, cache de quadros, filtros, captura e exportação |

### Destaques

- **Tabela de dispersão com LRU** (`src/cache_hash.c`): encadeamento separado, dispersão multiplicativa de Fibonacci,
  redimensionamento por fator de carga e expulsão LRU em O(1). É usada duas vezes: como **cache de nós** da árvore
  (99,5% de acerto) e como **cache de quadros** compartilhado (retroceder e repetir trechos sem refazer as
  buscas).
- **Leitura paralela**: três threads montam quadros numa fila circular (produtor/consumidor). Com o cache de nós, o
  player passa de ~2 fps (busca original) para 30 fps. A temporização segue o relógio, descartando quadros atrasados
  em vez de deixar o vídeo em câmera lenta.
- **Controles**: pausa, pulos, quadro a quadro, barra de progresso clicável, reprodução **invertida**, velocidade de
  0,25× a 4×, loop e **trecho A‑B**.
- **Filtros direto no YUV**: cinza, negativo, sépia, bordas (Sobel), desfoque 13×13 em O(1) por pixel e
  brilho/contraste por tabela de consulta.
- **Captura em BMP** escrita à mão (conversão YUV→RGB BT.601) e programa **`exportar`**, que grava um trecho `.yuv` ou
  um quadro `.bmp` lendo da árvore só os quadros pedidos.
- **90 testes unitários** (`make testes`), também verificados com AddressSanitizer e UBSan.

### Como executar

Pré-requisitos (Ubuntu/Debian): `sudo apt install build-essential libsdl2-dev pkgconf`. Os arquivos fornecidos
(`arquivo.dat` e `raizABM.dat`) vão em `Projeto2/arquivos/`, que não é versionada.

```bash
cd Projeto2
make                 # compila bin/recuperar, bin/player, bin/medir e bin/exportar
make testes          # testes unitários (não precisam do arquivo.dat)
./bin/recuperar      # gera saida/video_recuperado.yuv
./bin/player         # abre o player (tecla H mostra todas as teclas)
```

Instruções para macOS e Windows, opções de cada programa e medições de desempenho estão em
[`Projeto2/README.md`](Projeto2/README.md).

## Autores

Eduardo Gouvêa, Luis Felipe Fahning e Roberto Honorato — Trabalho de Estrutura de Dados II.

# Pokédex ED II — Skip List vs. Splay Tree

Trabalho da disciplina de **Estrutura de Dados II**. O projeto implementa do zero duas estruturas de dados de busca — **Skip List** e **Splay Tree** — usando como base de dados uma Pokédex com 808 Pokémon (gerações 1 a 7). Uma interface web permite buscar um Pokémon por ID ou nome e **visualizar, passo a passo, o caminho percorrido** por cada estrutura, comparando o número de iterações.

## Funcionalidades

- Busca por **ID** ou **nome** em Skip List ou Splay Tree (seleção por radio button).
- Animação do caminho de busca:
  - Skip List: nível e nó visitado em cada passo (`right` / `down` / `found`).
  - Splay Tree: nós visitados na descida e rotações da operação *splay* (`zig`, `zag`, `zig-zig`, `zag-zag`, `zig-zag`, `zag-zig`).
- Contagem de **iterações** por busca, para comparar as estruturas.
- Exibição do Pokémon encontrado (imagem, tipos, evolução) e de seu **antecessor** e **sucessor** na ordem da Pokédex.
- Visualização do estado atual da Splay Tree (raiz e 2 níveis abaixo), que muda a cada busca.
- Sugestões aleatórias de Pokémon na tela inicial.

## Diferencial: saltos entre o primeiro Pokémon de cada geração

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

**Como funciona (em `skiplist.py`):**

1. **`SkipList.GENERATION_STARTERS`** — conjunto com os IDs dos hubs.
2. **`determine_level()`** — se `pokemon.id` está em `GENERATION_STARTERS`, retorna `max_level` de forma determinística (sem sorteio). Para os demais, o nível é sorteado com probabilidade `p`, mas **limitado a `max_level - 1`**, garantindo que só os hubs alcancem o topo.
3. **`insert()`** — nenhuma mudança no algoritmo: como o hub tem nível máximo, o laço que eleva `self.level` e liga o `header` aos nós do nível já cuida de encadear `header → 1 → 152 → 252 → …` no topo.
4. **`search()`** — também não precisa de lógica especial. Ao começar no nível mais alto, o ponteiro anda de hub em hub até o último hub com ID menor que o alvo (a geração correta) e só então desce para os níveis inferiores, onde os atalhos aleatórios refinam a busca dentro da geração.

Exemplo real (busca pelo ID 700, `max_level=10`, `p=0.5`): o caminho começa no nível 10 com `header → 1 → 152 → 252 → 387 → 494 → 650` e só então desce — ou seja, salta direto para a geração 6 antes de refinar.

## Estrutura do projeto

```
.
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

## Detalhes das estruturas

### Skip List (`skiplist.py`)
- `Node` guarda `key` (ID), o `pokemon` e uma lista `forward` com um ponteiro por nível.
- Parâmetros: `max_level=10` e `p=0.5` (definidos em `main.py`).
- `insert(key, pokemon)`: busca os predecessores por nível (`update`), define o nível do novo nó e religa os ponteiros. IDs duplicados são ignorados.
- `search(key)`: desce do nível mais alto ao 0, registrando em `path` cada passo e contando `iterations`; retorna também o antecessor e o sucessor do Pokémon.

### Splay Tree (`splaytree.py`)
- Árvore binária de busca com ponteiro para o pai.
- `insert`: inserção BST seguida de *splay* do novo nó até a raiz.
- `search`: desce pela árvore registrando o caminho; ao encontrar, executa `splay` (registrando cada `zig/zag/...`), levando o nó acessado para a raiz — buscas repetidas ao mesmo Pokémon passam a custar 1 iteração.
- `predecessor` / `successor` para os vizinhos na ordem dos IDs.
- Como os IDs são inseridos em ordem crescente, a árvore inicialmente degenera em uma cadeia à esquerda. Isso torna a primeira busca por IDs baixos cara, e o *splay* vai rebalanceando a árvore de forma amortizada.

## API (FastAPI)

| Rota | Descrição |
|---|---|
| `GET /search/skiplist/{id}` | Busca na Skip List (404 se não existir) |
| `GET /search/splaytree/{id}` | Busca na Splay Tree (faz splay; 404 se não existir) |
| `GET /search/name/{nome}` | Converte nome em ID (busca linear no CSV, auxiliar do front-end) |
| `GET /random` | 5 Pokémon aleatórios para sugestões |
| `GET /splaytree/state` | Estado atual da Splay Tree (raiz + 2 níveis) |
| `/images/*` | Arquivos estáticos dos sprites |

O ID de cada Pokémon é a sua linha no CSV (1-indexado), e os dados são carregados no evento de `startup`.

## Como executar

Pré-requisitos: Python 3.9+.

```bash
# 1. instalar dependências
pip install fastapi uvicorn pydantic

# 2. iniciar o backend (na raiz do projeto)
uvicorn main:app --reload
```

O backend sobe em `http://localhost:8000` (URL fixa em `API_BASE` no `script.js`).
Para o front-end, abra o `index.html` no navegador (ou sirva a pasta, por exemplo com `python3 -m http.server 5500`).

## Tecnologias

- **Python** + **FastAPI** / Uvicorn / Pydantic (backend)
- **HTML, CSS e JavaScript** puro (frontend)
- Sprites e lista de Pokémon em `images/` e `pokemon.csv`

## Autores

Eduardo Gouvêa, Luis Felipe Fahning e Roberto Honorato — Trabalho de Estrutura de Dados II.

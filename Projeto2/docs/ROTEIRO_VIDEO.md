# Roteiro do vídeo de apresentação

O vídeo é dividido em três partes de tamanho parecido, na ordem em que os bytes percorrem o programa: do disco até a
árvore, da árvore até a tela e, por fim, o que fazemos com os quadros. Cada integrante explica uma parte e opera o
programa enquanto fala.

| Parte | Integrante | Tema | Duração sugerida |
|---|---|---|---|
| 1 | _(nome)_ | A árvore B+ e a recuperação do vídeo (Fase 1) | 3 a 4 min |
| 2 | _(nome)_ | O player lendo da árvore: desempenho, threads e controles (Fase 2 e controles da Fase 3) | 3 a 4 min |
| 3 | _(nome)_ | Tabela de dispersão, filtros, captura e exportação (Fase 3) | 3 a 4 min |

Para cada trecho há **o que mostrar na tela** e **o que falar**. O texto é um guia, não precisa ser lido palavra por
palavra. Detalhes e números estão no [`GUIA_DE_ESTUDO.md`](GUIA_DE_ESTUDO.md), indicado entre parênteses.

## Antes de gravar

- Compilar tudo: `make` e conferir `make testes` (90 verificações, 0 falhas).
- Gerar o vídeo recuperado antes, para não esperar na gravação: `./bin/recuperar -m varredura` (~13 s).
- Fechar outros programas pesados: o `arquivo.dat` (7,6 GB) disputa a RAM com eles, e com menos memória livre o player
  descarta mais quadros.
- Rodar o player uma vez antes de gravar, para o sistema já ter parte do arquivo em cache.
- Deixar abertos: um terminal na pasta `Projeto2/`, o editor com os arquivos citados e a pasta `saida/`.

---

## Parte 1 — A árvore B+ e a recuperação

**Objetivo:** mostrar o que é o `arquivo.dat`, como o vídeo está guardado nele e como o tiramos de lá.

### 1.1 Abertura e apresentação do problema (~40 s)

**Mostrar:** o enunciado ou a pasta `arquivos/` com `arquivo.dat` (7,58 GB) e `raizABM.dat` (4 bytes).

**Falar:**
- O professor entregou um arquivo binário de 7,6 GB que não é um vídeo comum: é uma árvore B+ gravada em disco, nó após
  nó. As folhas guardam o vídeo (yuv420p, 4K, 30 fps) em pedaços de 1024 bytes, com chaves 0, 1, 2, …
- O trabalho tem três fases: recuperar o vídeo, tocá-lo lendo da árvore e acrescentar funcionalidades e tabela de
  dispersão. Cada um de nós vai explicar uma parte.

### 1.2 A árvore B+ e o formato do arquivo (~1 min) (seções 2 e 3)

**Mostrar:** `src/bplus/bmais.h` (a struct `tNo`) e o comentário do topo de `src/bplus/bmais.c`.

**Falar:**
- Na B+ os dados ficam **só nas folhas**, e as folhas são **encadeadas** em ordem de chave. Os nós internos só têm
  chaves separadoras.
- O arquivo não tem cabeçalho: o nó *i* começa no byte `i × sizeof(tNo)`. A raiz é o nó 5306, lido do `raizABM.dat`.
- A árvore tem **altura 4**: 3.645.000 chaves alcançadas com 4 leituras de nó.
- Por que 7,6 GB para um vídeo de 3,7 GB: as folhas usam só 51 dos 100 itens (efeito da inserção em ordem crescente) e
  os nós internos carregam um vetor de itens que nunca usam.

### 1.3 Do quadro às chaves (~40 s) (seções 4 e 5)

**Mostrar:** `src/video.h`.

**Falar:**
- Um quadro yuv420p 4K tem 12.441.600 bytes: o plano Y em resolução cheia e U e V com um quarto do tamanho cada.
- 12.441.600 / 1024 = **12.150 chaves por quadro**, um número inteiro. Então o quadro *n* são as chaves
  `12150·n` até `12150·n + 12149`. Essa conta é a ponte entre "quero o quadro *n*" e a árvore.

### 1.4 Recuperação e validação (~1 min) (seção 6)

**Mostrar:** rodar no terminal

```sh
./bin/recuperar -m varredura
```

e depois uma imagem extraída (`saida/rec_150.png` ou `ffmpeg … -frames:v 1`).

**Falar:**
- Duas formas de recuperar: **busca** chave a chave com a função da árvore (~109 s) e **varredura** pela lista
  encadeada das folhas (~13 s, 8× mais rápida, porque desce uma vez só e lê cada folha uma vez).
- Resultado: 3.645.000 chaves, 300 quadros, 10 s de vídeo.
- Como sabemos que está certo: o tamanho é múltiplo exato do quadro, as imagens saem nítidas, e os dois métodos dão o
  **mesmo SHA-256**.
- Copiamos a árvore com duas correções que não mudam a busca: abrir só para leitura e usar offsets de 64 bits.

**Passagem:** "Agora que sabemos tirar o vídeo da árvore, a próxima parte mostra como tocá-lo direto dela."

---

## Parte 2 — O player lendo da árvore

**Objetivo:** mostrar que o player lê cada quadro pela busca da árvore, como chegamos a 30 fps e os controles de
reprodução.

### 2.1 O que o enunciado pede (~30 s) (seção 7)

**Mostrar:** `ler_quadro` em `src/fonte_video.c`.

**Falar:**
- O player **não lê o arquivo recuperado**. O único caminho até um pixel é `ler_quadro`, que faz as 12.150 buscas do
  quadro, uma por chave.
- A imagem vai para uma textura do SDL no formato IYUV, que é o próprio yuv420p; a conversão para RGB é feita pela GPU.

### 2.2 O problema de desempenho e a solução (~1 min 30 s) (seção 7)

**Mostrar:** primeiro, alguns segundos de

```sh
./bin/player --busca-original
```

(o título da janela mostra ~2 fps e os descartes) e depois o player normal, `./bin/player`, a 30 fps.

**Falar:**
- A busca original lê 4 nós inteiros de 104 KB para devolver 1 KB: cerca de 5 GB copiados por quadro. Resultado:
  **2 a 3 fps**.
- **Cache de nós** numa tabela de dispersão (a Parte 3 explica a tabela): os nós internos ficam sempre em memória e cada
  folha é lida uma vez por quadro. Acerto de 99,5%, e dá para prever: 51 chaves × 4 acessos = 204 acessos por folha,
  só o primeiro é falta. A descida pela árvore é idêntica à original; muda só de onde o nó vem.
- O gargalo passou a ser o disco: o arquivo é maior que a RAM. Solução: **três threads** montando quadros em paralelo
  numa fila circular, cada uma com sua cópia da árvore aberta. Medido: 20 fps com 1 thread, 28 com 2 e **30 com 3**.
- **O relógio manda**: o quadro exibido é o que corresponde ao tempo; se um atrasar, é descartado. O vídeo de 10 s
  sempre dura 10 s.

### 2.3 Controles de reprodução (~1 min 30 s) (seção 8)

**Mostrar:** no player, nesta ordem: H (lista de teclas), Espaço, ← e →, `,` e `.`, clique e arraste na barra, R
(invertido), `+` até 4× e `-` até 0,25×, L (sem loop, mostrar o "[FIM]"), A e B num trecho curto.

**Falar:**
- Todos os controles usam uma mesma ideia, a **`Sequencia`**: a posição 0, 1, 2, … vira os quadros
  `inicio + k·passo` dentro de um intervalo, com volta pelo outro extremo se houver loop.
- Pular é começar uma sequência nova; **invertido** é passo −1; **2× e 4×** é passo 2 ou 4 (as threads só montam os
  quadros que vão aparecer, então 4× não custa mais disco que 1×); o **trecho A‑B** é o intervalo `[A, B]` em loop.
- Tocar ao contrário funciona porque usamos **busca**, que acha qualquer chave em O(log n), e não a varredura.
- Essa lógica não depende do SDL e por isso tem testes unitários.

**Passagem:** "Deixando o trecho A‑B rodando, a próxima parte mostra o que acontece por trás: a tabela de dispersão."

---

## Parte 3 — Tabela de dispersão, filtros e exportação

**Objetivo:** explicar a tabela de dispersão (exigência da nota máxima) e as funcionalidades extras sobre a imagem.

### 3.1 A tabela de dispersão com LRU (~1 min 30 s) (seção 9)

**Mostrar:** `src/cache_hash.c` (`dispersar`, `cache_obter`, `cache_inserir`) e, no player com o trecho A‑B ativo, a
tecla **I** (painel de estatísticas).

**Falar:**
- **Encadeamento separado**: cada balde é uma lista. Escolhemos porque um cache remove o tempo todo, e remover numa
  lista é simples; no endereçamento aberto seria preciso marcar posições como apagadas.
- **Dispersão de Fibonacci**: `h(k) = (k × 2⁶⁴/φ) >> (64 − b)`. Nossas chaves são sequenciais; `k mod m` com *m*
  potência de 2 só olharia os bits baixos. A multiplicação espalha chaves vizinhas por baldes distantes.
- **Fator de carga**: acima de 0,75, o vetor de baldes dobra e as entradas são redistribuídas.
- **LRU em O(1)**: cada entrada está ao mesmo tempo na lista do balde (para achar pela chave) e numa lista duplamente
  encadeada de uso (para saber quem é o menos recente). Acessar move para a frente; expulsar tira o último.
- A mesma tabela é usada **duas vezes**: cache de nós (Parte 2) e **cache de quadros**, com chave = número do quadro.
  Mostrar no painel: no trecho A‑B a taxa de acerto sobe para ~90%, e um quadro sai do cache em ~4 ms contra
  40 a 190 ms pela árvore. A barra de progresso marca os quadros que estão no cache.

### 3.2 Filtros de imagem (~1 min) (seção 8)

**Mostrar:** pausar o vídeo e passar pelas teclas 1 a 5, depois ↑/↓ e PgUp/PgDn, e 0 para voltar.

**Falar:**
- Os filtros trabalham **direto em YUV**, sem converter para RGB, porque o brilho (Y) é separado da cor (U, V):
  cinza é U = V = 128; sépia mantém Y e fixa uma cor; negativo é 255 − valor.
- **Bordas (Sobel)**: duas máscaras 3×3 estimam a variação de brilho na horizontal e na vertical.
- **Desfoque 13×13** em O(1) por pixel, independente do raio: a média é separável (horizontal e depois vertical) e
  usa somas deslizantes.
- **Brilho e contraste** por tabela: Y só tem 256 valores, então a conta é feita uma vez por valor.
- Trocar de filtro com o vídeo pausado é instantâneo porque o cache guarda o quadro original e o filtro é aplicado
  depois, pelas threads.

### 3.3 Captura e exportação (~40 s) (seção 8)

**Mostrar:** tecla **S** no player e o BMP gerado em `saida/`; depois, no terminal:

```sh
./bin/exportar -q 150:150 -b saida/q150.bmp -f bordas
./bin/exportar -q 117:138 -o saida/trecho.yuv
```

**Falar:**
- O BMP é escrito à mão: cabeçalho de 54 bytes, pixels em BGR de baixo para cima e conversão YUV→RGB pelo padrão
  BT.601.
- O `exportar` usa a árvore como índice: monta **só os quadros pedidos**, por busca, com filtro opcional. O trecho
  exportado é idêntico, byte a byte, ao mesmo trecho do vídeo recuperado.

### 3.4 Encerramento (~20 s)

**Falar:** resumo em uma frase de cada parte (árvore e recuperação, player a 30 fps lendo da árvore, tabela de
dispersão e funcionalidades extras), e que o código tem 90 testes unitários verificados com AddressSanitizer.

---

## Gravação automática (opcional)

Para gravar trechos de forma reprodutível, a opção `--roteiro` aperta as teclas sozinha em instantes fixos
(segundos desde o início). Por exemplo, para a demonstração da Parte 2.3 e da Parte 3:

```sh
./bin/player --duracao 30 --roteiro "2:H;4:H;5:Right;7:Left;9:R;11:R;12:=;14:-;16:A;17:B;19:I;22:4;24:5;26:0;27:S"
```

Os nomes das teclas são os do SDL (`Space`, `Left`, `Right`, `Home`, `End`, `R`, `L`, `=`, `-`, …), e `t:clique@0.5` simula um
clique no meio da barra. Ao final, o player imprime no terminal um resumo com fps, descartes e taxas de acerto dos
caches.

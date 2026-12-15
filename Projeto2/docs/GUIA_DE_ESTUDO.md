# Guia de Estudo — Recuperação de Vídeo em Árvore B+

> Material interno do trio para entender, apresentar e modificar o projeto.
> Este guia é atualizado a cada fase. **Estado atual: Fase 2 concluída** (recuperação e player lendo da árvore).
> Seções marcadas como *(a escrever)* serão preenchidas nas fases seguintes.

---

## 1. Visão geral

O professor nos entregou um arquivo binário de 7,58 GB, o `arquivo.dat`, que não é um vídeo comum: é uma árvore B+ inteira gravada em disco, nó após nó, e as folhas dessa árvore guardam, em pedaços de 1024 bytes, os bytes de um vídeo bruto (sem compressão) em 4K. Junto com ele vieram o código em C que gerou a árvore, um player SDL simples que toca arquivos `.yuv` e um vídeo de exemplo. O trabalho é, em ordem crescente de nota, tirar o vídeo de dentro da árvore (6,0), tocá-lo lendo direto da árvore (8,0) e enriquecer o player com funcionalidades extras e tabela de dispersão (10,0).

A ideia central que amarra todas as fases é que o vídeo é só um fluxo de bytes. A árvore não sabe o que é um quadro: ela só sabe que a chave 0 tem os primeiros 1024 bytes, a chave 1 os 1024 seguintes, e assim por diante. Quem dá significado aos bytes somos nós, com uma conta simples que transforma "quero o quadro *n*" em "preciso das chaves de *a* até *b*" (seção 5). A Fase 1 percorre as chaves de 0 em diante e grava os bytes num arquivo; a Fase 2 faz a mesma coisa, mas só para as chaves do quadro que vai aparecer na tela agora.

O fluxo de dados, do disco até o pixel, é este:

```mermaid
flowchart LR
    A[(arquivo.dat<br/>72.899 nós de 104.016 B)] -->|fseeko + fread| B[bmais.c<br/>bmais_buscar / bmais_buscar_cache]
    R[(raizABM.dat<br/>raiz = nó 5306)] --> B
    B <-->|nós| CH[cache_hash.c<br/>hash + LRU de nós]
    B -->|tItem: 1024 bytes| C{Programa}
    C -->|Fase 1| D[recuperar.c<br/>grava em ordem]
    D --> E[(saida/video_recuperado.yuv<br/>3.732.480.000 B)]
    C -->|Fase 2/3| F[fonte_video.c<br/>quadro n → 12.150 buscas]
    F --> L[leitor.c<br/>3 threads + fila circular]
    L --> G[player.c<br/>relógio, SDL, textura IYUV]
    G --> H[Tela]
```

Em ASCII, para quem estiver lendo no terminal:

```
 arquivo.dat ──┐                          ┌──> recuperar.c ──> video_recuperado.yuv          (Fase 1)
               ├──> bmais.c (árvore B+) ──┤
 raizABM.dat ──┘     busca por chave      └──> fonte_video.c ──> leitor.c ──> player.c ──> tela
                         ^                     (quadro→chaves)  (threads)     (SDL)   (Fases 2 e 3)
                         └── cache_hash.c (cache LRU de nós)
```

O código fica organizado em camadas. Só `src/bplus/bmais.c` conhece o formato do arquivo; `src/video.h` concentra as constantes do vídeo e a matemática do mapeamento; `src/util.c` guarda o pouco que depende de sistema operacional (relógio, criação de pasta); `src/cache_hash.c` é a tabela de dispersão com LRU, usada como cache de nós dentro da árvore; `src/fonte_video.c` transforma "quadro *n*" em buscas na árvore; `src/leitor.c` roda essas leituras em threads paralelas; e cada programa (`recuperar.c`, `player.c`, `medir.c`) é construído em cima dessas peças.

---

## 2. Árvore B+ na teoria

Uma árvore B é uma árvore de busca em que cada nó guarda muitas chaves (não só uma, como na árvore binária) e tem muitos filhos. Ela foi inventada para disco: ler um bloco do disco custa caro e ler 1 byte ou 100 KB custa quase o mesmo, então vale a pena colocar muita informação em cada nó e assim deixar a árvore baixa. Uma árvore com 100 chaves por nó e altura 4 já indexa dezenas de milhões de registros com apenas 4 leituras de disco por busca.

A árvore B+ é uma variação com duas diferenças importantes. A primeira é que os **dados ficam só nas folhas**. Os nós internos guardam apenas chaves separadoras, que servem de placa de trânsito ("chaves menores que 51 à esquerda, maiores ou iguais à direita"). Como não carregam dados, os nós internos ficam pequenos e cabem muitos separadores em cada um, o que deixa a árvore ainda mais baixa. Na árvore B comum, ao contrário, um registro pode estar em qualquer nível, e os nós internos dividem espaço entre chaves e dados. A segunda diferença é que **as folhas são encadeadas**: cada folha aponta para a próxima, em ordem de chave. Isso permite ler todos os registros em ordem sem subir e descer a árvore: desce-se uma vez até a folha mais à esquerda e depois segue-se a lista. É a operação de varredura (*range scan*), essencial em bancos de dados para consultas do tipo "todos os registros entre 100 e 200".

Um exemplo pequeno, de ordem 4 (no máximo 3 chaves por nó), com as chaves 1 a 10:

```
                    [ 4 | 7 ]                 ← raiz: só separadores
                  /     |     \
         [1 2 3] ──> [4 5 6] ──> [7 8 9 10]   ← folhas: dados + encadeamento
```

Para buscar a chave 5, começamos na raiz: 5 ≥ 4 e 5 < 7, então descemos pelo filho do meio; na folha, achamos o 5. Repare que a chave 4 aparece duas vezes, como separador na raiz e como dado na folha. Isso é típico da B+: o separador é uma **cópia** da menor chave da subárvore direita. Para listar tudo em ordem, descemos até `[1 2 3]` e seguimos as setas.

Quanto às complexidades, com *n* chaves e *m* filhos por nó: a busca percorre a altura da árvore, ⌈log_m n⌉ nós, e dentro de cada nó faz uma busca linear (O(m)) ou binária (O(log m)). A inserção também é O(log_m n): desce até a folha, insere e, se a folha estourar, divide-a em duas (*split*) e sobe um separador para o pai, o que pode se propagar até a raiz; quando a raiz se divide, a árvore ganha um nível. A varredura de *k* registros consecutivos custa O(log_m n + k/m) leituras de nó: uma descida e depois uma leitura por folha.

---

## 3. Árvore B+ na prática deste trabalho

### O formato do `arquivo.dat`

Tudo aqui foi descoberto lendo o código fornecido e conferido com testes reais no arquivo (Fase 0).

O arquivo **não tem cabeçalho**: é simplesmente uma sequência de nós do tipo `tNo`, todos do mesmo tamanho. O nó número *i* começa no byte `i × sizeof(tNo)`. O número do nó raiz não está no `arquivo.dat`; ele fica num arquivo separado, o `raizABM.dat`, que tem exatamente 4 bytes: um `int` em little-endian, cujo valor é **5306**.

A ordem da árvore é `BMAIS_MAX = 100`: cada nó tem no máximo 100 chaves e 101 filhos. O registro guardado nas folhas é o `tItem`:

```c
typedef struct {
    int chave;                  // 4 bytes
    unsigned char dados[1024];  // o pedaço do vídeo
    int tamanhoDados;           // quantos bytes de "dados" valem
} tItem;                        // 1032 bytes
```

E o nó é:

```c
typedef struct {
    bool eh_folha;              // offset 0 (1 byte + 3 de alinhamento)
    int n;                      // offset 4: quantas chaves/itens estão em uso
    int proxima;                // offset 8: próxima folha (-1 = fim)
    int chaves[100];            // offset 12: separadores (nós internos)
    tItem itens[100];           // offset 412: registros (folhas)
    int filhos[101];            // offset 103612: números dos filhos (internos)
} tNo;                          // 104.016 bytes
```

Um detalhe que vale citar na apresentação: como folhas e nós internos usam a mesma struct, **todo nó interno carrega um vetor `itens` de 103 KB que nunca é usado**. E as folhas, por causa da forma como foram preenchidas (abaixo), usam só 51 dos 100 itens. Por isso o arquivo tem 7,58 GB para guardar um vídeo de 3,73 GB.

Os números medidos: 72.899 nós no total (7.582.662.384 / 104.016, divisão exata), dos quais 71.470 folhas e 1.429 internos. A árvore tem **altura 4**: a raiz (nó 5306, com 26 separadores e 27 filhos), dois níveis internos com 50 separadores cada e as folhas. Há 3.645.000 chaves, de 0 a 3.644.999, **todas** com `tamanhoDados = 1024`. Todas as folhas têm 51 itens, exceto a última, que tem 81.

Por que 51? Porque as chaves foram inseridas em ordem crescente. Quando uma folha com 100 itens recebe o 101º, ela se divide: a da esquerda fica com ⌈101/2⌉ = 51 e a nova, da direita, com 50 (`bmais.c`, função `bmais_inserir`, `no.n = (total + 1) / 2`). Como as próximas chaves são sempre maiores, todas vão para a folha da direita, que enche até 100 e se divide de novo, deixando outra folha com 51 para trás. Ou seja, inserção ordenada numa B+ com *split* ao meio deixa a árvore com cerca de 50% de ocupação. Pela mesma razão os separadores ficaram perfeitamente regulares: a raiz tem 132.651, 265.302, 397.953, … (múltiplos de 51 × 51 × 51), o nível de baixo tem múltiplos de 2.601 (51 × 51) e o penúltimo, múltiplos de 51.

### A implementação, função por função

A implementação original está em `arquivos/bmais_c.zip`. Copiamos para `src/bplus/` com três mudanças mínimas, explicadas no topo de `bmais.c` e marcadas com `[ALTERADO]` ou `[NOVO]`.

`posicao(numero)` converte o número do nó em offset de bytes (`numero × 104016`). No original o retorno era `long`; trocamos por `bmais_off_t` (64 bits) porque no Windows o `long` tem só 32 bits e estouraria a partir de 2 GB. No Linux e no macOS de 64 bits nada muda.

`ler_no` e `salvar_no` fazem `fseek` para o offset e `fread`/`fwrite` do nó **inteiro** (104.016 bytes). Não há nenhum cache: toda leitura vai ao arquivo. Isso vai ser central no desempenho do player.

`bmais_abrir(arvore, dados, raiz)` abre os dois arquivos em `"r+b"` (leitura e escrita) e, se não conseguir, em `"w+b"`, que **cria ou zera** o arquivo. Para nós isso é perigoso: um caminho errado criaria um `arquivo.dat` vazio. Por isso criamos `bmais_abrir_leitura`, que abre em `"rb"` e simplesmente falha se o arquivo não existir. `bmais_fechar` fecha os dois arquivos.

`bmais_buscar(arvore, chave, item)` é a função mais importante para nós e **não foi alterada**. Ela começa na raiz e, em cada nó interno, anda pelos separadores enquanto `chave >= chaves[teto]`; o índice em que parar é o filho por onde descer. Na folha, procura a chave exata no vetor `itens`. Se achar, copia o `tItem` para `*item` e devolve `true`; se não, devolve `false`. Atenção: ela devolve `false` também se der erro de leitura, então quem chama precisa usar `ferror()` para distinguir "não existe" de "deu erro" (é o que o `recuperar.c` faz). Cada busca neste arquivo lê 4 nós.

`bmais_inserir` e `bmais_remover` são usadas só para gerar a árvore (e no nosso teste com árvore pequena). A inserção usa a pilha (`pilha.c`) para lembrar o caminho da raiz até a folha, de modo que, quando há *split*, ela sobe pelos pais já lidos sem precisar procurá-los de novo no arquivo (`inserir_nos_pais`). A remoção faz empréstimo de irmãos ou fusão quando um nó fica abaixo do mínimo.

`bmais_percorrer_folhas` é nova: desce sempre por `filhos[0]` até a primeira folha e depois segue `proxima` até -1, chamando uma função *callback* para cada item. Ela só lê; serve para a recuperação por varredura (seção 6).

`bmais_buscar_cache` (Fase 2) também é nova, mas o corpo é **linha a linha** o de `bmais_buscar`: a única diferença é que `ler_no(a, pos, &noAtual)`, que lê 104 KB do disco, virou `obter_no(a, cache, pos)`, que devolve um ponteiro para o nó no cache e só vai ao disco em caso de falta. Quando vai, `ler_no_compacto` lê apenas a parte útil do registro: o cabeçalho (412 bytes) e, se for folha, os *n* itens logo em seguida; se for nó interno, os *n* + 1 filhos no fim do registro. Para garantir que o pedaço lido tem o mesmo layout do começo do `tNo`, há um `_Static_assert` que faz a compilação falhar se `sizeof(tNoCabecalho) != offsetof(tNo, itens)`.

---

## 4. O formato yuv420p

Um pixel colorido costuma ser pensado em RGB (vermelho, verde, azul). O YUV separa a mesma informação de outra forma: **Y** é a luminância, o "preto e branco" da imagem, e **U** (Cb) e **V** (Cr) são as crominâncias, que dizem o quanto a cor puxa para o azul ou para o vermelho em relação ao cinza. Essa separação existe porque o olho humano é muito mais sensível a detalhes de brilho do que a detalhes de cor. Então dá para guardar a cor com menos resolução sem que ninguém perceba, economizando espaço.

No **4:2:0** (o "420" do nome), o Y tem resolução cheia e U e V têm metade da resolução nas duas direções: um único par (U, V) vale para um quadrado de 2×2 pixels. O "p" significa *planar*: no arquivo não vêm pixels intercalados (YUVYUV…), mas três planos inteiros, um depois do outro: primeiro todo o Y, depois todo o U, depois todo o V.

Para 3840 × 2160:

- plano Y: 3840 × 2160 = **8.294.400 bytes** (1 byte por pixel);
- plano U: 1920 × 1080 = **2.073.600 bytes** (1 byte a cada 4 pixels);
- plano V: idem, **2.073.600 bytes**;
- total por quadro: **12.441.600 bytes**.

De onde sai o "1,5 byte por pixel": são 4 pixels com 4 bytes de Y, mais 1 de U e 1 de V, o que dá 6 bytes para 4 pixels. A conta direta é 3840 × 2160 × 1,5 = 12.441.600. O arquivo de vídeo é só um quadro depois do outro, sem cabeçalho; por isso precisamos saber de fora a resolução (3840 × 2160) e a taxa (30 fps).

Para mostrar na tela ou salvar como imagem, convertemos para RGB. Com a norma **BT.601** em faixa limitada (Y de 16 a 235), que é a usada por padrão pelo SDL e pelo ffmpeg para vídeo:

```
C = Y − 16      D = U − 128      E = V − 128
R = 1,164·C             + 1,596·E
G = 1,164·C − 0,392·D − 0,813·E
B = 1,164·C + 2,017·D
(depois limitar cada um a 0..255)
```

O 128 é o "zero" da crominância: U = V = 128 significa cor nenhuma (cinza). Isso vai ser usado no filtro de escala de cinza da Fase 3.

---

## 5. A matemática do mapeamento quadro → chaves

O vídeo é um fluxo contínuo de bytes numerados a partir de 0. Sejam **F** = 12.441.600 (bytes por quadro) e **T** = 1024 (bytes por chave). Então:

- o quadro *n* ocupa os bytes de `n·F` até `n·F + F − 1`;
- a chave *k* guarda os bytes de `k·T` até `k·T + T − 1`;
- logo, o byte *b* está na chave `⌊b / T⌋`, na posição `b mod T` dentro dela.

Aplicando isso ao primeiro e ao último byte do quadro, obtemos o intervalo de chaves e os deslocamentos nas pontas. É exatamente o que faz `video_intervalo_do_quadro()` em `src/video.h`.

**Exemplo resolvido: o quadro 100.**

1. Primeiro byte: 100 × 12.441.600 = **1.244.160.000**.
2. Primeira chave: 1.244.160.000 / 1024 = **1.215.000** (divisão exata), deslocamento 1.244.160.000 mod 1024 = **0**. O quadro começa no início da chave.
3. Último byte: 1.244.160.000 + 12.441.600 − 1 = **1.256.601.599**.
4. Última chave: ⌊1.256.601.599 / 1024⌋ = **1.227.149** (porque 1.227.149 × 1024 = 1.256.600.576 e o resto é 1023). Usamos os bytes 0..1023 dela, ou seja, a chave inteira.
5. Total: 1.227.149 − 1.215.000 + 1 = **12.150 chaves**, que é justamente F / T.

Como F / T = 12.150 é inteiro, neste vídeo **todo quadro começa e termina em fronteira de chave**, e a fórmula se resume a: o quadro *n* são as chaves `12150·n` até `12150·n + 12149`. Os planos também caem em fronteiras: dentro do quadro, Y são as chaves relativas 0..8099 (8.294.400 / 1024 = 8.100), U são 8100..10124 (2.025 chaves) e V são 10125..12149. Para o quadro 100: Y em 1.215.000..1.223.099, U em 1.223.100..1.225.124 e V em 1.225.125..1.227.149.

Por que então o código usa a fórmula geral? Porque ela continua correta se F não fosse múltiplo de T, e a pergunta "e se o quadro começasse no meio de uma chave?" é ótima para o professor fazer. Exemplo hipotético com T = 1000: o quadro 1 começaria no byte 12.441.600, que está na chave 12.441, na posição 600. A primeira chave contribuiria só com os bytes 600..999 (400 bytes), as do meio inteiras, e a última só com uma parte do início. O código trata isso com `desloc_inicial` e `bytes_finais`.

**Onde a chave 1.215.000 está na árvore?** Usando os separadores regulares da seção 3: na raiz, os separadores são múltiplos de 132.651, e 1.215.000 fica entre 9 × 132.651 = 1.193.859 e 10 × 132.651, então a busca desce pelo `filhos[9]`. Sobra 1.215.000 − 1.193.859 = 21.141; no nível seguinte (passos de 2.601), 21.141 / 2.601 = 8,1, então desce pelo `filhos[8]`. Sobra 21.141 − 8 × 2.601 = 333; no penúltimo nível (passos de 51), 333 / 51 = 6,5, então desce pelo `filhos[6]`. Na folha, a chave está na posição 333 − 6 × 51 = **27**. São 4 leituras de nó para achar 1 KB.

---

## 6. Recuperação (Fase 1)

### O algoritmo

O programa `bin/recuperar` abre a árvore em modo somente leitura e repete: busca a chave *k* (começando em 0) com `bmais_buscar`; se ela existir, grava os `tamanhoDados` bytes válidos no arquivo de saída e passa para *k* + 1; se não existir, terminou. É literalmente o que o enunciado pede: "recupera as chaves do arquivo, a partir da 0, e recria o arquivo". O laço para na primeira chave inexistente. Não sabemos de antemão quantas chaves há, e o enunciado garante que elas são sequenciais. Se `bmais_buscar` falhar por **erro de leitura** (e não por chave inexistente), `ferror()` detecta e o programa aborta com erro, em vez de gravar um vídeo truncado achando que acabou.

### Decisões

Cada chave rende só 1 KB, e chamar `write()` no sistema operacional 3,6 milhões de vezes seria lento. Por isso o arquivo de saída recebe um **buffer de 8 MiB** (`setvbuf`): o `fwrite` só copia para a memória e o sistema só é chamado quando o buffer enche. Toda função de E/S tem o retorno verificado, inclusive o `fclose`, porque um "disco cheio" pode só aparecer quando o buffer final é descarregado.

A mesma função `gravar_item` valida cada item nos dois modos: a chave tem que ser a esperada (detecta buraco ou folha fora de ordem), `tamanhoDados` tem que estar entre 0 e 1024, e um bloco parcial (menor que 1024) só é aceito se for o último. Este último caso não aparece no arquivo real, mas o testamos (abaixo).

Há duas proteções contra acidentes: a árvore é aberta com `bmais_abrir_leitura` (nunca cria nem trunca), e o programa se recusa a rodar se o arquivo de saída for o próprio `.dat` ou `raiz.dat`, comparando dispositivo e inode com `stat`. Sem isso, `-o arquivos/arquivo.dat` apagaria a árvore.

O progresso (chaves, MB, quadros completos, tempo e MB/s) é impresso no `stderr` a cada 0,5 s, na mesma linha (`\r`), e no fim sai um resumo no `stdout`.

### Validação

| Verificação | Resultado |
|---|---|
| Chaves lidas | 3.645.000 (0 a 3.644.999), sem buracos |
| Bytes gravados | 3.732.480.000 |
| Múltiplo de 12.441.600? | Sim, resto 0 → **300 quadros** |
| Duração a 30 fps | **10,0 s** |
| Primeiro quadro (ffmpeg → PNG) | imagem nítida e cores corretas: avenida com trânsito, marca d'água "NERC DTV" |
| Quadros 150 e 299 | mesma cena, com os carros em outras posições (há movimento) |
| SHA-256 busca × varredura | idênticos: `2b290e3c…f46f870` |

Comando usado para ver o quadro: `ffmpeg -f rawvideo -pix_fmt yuv420p -s 3840x2160 -i saida/video_recuperado.yuv -frames:v 1 saida/frame0.png`.

Um ponto que pode gerar dúvida: o vídeo de exemplo `Bund Nightscape.yuv` tem **exatamente o mesmo tamanho** (3.732.480.000 bytes) mas **conteúdo diferente** (hash `b15ea1fb…`): é uma cena noturna de outro trecho do mesmo acervo 4K. São dois vídeos de 10 s; o de exemplo serve só para testar o player.

Também geramos, com a própria `bmais_inserir`, uma árvore pequena de teste (5.000 chaves, altura 3, a última com só 100 bytes) e conferimos que os dois modos de recuperação produzem um arquivo com o mesmo SHA-256 do original. Isso testa o caso do bloco parcial, que o arquivo real não exercita.

### Busca × varredura

| Modo | Tempo | Por chave | Nós lidos |
|---|---|---|---|
| Busca (chave a chave) | **108,7 s** | 29,8 µs | 4 por chave → 14,6 milhões |
| Varredura (folhas encadeadas) | **12,7 s** | 3,5 µs | 1 por folha → 71.473 |

A diferença de cerca de 8,5× tem explicação direta. Na busca, cada chave custa 4 leituras de nó de 104 KB, ou seja, lemos 416 KB para aproveitar 1 KB, uma amplificação de cerca de 400×. As mesmas folhas e nós internos são relidos milhares de vezes (só não é muito mais lento porque o sistema operacional mantém esses blocos no cache de páginas da RAM). Na varredura, cada folha é lida uma única vez e entrega 51 chaves de uma vez; o custo fica dominado pela leitura sequencial do disco e pela escrita do arquivo de saída. É a demonstração prática do porquê de a B+ encadear as folhas. Ainda assim, o modo padrão é o de busca, porque é o que o enunciado pede.

---

## 7. O player (Fase 2)

### O que o enunciado exige e como cumprimos

O player precisa ler os bytes **pela função de busca da árvore**, e não do arquivo recuperado. No nosso código, o único caminho até um pixel passa por `ler_quadro()` (`src/fonte_video.c`). Ela calcula o intervalo de chaves do quadro (seção 5) e chama a busca da árvore para **cada uma** das 12.150 chaves, copiando os 1024 bytes de cada resultado para o buffer do quadro. O player nem recebe o caminho do `.yuv` recuperado como opção. Há duas variantes da busca, escolhidas na abertura da fonte: `bmais_buscar`, exatamente a original (opção `--busca-original`), e `bmais_buscar_cache`, a mesma descida pela árvore com os nós vindos de um cache (padrão). As duas fazem as mesmas comparações; o que muda é se o nó é lido do disco ou encontrado na memória.

### Fundamentos do SDL que usamos

O SDL organiza a exibição em quatro objetos. A **janela** (`SDL_Window`) é o retângulo na tela; abrimos com 1280×720 e redimensionável. O **renderer** (`SDL_Renderer`) é quem desenha nela, normalmente usando a GPU (`SDL_RENDERER_ACCELERATED`, com o modo software como plano B). A **textura** (`SDL_Texture`) é uma imagem que mora na memória da GPU. Criamos uma de 3840×2160 no formato `SDL_PIXELFORMAT_IYUV`, que é justamente o yuv420p com os três planos separados, e com acesso `STREAMING`, próprio para conteúdo que muda a cada quadro. A cada quadro novo, `SDL_UpdateYUVTexture` copia os três planos para a textura, informando o *pitch* (bytes por linha) de cada um: 3840 para Y e 1920 para U e V. A conversão YUV→RGB é feita pela GPU, sem custo de CPU para nós. Por fim, `SDL_RenderSetLogicalSize(3840, 2160)` diz ao renderer que nossas coordenadas são as do vídeo; ao desenhar a textura, o SDL escala para o tamanho real da janela **mantendo 16:9** e preenche o que sobra com barras pretas.

O programa é guiado por um **laço de eventos**. A cada volta ele espera eventos (teclado, fechar a janela, redimensionar) com `SDL_WaitEventTimeout`, trata todos os pendentes, consulta o relógio, pega um quadro novo se for a hora e redesenha. O tempo de espera é calculado para acordar exatamente quando o próximo quadro deve aparecer, então o player não gasta CPU girando à toa. As threads de leitura também enviam um evento próprio (`SDL_RegisterEvents`) quando um quadro fica pronto, o que acorda o laço na hora certa se ele estiver esperando um quadro atrasado.

### Temporização por relógio e descarte de quadros

O player de exemplo do professor faz "mostra um quadro e espera 33 ms". Se a leitura demorar 50 ms, o vídeo inteiro fica em câmera lenta e o atraso se acumula. Nós fazemos o contrário: **o relógio manda**. Guardamos o instante `t0` em que o primeiro quadro apareceu e, a qualquer momento *t*, o quadro que deveria estar na tela é a posição `⌊(t − t0) × 30⌋`. O relógio é o contador de alta resolução do SDL (`SDL_GetPerformanceCounter`), com precisão de nanossegundos.

A cada volta, o player pede ao leitor "o quadro pronto mais recente com posição até o alvo". Se o leitor estiver em dia, é exatamente o alvo. Se estiver atrasado, as posições intermediárias nunca são exibidas: são os **quadros descartados**, contados como `posição exibida − posição anterior − 1`. O resultado é que o vídeo de 10 s sempre dura 10 s; quando falta desempenho, ele fica "picotado", mas nunca lento. As próprias threads leitoras também usam o alvo: se uma delas perceber que está atrás do relógio, pula direto para a posição que estará na tela quando ela terminar de montar (alvo + tempo médio de montagem × 30), em vez de gastar tempo montando quadros que já passaram.

A pausa usa a mesma ideia. Ao continuar, `t0` é empurrado para frente pelo tempo que o vídeo ficou parado, e o relógio retoma de onde estava.

### O módulo `fonte_video`

A `FonteVideo` esconde a árvore do resto do programa. `fonte_abrir` abre a árvore em modo leitura, cria o cache de nós e **descobre quantos quadros existem usando a própria busca**: testa as chaves 1, 2, 4, 8, … até achar uma inexistente (busca exponencial) e depois faz uma busca binária entre a última existente e a primeira inexistente. São cerca de 44 buscas para achar a chave 3.644.999, em vez de percorrer 3,6 milhões. `ler_quadro(f, n, destino)` faz as 12.150 buscas do quadro *n* e devolve 0, ou −1 com uma mensagem (quadro fora do intervalo, chave inexistente ou erro de leitura). Cada `FonteVideo` pertence a uma única thread, então não há trava dentro dela.

### Desempenho: o problema, o diagnóstico e a solução

Este é o trecho que melhor mostra domínio do assunto na apresentação, então vale entender a sequência.

**1. A busca original não serve para tempo real.** Cada `bmais_buscar` lê 4 nós inteiros (4 × 104.016 bytes) para devolver 1 KB. Um quadro são 12.150 buscas, ou seja, cerca de 5 GB copiados. Medido: **~320 ms por quadro, cerca de 3 fps**.

**2. Cache de nós.** Todas as buscas passam pelos mesmos nós internos (são só 1.429), e as 51 chaves de uma folha são buscadas em sequência. Com um cache (seção 9), cada nó interno é lido do disco uma vez na vida e cada folha uma vez por quadro. Além disso, o cache guarda e lê **só a parte útil** de cada nó: num nó interno, cabeçalho, chaves e filhos (816 bytes em vez de 104 KB); numa folha, cabeçalho e os 51 itens (53 KB em vez de 104 KB). O formato do arquivo não muda; só deixamos de ler as partes vazias. A taxa de acerto medida é de **99,5%**, e dá para prever: cada folha recebe 51 buscas × 4 acessos = 204 acessos, dos quais só o primeiro é falta (1/204 ≈ 0,49%).

**3. Para onde foi o gargalo?** Com o cache, o tempo médio caiu para ~37 ms por quadro, mas variava de 8 a 58 ms. Para entender, medimos separadamente: com as folhas já no cache de páginas do sistema operacional (RAM), um quadro custa **~8 ms**; lidas do disco, **40 a 58 ms**. O tempo de CPU do processo era pequeno (0,19 s para 30 quadros); quase tudo era espera de leitura. A explicação está na máquina: o `arquivo.dat` tem 7,6 GB e o computador tem 7 GB de RAM, então o sistema operacional não consegue manter o arquivo em memória, e tocar o vídeo significa ler ~12,6 MB de folhas do SSD por quadro, ou ~380 MB/s a 30 fps.

**4. Leitura em paralelo.** Um SSD NVMe rende muito mais com várias leituras simultâneas do que com uma de cada vez. O módulo `leitor.c` cria várias threads trabalhadoras, cada uma com a **sua própria** `FonteVideo` (seu `FILE*` e seu cache de nós, então elas nunca disputam trava durante a busca). Cada uma reserva a próxima posição da sequência, monta o quadro e o coloca numa fila circular de slots. A thread principal só copia o quadro pronto quando chega a hora.

Resultados medidos no player, com 15 a 20 s de reprodução (o vídeo em loop):

| Configuração | fps exibidos | Quadros descartados | Montagem de 1 quadro (por thread) |
|---|---|---|---|
| Busca original, 3 threads | **2,3** | 370 em 15 s | ~1.010 ms |
| Cache de nós, 1 thread | 20,2 | 147 em 15 s | 50 ms |
| Cache de nós, 2 threads | 28,0 | 30 em 15 s | 71 ms |
| **Cache de nós, 3 threads (padrão)** | **30,0** | **0 em 20 s** | 87 ms |

Repare que o tempo de montagem **por thread** aumenta com mais threads (50 → 87 ms), porque elas dividem o disco, mas como três quadros são montados ao mesmo tempo o resultado efetivo é um quadro a cada ~29 ms, o bastante para 30 fps. Com a busca original, a montagem paralela é ainda mais lenta (as três threads disputam a banda de memória copiando 5 GB por quadro), e o descarte mantém o vídeo sincronizado, exibindo cerca de 2 quadros por segundo.

### Validação

O programa `bin/medir` monta quadros pela mesma `fonte_video` do player e compara byte a byte com o vídeo recuperado na Fase 1. Os **300 quadros** lidos pela busca com cache são idênticos. Também testamos com um cache minúsculo, de 1 MB, que força centenas de expulsões LRU, e com a busca original, ambos sem diferenças. O player e o `medir` foram rodados com AddressSanitizer e UndefinedBehaviorSanitizer (`make debug`), sem erros nem vazamentos de memória.

## 8. Funcionalidades extras (Fase 3) *(a escrever)*

## 9. Tabela de dispersão

> Estado: implementada (`src/cache_hash.c`) e em uso como **cache de nós** da árvore desde a Fase 2. O **cache de quadros** entra na Fase 3.

### Teoria

Uma tabela de dispersão (*hash table*) guarda pares chave → valor num vetor de **baldes**. Uma **função de dispersão** *h* transforma a chave num índice do vetor, e o par vai para o balde `h(chave)`. Se *h* espalhar bem as chaves, cada balde tem pouquíssimos elementos e buscar, inserir ou remover custam O(1) em média, contra O(log n) numa árvore balanceada. Quando duas chaves caem no mesmo balde, temos uma **colisão**. As duas formas clássicas de tratá-las são o **encadeamento separado**, em que cada balde é uma lista e quem colide entra na lista, e o **endereçamento aberto**, em que quem colide procura outro balde vazio no próprio vetor (sondagem linear, quadrática, dupla dispersão).

O **fator de carga** α = (número de entradas) / (número de baldes) controla o desempenho. Com encadeamento separado, uma busca bem-sucedida examina em média 1 + α/2 elementos. Por isso, quando α passa de um limite, **redimensionamos**: alocamos um vetor maior (o dobro) e reinserimos todas as entradas, porque o índice depende do tamanho do vetor. Isso custa O(n), mas acontece cada vez mais raramente (a cada duplicação), então o custo **amortizado** por inserção continua O(1).

### Nossas escolhas e por quê

**Encadeamento separado.** Escolhemos o encadeamento separado, e não o endereçamento aberto, por três motivos. Remover é simples (tira-se o elemento da lista), enquanto no endereçamento aberto a remoção exige marcadores de "apagado" que degradam a tabela com o tempo. E um cache remove o tempo todo. Além disso, cada entrada já é um nó alocado com ponteiros para a lista LRU, então a lista do balde custa só mais um ponteiro. Por fim, o desempenho degrada suavemente se o fator de carga subir.

**Dispersão multiplicativa de Fibonacci.** `h(k) = (k × 11400714819323198485) >> (64 − b)`, com 2^b baldes. O número mágico é 2⁶⁴/φ (φ = razão áurea). Multiplicar espalha a influência de todos os bits da chave para os bits altos do produto, e pegamos justamente os *b* bits mais altos. As nossas chaves são inteiros sequenciais ou com passo regular (números de nó, números de quadro). O clássico `k mod m` com *m* potência de 2 só olha os bits baixos e colidiria em chaves com passo 2ʲ; a multiplicação de Fibonacci espalha chaves vizinhas por baldes distantes, custando uma multiplicação e um deslocamento. É o método multiplicativo descrito por Knuth.

**Redimensionamento** quando α > 0,75: o vetor dobra de tamanho.

### LRU: por que e como em O(1)

O cache tem um orçamento de memória (64 MB por thread no player), e quando enche precisamos escolher quem sai. A política **LRU** (*Least Recently Used*) expulsa o elemento usado há mais tempo, apostando que o passado recente prevê o futuro próximo (localidade temporal). Para a árvore, a aposta é perfeita: os nós internos são usados em **toda** busca, então estão sempre entre os mais recentes e nunca saem; as folhas são usadas 51 vezes seguidas e depois não servem mais (na reprodução para frente), então são as primeiras a sair.

Para o LRU custar O(1), cada entrada está em **duas estruturas ao mesmo tempo**: a lista do seu balde (para achar pela chave) e uma **lista duplamente encadeada de uso**, da mais recente (cabeça) à menos recente (cauda). Ao acessar uma entrada, a hash a encontra em O(1); como ela conhece o anterior e o próximo na lista de uso, conseguimos tirá-la do meio e colocá-la na cabeça em O(1). Para expulsar, basta pegar a cauda, também O(1). Sem a lista dupla, achar o menos recente exigiria percorrer tudo (O(n)); sem a hash, achar uma chave na lista exigiria O(n).

```
 baldes (hash)                      lista LRU (duplamente encadeada)        [exemplo ilustrativo]
 [0] → nó 5306                      recente                                  antiga
 [1] → (vazio)                        ↓                                        ↓
 [2] → nó 104 → folha 23823   ↔   nó 5306 ⇄ nó 104 ⇄ nó 2 ⇄ folha 23823 ⇄ ... ⇄ folha 23700
 [3] → nó 2                                 (acesso: move para a cabeça; expulsão: remove a cauda)
```

### Resultados medidos (cache de nós)

Nos 300 quadros, com 256 MB: 14.507.255 acertos e 72.929 faltas (**99,5% de acerto**). O cache ficou com 5.122 entradas em 8.192 baldes (α = 0,63), **maior cadeia de 2 elementos**, um único redimensionamento (de 4.096 para 8.192 baldes) e 8.687 colisões ao longo de todas as inserções. Ou seja, a função de dispersão espalhou bem as chaves: em média, buscar na hash custa olhar um ou dois elementos.

## 10. Passeio pelo código

Ordem de leitura recomendada (até a Fase 2):

1. `src/video.h`: constantes e a função de mapeamento. É curto e dá o vocabulário do resto.
2. `src/bplus/bmais.h` e `src/bplus/bmais.c`: comece pelo comentário do topo, depois `posicao`, `ler_no`, `bmais_abrir_leitura`, `bmais_buscar` e `bmais_percorrer_folhas`. No fim do arquivo, compare `bmais_buscar_cache` com `bmais_buscar` lado a lado e leia `obter_no` e `ler_no_compacto`. Inserção e remoção podem ficar para depois.
3. `src/recuperar.c`: `main` → `recuperar_por_busca` → `gravar_item` → `resumo`.
4. `src/cache_hash.h` e `src/cache_hash.c`: `dispersar`, `cache_obter`, `cache_inserir` (expulsão LRU) e `redimensionar`.
5. `src/fonte_video.c`: `descobrir_tamanho` (busca exponencial + binária) e `ler_quadro`.
6. `src/leitor.c`: os estados de um slot (comentário do topo), `trabalhar` (a thread) e `leitor_obter` (o consumidor).
7. `src/player.c`: `main` (criação do SDL e o laço), `avancar` (relógio e descarte), `espera_ms`, `enviar_textura` e `desenhar`.
8. `src/medir.c`: a ferramenta de medição, útil para refazer os números deste guia.
9. `src/util.c`: relógio monotônico, criação de pasta e a proteção `util_mesmo_arquivo`.

## 11. Como compilar, rodar e depurar

No Linux (Ubuntu), as dependências são o gcc e o make (e, a partir da Fase 2, `sudo apt install libsdl2-dev pkgconf`).

```sh
make                 # compila bin/recuperar, bin/player e bin/medir
./bin/recuperar      # usa arquivos/arquivo.dat e arquivos/raizABM.dat por padrão
./bin/recuperar -m varredura -o saida/outro.yuv
./bin/player                       # 3 threads, cache de nós de 64 MB por thread
./bin/player -t 1                  # uma thread só: dá para ver os descartes no título
./bin/player --busca-original      # a busca sem cache: ~2 fps
./bin/medir -m ambos -q 10 -c saida/video_recuperado.yuv   # tempos e conferência byte a byte
make debug           # recompila com AddressSanitizer e UBSan
```

Para depurar o player, `./bin/player --duracao 10` fecha sozinho depois de 10 s e imprime o resumo (quadros exibidos, descartados, tempo de montagem, taxa de acerto do cache). Isso é útil para comparar configurações sem precisar fechar a janela na mão.

**Problemas encontrados até aqui e como foram resolvidos:**

- *`bmais_abrir` cria e trunca arquivos.* Um caminho errado criaria um `arquivo.dat` vazio. Resolvido com `bmais_abrir_leitura`.
- *Offsets maiores que 2 GB.* No Windows, `long` tem 32 bits. Resolvido com `fseeko`/`_fseeki64` e `-D_FILE_OFFSET_BITS=64`.
- *`bmais_buscar` devolve `false` tanto para "não existe" quanto para "erro".* Resolvido distinguindo os dois com `ferror()`.
- *O vídeo de exemplo tem o mesmo tamanho do recuperado mas hash diferente.* Investigado: é outro vídeo (seção 6).
- *A máquina de desenvolvimento tem 6,9 GB de RAM e o `.dat` tem 7,6 GB,* então ele não cabe inteiro no cache de páginas. Isso vai pesar no dimensionamento dos caches da Fase 3.
- *O player com a busca original fazia ~3 fps.* Resolvido com o cache de nós (seção 7, passo 2).
- *Mesmo com cache, ~25 fps e variação grande entre quadros.* Não dava para usar o `perf` (sem permissão na máquina), então diagnosticamos por experimento: `/usr/bin/time` mostrou pouco tempo de CPU, `strace -c` mostrou o tempo concentrado em `read`, e um micro-teste lendo as mesmas folhas duas vezes mostrou 8 ms (quente) contra ~27 a 58 ms (frio). Conclusão: limite de disco. Resolvido com leitura paralela em 3 threads.
- *Tamanho do cache de nós.* Testamos 16, 64 e 256 MB e o tempo foi o mesmo na reprodução para frente, porque cada folha só serve para um quadro. Por isso o padrão é modesto (64 MB por thread); o cache de quadros da Fase 3 é que vai aproveitar memória para retroceder e repetir.

## 12. Perguntas prováveis do professor *(lista parcial, a ampliar na Fase 3)*

**Por que a recuperação por busca é tão mais lenta que a varredura?** Cada busca lê 4 nós inteiros de 104 KB para devolver 1 KB, e repete isso para cada uma das 3,6 milhões de chaves. A varredura desce uma vez e depois lê cada folha uma só vez, aproveitando as 51 chaves dela. É a vantagem do encadeamento das folhas da B+.

**O que acontece se uma chave não existir?** Na recuperação, a primeira chave inexistente marca o fim do vídeo (o enunciado garante que as chaves são sequenciais). Se fosse um buraco no meio, o arquivo sairia truncado, mas a validação de tamanho (múltiplo de 12.441.600) acusaria. Na varredura, o buraco é detectado explicitamente, porque comparamos cada chave com a esperada.

**Como vocês sabem que o arquivo recuperado está certo?** Por quatro evidências independentes: o tamanho é múltiplo exato do quadro; as imagens extraídas pelo ffmpeg estão nítidas e com cores corretas (um erro de um único byte no alinhamento embaralharia tudo); dois algoritmos diferentes (busca e varredura) produzem o mesmo SHA-256; e o teste com árvore pequena gerada por nós reproduz o original byte a byte.

**Por que o arquivo.dat tem 7,6 GB se o vídeo tem 3,7 GB?** Porque cada nó tem o tamanho fixo de 104 KB, mas as folhas usam só 51 dos 100 itens (efeito da inserção em ordem crescente com *split* ao meio) e os 1.429 nós internos carregam um vetor de itens vazio.

**Qual a altura da árvore e por que ela é tão baixa?** A altura é 4: três níveis internos e as folhas. Na prática cada nó interno tem 51 filhos e cada folha 51 chaves, então os dois níveis internos de baixo já endereçam 51 × 51 = 2.601 folhas, ou 132.651 chaves, por filho da raiz; com 27 filhos na raiz chegamos às 3.645.000 chaves. A altura cresce com o logaritmo na base ~51 do número de chaves: a raiz só se divide (e a árvore só ganha o 5º nível) quando passar de 101 filhos, isto é, por volta de 101 × 132.651 ≈ 13,4 milhões de chaves com este padrão de preenchimento.

**Por que vocês copiaram a árvore em vez de usar o arquivo original?** Para corrigir dois problemas sem mexer no formato nem na lógica de busca: abrir só para leitura (o original pode criar ou truncar arquivos) e usar offsets de 64 bits (o original quebraria no Windows). Todas as mudanças estão marcadas no código.

**Por que o player não lê o arquivo recuperado?** Porque o objetivo do trabalho é usar a árvore B+ como estrutura de acesso: o enunciado pede explicitamente que o player leia os bytes pela função de busca. Ler o `.yuv` seria só tocar um arquivo comum, e a árvore não teria papel nenhum. No nosso código, o único caminho até um pixel é `ler_quadro` → `bmais_buscar_cache` (ou `bmais_buscar`).

**Qual a complexidade de exibir um quadro?** São F/T = 12.150 buscas, cada uma com custo O(log_m K): 4 acessos a nó (a altura) e, em cada nó, uma busca linear de O(m) comparações. Com o cache, cada acesso a nó é O(1) em média na hash, e só cerca de 240 folhas (12.150/51, mais uma de borda) por quadro precisam vir do disco. Sem o cache, são 12.150 × 4 = 48.600 leituras de 104 KB por quadro.

**Por que a taxa de acerto do cache é 99,5%?** Cada folha tem 51 chaves, e cada busca acessa 4 nós, então uma folha "gera" 51 × 4 = 204 acessos. Só o primeiro acesso a cada folha é falta, porque os nós internos ficam sempre no cache. 1/204 ≈ 0,49% de faltas.

**Vocês mudaram a função de busca? Isso não é trapaça?** A descida é idêntica, comparação por comparação: `bmais_buscar_cache` tem o mesmo corpo de `bmais_buscar`. Mudou só a origem do nó, que vem de uma cache em memória em vez de uma releitura do disco. É o que todo banco de dados real faz (o *buffer pool*). A versão original continua disponível (`--busca-original`) e serve justamente para mostrar a diferença.

**Por que threads?** Porque o gargalo, depois do cache, passou a ser o disco: o arquivo (7,6 GB) não cabe na RAM desta máquina, e um quadro exige ~12,6 MB de folhas. Um SSD NVMe atende várias leituras ao mesmo tempo, então três threads, cada uma montando um quadro diferente com sua própria `FonteVideo`, triplicam a vazão. Medido: 20 fps com 1 thread, 28 com 2 e 30 com 3.

**Como vocês garantem 30 fps "de verdade"?** O tempo é medido com `SDL_GetPerformanceCounter`, e o quadro exibido é sempre o que corresponde ao relógio, não "o próximo da fila". Se um quadro atrasar, ele é descartado e o contador de descartes aparece no título da janela. Com 3 threads, foram 0 descartes em 20 s.

**O que acontece quando o vídeo acaba?** Na Fase 2 ele recomeça (loop), como o player de exemplo. A sequência de posições continua crescendo e o leitor converte cada posição em quadro módulo 300, de forma que a virada do quadro 299 para o 0 não tem nenhum tratamento especial nem pausa.

## 13. Exercícios de fixação *(a escrever)*

## 14. Divisão sugerida para a apresentação *(a escrever)*

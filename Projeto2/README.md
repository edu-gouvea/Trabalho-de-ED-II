# Recuperação de Vídeo Sem Compressão em Árvore B+

Trabalho de Estrutura de Dados e Algoritmos II (UFPB). O arquivo `arquivo.dat` contém uma árvore B+ serializada em disco
cujas folhas guardam, em blocos de 1024 bytes (chaves 0, 1, 2, …), um vídeo yuv420p 3840×2160 a 30 fps.

| Fase | Programa | Estado |
|---|---|---|
| 1 — Recuperação (6,0) | `bin/recuperar` | ✅ concluída |
| 2 — Player lendo da árvore (8,0) | `bin/player` | ✅ concluída |
| 3 — Funcionalidades extras e hash (10,0) | `bin/player`, `bin/exportar` | ✅ concluída |

O estudo completo do projeto está em [`docs/GUIA_DE_ESTUDO.md`](docs/GUIA_DE_ESTUDO.md), e o texto de descrição pedido na entrega, em [`docs/DESCRICAO.md`](docs/DESCRICAO.md).

## Arquivos de entrada

Coloque o material fornecido em `arquivos/` (pasta ignorada pelo git):

```
arquivos/arquivo.dat     árvore B+ (7.582.662.384 bytes)
arquivos/raizABM.dat     número do nó raiz (4 bytes)
```

## Compilação

Linux (Debian/Ubuntu):

```sh
sudo apt install build-essential libsdl2-dev pkgconf
make            # gera bin/recuperar, bin/player, bin/medir e bin/exportar
make testes     # testes unitários (não precisam do arquivo.dat nem de janela)
make debug      # recompila com -g -fsanitize=address,undefined
make clean
```

macOS: `xcode-select --install` (e, para o player, `brew install sdl2 pkg-config`), depois `make`.

Windows (MSYS2, terminal UCRT64): `pacman -S mingw-w64-ucrt-x86_64-gcc make` (e `mingw-w64-ucrt-x86_64-SDL2 mingw-w64-ucrt-x86_64-pkgconf` para o player), depois `make`.
O código usa `_fseeki64` no Windows, pois lá `long` tem 32 bits e não alcança offsets de 7,5 GB.

## Uso — `recuperar`

```sh
./bin/recuperar                              # padrões abaixo, modo busca
./bin/recuperar -m varredura                 # segue o encadeamento das folhas (≈ 8× mais rápido)
./bin/recuperar -d arq.dat -r raiz.dat -o saida/video.yuv
```

| Opção | Padrão | Significado |
|---|---|---|
| `-d`, `--dados` | `arquivos/arquivo.dat` | arquivo de nós da árvore |
| `-r`, `--raiz` | `arquivos/raizABM.dat` | arquivo com o número da raiz |
| `-o`, `--saida` | `saida/video_recuperado.yuv` | vídeo recuperado |
| `-m`, `--modo` | `busca` | `busca` (chave a chave, `bmais_buscar`) ou `varredura` |

Códigos de saída: `0` ok; `1` erro; `2` recuperou, mas o tamanho não é múltiplo de um quadro.

Resultado no arquivo fornecido: 3.645.000 chaves, 3.732.480.000 bytes, **300 quadros (10 s)**; busca em ~109 s,
varredura em ~13 s, com SHA-256 idêntico.

Para conferir visualmente:

```sh
ffmpeg -f rawvideo -pix_fmt yuv420p -s 3840x2160 -i saida/video_recuperado.yuv -frames:v 1 saida/frame0.png
```

## Uso — `player`

Toca o vídeo **lendo cada quadro da árvore B+ pela função de busca** (12.150 buscas por quadro), sem usar o arquivo recuperado.

```sh
./bin/player                      # padrão: 3 threads de leitura, cache de nós e cache de quadros
./bin/player -t 1                 # 1 thread (mostra o efeito do disco: ~20 fps com descartes)
./bin/player --busca-original     # bmais_buscar sem cache (~2 fps), para comparação
./bin/player --cache-quadros-mb 0 # sem cache de quadros (retroceder volta a buscar na árvore)
./bin/player --duracao 10         # fecha sozinho após 10 s e imprime o resumo
./bin/player --duracao 14 --roteiro "1:A;1.8:B;6:R;8:4"   # demonstração automática
```

| Opção | Padrão | Significado |
|---|---|---|
| `-d`, `-r` | `arquivos/arquivo.dat`, `arquivos/raizABM.dat` | árvore B+ |
| `-t`, `--trabalhadoras` | 3 | threads que montam quadros em paralelo (1–8) |
| `--cache-mb` | 32 | cache de nós (hash LRU) de cada thread |
| `--cache-quadros-mb` | 373 (~30 quadros) | cache de quadros (hash LRU) compartilhado; `0` desliga. Limitado a metade da RAM disponível |
| `--busca-original` | — | usa a `bmais_buscar` original, sem cache |
| `--fps` | 30 | taxa de reprodução |
| `--duracao` | — | encerra após N segundos (testes) |
| `--roteiro` | — | ações automáticas `t:tecla` ou `t:clique@fração`, separadas por `;` (nomes de tecla do SDL) |

A barra de progresso mostra a posição, o trecho A‑B e os quadros que estão no cache de quadros. A linha de estado mostra
quadro/total, tempo, velocidade, direção, loop, filtro e fps medido.

| Tecla | Ação |
|---|---|
| Espaço | pausa / continua |
| ← / → | volta / avança 5 s |
| `,` / `.` | quadro anterior / próximo (pausa) |
| Home / End | início / fim |
| clique ou arraste na barra | pula para o ponto |
| R | inverte a direção (toca de trás para frente) |
| `-` / `+` | velocidade 0,25×, 0,5×, 1×, 1,5×, 2×, 4× |
| L | liga/desliga o loop do vídeo |
| A / B / X | marca início / fim do trecho repetido; X limpa |
| 1 a 5 | filtros: cinza, negativo, sépia, bordas (Sobel), desfoque |
| ↑ / ↓ | brilho |
| PgUp / PgDn | contraste |
| 0 | remove filtro e ajustes |
| S | salva o quadro em BMP 3840×2160 (com o filtro, sem o HUD) em `saida/` |
| F12 | salva a janela como está (com o HUD) |
| I | painel de estatísticas (caches, colisões, fator de carga, tempos) |
| H | lista de teclas (na tela e no terminal) |
| O | mostra/esconde a barra |
| Esc, Q | sai |

Desempenho medido (Ubuntu, NVMe, 7 GB de RAM): busca original 2,3 fps; com cache e 1/2/3 threads, 20,2/28,0/**30,0 fps**
(0 descartes em 20 s). Num trecho A‑B de ~1 s em loop, o cache de quadros acertou **89,9%**: 4,4 ms por quadro vindo do
cache contra ~40–190 ms montando pela árvore (depende de quanto do `arquivo.dat` está no cache de páginas do sistema).

## Uso — `exportar`

Exporta um trecho do vídeo em `.yuv`, ou um quadro em `.bmp`, **montando só os quadros pedidos pela busca na árvore**
(a mesma leitura do player), opcionalmente com um filtro. Os quadros são numerados de 1 a 300, como no HUD do player,
para exportar o trecho A‑B marcado lá.

```sh
./bin/exportar -q 117:138 -o saida/trecho.yuv          # quadros 117 a 138
./bin/exportar -s 2.5:4 -o saida/trecho.yuv            # de 2,5 s a 4 s
./bin/exportar -q 150:150 -b saida/q150.bmp -f bordas  # um quadro, com filtro de Sobel
```

| Opção | Significado |
|---|---|
| `-q DE:ATE` / `-s DE:ATE` | trecho em quadros (1..300) ou em segundos (padrão: vídeo inteiro) |
| `-o ARQ.yuv` | grava o trecho em yuv420p 3840×2160 |
| `-b ARQ.bmp` | grava o primeiro quadro do trecho como BMP |
| `-f FILTRO` | `cinza`, `negativo`, `sepia`, `bordas` ou `desfoque` |
| `-d`, `-r` | árvore B+ (mesmos padrões do player) |

## Testes

`make testes` roda 90 verificações que não precisam do `arquivo.dat` nem de janela: tabela hash (acerto/falta, ordem LRU,
expulsão, redimensionamento), lógica de reprodução (velocidade, inversão, A‑B, fim sem loop), filtros (desfoque comparado
com a definição direta, Sobel num degrau, saturação) e gravação do BMP. Também passam com `make MODO=debug testes`
(AddressSanitizer e UBSan).

## Uso — `medir`

Mede o tempo de montar quadros pela árvore e confere byte a byte com um `.yuv`:

```sh
./bin/medir -m ambos -i 0 -q 10 -c saida/video_recuperado.yuv
```

# Recuperação de Vídeo Sem Compressão em Árvore B+

Trabalho de Estrutura de Dados e Algoritmos II (UFPB). O arquivo `arquivo.dat` contém uma árvore B+ serializada em disco
cujas folhas guardam, em blocos de 1024 bytes (chaves 0, 1, 2, …), um vídeo yuv420p 3840×2160 a 30 fps.

| Fase | Programa | Estado |
|---|---|---|
| 1 — Recuperação (6,0) | `bin/recuperar` | ✅ concluída |
| 2 — Player lendo da árvore (8,0) | `bin/player` | ✅ concluída |
| 3 — Funcionalidades extras e hash (10,0) | `bin/player` | em andamento |

O estudo completo do projeto está em [`docs/GUIA_DE_ESTUDO.md`](docs/GUIA_DE_ESTUDO.md).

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
make            # gera bin/recuperar, bin/player e bin/medir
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
./bin/player                      # padrão: 3 threads de leitura, cache de nós de 64 MB por thread
./bin/player -t 1                 # 1 thread (mostra o efeito do disco: ~20 fps com descartes)
./bin/player --busca-original     # bmais_buscar sem cache (~2 fps), para comparação
./bin/player --duracao 10         # fecha sozinho após 10 s e imprime o resumo
```

| Opção | Padrão | Significado |
|---|---|---|
| `-d`, `-r` | `arquivos/arquivo.dat`, `arquivos/raizABM.dat` | árvore B+ |
| `-t`, `--trabalhadoras` | 3 | threads que montam quadros em paralelo (1–8) |
| `--cache-mb` | 64 | cache de nós (hash LRU) de cada thread |
| `--busca-original` | — | usa a `bmais_buscar` original, sem cache |
| `--fps` | 30 | taxa de reprodução |
| `--duracao` | — | encerra após N segundos (testes) |

O título da janela mostra o quadro atual/total, o tempo, o fps medido e os quadros descartados.

| Tecla | Ação |
|---|---|
| Espaço | pausa / continua |
| Esc, Q | sai |

Desempenho medido (Ubuntu, NVMe, 7 GB de RAM): busca original 2,3 fps; com cache e 1/2/3 threads, 20,2/28,0/**30,0 fps** (0 descartes em 20 s).

## Uso — `medir`

Mede o tempo de montar quadros pela árvore e confere byte a byte com um `.yuv`:

```sh
./bin/medir -m ambos -i 0 -q 10 -c saida/video_recuperado.yuv
```

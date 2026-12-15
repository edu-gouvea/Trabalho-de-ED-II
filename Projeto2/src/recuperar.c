/*
 * recuperar.c — Fase 1 (6,0 pontos): recria o video original a partir da
 * arvore B+ gravada em arquivo.dat.
 *
 * Como funciona (modo padrao, "busca"): chama bmais_buscar() para as chaves
 * 0, 1, 2, ... ate a primeira chave inexistente e escreve, em ordem, os
 * tamanhoDados bytes validos de cada uma. O resultado e o arquivo .yuv
 * original, byte a byte.
 *
 * Modo alternativo ("varredura"): desce uma unica vez ate a folha mais a
 * esquerda e segue o encadeamento das folhas (bmais_percorrer_folhas). Le
 * cada no uma so vez, entao e muito mais rapido; serve para comparar
 * desempenho e conferir que os dois modos geram o mesmo arquivo (sha256).
 *
 * Validacoes: chaves consecutivas a partir de 0; 0 <= tamanhoDados <= 1024;
 * bloco parcial (< 1024) so pode ser o ultimo; tamanho final multiplo de
 * VIDEO_TAM_QUADRO.
 *
 * Codigos de saida: 0 = ok; 1 = erro de E/S ou de argumentos;
 *                   2 = recuperou, mas o tamanho nao e multiplo do quadro.
 */
#include "bmais.h"
#include "util.h"
#include "video.h"

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PADRAO_DADOS "arquivos/arquivo.dat"
#define PADRAO_RAIZ  "arquivos/raizABM.dat"
#define PADRAO_SAIDA "saida/video_recuperado.yuv"

/* Buffer de escrita de 8 MiB: o stdio so chama write() quando ele enche,
 * entao ~8000 blocos de 1 KB viram uma unica chamada de sistema. */
#define TAM_BUFFER_ESCRITA (8u * 1024u * 1024u)

/* Intervalo minimo entre duas linhas de progresso (segundos). */
#define INTERVALO_PROGRESSO 0.5

typedef enum { MODO_BUSCA, MODO_VARREDURA } Modo;

/** Opcoes de linha de comando. */
typedef struct {
    const char *dados;
    const char *raiz;
    const char *saida;
    Modo modo;
} Opcoes;

/** Estado da recuperacao, passado por ponteiro (inclusive ao callback da
 *  varredura) em vez de variaveis globais. */
typedef struct {
    FILE *saida;
    int64_t chaves;            /* chaves gravadas */
    int64_t bytes;             /* bytes gravados */
    int proxima_chave;         /* chave esperada na proxima gravacao */
    int chave_parcial;         /* -1, ou a chave do bloco parcial ja visto */
    double inicio;
    double ultimo_relatorio;
    const char *erro;          /* mensagem do primeiro erro, se houver */
} Recuperacao;

static void uso(const char *prog)
{
    fprintf(stderr,
            "Uso: %s [opcoes]\n"
            "  -d, --dados ARQ    arquivo de nos da arvore B+ (padrao: %s)\n"
            "  -r, --raiz ARQ     arquivo com o numero da raiz (padrao: %s)\n"
            "  -o, --saida ARQ    video .yuv recuperado (padrao: %s)\n"
            "  -m, --modo MODO    busca (chave a chave, padrao) ou varredura\n"
            "                     (segue o encadeamento das folhas)\n"
            "  -h, --ajuda        mostra esta ajuda\n",
            prog, PADRAO_DADOS, PADRAO_RAIZ, PADRAO_SAIDA);
}

/* Le argv. Devolve 0 se ok, 1 se erro, -1 se pediu ajuda. */
static int ler_opcoes(int argc, char **argv, Opcoes *op)
{
    op->dados = PADRAO_DADOS;
    op->raiz = PADRAO_RAIZ;
    op->saida = PADRAO_SAIDA;
    op->modo = MODO_BUSCA;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-h") || !strcmp(a, "--ajuda"))
            return -1;

        const char **destino = NULL;
        const char *valor;
        if (!strcmp(a, "-d") || !strcmp(a, "--dados"))
            destino = &op->dados;
        else if (!strcmp(a, "-r") || !strcmp(a, "--raiz"))
            destino = &op->raiz;
        else if (!strcmp(a, "-o") || !strcmp(a, "--saida"))
            destino = &op->saida;
        else if (strcmp(a, "-m") && strcmp(a, "--modo")) {
            fprintf(stderr, "Opcao desconhecida: %s\n", a);
            return 1;
        }

        if (i + 1 >= argc) {
            fprintf(stderr, "A opcao %s precisa de um valor.\n", a);
            return 1;
        }
        valor = argv[++i];

        if (destino) {
            *destino = valor;
        } else if (!strcmp(valor, "busca")) {
            op->modo = MODO_BUSCA;
        } else if (!strcmp(valor, "varredura")) {
            op->modo = MODO_VARREDURA;
        } else {
            fprintf(stderr, "Modo invalido: %s (use busca ou varredura)\n", valor);
            return 1;
        }
    }
    return 0;
}

static void mostrar_progresso(Recuperacao *r, bool final)
{
    double t = util_agora();
    if (!final && t - r->ultimo_relatorio < INTERVALO_PROGRESSO)
        return;
    r->ultimo_relatorio = t;

    double dt = t - r->inicio;
    double mb = (double)r->bytes / (1024.0 * 1024.0);
    fprintf(stderr,
            "\r  chaves: %9" PRId64 " | %8.1f MB | quadros: %4" PRId64
            " | %6.1f s | %7.1f MB/s ",
            r->chaves, mb, r->bytes / VIDEO_TAM_QUADRO, dt,
            dt > 0 ? mb / dt : 0.0);
    if (final)
        fputc('\n', stderr);
    fflush(stderr);
}

/*
 * Valida e grava um item. Usada pelos dois modos, para que as regras de
 * validacao sejam exatamente as mesmas. Devolve false (e preenche r->erro)
 * no primeiro problema.
 */
static bool gravar_item(Recuperacao *r, const tItem *it)
{
    /* As chaves precisam ser 0,1,2,... sem buracos. No modo busca isso e
     * garantido pela construcao do laco; na varredura e a unica forma de
     * detectar uma folha fora de ordem ou um buraco na sequencia. */
    if (it->chave != r->proxima_chave) {
        r->erro = "sequencia de chaves quebrada";
        fprintf(stderr, "\nEsperava a chave %d e encontrei %d.\n",
                r->proxima_chave, it->chave);
        return false;
    }
    if (it->tamanhoDados < 0 || it->tamanhoDados > (int)sizeof it->dados) {
        r->erro = "tamanhoDados fora do intervalo 0..1024";
        fprintf(stderr, "\nChave %d com tamanhoDados = %d.\n",
                it->chave, it->tamanhoDados);
        return false;
    }
    /* Um bloco parcial so faz sentido no fim do arquivo. Se aparecer outro
     * bloco depois dele, os bytes ainda podem ser gravados fielmente, mas o
     * mapeamento quadro -> chave (que supoe blocos cheios) ficaria errado.
     * Nao aconteceu no arquivo.dat real; e tratado como erro para nao passar
     * despercebido. */
    if (r->chave_parcial >= 0) {
        r->erro = "bloco parcial no meio do arquivo";
        fprintf(stderr, "\nA chave %d tem bloco parcial mas nao e a ultima.\n",
                r->chave_parcial);
        return false;
    }
    if (it->tamanhoDados < VIDEO_BYTES_POR_CHAVE)
        r->chave_parcial = it->chave;

    if (it->tamanhoDados > 0
        && fwrite(it->dados, 1, (size_t)it->tamanhoDados, r->saida)
               != (size_t)it->tamanhoDados) {
        r->erro = strerror(errno);
        return false;
    }

    r->chaves++;
    r->bytes += it->tamanhoDados;
    if (r->proxima_chave == INT_MAX) {
        r->erro = "chave maxima de int atingida";
        return false;
    }
    r->proxima_chave++;
    mostrar_progresso(r, false);
    return true;
}

/* Callback da varredura: apenas adapta a assinatura. */
static bool visitar_item(const tItem *it, void *ctx)
{
    return gravar_item((Recuperacao *)ctx, it);
}

/*
 * Modo busca: e o algoritmo pedido no enunciado. Para cada chave k a busca
 * desce raiz -> folha (4 leituras de no). bmais_buscar devolve false tanto
 * para "chave inexistente" quanto para "erro de leitura"; ferror() distingue
 * os dois casos.
 */
static bool recuperar_por_busca(BMais *arv, Recuperacao *r)
{
    tItem item;
    for (;;) {
        if (!bmais_buscar(arv, r->proxima_chave, &item)) {
            if (ferror(arv->dados)) {
                r->erro = "erro de leitura no arquivo de dados";
                return false;
            }
            return true; /* primeira chave inexistente: fim do video */
        }
        if (!gravar_item(r, &item))
            return false;
    }
}

static void resumo(const Opcoes *op, const Recuperacao *r, double dt)
{
    int64_t quadros = r->bytes / VIDEO_TAM_QUADRO;
    int64_t resto = r->bytes % VIDEO_TAM_QUADRO;
    char dur[16];
    util_formatar_mmss((double)quadros / VIDEO_FPS, dur, sizeof dur);

    printf("\n=== Resumo da recuperacao ===\n");
    printf("Modo              : %s\n", op->modo == MODO_BUSCA ? "busca (chave a chave)"
                                                              : "varredura (folhas encadeadas)");
    printf("Saida             : %s\n", op->saida);
    printf("Chaves lidas      : %" PRId64 " (0 a %" PRId64 ")\n", r->chaves, r->chaves - 1);
    printf("Bytes escritos    : %" PRId64 " (%.2f MB)\n", r->bytes,
           (double)r->bytes / (1024.0 * 1024.0));
    if (r->chave_parcial >= 0)
        printf("Ultimo bloco      : parcial (chave %d)\n", r->chave_parcial);
    else
        printf("Ultimo bloco      : cheio (%d bytes)\n", VIDEO_BYTES_POR_CHAVE);
    printf("Tamanho do quadro : %" PRId64 " bytes (%dx%d yuv420p)\n",
           (int64_t)VIDEO_TAM_QUADRO, VIDEO_LARGURA, VIDEO_ALTURA);
    printf("Quadros           : %" PRId64 " (resto %" PRId64 " bytes)\n", quadros, resto);
    printf("Duracao a %d fps  : %.2f s (%s)\n", VIDEO_FPS, (double)quadros / VIDEO_FPS, dur);
    printf("Tempo total       : %.2f s (%.1f MB/s, %.1f us por chave)\n", dt,
           dt > 0 ? (double)r->bytes / (1024.0 * 1024.0) / dt : 0.0,
           r->chaves > 0 ? dt * 1e6 / (double)r->chaves : 0.0);
    printf("Validacao         : %s\n",
           resto == 0 ? "OK - tamanho e multiplo exato do quadro"
                      : "FALHOU - tamanho NAO e multiplo do quadro");
}

int main(int argc, char **argv)
{
    Opcoes op;
    int st = ler_opcoes(argc, argv, &op);
    if (st != 0) {
        uso(argv[0]);
        return st < 0 ? 0 : 1;
    }

    /* Protecao: abrir a saida com "wb" trunca o arquivo. Se o usuario
     * apontar a saida para o proprio .dat, perderiamos a arvore. */
    if (util_mesmo_arquivo(op.saida, op.dados) || util_mesmo_arquivo(op.saida, op.raiz)) {
        fprintf(stderr, "Recusado: a saida '%s' e o proprio arquivo da arvore.\n", op.saida);
        return 1;
    }

    BMais arv;
    if (!bmais_abrir_leitura(&arv, op.dados, op.raiz)) {
        fprintf(stderr, "Falha ao abrir a arvore ('%s', '%s'): %s\n",
                op.dados, op.raiz, strerror(errno));
        return 1;
    }
    printf("Arvore aberta: %s (raiz no no %d)\n", op.dados, arv.raiz);

    if (!util_criar_diretorio_pai(op.saida)) {
        fprintf(stderr, "Falha ao criar o diretorio de '%s': %s\n", op.saida, strerror(errno));
        bmais_fechar(&arv);
        return 1;
    }
    FILE *saida = fopen(op.saida, "wb");
    if (!saida) {
        fprintf(stderr, "Falha ao criar '%s': %s\n", op.saida, strerror(errno));
        bmais_fechar(&arv);
        return 1;
    }
    char *buffer = malloc(TAM_BUFFER_ESCRITA);
    if (!buffer || setvbuf(saida, buffer, _IOFBF, TAM_BUFFER_ESCRITA) != 0) {
        fprintf(stderr, "Falha ao preparar o buffer de escrita de %u bytes.\n",
                TAM_BUFFER_ESCRITA);
        fclose(saida);
        free(buffer);
        bmais_fechar(&arv);
        return 1;
    }

    Recuperacao r = {0};
    r.saida = saida;
    r.chave_parcial = -1;
    r.inicio = r.ultimo_relatorio = util_agora();

    printf("Recuperando por %s...\n", op.modo == MODO_BUSCA ? "busca" : "varredura");
    bool ok = op.modo == MODO_BUSCA ? recuperar_por_busca(&arv, &r)
                                    : bmais_percorrer_folhas(&arv, visitar_item, &r);
    if (!ok && !r.erro)
        r.erro = "erro de leitura ou encadeamento de folhas inconsistente";

    /* fclose descarrega o buffer: um erro de disco cheio pode aparecer so
     * aqui, por isso o retorno e verificado. O buffer so pode ser liberado
     * depois do fclose. */
    if (fclose(saida) != 0 && ok) {
        ok = false;
        r.erro = strerror(errno);
    }
    free(buffer);
    bmais_fechar(&arv);
    double dt = util_agora() - r.inicio;
    mostrar_progresso(&r, true);

    if (!ok) {
        fprintf(stderr, "ERRO: %s (apos %" PRId64 " chaves).\n", r.erro, r.chaves);
        return 1;
    }
    if (r.chaves == 0) {
        fprintf(stderr, "ERRO: a chave 0 nao existe; a arvore esta vazia?\n");
        return 1;
    }
    resumo(&op, &r, dt);
    return r.bytes % VIDEO_TAM_QUADRO == 0 ? 0 : 2;
}

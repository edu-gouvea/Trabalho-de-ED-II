/*
 * exportar.c — Exporta um trecho do video (ou um unico quadro como BMP)
 * lendo os bytes direto da arvore B+ (funcionalidade extra da Fase 3).
 *
 * Diferente do recuperar, que reconstroi o video inteiro, aqui so os
 * quadros pedidos sao montados, com as mesmas buscas que o player usa
 * (fonte_video.c: 12.150 buscas por quadro, com o cache de nos). Opcionalmente
 * aplica um dos filtros do player antes de gravar.
 *
 * Numeracao: quadros de 1 a 300, como aparece no HUD do player, para que
 * o trecho A-B marcado la possa ser exportado com os mesmos numeros.
 *
 * Codigos de saida: 0 = ok; 1 = erro.
 */
#include "filtros.h"
#include "fonte_video.h"
#include "imagem.h"
#include "util.h"
#include "video.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PADRAO_DADOS "arquivos/arquivo.dat"
#define PADRAO_RAIZ  "arquivos/raizABM.dat"
#define CACHE_NOS_BYTES (32u * 1024u * 1024u)

/** Opcoes de linha de comando. Quadros em numeracao de 1 a N; 0 = nao informado. */
typedef struct {
    const char *dados, *raiz;
    const char *saida_yuv;     /* -o: trecho em yuv420p */
    const char *saida_bmp;     /* -b: primeiro quadro do trecho em BMP */
    long de, ate;              /* -q DE:ATE */
    double seg_de, seg_ate;    /* -s DE:ATE em segundos (alternativa a -q) */
    bool por_segundos;
    TipoFiltro filtro;
} Opcoes;

static void uso(const char *prog)
{
    fprintf(stderr,
            "Uso: %s [opcoes] (-o trecho.yuv | -b quadro.bmp)\n"
            "  -q DE:ATE       quadros a exportar, de 1 ao total (padrao: todos)\n"
            "  -s DE:ATE       o mesmo em segundos (ex.: -s 2.5:4)\n"
            "  -o ARQ.yuv      grava o trecho em yuv420p 3840x2160\n"
            "  -b ARQ.bmp      grava o primeiro quadro do trecho como BMP\n"
            "  -f FILTRO       cinza | negativo | sepia | bordas | desfoque\n"
            "  -d ARQ          arvore (padrao %s)\n"
            "  -r ARQ          raiz   (padrao %s)\n"
            "Exemplo: %s -q 117:138 -o saida/trecho.yuv\n",
            prog, PADRAO_DADOS, PADRAO_RAIZ, prog);
}

static bool ler_par_long(const char *s, long *a, long *b)
{
    char extra;
    return sscanf(s, "%ld:%ld%c", a, b, &extra) == 2;
}

static bool ler_par_double(const char *s, double *a, double *b)
{
    char extra;
    return sscanf(s, "%lf:%lf%c", a, b, &extra) == 2;
}

/* Le argv. Devolve 0 se ok, 1 se erro, -1 se pediu ajuda. */
static int ler_opcoes(int argc, char **argv, Opcoes *op)
{
    static const char *filtros[] = {"nenhum", "cinza", "negativo", "sepia", "bordas", "desfoque"};
    *op = (Opcoes){PADRAO_DADOS, PADRAO_RAIZ, NULL, NULL, 0, 0, 0, 0, false, FILTRO_NENHUM};
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-h") || !strcmp(a, "--ajuda"))
            return -1;
        if (i + 1 >= argc) {
            fprintf(stderr, "Opcao %s sem valor (ou desconhecida)\n", a);
            return 1;
        }
        const char *v = argv[++i];
        if (!strcmp(a, "-d"))
            op->dados = v;
        else if (!strcmp(a, "-r"))
            op->raiz = v;
        else if (!strcmp(a, "-o"))
            op->saida_yuv = v;
        else if (!strcmp(a, "-b"))
            op->saida_bmp = v;
        else if (!strcmp(a, "-q")) {
            if (!ler_par_long(v, &op->de, &op->ate)) {
                fprintf(stderr, "-q espera DE:ATE (ex.: 10:40)\n");
                return 1;
            }
        } else if (!strcmp(a, "-s")) {
            if (!ler_par_double(v, &op->seg_de, &op->seg_ate)) {
                fprintf(stderr, "-s espera DE:ATE em segundos (ex.: 2.5:4)\n");
                return 1;
            }
            op->por_segundos = true;
        } else if (!strcmp(a, "-f")) {
            int k = -1;
            for (int j = 0; j < FILTRO_N; j++)
                if (!strcmp(v, filtros[j]))
                    k = j;
            if (k < 0) {
                fprintf(stderr, "Filtro desconhecido: %s\n", v);
                return 1;
            }
            op->filtro = (TipoFiltro)k;
        } else {
            fprintf(stderr, "Opcao desconhecida: %s\n", a);
            return 1;
        }
    }
    if (!op->saida_yuv && !op->saida_bmp) {
        fprintf(stderr, "Informe -o (trecho .yuv) e/ou -b (quadro .bmp)\n");
        return 1;
    }
    return 0;
}

/* Recusa gravar por cima da arvore ou da raiz (mesmo cuidado do recuperar). */
static bool saida_segura(const Opcoes *op, const char *saida)
{
    if (util_mesmo_arquivo(saida, op->dados) || util_mesmo_arquivo(saida, op->raiz)) {
        fprintf(stderr, "Recusado: %s e o proprio arquivo da arvore\n", saida);
        return false;
    }
    return true;
}

int main(int argc, char **argv)
{
    Opcoes op;
    int st = ler_opcoes(argc, argv, &op);
    if (st) {
        uso(argv[0]);
        return st < 0 ? 0 : 1;
    }
    if ((op.saida_yuv && !saida_segura(&op, op.saida_yuv)) ||
        (op.saida_bmp && !saida_segura(&op, op.saida_bmp)))
        return 1;

    char erro[256];
    FonteVideo *fonte = fonte_abrir(op.dados, op.raiz, FONTE_BUSCA_CACHE, CACHE_NOS_BYTES,
                                    erro, sizeof erro);
    if (!fonte) {
        fprintf(stderr, "Erro: %s\n", erro);
        return 1;
    }
    const long total = fonte_total_quadros(fonte);

    /* Intervalo em numeracao 0..total-1 (interna). */
    long ini = 0, fim = total - 1;
    if (op.por_segundos) {
        ini = (long)(op.seg_de * VIDEO_FPS);
        fim = (long)(op.seg_ate * VIDEO_FPS) - 1;   /* ate o instante, exclusivo */
    } else if (op.de || op.ate) {
        ini = op.de - 1;
        fim = op.ate - 1;
    }
    if (ini < 0 || fim >= total || ini > fim) {
        fprintf(stderr, "Trecho invalido: o video tem quadros de 1 a %ld\n", total);
        fonte_fechar(fonte);
        return 1;
    }

    uint8_t *quadro = malloc(VIDEO_TAM_QUADRO);
    uint8_t *filtrado = op.filtro != FILTRO_NENHUM ? malloc(VIDEO_TAM_QUADRO) : NULL;
    Filtros *filtros = op.filtro != FILTRO_NENHUM ? filtros_criar(VIDEO_LARGURA, VIDEO_ALTURA) : NULL;
    FILE *saida = NULL;
    int rc = 1;
    if (!quadro || (op.filtro != FILTRO_NENHUM && (!filtrado || !filtros))) {
        fprintf(stderr, "Erro: sem memoria\n");
        goto fim;
    }
    if (op.saida_yuv) {
        if (!util_criar_diretorio_pai(op.saida_yuv) || !(saida = fopen(op.saida_yuv, "wb"))) {
            fprintf(stderr, "Erro ao criar %s: %s\n", op.saida_yuv, strerror(errno));
            goto fim;
        }
    }

    AjusteImagem aj = ajuste_neutro();
    aj.tipo = op.filtro;
    const long n = op.saida_yuv ? fim - ini + 1 : 1;   /* so BMP: basta o primeiro */
    double t0 = util_agora();
    for (long q = ini; q < ini + n; q++) {
        if (ler_quadro(fonte, q, quadro) != 0) {
            fprintf(stderr, "\nErro ao ler o quadro %ld: %s\n", q + 1, fonte_erro(fonte));
            goto fim;
        }
        const uint8_t *pronto = quadro;
        if (filtros) {
            filtros_aplicar(filtros, &aj, quadro, filtrado);
            pronto = filtrado;
        }
        if (q == ini && op.saida_bmp) {
            if (!util_criar_diretorio_pai(op.saida_bmp) ||
                !imagem_salvar_bmp(op.saida_bmp, pronto, VIDEO_LARGURA, VIDEO_ALTURA, erro, sizeof erro)) {
                fprintf(stderr, "Erro no BMP: %s\n", erro);
                goto fim;
            }
            printf("Quadro %ld salvo em %s\n", q + 1, op.saida_bmp);
        }
        if (saida && fwrite(pronto, 1, VIDEO_TAM_QUADRO, saida) != VIDEO_TAM_QUADRO) {
            fprintf(stderr, "\nErro ao gravar %s: %s\n", op.saida_yuv, strerror(errno));
            goto fim;
        }
        if (saida)
            fprintf(stderr, "\rQuadro %ld de %ld (%ld/%ld)", q + 1, fim + 1, q - ini + 1, n);
    }
    if (saida) {
        if (fclose(saida) != 0) {
            saida = NULL;
            fprintf(stderr, "\nErro ao fechar %s\n", op.saida_yuv);
            goto fim;
        }
        saida = NULL;
        double dt = util_agora() - t0;
        printf("\n%ld quadros (%ld a %ld, %.2f s de video) gravados em %s em %.1f s\n",
               n, ini + 1, fim + 1, (double)n / VIDEO_FPS, op.saida_yuv, dt);
        printf("Reproduzir: ffplay -f rawvideo -pixel_format yuv420p -video_size %dx%d "
               "-framerate %d %s\n", VIDEO_LARGURA, VIDEO_ALTURA, VIDEO_FPS, op.saida_yuv);
    }
    rc = 0;

fim:
    if (saida) {
        fclose(saida);
        remove(op.saida_yuv);   /* nao deixa arquivo pela metade */
    }
    filtros_destruir(filtros);
    free(filtrado);
    free(quadro);
    fonte_fechar(fonte);
    return rc;
}

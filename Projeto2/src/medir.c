/*
 * medir.c — Mede quanto custa montar quadros pela busca na arvore B+.
 *
 * Papel no projeto: ferramenta de diagnostico da Fase 2. Usa o mesmo modulo
 * do player (fonte_video) e compara a busca original com a busca com cache
 * de nos. Opcionalmente confere, byte a byte, cada quadro montado contra o
 * video recuperado na Fase 1 (a comparacao fica fora da medicao de tempo).
 *
 * Exemplo:
 *   ./bin/medir --modo ambos --inicio 0 --quantidade 30 \
 *               --comparar saida/video_recuperado.yuv
 */
#include "fonte_video.h"
#include "util.h"
#include "video.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *dados, *raiz, *comparar;
    const char *modo;       /* cache | original | ambos */
    long inicio, quantidade;
    size_t cache_mb;
} Opcoes;

static void uso(const char *p)
{
    fprintf(stderr,
            "Uso: %s [opcoes]\n"
            "  -d, --dados ARQ       (padrao arquivos/arquivo.dat)\n"
            "  -r, --raiz ARQ        (padrao arquivos/raizABM.dat)\n"
            "  -m, --modo M          cache | original | ambos (padrao cache)\n"
            "  -i, --inicio N        primeiro quadro (padrao 0)\n"
            "  -q, --quantidade Q    quantos quadros (padrao 30)\n"
            "      --cache-mb MB     cache de nos (padrao 256)\n"
            "  -c, --comparar ARQ    confere cada quadro com um .yuv recuperado\n", p);
}

static bool ler_long(const char *s, long *v)
{
    char *fim;
    errno = 0;
    long x = strtol(s, &fim, 10);
    if (errno || fim == s || *fim || x < 0)
        return false;
    *v = x;
    return true;
}

static int ler_opcoes(int argc, char **argv, Opcoes *o)
{
    *o = (Opcoes){"arquivos/arquivo.dat", "arquivos/raizABM.dat", NULL, "cache", 0, 30, 256};
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-h") || !strcmp(a, "--ajuda"))
            return -1;
        if (i + 1 >= argc) {
            fprintf(stderr, "Opcao %s sem valor ou desconhecida.\n", a);
            return 1;
        }
        const char *v = argv[++i];
        long x;
        if (!strcmp(a, "-d") || !strcmp(a, "--dados")) o->dados = v;
        else if (!strcmp(a, "-r") || !strcmp(a, "--raiz")) o->raiz = v;
        else if (!strcmp(a, "-c") || !strcmp(a, "--comparar")) o->comparar = v;
        else if (!strcmp(a, "-m") || !strcmp(a, "--modo")) o->modo = v;
        else if ((!strcmp(a, "-i") || !strcmp(a, "--inicio")) && ler_long(v, &x)) o->inicio = x;
        else if ((!strcmp(a, "-q") || !strcmp(a, "--quantidade")) && ler_long(v, &x)) o->quantidade = x;
        else if (!strcmp(a, "--cache-mb") && ler_long(v, &x) && x > 0) o->cache_mb = (size_t)x;
        else {
            fprintf(stderr, "Opcao ou valor invalido: %s %s\n", a, v);
            return 1;
        }
    }
    if (strcmp(o->modo, "cache") && strcmp(o->modo, "original") && strcmp(o->modo, "ambos")) {
        fprintf(stderr, "Modo invalido: %s\n", o->modo);
        return 1;
    }
    return 0;
}

/* Mede um modo. Devolve 0 se tudo ok, 1 em erro, 2 se algum quadro diferiu. */
static int medir(const Opcoes *o, FonteBusca busca, uint8_t *q, uint8_t *ref, FILE *yuv)
{
    const char *nome = busca == FONTE_BUSCA_CACHE ? "cache de nos" : "busca original";
    char erro[256];
    double t_abrir = util_agora();
    FonteVideo *f = fonte_abrir(o->dados, o->raiz, busca, o->cache_mb << 20, erro, sizeof erro);
    if (!f) {
        fprintf(stderr, "[%s] %s\n", nome, erro);
        return 1;
    }
    t_abrir = util_agora() - t_abrir;
    long total = fonte_total_quadros(f);
    long fim = o->inicio + o->quantidade;
    if (fim > total)
        fim = total;

    printf("\n== %s ==\n", nome);
    printf("abertura + descoberta do tamanho: %.3f s -> %d chaves, %ld quadros\n",
           t_abrir, fonte_total_chaves(f), total);
    printf("quadro      ms   (acumulado de leituras de no do disco)\n");

    double soma = 0, minimo = 1e9, maximo = 0;
    long medidos = 0, diferentes = 0;
    int ret = 0;
    for (long n = o->inicio; n < fim; n++) {
        double t0 = util_agora();
        if (ler_quadro(f, n, q) != 0) {
            fprintf(stderr, "[%s] quadro %ld: %s\n", nome, n, fonte_erro(f));
            ret = 1;
            break;
        }
        double dt = util_agora() - t0;
        soma += dt;
        medidos++;
        if (dt < minimo) minimo = dt;
        if (dt > maximo) maximo = dt;

        FonteEstat e;
        fonte_estatisticas(f, &e);
        if (n < o->inicio + 5 || n == fim - 1)
            printf("%6ld %8.2f   (%" PRIu64 " nos)\n", n, dt * 1e3, e.cache.nos_lidos_disco);

        if (yuv) {
            if (fseeko(yuv, (off_t)n * VIDEO_TAM_QUADRO, SEEK_SET) != 0
                || fread(ref, 1, VIDEO_TAM_QUADRO, yuv) != (size_t)VIDEO_TAM_QUADRO) {
                fprintf(stderr, "Falha ao ler o quadro %ld do arquivo de comparacao.\n", n);
                ret = 1;
                break;
            }
            if (memcmp(q, ref, VIDEO_TAM_QUADRO) != 0)
                diferentes++;
        }
    }

    if (medidos > 0) {
        double media = soma / (double)medidos;
        printf("quadros: %ld | media %.2f ms | min %.2f | max %.2f | %.1f quadros/s | %.0f MB/s de video\n",
               medidos, media * 1e3, minimo * 1e3, maximo * 1e3, 1.0 / media,
               (double)VIDEO_TAM_QUADRO / media / (1024.0 * 1024.0));
    }
    FonteEstat e;
    fonte_estatisticas(f, &e);
    printf("buscas na arvore: %" PRIu64 " (%.0f por quadro)\n", e.buscas,
           medidos ? (double)e.buscas / (double)medidos : 0.0);
    if (e.tem_cache) {
        const CacheEstatisticas *h = &e.cache.hash;
        uint64_t acessos = h->acertos + h->faltas;
        printf("cache de nos: %" PRIu64 " acertos, %" PRIu64 " faltas (%.3f%% de acerto)\n",
               h->acertos, h->faltas, acessos ? 100.0 * (double)h->acertos / (double)acessos : 0.0);
        printf("  nos lidos do disco: %" PRIu64 " (%.1f MB) | expulsos (LRU): %" PRIu64 "\n",
               e.cache.nos_lidos_disco, (double)e.cache.bytes_lidos_disco / 1048576.0, h->remocoes_lru);
        printf("  ocupacao: %zu entradas em %zu baldes (carga %.2f), maior cadeia %zu, "
               "%" PRIu64 " colisoes, %" PRIu64 " redimensionamentos, %.1f/%.1f MB\n",
               h->entradas, h->baldes, (double)h->entradas / (double)h->baldes, h->maior_cadeia,
               h->colisoes, h->redimensionamentos, (double)h->bytes_usados / 1048576.0,
               (double)h->capacidade_bytes / 1048576.0);
    }
    if (yuv)
        printf("comparacao com o .yuv: %ld de %ld quadros DIFERENTES\n", diferentes, medidos);
    if (ret == 0 && diferentes > 0)
        ret = 2;
    fonte_fechar(f);
    return ret;
}

int main(int argc, char **argv)
{
    Opcoes o;
    int st = ler_opcoes(argc, argv, &o);
    if (st) {
        uso(argv[0]);
        return st < 0 ? 0 : 1;
    }
    uint8_t *q = malloc(VIDEO_TAM_QUADRO);
    uint8_t *ref = o.comparar ? malloc(VIDEO_TAM_QUADRO) : NULL;
    FILE *yuv = o.comparar ? fopen(o.comparar, "rb") : NULL;
    if (!q || (o.comparar && (!ref || !yuv))) {
        fprintf(stderr, "Falha ao alocar buffers ou abrir '%s'.\n", o.comparar ? o.comparar : "");
        free(q);
        free(ref);
        if (yuv) fclose(yuv);
        return 1;
    }

    int ret = 0;
    if (strcmp(o.modo, "original") != 0)
        ret = medir(&o, FONTE_BUSCA_CACHE, q, ref, yuv);
    if (ret == 0 && strcmp(o.modo, "cache") != 0)
        ret = medir(&o, FONTE_BUSCA_ORIGINAL, q, ref, yuv);

    free(q);
    free(ref);
    if (yuv) fclose(yuv);
    return ret;
}

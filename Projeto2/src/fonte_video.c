/*
 * fonte_video.c — Implementacao da fonte de quadros (ver fonte_video.h).
 */
#include "fonte_video.h"

#include "util.h"
#include "video.h"

#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct FonteVideo {
    BMais arvore;
    BMaisCache *cache;          /* NULL no modo de busca original */
    int total_chaves;
    int64_t total_bytes;
    long total_quadros;
    char erro[256];
    FonteEstat est;
};

static void definir_erro(FonteVideo *f, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(f->erro, sizeof f->erro, fmt, ap);
    va_end(ap);
}

/* Ponto unico por onde passam TODAS as buscas: decide entre a busca
 * original e a busca com cache, e distingue "nao existe" de "erro". */
static bool buscar(FonteVideo *f, int chave, tItem *item, bool *erro)
{
    bool achou;
    f->est.buscas++;
    if (f->cache) {
        achou = bmais_buscar_cache(&f->arvore, f->cache, chave, item);
        *erro = !achou && (bmais_cache_erro(f->cache) || ferror(f->arvore.dados));
    } else {
        achou = bmais_buscar(&f->arvore, chave, item);
        *erro = !achou && ferror(f->arvore.dados);
    }
    return achou;
}

/*
 * Descobre a maior chave existente supondo chaves 0..K-1 contiguas (garantido
 * pelo enunciado). Busca exponencial: testa 1, 2, 4, ... ate achar uma
 * inexistente "alto"; a ultima existente "baixo" e a resposta esta em
 * [baixo, alto). Depois, busca binaria nesse intervalo.
 */
static bool descobrir_tamanho(FonteVideo *f)
{
    tItem item;
    bool erro;
    if (!buscar(f, 0, &item, &erro)) {
        definir_erro(f, erro ? "erro de leitura na chave 0" : "a arvore nao tem a chave 0");
        return false;
    }

    int baixo = 0, alto = 1;
    while (buscar(f, alto, NULL, &erro)) {
        baixo = alto;
        if (alto > INT_MAX / 2) { alto = INT_MAX; break; }
        alto *= 2;
    }
    if (erro) {
        definir_erro(f, "erro de leitura ao procurar o fim do video");
        return false;
    }
    while (alto - baixo > 1) {           /* invariante: baixo existe, alto nao */
        int meio = baixo + (alto - baixo) / 2;
        if (buscar(f, meio, NULL, &erro))
            baixo = meio;
        else if (erro) {
            definir_erro(f, "erro de leitura na busca binaria");
            return false;
        } else
            alto = meio;
    }

    if (!buscar(f, baixo, &item, &erro)) {
        definir_erro(f, "erro de leitura na ultima chave");
        return false;
    }
    f->total_chaves = baixo + 1;
    /* Todas as chaves menos a ultima tem VIDEO_BYTES_POR_CHAVE bytes
     * (conferido na Fase 1); a ultima pode ser parcial. */
    f->total_bytes = (int64_t)baixo * VIDEO_BYTES_POR_CHAVE + item.tamanhoDados;
    f->total_quadros = (long)(f->total_bytes / VIDEO_TAM_QUADRO);
    if (f->total_quadros == 0) {
        definir_erro(f, "a arvore tem menos bytes que um quadro");
        return false;
    }
    return true;
}

FonteVideo *fonte_abrir(const char *dados, const char *raiz, FonteBusca busca,
                        size_t cache_bytes, char *erro, size_t tam_erro)
{
    FonteVideo *f = calloc(1, sizeof *f);
    if (!f) {
        if (erro) snprintf(erro, tam_erro, "sem memoria");
        return NULL;
    }
    if (!bmais_abrir_leitura(&f->arvore, dados, raiz)) {
        if (erro) snprintf(erro, tam_erro, "nao foi possivel abrir '%s' / '%s': %s",
                           dados, raiz, strerror(errno));
        free(f);
        return NULL;
    }
    if (busca == FONTE_BUSCA_CACHE) {
        f->cache = bmais_cache_criar(cache_bytes);
        if (!f->cache) {
            if (erro) snprintf(erro, tam_erro, "sem memoria para o cache de nos");
            fonte_fechar(f);
            return NULL;
        }
    }
    if (!descobrir_tamanho(f)) {
        if (erro) snprintf(erro, tam_erro, "%s", f->erro);
        fonte_fechar(f);
        return NULL;
    }
    f->est.buscas = 0; /* as buscas de descoberta nao contam como leitura de quadro */
    return f;
}

void fonte_fechar(FonteVideo *f)
{
    if (!f)
        return;
    bmais_cache_destruir(f->cache);
    bmais_fechar(&f->arvore);
    free(f);
}

long fonte_total_quadros(const FonteVideo *f) { return f->total_quadros; }
int fonte_total_chaves(const FonteVideo *f) { return f->total_chaves; }
const char *fonte_erro(const FonteVideo *f) { return f->erro; }

int ler_quadro(FonteVideo *f, long n, uint8_t *destino)
{
    if (n < 0 || n >= f->total_quadros) {
        definir_erro(f, "quadro %ld fora do intervalo 0..%ld", n, f->total_quadros - 1);
        return -1;
    }
    double t0 = util_agora();
    IntervaloQuadro iq = video_intervalo_do_quadro(n);
    uint8_t *p = destino;
    tItem item;
    bool erro;

    for (int k = iq.chave_inicial; k <= iq.chave_final; k++) {
        if (!buscar(f, k, &item, &erro)) {
            definir_erro(f, erro ? "erro de leitura na chave %d" : "chave %d inexistente", k);
            return -1;
        }
        /* Fatia da chave k que pertence ao quadro: na primeira chave comeca
         * em desloc_inicial; na ultima termina em bytes_finais; nas do meio
         * e a chave inteira. Neste video desloc_inicial = 0 e
         * bytes_finais = 1024 sempre, mas o caso geral fica tratado. */
        int de = (k == iq.chave_inicial) ? iq.desloc_inicial : 0;
        int ate = (k == iq.chave_final) ? iq.bytes_finais : VIDEO_BYTES_POR_CHAVE;
        if (item.tamanhoDados < ate) {
            definir_erro(f, "chave %d tem so %d bytes (esperado %d)", k, item.tamanhoDados, ate);
            return -1;
        }
        memcpy(p, item.dados + de, (size_t)(ate - de));
        p += ate - de;
    }

    f->est.quadros_lidos++;
    f->est.segundos_leitura += util_agora() - t0;
    return 0;
}

void fonte_estatisticas(const FonteVideo *f, FonteEstat *e)
{
    *e = f->est;
    e->tem_cache = f->cache != NULL;
    if (f->cache)
        bmais_cache_estatisticas(f->cache, &e->cache);
    else
        memset(&e->cache, 0, sizeof e->cache);
}

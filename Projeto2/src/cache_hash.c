/*
 * cache_hash.c — Implementacao da tabela hash com LRU (ver cache_hash.h).
 *
 * Cada entrada participa de DUAS listas ao mesmo tempo:
 *   1. a lista do seu balde (simplesmente encadeada, campo prox_balde), que
 *      resolve colisoes por encadeamento separado;
 *   2. a lista de uso (duplamente encadeada, campos ant/prox), que ordena as
 *      entradas da mais recente (c->recente) para a menos recente (c->antiga).
 *
 * A hash da acesso O(1) a uma entrada pela chave; a lista dupla permite, em
 * O(1), tirar uma entrada do meio (porque ela conhece o anterior) e coloca-la
 * na frente, ou remover a ultima. E essa combinacao que da LRU em O(1).
 */
#include "cache_hash.h"

#include <stdlib.h>

typedef struct Entrada {
    uint64_t chave;
    void *valor;
    size_t tamanho;
    struct Entrada *prox_balde;   /* proxima entrada no mesmo balde */
    struct Entrada *ant;          /* vizinho mais recente na lista LRU */
    struct Entrada *prox;         /* vizinho menos recente na lista LRU */
} Entrada;

struct CacheHash {
    Entrada **baldes;
    size_t n_baldes;              /* sempre potencia de 2 */
    unsigned bits;                /* n_baldes = 2^bits */
    Entrada *recente;             /* cabeca da lista LRU */
    Entrada *antiga;              /* cauda da lista LRU (proxima a sair) */
    CacheLiberar liberar;
    void *ctx;
    CacheEstatisticas est;
};

/* Fator de carga maximo = entradas / baldes. Com encadeamento separado o
 * custo medio de uma busca e ~1 + alfa/2; 0,75 mantem as listas curtissimas
 * sem desperdicar muita memoria em baldes vazios. */
#define CARGA_MAX_NUM 3
#define CARGA_MAX_DEN 4

/*
 * Dispersao multiplicativa de Fibonacci: multiplica a chave por 2^64/phi
 * (phi = razao aurea) e pega os "bits" bits MAIS ALTOS do produto.
 *
 * Por que essa: nossas chaves sao inteiros sequenciais ou com passo fixo
 * (numeros de no, numeros de quadro). A multiplicacao espalha os bits da
 * chave inteira para o topo da palavra, de forma que chaves vizinhas caem
 * em baldes distantes, e o uso dos bits altos evita a fraqueza de "k mod 2^b"
 * (que olha so os bits baixos e colide em chaves de passo 2^j). Custa uma
 * multiplicacao e um deslocamento, e funciona com tabela de tamanho 2^b.
 */
static size_t dispersar(const CacheHash *c, uint64_t chave)
{
    return (size_t)((chave * UINT64_C(11400714819323198485)) >> (64 - c->bits));
}

/* ---- Lista LRU ---- */

static void lru_desligar(CacheHash *c, Entrada *e)
{
    if (e->ant) e->ant->prox = e->prox; else c->recente = e->prox;
    if (e->prox) e->prox->ant = e->ant; else c->antiga = e->ant;
    e->ant = e->prox = NULL;
}

static void lru_na_frente(CacheHash *c, Entrada *e)
{
    e->ant = NULL;
    e->prox = c->recente;
    if (c->recente) c->recente->ant = e; else c->antiga = e;
    c->recente = e;
}

/* ---- Baldes ---- */

/* Tira "e" da lista do seu balde. Precisa percorrer o balde para achar o
 * anterior, mas a lista tem em media < 1 elemento alem de "e". */
static void balde_desligar(CacheHash *c, Entrada *e)
{
    Entrada **p = &c->baldes[dispersar(c, e->chave)];
    while (*p != e)
        p = &(*p)->prox_balde;
    *p = e->prox_balde;
}

static void remover_entrada(CacheHash *c, Entrada *e)
{
    balde_desligar(c, e);
    lru_desligar(c, e);
    c->est.entradas--;
    c->est.bytes_usados -= e->tamanho;
    if (c->liberar)
        c->liberar(e->valor, c->ctx);
    free(e);
}

/* Dobra o vetor de baldes e redistribui as entradas: a posicao depende de
 * n_baldes, entao todas precisam ser recalculadas. A ordem LRU nao muda. */
static void redimensionar(CacheHash *c)
{
    unsigned bits = c->bits + 1;
    size_t n = (size_t)1 << bits;
    Entrada **novos = calloc(n, sizeof *novos);
    if (!novos)
        return; /* sem memoria: segue com o vetor atual, so fica mais lento */

    Entrada **antigos = c->baldes;
    size_t n_antigos = c->n_baldes;
    c->baldes = novos;
    c->n_baldes = n;
    c->bits = bits;
    for (size_t i = 0; i < n_antigos; i++) {
        Entrada *e = antigos[i];
        while (e) {
            Entrada *seguinte = e->prox_balde;
            size_t j = dispersar(c, e->chave);
            e->prox_balde = novos[j];
            novos[j] = e;
            e = seguinte;
        }
    }
    free(antigos);
    c->est.redimensionamentos++;
}

/* ---- Interface publica ---- */

CacheHash *cache_criar(size_t capacidade_bytes, size_t baldes_iniciais,
                       CacheLiberar liberar, void *ctx)
{
    CacheHash *c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    c->bits = 4;
    while (((size_t)1 << c->bits) < baldes_iniciais && c->bits < 40)
        c->bits++;
    c->n_baldes = (size_t)1 << c->bits;
    c->baldes = calloc(c->n_baldes, sizeof *c->baldes);
    if (!c->baldes) {
        free(c);
        return NULL;
    }
    c->liberar = liberar;
    c->ctx = ctx;
    c->est.capacidade_bytes = capacidade_bytes;
    return c;
}

void cache_limpar(CacheHash *c)
{
    while (c->antiga)
        remover_entrada(c, c->antiga);
}

void cache_destruir(CacheHash *c)
{
    if (!c)
        return;
    cache_limpar(c);
    free(c->baldes);
    free(c);
}

static Entrada *procurar(const CacheHash *c, uint64_t chave)
{
    Entrada *e = c->baldes[dispersar(c, chave)];
    while (e && e->chave != chave)
        e = e->prox_balde;
    return e;
}

bool cache_contem(const CacheHash *c, uint64_t chave)
{
    return procurar(c, chave) != NULL;
}

void *cache_obter(CacheHash *c, uint64_t chave)
{
    Entrada *e = procurar(c, chave);
    if (!e) {
        c->est.faltas++;
        return NULL;
    }
    c->est.acertos++;
    if (e != c->recente) {      /* "usar" = passar para a frente da fila */
        lru_desligar(c, e);
        lru_na_frente(c, e);
    }
    return e->valor;
}

bool cache_inserir(CacheHash *c, uint64_t chave, void *valor, size_t tamanho)
{
    if (tamanho > c->est.capacidade_bytes)
        return false;

    Entrada *velha = procurar(c, chave);
    if (velha)
        remover_entrada(c, velha);

    /* Expulsa as menos recentemente usadas ate o novo valor caber. */
    while (c->antiga && c->est.bytes_usados + tamanho > c->est.capacidade_bytes) {
        remover_entrada(c, c->antiga);
        c->est.remocoes_lru++;
    }

    Entrada *e = malloc(sizeof *e);
    if (!e)
        return false;
    e->chave = chave;
    e->valor = valor;
    e->tamanho = tamanho;

    size_t i = dispersar(c, chave);
    if (c->baldes[i])
        c->est.colisoes++;
    e->prox_balde = c->baldes[i];
    c->baldes[i] = e;
    lru_na_frente(c, e);

    c->est.entradas++;
    c->est.insercoes++;
    c->est.bytes_usados += tamanho;

    if (c->est.entradas * CARGA_MAX_DEN > c->n_baldes * CARGA_MAX_NUM)
        redimensionar(c);
    return true;
}

void cache_estatisticas(const CacheHash *c, CacheEstatisticas *e)
{
    *e = c->est;
    e->baldes = c->n_baldes;
    e->maior_cadeia = 0;
    for (size_t i = 0; i < c->n_baldes; i++) {
        size_t n = 0;
        for (const Entrada *x = c->baldes[i]; x; x = x->prox_balde)
            n++;
        if (n > e->maior_cadeia)
            e->maior_cadeia = n;
    }
}

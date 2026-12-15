/*
 * leitor.c — Implementacao da leitura antecipada (ver leitor.h).
 *
 * Fila circular de N slots: a posicao p usa o slot p % N. Cada slot passa
 * pelos estados
 *
 *     LIVRE --(trabalhadora reserva)--> MONTANDO --(quadro pronto)--> PRONTO
 *       ^                                                               |
 *       +---------(consumidor terminou de copiar)<-- COPIANDO <---------+
 *
 * e volta a LIVRE direto se ficar obsoleto (outra geracao ou posicao que o
 * consumidor ja deixou para tras). Todo acesso ao estado compartilhado e
 * feito com o mutex; a montagem (lenta) e a copia de 12 MB acontecem FORA
 * dele, porque o slot reservado (MONTANDO/COPIANDO) pertence a uma so thread.
 *
 * "geracao" muda a cada leitor_reiniciar (pulo, inversao...). Uma
 * trabalhadora que termina um quadro de uma geracao antiga simplesmente o
 * descarta: assim nunca e preciso interromper uma montagem no meio.
 */
#include "leitor.h"

#include "util.h"
#include "video.h"

#include <SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { SLOT_LIVRE, SLOT_MONTANDO, SLOT_PRONTO, SLOT_COPIANDO } EstadoSlot;

typedef struct {
    EstadoSlot estado;
    uint64_t geracao;
    int64_t posicao;
    long quadro;
    uint8_t *dados;              /* VIDEO_TAM_QUADRO bytes */
} Slot;

/* Buffers de quadro expulsos do cache ficam guardados para reuso: alocar e
 * liberar 12 MB a cada expulsao custaria chamadas ao sistema e ~3000 faltas
 * de pagina por quadro. */
#define POOL_MAX 4

typedef struct {
    struct Leitor *L;
    FonteVideo *fonte;           /* exclusiva desta thread */
    Filtros *filtros;            /* buffers auxiliares dos filtros desta thread */
    uint8_t *bruto;              /* quadro original quando ha filtro a aplicar */
    SDL_Thread *thread;
    FonteEstat est;              /* copia publicada sob o mutex */
} Trabalhadora;

struct Leitor {
    SDL_mutex *mtx;
    SDL_cond *cond;
    Slot *slots;
    int n_slots;
    Trabalhadora *trab;
    int n_trab;
    long total;
    uint32_t evento;

    /* Sequencia atual */
    bool ativo;
    uint64_t geracao;
    Sequencia seq;
    int64_t ultima_pos;          /* -1 = infinita (loop) */
    int64_t prox_pos;            /* proxima posicao a ser reservada */
    int64_t base;                /* posicoes < base nao interessam mais */
    int64_t alvo;
    double taxa;                 /* posicoes por segundo */

    bool sair;
    bool falhou;
    char msg[256];

    uint64_t montados, pulados, descartados;
    double soma_s, max_s;

    /* Cache de quadros: hash LRU (chave = numero do quadro), com mutex
     * proprio para nao bloquear a fila durante as copias de 12 MB. */
    SDL_mutex *cq_mtx;
    CacheHash *cq;
    uint8_t *pool[POOL_MAX];
    int n_pool;
    bool destruindo;          /* em leitor_destruir: devolver_buffer so libera */
    AjusteImagem ajuste;      /* filtro atual (lido pelas trabalhadoras sob o mutex) */
    uint64_t filtrados;
    double soma_filtro_s;
    uint64_t obtidos_cache, obtidos_arvore;
    double soma_cache_s, soma_arvore_s;
};

/* ---- Cache de quadros ---- */

/* Chamada pela tabela hash ao expulsar um quadro (com cq_mtx travado). */
static void devolver_buffer(void *valor, void *ctx)
{
    Leitor *L = ctx;
    if (!L->destruindo && L->n_pool < POOL_MAX)
        L->pool[L->n_pool++] = valor;
    else
        free(valor);
}

/* Copia o quadro do cache para "destino", se estiver la. A copia e feita
 * com a trava: sem ela, outra thread poderia expulsar (e reaproveitar) o
 * buffer no meio da copia. */
static bool cache_quadros_copiar(Leitor *L, long quadro, uint8_t *destino)
{
    if (!L->cq)
        return false;
    SDL_LockMutex(L->cq_mtx);
    uint8_t *b = cache_obter(L->cq, (uint64_t)quadro);
    if (b)
        memcpy(destino, b, VIDEO_TAM_QUADRO);
    SDL_UnlockMutex(L->cq_mtx);
    return b != NULL;
}

/* Guarda uma copia do quadro recem-montado. A copia para o buffer novo e
 * feita sem trava (o buffer ainda e so desta thread); so a insercao na
 * hash, que pode expulsar o quadro menos recente, e protegida. */
static void cache_quadros_guardar(Leitor *L, long quadro, const uint8_t *origem)
{
    if (!L->cq)
        return;
    SDL_LockMutex(L->cq_mtx);
    uint8_t *b = L->n_pool > 0 ? L->pool[--L->n_pool] : NULL;
    SDL_UnlockMutex(L->cq_mtx);
    if (!b && !(b = malloc(VIDEO_TAM_QUADRO)))
        return;   /* sem memoria: simplesmente nao guarda */
    memcpy(b, origem, VIDEO_TAM_QUADRO);

    SDL_LockMutex(L->cq_mtx);
    if (!cache_inserir(L->cq, (uint64_t)quadro, b, VIDEO_TAM_QUADRO))
        devolver_buffer(b, L);
    SDL_UnlockMutex(L->cq_mtx);
}

void leitor_quadros_em_cache(Leitor *L, uint8_t *marcas, long total)
{
    if (!L->cq) {
        memset(marcas, 0, (size_t)total);
        return;
    }
    SDL_LockMutex(L->cq_mtx);
    for (long q = 0; q < total; q++)
        marcas[q] = cache_contem(L->cq, (uint64_t)q);
    SDL_UnlockMutex(L->cq_mtx);
}

long leitor_total_quadros(const Leitor *L) { return L->total; }

/* Slot reaproveitavel? PRONTO obsoleto conta como livre. */
static bool slot_disponivel(Leitor *L, Slot *s)
{
    if (s->estado == SLOT_LIVRE)
        return true;
    if (s->estado == SLOT_PRONTO && (s->geracao != L->geracao || s->posicao < L->base)) {
        s->estado = SLOT_LIVRE;
        L->descartados++;
        return true;
    }
    return false;
}

/* ---- Thread trabalhadora ---- */

static int trabalhar(void *arg)
{
    Trabalhadora *t = arg;
    Leitor *L = t->L;

    SDL_LockMutex(L->mtx);
    for (;;) {
        if (L->sair)
            break;
        if (!L->ativo || L->falhou) {
            SDL_CondWait(L->cond, L->mtx);
            continue;
        }

        /* Atrasada em relacao ao relogio? Pula direto para a posicao que
         * deve estar na tela quando a montagem terminar (alvo + tempo medio
         * de montagem x ritmo), em vez de montar quadros que ja passaram. */
        if (L->prox_pos < L->alvo) {
            double media = L->montados ? L->soma_s / (double)L->montados : 0.0;
            int64_t adiant = (int64_t)ceil(media * L->taxa);
            if (adiant > L->n_slots / 2)
                adiant = L->n_slots / 2;
            L->pulados += (uint64_t)(L->alvo + adiant - L->prox_pos);
            L->prox_pos = L->alvo + adiant;
        }
        if (L->prox_pos < L->base)
            L->prox_pos = L->base;

        int64_t ref = L->alvo > L->base ? L->alvo : L->base;
        bool fim = L->ultima_pos >= 0 && L->prox_pos > L->ultima_pos;
        Slot *s = &L->slots[L->prox_pos % L->n_slots];
        if (fim || L->prox_pos >= ref + L->n_slots || !slot_disponivel(L, s)) {
            SDL_CondWait(L->cond, L->mtx);   /* nada a fazer: espera mudar algo */
            continue;
        }

        int64_t pos = L->prox_pos++;
        uint64_t ger = L->geracao;
        long quadro = sequencia_quadro(&L->seq, pos);
        s->estado = SLOT_MONTANDO;
        s->geracao = ger;
        s->posicao = pos;
        s->quadro = quadro;
        AjusteImagem aj = L->ajuste;
        bool filtrar = ajuste_ativo(&aj);
        SDL_UnlockMutex(L->mtx);

        /* Parte lenta, sem a trava da fila: primeiro o cache de quadros;
         * se nao estiver la, 12.150 buscas na arvore (e guarda no cache). */
        /* Com filtro, o quadro original vai para t->bruto e o filtro
         * escreve o resultado no slot; sem filtro, direto no slot. */
        uint8_t *destino = filtrar ? t->bruto : s->dados;
        double t0 = util_agora();
        int rc = 0;
        bool do_cache = cache_quadros_copiar(L, quadro, destino);
        if (!do_cache) {
            rc = ler_quadro(t->fonte, quadro, destino);
            if (rc == 0)
                cache_quadros_guardar(L, quadro, destino);
        }
        double dt = util_agora() - t0;
        double dt_filtro = 0;
        if (rc == 0 && filtrar) {
            double tf = util_agora();
            filtros_aplicar(t->filtros, &aj, t->bruto, s->dados);
            dt_filtro = util_agora() - tf;
        }

        SDL_LockMutex(L->mtx);
        fonte_estatisticas(t->fonte, &t->est);
        if (rc == 0 && filtrar) {
            L->filtrados++;
            L->soma_filtro_s += dt_filtro;
        }
        if (rc == 0 && do_cache) {
            L->obtidos_cache++;
            L->soma_cache_s += dt;
        } else if (rc == 0) {
            L->obtidos_arvore++;
            L->soma_arvore_s += dt;
        }
        if (rc != 0) {
            L->falhou = true;
            snprintf(L->msg, sizeof L->msg, "quadro %ld: %s", quadro, fonte_erro(t->fonte));
            s->estado = SLOT_LIVRE;
        } else {
            L->montados++;
            L->soma_s += dt;
            if (dt > L->max_s)
                L->max_s = dt;
            if (ger != L->geracao || pos < L->base) {
                s->estado = SLOT_LIVRE;          /* ficou obsoleto enquanto montava */
                L->descartados++;
            } else {
                s->estado = SLOT_PRONTO;
                if (L->evento) {
                    SDL_Event ev;
                    SDL_zero(ev);
                    ev.type = L->evento;
                    SDL_PushEvent(&ev);          /* acorda a thread principal */
                }
            }
        }
        SDL_CondBroadcast(L->cond);
    }
    SDL_UnlockMutex(L->mtx);
    return 0;
}

/* ---- Interface publica ---- */

Leitor *leitor_criar(const LeitorConfig *cfg, char *erro, size_t tam_erro)
{
    int nt = cfg->trabalhadoras < 1 ? 1 : cfg->trabalhadoras > 8 ? 8 : cfg->trabalhadoras;
    int ns = cfg->slots < nt + 2 ? nt + 2 : cfg->slots;

    Leitor *L = calloc(1, sizeof *L);
    if (!L) {
        snprintf(erro, tam_erro, "sem memoria");
        return NULL;
    }
    L->n_trab = nt;
    L->n_slots = ns;
    L->evento = cfg->evento_pronto;
    L->mtx = SDL_CreateMutex();
    L->cond = SDL_CreateCond();
    L->slots = calloc((size_t)ns, sizeof *L->slots);
    L->trab = calloc((size_t)nt, sizeof *L->trab);
    if (!L->mtx || !L->cond || !L->slots || !L->trab) {
        snprintf(erro, tam_erro, "falha ao criar mutex/cond ou sem memoria");
        leitor_destruir(L);
        return NULL;
    }
    if (cfg->cache_quadros_bytes >= (size_t)VIDEO_TAM_QUADRO) {
        /* 16 baldes iniciais de proposito: com 30 quadros a tabela se
         * redimensiona duas vezes (16 -> 32 -> 64), o que aparece nas
         * estatisticas e ilustra o fator de carga. */
        L->cq_mtx = SDL_CreateMutex();
        L->cq = cache_criar(cfg->cache_quadros_bytes, 16, devolver_buffer, L);
        if (!L->cq_mtx || !L->cq) {
            snprintf(erro, tam_erro, "falha ao criar o cache de quadros");
            leitor_destruir(L);
            return NULL;
        }
    }
    for (int i = 0; i < ns; i++) {
        L->slots[i].dados = malloc(VIDEO_TAM_QUADRO);
        if (!L->slots[i].dados) {
            snprintf(erro, tam_erro, "sem memoria para %d quadros (%.0f MB)", ns,
                     ns * (double)VIDEO_TAM_QUADRO / 1048576.0);
            leitor_destruir(L);
            return NULL;
        }
    }
    L->ajuste = ajuste_neutro();
    for (int i = 0; i < nt; i++) {
        L->trab[i].L = L;
        L->trab[i].filtros = filtros_criar(VIDEO_LARGURA, VIDEO_ALTURA);
        L->trab[i].bruto = malloc(VIDEO_TAM_QUADRO);
        if (!L->trab[i].filtros || !L->trab[i].bruto) {
            snprintf(erro, tam_erro, "sem memoria para os filtros");
            leitor_destruir(L);
            return NULL;
        }
        L->trab[i].fonte = fonte_abrir(cfg->dados, cfg->raiz, cfg->busca,
                                       cfg->cache_nos_bytes, erro, tam_erro);
        if (!L->trab[i].fonte) {
            leitor_destruir(L);
            return NULL;
        }
    }
    L->total = fonte_total_quadros(L->trab[0].fonte);
    for (int i = 0; i < nt; i++) {
        char nome[32];
        snprintf(nome, sizeof nome, "leitor-%d", i);
        L->trab[i].thread = SDL_CreateThread(trabalhar, nome, &L->trab[i]);
        if (!L->trab[i].thread) {
            snprintf(erro, tam_erro, "SDL_CreateThread falhou: %s", SDL_GetError());
            leitor_destruir(L);
            return NULL;
        }
    }
    return L;
}

void leitor_destruir(Leitor *L)
{
    if (!L)
        return;
    if (L->mtx) {
        SDL_LockMutex(L->mtx);
        L->sair = true;
        if (L->cond)
            SDL_CondBroadcast(L->cond);
        SDL_UnlockMutex(L->mtx);
    }
    for (int i = 0; L->trab && i < L->n_trab; i++) {
        if (L->trab[i].thread)
            SDL_WaitThread(L->trab[i].thread, NULL);
        fonte_fechar(L->trab[i].fonte);
        filtros_destruir(L->trab[i].filtros);
        free(L->trab[i].bruto);
    }
    for (int i = 0; L->slots && i < L->n_slots; i++)
        free(L->slots[i].dados);
    if (L->cq) {
        L->destruindo = true;          /* quadros do cache sao liberados, nao vao ao pool */
        cache_destruir(L->cq);
    }
    for (int i = 0; i < L->n_pool; i++)
        free(L->pool[i]);
    if (L->cq_mtx) SDL_DestroyMutex(L->cq_mtx);
    free(L->slots);
    free(L->trab);
    if (L->cond) SDL_DestroyCond(L->cond);
    if (L->mtx) SDL_DestroyMutex(L->mtx);
    free(L);
}

void leitor_reiniciar(Leitor *L, const Sequencia *seq)
{
    SDL_LockMutex(L->mtx);
    L->geracao++;
    L->ativo = true;
    L->seq = *seq;
    L->ultima_pos = sequencia_ultima_posicao(seq);
    L->prox_pos = 0;
    L->base = 0;
    L->alvo = 0;
    for (int i = 0; i < L->n_slots; i++)
        if (L->slots[i].estado == SLOT_PRONTO)
            L->slots[i].estado = SLOT_LIVRE;   /* MONTANDO: a dona descarta ao terminar */
    SDL_CondBroadcast(L->cond);
    SDL_UnlockMutex(L->mtx);
}

void leitor_definir_alvo(Leitor *L, int64_t alvo, double taxa)
{
    SDL_LockMutex(L->mtx);
    if (alvo != L->alvo || taxa != L->taxa) {
        L->alvo = alvo;
        L->taxa = taxa;
        SDL_CondBroadcast(L->cond);
    }
    SDL_UnlockMutex(L->mtx);
}

bool leitor_obter(Leitor *L, int64_t ultima, int64_t alvo, uint8_t *destino,
                  long *quadro, int64_t *posicao)
{
    SDL_LockMutex(L->mtx);
    Slot *melhor = NULL;
    for (int i = 0; i < L->n_slots; i++) {
        Slot *s = &L->slots[i];
        if (s->estado == SLOT_PRONTO && s->geracao == L->geracao
            && s->posicao > ultima && s->posicao <= alvo
            && (!melhor || s->posicao > melhor->posicao))
            melhor = s;
    }
    if (!melhor) {
        SDL_UnlockMutex(L->mtx);
        return false;
    }
    /* Prontos mais antigos que o escolhido nunca serao exibidos. */
    for (int i = 0; i < L->n_slots; i++) {
        Slot *s = &L->slots[i];
        if (s->estado == SLOT_PRONTO && s != melhor
            && (s->geracao != L->geracao || s->posicao < melhor->posicao)) {
            s->estado = SLOT_LIVRE;
            L->descartados++;
        }
    }
    melhor->estado = SLOT_COPIANDO;
    L->base = melhor->posicao + 1;
    *quadro = melhor->quadro;
    *posicao = melhor->posicao;
    SDL_UnlockMutex(L->mtx);

    memcpy(destino, melhor->dados, VIDEO_TAM_QUADRO);   /* fora da trava */

    SDL_LockMutex(L->mtx);
    melhor->estado = SLOT_LIVRE;
    SDL_CondBroadcast(L->cond);
    SDL_UnlockMutex(L->mtx);
    return true;
}

void leitor_definir_ajuste(Leitor *L, const AjusteImagem *a)
{
    SDL_LockMutex(L->mtx);
    L->ajuste = *a;
    SDL_UnlockMutex(L->mtx);
}

bool leitor_falhou(Leitor *L, char *msg, size_t tam)
{
    SDL_LockMutex(L->mtx);
    bool f = L->falhou;
    if (f && msg)
        snprintf(msg, tam, "%s", L->msg);
    SDL_UnlockMutex(L->mtx);
    return f;
}

static void somar_hash(CacheEstatisticas *a, const CacheEstatisticas *b)
{
    a->acertos += b->acertos;
    a->faltas += b->faltas;
    a->insercoes += b->insercoes;
    a->remocoes_lru += b->remocoes_lru;
    a->colisoes += b->colisoes;
    a->redimensionamentos += b->redimensionamentos;
    a->entradas += b->entradas;
    a->baldes += b->baldes;
    a->bytes_usados += b->bytes_usados;
    a->capacidade_bytes += b->capacidade_bytes;
    if (b->maior_cadeia > a->maior_cadeia)
        a->maior_cadeia = b->maior_cadeia;
}

void leitor_estatisticas(Leitor *L, LeitorEstat *e)
{
    memset(e, 0, sizeof *e);
    SDL_LockMutex(L->mtx);
    e->montados = L->montados;
    e->pulados = L->pulados;
    e->descartados = L->descartados;
    e->ms_medio = L->montados ? 1e3 * L->soma_s / (double)L->montados : 0.0;
    e->ms_maximo = 1e3 * L->max_s;
    e->obtidos_cache = L->obtidos_cache;
    e->obtidos_arvore = L->obtidos_arvore;
    e->ms_cache = L->obtidos_cache ? 1e3 * L->soma_cache_s / (double)L->obtidos_cache : 0.0;
    e->ms_arvore = L->obtidos_arvore ? 1e3 * L->soma_arvore_s / (double)L->obtidos_arvore : 0.0;
    e->filtrados = L->filtrados;
    e->ms_filtro = L->filtrados ? 1e3 * L->soma_filtro_s / (double)L->filtrados : 0.0;
    for (int i = 0; i < L->n_trab; i++) {
        const FonteEstat *f = &L->trab[i].est;
        e->fonte.quadros_lidos += f->quadros_lidos;
        e->fonte.buscas += f->buscas;
        e->fonte.segundos_leitura += f->segundos_leitura;
        e->fonte.tem_cache = f->tem_cache;
        e->fonte.cache.nos_lidos_disco += f->cache.nos_lidos_disco;
        e->fonte.cache.bytes_lidos_disco += f->cache.bytes_lidos_disco;
        somar_hash(&e->fonte.cache.hash, &f->cache.hash);
    }
    SDL_UnlockMutex(L->mtx);

    if (L->cq) {
        SDL_LockMutex(L->cq_mtx);
        cache_estatisticas(L->cq, &e->quadros);
        SDL_UnlockMutex(L->cq_mtx);
        e->tem_cache_quadros = true;
    }
}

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

typedef struct {
    struct Leitor *L;
    FonteVideo *fonte;           /* exclusiva desta thread */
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
    long inicio;
    int passo;
    bool loop;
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
};

/* ---- Mapeamento posicao -> quadro ---- */

static long quadro_da_posicao(const Leitor *L, int64_t p)
{
    int64_t q = (int64_t)L->inicio + p * L->passo;
    if (L->loop)
        q = ((q % L->total) + L->total) % L->total;   /* modulo sempre >= 0 */
    return (long)q;
}

long leitor_quadro_da_posicao(const Leitor *L, int64_t p) { return quadro_da_posicao(L, p); }
int64_t leitor_ultima_posicao(const Leitor *L) { return L->ultima_pos; }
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
        long quadro = quadro_da_posicao(L, pos);
        s->estado = SLOT_MONTANDO;
        s->geracao = ger;
        s->posicao = pos;
        s->quadro = quadro;
        SDL_UnlockMutex(L->mtx);

        /* Parte lenta, sem trava: 12.150 buscas na arvore. */
        double t0 = util_agora();
        int rc = ler_quadro(t->fonte, quadro, s->dados);
        double dt = util_agora() - t0;

        SDL_LockMutex(L->mtx);
        fonte_estatisticas(t->fonte, &t->est);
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
    L->passo = 1;
    L->mtx = SDL_CreateMutex();
    L->cond = SDL_CreateCond();
    L->slots = calloc((size_t)ns, sizeof *L->slots);
    L->trab = calloc((size_t)nt, sizeof *L->trab);
    if (!L->mtx || !L->cond || !L->slots || !L->trab) {
        snprintf(erro, tam_erro, "falha ao criar mutex/cond ou sem memoria");
        leitor_destruir(L);
        return NULL;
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
    for (int i = 0; i < nt; i++) {
        L->trab[i].L = L;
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
    }
    for (int i = 0; L->slots && i < L->n_slots; i++)
        free(L->slots[i].dados);
    free(L->slots);
    free(L->trab);
    if (L->cond) SDL_DestroyCond(L->cond);
    if (L->mtx) SDL_DestroyMutex(L->mtx);
    free(L);
}

void leitor_reiniciar(Leitor *L, long inicio, int passo, bool loop)
{
    SDL_LockMutex(L->mtx);
    L->geracao++;
    L->ativo = true;
    L->inicio = inicio < 0 ? 0 : inicio >= L->total ? L->total - 1 : inicio;
    L->passo = passo == 0 ? 1 : passo;
    L->loop = loop;
    if (loop)
        L->ultima_pos = -1;
    else if (L->passo > 0)
        L->ultima_pos = (L->total - 1 - L->inicio) / L->passo;
    else
        L->ultima_pos = L->inicio / -L->passo;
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
}

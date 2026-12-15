/*
 * reproducao.c — Implementacao do estado de reproducao (ver reproducao.h).
 */
#include "reproducao.h"

#include <math.h>

/* ---- Sequencia ---- */

long sequencia_quadro(const Sequencia *s, int64_t pos)
{
    int64_t n = (int64_t)(s->hi - s->lo + 1);
    int64_t rel = (int64_t)(s->inicio - s->lo) + pos * s->passo;  /* deslocamento dentro de [lo, hi] */
    if (s->loop)
        rel = ((rel % n) + n) % n;   /* % de C pode dar negativo; isto da sempre 0..n-1 */
    return (long)(s->lo + rel);
}

int64_t sequencia_ultima_posicao(const Sequencia *s)
{
    if (s->loop)
        return -1;
    if (s->passo > 0)
        return (int64_t)(s->hi - s->inicio) / s->passo;
    return (int64_t)(s->inicio - s->lo) / -s->passo;
}

/* ---- Reproducao ---- */

const double REPRO_VELOCIDADES[REPRO_N_VELOCIDADES] = {0.25, 0.5, 1.0, 1.5, 2.0, 4.0};
#define IND_1X 2

bool repro_ab_ativo(const Reproducao *r)
{
    return r->marca_a >= 0 && r->marca_b >= 0;
}

static long limitar(long q, long lo, long hi)
{
    return q < lo ? lo : q > hi ? hi : q;
}

/*
 * Comeca uma sequencia nova a partir de "quadro", com as escolhas atuais do
 * usuario. Todo controle (pular, inverter, mudar velocidade...) termina aqui.
 */
static void recomecar(Reproducao *r, long quadro)
{
    /* Intervalo: o trecho A-B, se houver; senao o video inteiro. */
    r->seq.lo = 0;
    r->seq.hi = r->total - 1;
    if (repro_ab_ativo(r)) {
        r->seq.lo = r->marca_a < r->marca_b ? r->marca_a : r->marca_b;
        r->seq.hi = r->marca_a < r->marca_b ? r->marca_b : r->marca_a;
    }
    r->seq.loop = r->loop || repro_ab_ativo(r);   /* A-B sempre repete */

    /* Velocidade: para 2x e 4x anda 2 ou 4 quadros por posicao e mantem
     * 30 posicoes/s, assim as trabalhadoras so montam os quadros que vao
     * aparecer. Para 0,25x, 0,5x e 1,5x anda 1 quadro e muda o ritmo do
     * relogio (7,5, 15 ou 45 posicoes/s); a 1,5x o descarte por atraso
     * cuida do que nao der tempo de mostrar. */
    double v = REPRO_VELOCIDADES[r->ind_velocidade];
    int passo = 1;
    r->taxa = r->fps * v;
    if (v >= 2.0 && v == floor(v)) {
        passo = (int)v;
        r->taxa = r->fps;
    }
    r->seq.passo = r->direcao * passo;
    r->seq.inicio = limitar(quadro, r->seq.lo, r->seq.hi);

    r->aguardando = true;
    r->ultima = -1;
    r->no_fim = false;
    r->reiniciar_leitor = true;
}

/* Quadro de referencia para pulos relativos: se um pulo ainda esta
 * pendente (aguardando o quadro novo), parte do destino dele, e nao do
 * quadro que ainda esta na tela. Assim tres "." seguidos andam 3 quadros. */
static long quadro_referencia(const Reproducao *r)
{
    return r->aguardando ? r->seq.inicio : r->quadro_atual;
}

void repro_iniciar(Reproducao *r, long total, double fps)
{
    *r = (Reproducao){0};
    r->total = total;
    r->fps = fps;
    r->quadro_atual = 0;
    r->direcao = +1;
    r->ind_velocidade = IND_1X;
    r->loop = true;
    r->marca_a = r->marca_b = -1;
    recomecar(r, 0);
}

int64_t repro_alvo(const Reproducao *r, double agora)
{
    if (r->aguardando)
        return 0;
    if (r->pausado)
        return -1;
    return (int64_t)floor((agora - r->t0) * r->taxa);
}

void repro_quadro_recebido(Reproducao *r, int64_t pos, long quadro, double agora)
{
    if (r->aguardando) {
        r->aguardando = false;
        r->t0 = agora;                /* o relogio da sequencia comeca agora */
        if (r->pausado)
            r->inicio_pausa = agora;  /* pulo durante a pausa: continua pausado */
    } else {
        r->descartados += (uint64_t)(pos - r->ultima - 1);
    }
    r->ultima = pos;
    r->quadro_atual = quadro;
    r->exibidos++;

    int64_t ultima = sequencia_ultima_posicao(&r->seq);
    if (ultima >= 0 && pos >= ultima) {    /* fim de sequencia sem loop */
        r->no_fim = true;
        if (!r->pausado) {
            r->pausado = true;
            r->inicio_pausa = agora;
        }
    }
}

void repro_alternar_pausa(Reproducao *r, double agora)
{
    if (r->no_fim && r->pausado) {
        /* Terminou e o usuario pediu "play": recomeca do outro extremo. */
        recomecar(r, r->seq.passo > 0 ? r->seq.lo : r->seq.hi);
        r->pausado = false;
        return;
    }
    if (!r->pausado) {
        r->pausado = true;
        r->inicio_pausa = agora;
    } else {
        r->pausado = false;
        if (!r->aguardando)
            r->t0 += agora - r->inicio_pausa;  /* o tempo parado nao conta */
    }
}

void repro_ir_para(Reproducao *r, long quadro, double agora)
{
    (void)agora;
    quadro = limitar(quadro, 0, r->total - 1);
    if (repro_ab_ativo(r) && (quadro < r->seq.lo || quadro > r->seq.hi))
        r->marca_a = r->marca_b = -1;   /* pulou para fora do trecho: desfaz o A-B */
    recomecar(r, quadro);
}

void repro_avancar_segundos(Reproducao *r, double segundos, double agora)
{
    long delta = (long)lround(segundos * r->fps);
    repro_ir_para(r, quadro_referencia(r) + delta, agora);
}

void repro_passo_quadro(Reproducao *r, int delta, double agora)
{
    if (!r->pausado) {
        r->pausado = true;
        r->inicio_pausa = agora;
    }
    repro_ir_para(r, quadro_referencia(r) + delta, agora);
}

void repro_recarregar(Reproducao *r, double agora)
{
    (void)agora;
    recomecar(r, quadro_referencia(r));
}

void repro_inverter(Reproducao *r, double agora)
{
    (void)agora;
    r->direcao = -r->direcao;
    recomecar(r, quadro_referencia(r));
}

void repro_mudar_velocidade(Reproducao *r, int delta, double agora)
{
    (void)agora;
    int i = r->ind_velocidade + delta;
    if (i < 0 || i >= REPRO_N_VELOCIDADES)
        return;
    r->ind_velocidade = i;
    recomecar(r, quadro_referencia(r));
}

double repro_velocidade(const Reproducao *r)
{
    return REPRO_VELOCIDADES[r->ind_velocidade];
}

void repro_alternar_loop(Reproducao *r, double agora)
{
    (void)agora;
    r->loop = !r->loop;
    recomecar(r, quadro_referencia(r));
}

void repro_marcar_a(Reproducao *r, double agora)
{
    (void)agora;
    r->marca_a = quadro_referencia(r);
    if (repro_ab_ativo(r))
        recomecar(r, r->marca_a < r->marca_b ? r->marca_a : r->marca_b);
}

void repro_marcar_b(Reproducao *r, double agora)
{
    (void)agora;
    r->marca_b = quadro_referencia(r);
    if (repro_ab_ativo(r))
        recomecar(r, r->marca_a < r->marca_b ? r->marca_a : r->marca_b);
}

void repro_limpar_ab(Reproducao *r, double agora)
{
    (void)agora;
    bool estava = repro_ab_ativo(r);
    r->marca_a = r->marca_b = -1;
    if (estava)
        recomecar(r, quadro_referencia(r));
}

double repro_segundos(const Reproducao *r)
{
    return (double)r->quadro_atual / r->fps;
}

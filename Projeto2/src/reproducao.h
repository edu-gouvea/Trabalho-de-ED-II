/*
 * reproducao.h — Estado e regras da reproducao (pausa, posicao, relogio).
 *
 * Papel no projeto: concentra TODA a logica de "qual quadro mostrar e
 * quando", sem depender do SDL nem de threads. O player traduz teclas e
 * cliques em chamadas destas funcoes; o leitor recebe daqui a Sequencia a
 * montar. Por nao depender de nada externo, o modulo e testado em
 * tests/testes.c.
 *
 * Modelo: uma Sequencia diz que a posicao 0, 1, 2, ... corresponde aos
 * quadros inicio, inicio+passo, inicio+2*passo, ... dentro do intervalo
 * [lo, hi] (com volta ao outro extremo se loop). O relogio diz qual posicao
 * deveria estar na tela: floor((agora - t0) * taxa). Pular, mudar a direcao
 * ou a velocidade e simplesmente comecar uma Sequencia nova.
 */
#ifndef REPRODUCAO_H
#define REPRODUCAO_H

#include <stdbool.h>
#include <stdint.h>

/** Sequencia de quadros que o leitor deve montar. */
typedef struct {
    long inicio;   /**< quadro da posicao 0 */
    int passo;     /**< quadros avancados por posicao (negativo = para tras) */
    long lo, hi;   /**< intervalo permitido de quadros, inclusive */
    bool loop;     /**< ao sair de [lo, hi], volta pelo outro extremo */
} Sequencia;

/**
 * @brief Quadro correspondente a uma posicao da sequencia.
 * Com loop usa aritmetica modular em [lo, hi]; sem loop, a posicao deve ser
 * <= sequencia_ultima_posicao(). O(1).
 */
long sequencia_quadro(const Sequencia *s, int64_t pos);

/** Ultima posicao valida, ou -1 se a sequencia e infinita (loop). O(1). */
int64_t sequencia_ultima_posicao(const Sequencia *s);

/** Velocidades disponiveis (teclas + e -). */
#define REPRO_N_VELOCIDADES 6
extern const double REPRO_VELOCIDADES[REPRO_N_VELOCIDADES];

/** Estado completo da reproducao. Campos so devem ser alterados pelas funcoes repro_*. */
typedef struct {
    long total;            /**< quadros do video */
    double fps;            /**< taxa nominal (30) */

    /* Escolhas do usuario */
    bool pausado;
    int direcao;           /**< +1 para frente, -1 para tras */
    int ind_velocidade;    /**< indice em REPRO_VELOCIDADES */
    bool loop;             /**< recomecar ao chegar ao fim */
    long marca_a, marca_b; /**< trecho A-B (-1 = sem marca); com as duas, repete o trecho */

    /* Sequencia e relogio */
    Sequencia seq;
    double taxa;           /**< posicoes por segundo */
    bool aguardando;       /**< esperando a posicao 0 da sequencia nova */
    double t0;             /**< instante em que a posicao 0 apareceu */
    double inicio_pausa;
    int64_t ultima;        /**< ultima posicao exibida (-1 = nenhuma) */
    long quadro_atual;     /**< quadro na tela */
    bool no_fim;           /**< chegou ao fim de uma sequencia sem loop */
    bool reiniciar_leitor; /**< a Sequencia mudou: o player deve repassa-la ao leitor */

    uint64_t exibidos;
    uint64_t descartados;  /**< posicoes puladas por atraso */
} Reproducao;

/** Comeca do quadro 0, para frente, em loop, a fps quadros por segundo. */
void repro_iniciar(Reproducao *r, long total, double fps);

/**
 * @brief Posicao que deveria estar na tela agora, ou -1 se nenhum quadro
 *        novo e necessario (pausado). Aguardando uma sequencia nova,
 *        devolve 0 mesmo pausado: o primeiro quadro de um pulo sempre aparece.
 */
int64_t repro_alvo(const Reproducao *r, double agora);

/** Registra que a posicao "pos" (quadro "quadro") foi exibida. */
void repro_quadro_recebido(Reproducao *r, int64_t pos, long quadro, double agora);

/** Pausa ou continua. Continuar desloca t0 pelo tempo parado. */
void repro_alternar_pausa(Reproducao *r, double agora);

/** Pula para um quadro (limitado a [0, total-1]); mantem pausa/execucao. */
void repro_ir_para(Reproducao *r, long quadro, double agora);

/** Pula "segundos" para frente (positivo) ou para tras (negativo). */
void repro_avancar_segundos(Reproducao *r, double segundos, double agora);

/** Quadro a quadro: pausa (se preciso) e anda "delta" quadros. */
void repro_passo_quadro(Reproducao *r, int delta, double agora);

/** Recomeca no quadro atual com as mesmas escolhas (usado quando o
 *  processamento da imagem muda, ex.: filtro, para remontar o quadro). */
void repro_recarregar(Reproducao *r, double agora);

/** Inverte a direcao (tocar de tras para frente). */
void repro_inverter(Reproducao *r, double agora);

/** Muda a velocidade: delta = +1 (mais rapido) ou -1 (mais lento). */
void repro_mudar_velocidade(Reproducao *r, int delta, double agora);

/** Velocidade atual (0,25 a 4). */
double repro_velocidade(const Reproducao *r);

/** Liga/desliga o loop do video inteiro. */
void repro_alternar_loop(Reproducao *r, double agora);

/** Marca o inicio (A) ou o fim (B) do trecho a repetir no quadro atual. */
void repro_marcar_a(Reproducao *r, double agora);
void repro_marcar_b(Reproducao *r, double agora);

/** Remove as marcas A e B. */
void repro_limpar_ab(Reproducao *r, double agora);

/** true se ha trecho A-B ativo (as duas marcas). */
bool repro_ab_ativo(const Reproducao *r);

/** Tempo do quadro atual no video, em segundos. */
double repro_segundos(const Reproducao *r);

#endif

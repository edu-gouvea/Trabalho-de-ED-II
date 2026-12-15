/*
 * leitor.h — Leitura antecipada de quadros em threads (produtor/consumidor).
 *
 * Papel no projeto: separa "montar quadros" (lento: 12.150 buscas na arvore
 * e ate ~12 MB lidos do disco por quadro) de "exibir quadros" (thread
 * principal, SDL). Varias threads TRABALHADORAS montam, em paralelo, os
 * proximos quadros numa fila circular de slots; a thread principal so copia
 * o quadro pronto quando chega a hora de exibi-lo.
 *
 * Cada trabalhadora tem sua propria FonteVideo (proprio FILE* e proprio cache
 * de nos), entao as buscas na arvore nunca disputam trava entre si. Com o
 * arquivo maior que a RAM, o gargalo e o disco, e varias leituras
 * simultaneas aproveitam melhor um SSD NVMe do que uma so.
 *
 * Sequencia de reproducao: depois de leitor_reiniciar(inicio, passo, loop),
 * a "posicao" s = 0, 1, 2, ... corresponde ao quadro inicio + s*passo (com
 * volta ao inicio se loop). O consumidor pede pela posicao s, calculada a
 * partir do relogio; isso permite tocar para tras (passo = -1) e descartar
 * quadros atrasados com a mesma logica.
 */
#ifndef LEITOR_H
#define LEITOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "fonte_video.h"

typedef struct Leitor Leitor;

typedef struct {
    const char *dados;
    const char *raiz;
    FonteBusca busca;
    size_t cache_nos_bytes;   /**< orcamento do cache de nos de CADA trabalhadora */
    int trabalhadoras;        /**< threads de leitura (1..8) */
    int slots;                /**< quadros na fila circular (>= trabalhadoras + 1) */
    uint32_t evento_pronto;   /**< tipo de evento SDL enviado quando um quadro fica pronto (0 = nenhum) */
} LeitorConfig;

typedef struct {
    uint64_t montados;        /**< quadros montados e entregues a fila */
    uint64_t pulados;         /**< posicoes que as trabalhadoras nem montaram (atraso) */
    uint64_t descartados;     /**< prontos, mas obsoletos quando o consumidor chegou */
    double ms_medio;          /**< tempo medio para montar um quadro (por thread) */
    double ms_maximo;
    FonteEstat fonte;         /**< soma das estatisticas das fontes das trabalhadoras */
} LeitorEstat;

/**
 * @brief Abre uma FonteVideo por trabalhadora e inicia as threads, paradas
 *        ate o primeiro leitor_reiniciar().
 * @return o leitor, ou NULL (mensagem em "erro").
 */
Leitor *leitor_criar(const LeitorConfig *cfg, char *erro, size_t tam_erro);

/** Para as threads, espera que terminem e libera tudo. Aceita NULL. */
void leitor_destruir(Leitor *L);

/** Total de quadros do video. */
long leitor_total_quadros(const Leitor *L);

/**
 * @brief Recomeca a sequencia: posicao 0 = quadro "inicio", cada posicao
 *        seguinte anda "passo" quadros. Descarta tudo que estava na fila.
 */
void leitor_reiniciar(Leitor *L, long inicio, int passo, bool loop);

/**
 * @brief Informa em que posicao o consumidor esta e a que ritmo (posicoes
 *        por segundo). Trabalhadoras atrasadas pulam direto para perto do
 *        alvo, mirando no quadro que estara na tela quando terminarem.
 */
void leitor_definir_alvo(Leitor *L, int64_t alvo, double posicoes_por_segundo);

/**
 * @brief Entrega o quadro mais recente que ja esta pronto com posicao em
 *        (ultima, alvo]. Quadros prontos mais antigos sao descartados.
 * @param ultima  posicao do ultimo quadro exibido (-1 se nenhum).
 * @param destino buffer de VIDEO_TAM_QUADRO bytes.
 * @param quadro, posicao recebem o numero do quadro e a posicao entregues.
 * @return true se copiou um quadro; false se nenhum pronto no intervalo.
 */
bool leitor_obter(Leitor *L, int64_t ultima, int64_t alvo, uint8_t *destino,
                  long *quadro, int64_t *posicao);

/** Ultima posicao valida da sequencia atual (-1 se ha loop: infinita). */
int64_t leitor_ultima_posicao(const Leitor *L);

/** Quadro correspondente a uma posicao da sequencia atual. */
long leitor_quadro_da_posicao(const Leitor *L, int64_t posicao);

/** true se alguma trabalhadora falhou; copia a mensagem. */
bool leitor_falhou(Leitor *L, char *msg, size_t tam);

/** Copia as estatisticas acumuladas (thread-safe). */
void leitor_estatisticas(Leitor *L, LeitorEstat *e);

#endif

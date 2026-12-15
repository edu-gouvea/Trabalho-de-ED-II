/*
 * leitor.h — Leitura antecipada de quadros em threads (produtor/consumidor).
 *
 * Papel no projeto: separa "montar quadros" (lento: 12.150 buscas na arvore
 * e ate ~12 MB lidos do disco por quadro) de "exibir quadros" (thread
 * principal, SDL). Varias threads TRABALHADORAS montam, em paralelo, os
 * proximos quadros numa fila circular de slots; a thread principal so copia
 * o quadro pronto quando chega a hora de exibi-lo.
 *
 * CACHE DE QUADROS: antes de montar um quadro pela arvore, a trabalhadora
 * consulta uma tabela hash com LRU (cache_hash.c) cuja chave e o numero do
 * quadro e o valor e o quadro inteiro (12 MB). Retroceder, tocar ao
 * contrario e repetir um trecho em loop reaproveitam quadros ja montados
 * em ~3 ms, em vez de ~40-90 ms de buscas na arvore. O cache e
 * compartilhado pelas trabalhadoras e protegido por um mutex proprio.
 *
 * FILTROS: tambem sao aplicados pelas trabalhadoras, depois de obter o
 * quadro (o cache guarda sempre o quadro original). Assim o custo do filtro
 * (ate ~24 ms no desfoque) e dividido entre as threads, em paralelo, e nao
 * pesa na thread que desenha.
 *
 * Cada trabalhadora tem sua propria FonteVideo (proprio FILE* e proprio cache
 * de nos), entao as buscas na arvore nunca disputam trava entre si. Com o
 * arquivo maior que a RAM, o gargalo e o disco, e varias leituras
 * simultaneas aproveitam melhor um SSD NVMe do que uma so.
 *
 * Sequencia de reproducao: depois de leitor_reiniciar(seq), a "posicao"
 * s = 0, 1, 2, ... corresponde ao quadro sequencia_quadro(seq, s) (ver
 * reproducao.h). O consumidor pede pela posicao s, calculada a partir do
 * relogio; isso permite tocar para tras, em outra velocidade ou em loop A-B
 * e descartar quadros atrasados com a mesma logica.
 */
#ifndef LEITOR_H
#define LEITOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "filtros.h"
#include "fonte_video.h"
#include "reproducao.h"

typedef struct Leitor Leitor;

typedef struct {
    const char *dados;
    const char *raiz;
    FonteBusca busca;
    size_t cache_nos_bytes;   /**< orcamento do cache de nos de CADA trabalhadora */
    int trabalhadoras;        /**< threads de leitura (1..8) */
    int slots;                /**< quadros na fila circular (>= trabalhadoras + 1) */
    size_t cache_quadros_bytes; /**< orcamento do cache de quadros (0 = sem cache) */
    uint32_t evento_pronto;   /**< tipo de evento SDL enviado quando um quadro fica pronto (0 = nenhum) */
} LeitorConfig;

typedef struct {
    uint64_t montados;        /**< quadros montados e entregues a fila */
    uint64_t pulados;         /**< posicoes que as trabalhadoras nem montaram (atraso) */
    uint64_t descartados;     /**< prontos, mas obsoletos quando o consumidor chegou */
    double ms_medio;          /**< tempo medio para montar um quadro (por thread) */
    double ms_maximo;
    FonteEstat fonte;         /**< soma das estatisticas das fontes das trabalhadoras */

    bool tem_cache_quadros;
    CacheEstatisticas quadros;/**< tabela hash do cache de quadros */
    uint64_t obtidos_cache;   /**< quadros entregues pelo cache de quadros */
    uint64_t obtidos_arvore;  /**< quadros montados com buscas na arvore */
    double ms_cache;          /**< tempo medio para obter um quadro do cache */
    double ms_arvore;         /**< tempo medio para montar um quadro pela arvore */
    uint64_t filtrados;       /**< quadros que passaram por filtro */
    double ms_filtro;         /**< tempo medio do filtro por quadro */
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
 * @brief Recomeca a reproducao com uma nova sequencia de quadros (pulo,
 *        inversao, velocidade, loop...). Descarta tudo que estava na fila.
 */
void leitor_reiniciar(Leitor *L, const Sequencia *seq);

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

/**
 * @brief Marca quais quadros estao no cache de quadros (para desenhar na
 *        barra de progresso). marcas[q] = 1 se o quadro q esta no cache.
 *        Nao altera a ordem LRU. O(total).
 */
void leitor_quadros_em_cache(Leitor *L, uint8_t *marcas, long total);

/** Define o filtro/ajuste aplicado aos proximos quadros montados. Para que
 *  os quadros ja na fila tambem mudem, reinicie a sequencia em seguida. */
void leitor_definir_ajuste(Leitor *L, const AjusteImagem *a);

/** true se alguma trabalhadora falhou; copia a mensagem. */
bool leitor_falhou(Leitor *L, char *msg, size_t tam);

/** Copia as estatisticas acumuladas (thread-safe). */
void leitor_estatisticas(Leitor *L, LeitorEstat *e);

#endif

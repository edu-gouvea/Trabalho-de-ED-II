/*
 * fonte_video.h — "Fonte de quadros": entrega quadros do video lendo os bytes
 * DIRETAMENTE da arvore B+, pela funcao de busca.
 *
 * Papel no projeto: e a fronteira entre a arvore e o player. O player so
 * conhece "quadros"; quem traduz "quadro n" em "chaves k0..k1" (video.h) e
 * chama a busca da arvore para cada chave e este modulo. O arquivo
 * recuperado na Fase 1 nunca e usado aqui.
 *
 * Duas estrategias de busca, escolhidas na abertura:
 *   - FONTE_BUSCA_CACHE: bmais_buscar_cache (cache LRU de nos, padrao);
 *   - FONTE_BUSCA_ORIGINAL: bmais_buscar exatamente como fornecida
 *     (le 4 nos inteiros do disco por chave; ~3 quadros/s). Serve para
 *     demonstrar e medir o ganho do cache.
 *
 * Nao e thread-safe: cada FonteVideo deve ser usada por uma unica thread.
 */
#ifndef FONTE_VIDEO_H
#define FONTE_VIDEO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "bmais.h"

typedef enum { FONTE_BUSCA_CACHE, FONTE_BUSCA_ORIGINAL } FonteBusca;

typedef struct FonteVideo FonteVideo;

/** Medidas acumuladas pela fonte. */
typedef struct {
    uint64_t quadros_lidos;      /**< chamadas bem-sucedidas de ler_quadro */
    uint64_t buscas;             /**< chamadas da funcao de busca da arvore */
    double segundos_leitura;     /**< tempo total gasto em ler_quadro */
    bool tem_cache;              /**< false no modo original */
    BMaisCacheEstat cache;       /**< valido se tem_cache */
} FonteEstat;

/**
 * @brief Abre a arvore (somente leitura) e descobre quantos quadros ha.
 *
 * O total de chaves e descoberto com a propria busca da arvore: busca
 * exponencial (1, 2, 4, 8... ate uma chave inexistente) seguida de busca
 * binaria entre a ultima existente e a primeira inexistente. Sao
 * O(log K) buscas (~44 para K = 3.645.000), em vez de percorrer tudo.
 *
 * @param dados, raiz caminhos do arquivo.dat e do raizABM.dat.
 * @param busca estrategia de busca.
 * @param cache_bytes orcamento do cache de nos (ignorado no modo original).
 * @param erro buffer para mensagem de erro (pode ser NULL); @param tam_erro seu tamanho.
 * @return a fonte, ou NULL em caso de erro (mensagem em "erro").
 */
FonteVideo *fonte_abrir(const char *dados, const char *raiz, FonteBusca busca,
                        size_t cache_bytes, char *erro, size_t tam_erro);

/** Fecha a arvore e libera o cache. Aceita NULL. */
void fonte_fechar(FonteVideo *f);

/** Numero de quadros completos do video. O(1). */
long fonte_total_quadros(const FonteVideo *f);

/** Numero total de chaves da arvore. O(1). */
int fonte_total_chaves(const FonteVideo *f);

/**
 * @brief Monta o quadro n no buffer destino, buscando na arvore cada chave
 *        que contem bytes dele.
 * @param f fonte aberta.
 * @param n quadro desejado, 0 <= n < fonte_total_quadros(f).
 * @param destino buffer com VIDEO_TAM_QUADRO bytes (Y, depois U, depois V).
 * @return 0 se ok; -1 se n esta fora do intervalo, alguma chave nao existe
 *         ou houve erro de leitura (mensagem em fonte_erro()).
 * @note 12.150 buscas por quadro, cada uma O(log_m K). Com o cache, os nos
 *       internos (que todas as buscas atravessam) ficam na memoria e cada
 *       folha e lida do disco ~1 vez por quadro.
 */
int ler_quadro(FonteVideo *f, long n, uint8_t *destino);

/** Mensagem do ultimo erro (string vazia se nenhum). */
const char *fonte_erro(const FonteVideo *f);

/** Copia as estatisticas acumuladas. */
void fonte_estatisticas(const FonteVideo *f, FonteEstat *e);

#endif

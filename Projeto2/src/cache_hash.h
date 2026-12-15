/*
 * cache_hash.h — Tabela de dispersao (hash) com politica de substituicao LRU.
 *
 * Papel no projeto: estrutura generica de cache "chave inteira -> bloco de
 * memoria", limitada por um orcamento em bytes. E usada em dois lugares:
 *   - Fase 2: cache de nos da arvore B+ (chave = numero do no no arquivo),
 *     dentro de bmais.c, para que cada busca nao precise reler 4 nos do disco;
 *   - Fase 3: cache de quadros ja montados (chave = numero do quadro).
 *
 * Organizacao interna (detalhes em cache_hash.c):
 *   - vetor de baldes com ENCADEAMENTO SEPARADO (cada balde e uma lista);
 *   - funcao de dispersao multiplicativa de Fibonacci (Knuth);
 *   - redimensionamento (dobra o vetor) quando o fator de carga passa de 0,75;
 *   - todas as entradas tambem ficam numa LISTA DUPLAMENTE ENCADEADA em ordem
 *     de uso: a cabeca e a mais recente, a cauda a menos recente (LRU).
 *     Buscar, inserir e remover a menos recente custam O(1) em media.
 *
 * Nao e thread-safe: cada cache deve ser usado por uma unica thread.
 */
#ifndef CACHE_HASH_H
#define CACHE_HASH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct CacheHash CacheHash;

/** Funcao chamada para liberar um valor quando ele sai do cache. */
typedef void (*CacheLiberar)(void *valor, void *ctx);

/** Contadores e medidas de ocupacao do cache. */
typedef struct {
    uint64_t acertos;          /**< cache_obter encontrou a chave */
    uint64_t faltas;           /**< cache_obter nao encontrou */
    uint64_t insercoes;
    uint64_t remocoes_lru;     /**< entradas expulsas por falta de espaco */
    uint64_t colisoes;         /**< insercoes em balde que ja tinha entrada */
    uint64_t redimensionamentos;
    size_t entradas;           /**< entradas presentes agora */
    size_t baldes;             /**< tamanho atual do vetor de baldes */
    size_t maior_cadeia;       /**< maior lista de um balde (calculado na hora) */
    size_t bytes_usados;       /**< soma dos tamanhos declarados */
    size_t capacidade_bytes;   /**< orcamento maximo */
} CacheEstatisticas;

/**
 * @brief Cria um cache vazio.
 * @param capacidade_bytes orcamento maximo de memoria (soma dos tamanhos
 *        declarados em cache_inserir).
 * @param baldes_iniciais  sugestao de tamanho inicial (arredondado para a
 *        proxima potencia de 2, minimo 16).
 * @param liberar funcao que libera um valor removido (pode ser NULL).
 * @param ctx     repassado a liberar().
 * @return o cache, ou NULL se faltar memoria.
 */
CacheHash *cache_criar(size_t capacidade_bytes, size_t baldes_iniciais,
                       CacheLiberar liberar, void *ctx);

/** Libera todas as entradas (chamando liberar) e o proprio cache. O(n). */
void cache_destruir(CacheHash *c);

/**
 * @brief Procura uma chave. Se achar, marca a entrada como a mais recente.
 * @return o valor guardado, ou NULL se a chave nao esta no cache.
 *         O ponteiro continua valido ate a proxima insercao no cache (que
 *         pode expulsa-lo).
 * @note O(1) em media (fator de carga <= 0,75).
 */
void *cache_obter(CacheHash *c, uint64_t chave);

/**
 * @brief Insere (ou substitui) uma entrada, expulsando as menos recentes
 *        ate caber no orcamento.
 * @param tamanho bytes que o valor ocupa (para o orcamento).
 * @return true se inseriu: o cache passa a ser dono de "valor". false se o
 *         valor sozinho excede a capacidade ou faltou memoria: nesse caso o
 *         chamador continua dono de "valor".
 * @note O(1) amortizado (redimensionamento ocasional e O(n)).
 */
bool cache_inserir(CacheHash *c, uint64_t chave, void *valor, size_t tamanho);

/** true se a chave esta no cache. NAO conta como uso (nao mexe na ordem
 *  LRU nem nas estatisticas): serve para desenhar o conteudo do cache. O(1). */
bool cache_contem(const CacheHash *c, uint64_t chave);

/** Remove todas as entradas, mantendo estatisticas acumuladas. O(n). */
void cache_limpar(CacheHash *c);

/** Copia as estatisticas atuais. O(baldes), por causa de maior_cadeia. */
void cache_estatisticas(const CacheHash *c, CacheEstatisticas *e);

#endif

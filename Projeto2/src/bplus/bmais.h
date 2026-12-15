/*
 * bmais.h — Interface da arvore B+ em disco (copia da implementacao fornecida).
 *
 * As structs tItem e BMais e a constante BMAIS_MAX sao IDENTICAS ao original:
 * o arquivo.dat foi gravado com esse layout (sizeof(tItem) = 1032,
 * sizeof(tNo) = 104016 em x86-64/arm64) e so pode ser lido com ele.
 * Foram acrescentadas apenas bmais_abrir_leitura() e bmais_percorrer_folhas()
 * (ver comentario no topo de bmais.c).
 */
#ifndef BMAIS_SEM_CABECALHO_H
#define BMAIS_SEM_CABECALHO_H

#include <stdbool.h>
#include <stdio.h>

/** Ordem da arvore: maximo de chaves por no (folha ou interno). */
#define BMAIS_MAX 100

/** Registro guardado nas folhas: uma chave e ate 1024 bytes de dados.
 *  tamanhoDados diz quantos bytes de "dados" sao validos (permite um
 *  ultimo pedaco parcial). */
typedef struct {
    int chave;
    unsigned char dados[1024];
    int tamanhoDados;
} tItem;

/** Descritor de uma arvore aberta. Em memoria fica apenas o numero do no
 *  raiz; todos os nos sao lidos do disco sob demanda. */
typedef struct {
    FILE *dados;          /**< arquivo com a sequencia de nos (arquivo.dat) */
    FILE *arquivo_raiz;   /**< arquivo de 4 bytes com o numero do no raiz */
    char nome_dados[260];
    int raiz;             /**< numero do no raiz (-1 = arvore vazia) */
} BMais;

/** Abre (ou cria, se nao existir) a arvore para leitura e escrita.
 *  ATENCAO: usa "w+b" como alternativa, o que cria/trunca arquivos.
 *  Para apenas ler, prefira bmais_abrir_leitura(). */
bool bmais_abrir(BMais *arvore, const char *dados, const char *raiz);

/**
 * @brief Abre uma arvore existente SOMENTE para leitura ("rb").
 * @param arvore descritor a preencher.
 * @param dados  caminho do arquivo de nos (ex.: arquivos/arquivo.dat).
 * @param raiz   caminho do arquivo com o numero da raiz (ex.: raizABM.dat).
 * @return true se os dois arquivos abriram e a raiz foi lida; false caso
 *         contrario (errno indica o motivo; nada e criado nem alterado).
 * @note Complexidade O(1).
 */
bool bmais_abrir_leitura(BMais *arvore, const char *dados, const char *raiz);

/** Fecha os arquivos da arvore. Pode ser chamada com arquivos ja nulos. */
void bmais_fechar(BMais *arvore);
bool bmais_limpar(BMais *arvore);

bool bmais_inserir(BMais *arvore, tItem item);
bool bmais_remover(BMais *arvore, int chave);

/**
 * @brief Procura uma chave descendo da raiz ate a folha.
 * @param arvore arvore aberta.
 * @param chave  chave procurada.
 * @param item   se nao nulo, recebe uma copia do registro encontrado.
 * @return true se a chave existe; false se nao existe ou houve erro de E/S.
 * @note Complexidade O(log_m n) leituras de no (m ~ 51 filhos efetivos,
 *       n = numero de chaves). Para este arquivo: altura 4 => 4 leituras de
 *       104 KB por busca. Busca linear dentro de cada no: O(m) comparacoes.
 */
bool bmais_buscar(BMais *arvore, int chave, tItem *item);

/**
 * @brief Percorre todas as folhas em ordem crescente de chave, seguindo o
 *        encadeamento "proxima", chamando visitar() para cada item.
 * @param arvore arvore aberta.
 * @param visitar callback; se devolver false a varredura para.
 * @param ctx    ponteiro repassado ao callback.
 * @return true se percorreu tudo; false se o callback interrompeu ou houve
 *         erro de leitura / encadeamento inconsistente.
 * @note Complexidade O(F + h) leituras de no, F = numero de folhas.
 *       Nao e reentrante (usa um buffer estatico de um no).
 */
bool bmais_percorrer_folhas(BMais *arvore,
                            bool (*visitar)(const tItem *item, void *ctx),
                            void *ctx);

/* ------------------------------------------------------------------------
 * [NOVO] Busca com cache de nos (Fase 2)
 *
 * A bmais_buscar original le 4 nos inteiros (4 x 104 KB) do disco a cada
 * chamada. Montar um quadro exige 12.150 buscas, o que da ~5 GB copiados e
 * ~0,3 s por quadro. O cache guarda nos ja lidos numa tabela hash com LRU
 * (cache_hash.c), indexada pelo numero do no. A descida pela arvore e
 * IDENTICA a da bmais_buscar; muda apenas de onde o no vem.
 *
 * O cache supoe que a arvore nao e alterada enquanto ele existe (somente
 * leitura), o que vale para todo este projeto.
 * ------------------------------------------------------------------------ */
#include <stdint.h>
#include "cache_hash.h"

typedef struct BMaisCache BMaisCache;

/** Estatisticas do cache de nos. */
typedef struct {
    uint64_t nos_lidos_disco;    /**< leituras de no que foram ao arquivo */
    uint64_t bytes_lidos_disco;  /**< bytes efetivamente lidos do arquivo */
    CacheEstatisticas hash;      /**< acertos, faltas, colisoes, ocupacao... */
} BMaisCacheEstat;

/**
 * @brief Cria um cache de nos com orcamento de memoria.
 * @param capacidade_bytes memoria maxima para nos guardados (minimo 1 MB,
 *        para caber ao menos o caminho raiz -> folha).
 * @return o cache, ou NULL se faltar memoria.
 */
BMaisCache *bmais_cache_criar(size_t capacidade_bytes);

/** Libera o cache e todos os nos guardados. Aceita NULL. */
void bmais_cache_destruir(BMaisCache *cache);

/**
 * @brief Mesma busca de bmais_buscar(), mas obtendo os nos do cache e so
 *        lendo do disco os que faltam.
 *
 * No cache cada no e guardado de forma COMPACTA: so a parte util do
 * registro de 104.016 bytes. Num no interno sao o cabecalho, as chaves e os
 * filhos (~820 bytes); numa folha, o cabecalho e os n itens (~53 KB com 51
 * itens). O formato do arquivo nao muda: apenas deixamos de ler (e de
 * guardar) as partes vazias do registro.
 *
 * @return true se achou (copia o item para *item se item != NULL); false
 *         se a chave nao existe ou houve erro (ver bmais_cache_erro()).
 * @note O(log_m n) acessos a no; cada acesso e O(1) em media na hash e so
 *       vai ao disco em caso de falta.
 */
bool bmais_buscar_cache(BMais *arvore, BMaisCache *cache, int chave, tItem *item);

/** true se alguma leitura de no falhou ou encontrou dado invalido. */
bool bmais_cache_erro(const BMaisCache *cache);

/** Copia as estatisticas acumuladas do cache. */
void bmais_cache_estatisticas(const BMaisCache *cache, BMaisCacheEstat *e);

#endif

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

#endif

/*
 * util.h — Funcoes utilitarias compartilhadas (relogio, formatacao, arquivos).
 *
 * Papel no projeto: isola o pouco de codigo dependente de sistema
 * operacional (relogio monotono, criacao de diretorio, identidade de
 * arquivos), para que recuperar.c e o player fiquem em C portavel.
 */
#ifndef UTIL_H
#define UTIL_H

#include <stdbool.h>
#include <stddef.h>

/**
 * @brief Instante atual em segundos de um relogio monotono (nao volta no
 *        tempo se o relogio do sistema for ajustado). So faz sentido
 *        subtrair dois valores. O(1).
 */
double util_agora(void);

/**
 * @brief Formata uma duracao em segundos como "mm:ss".
 * @param segundos duracao (valores negativos viram 0).
 * @param buf destino; @param tam tamanho do destino (>= 8 recomendado).
 */
void util_formatar_mmss(double segundos, char *buf, size_t tam);

/**
 * @brief Cria o diretorio que contem "caminho", se ainda nao existir
 *        (apenas um nivel: "saida/video.yuv" cria "saida").
 * @return true se o diretorio existe ao final (ou se nao ha diretorio no
 *         caminho); false em caso de erro (errno preenchido).
 */
bool util_criar_diretorio_pai(const char *caminho);

/**
 * @brief Diz se dois caminhos apontam para o MESMO arquivo existente.
 *        Usado para impedir que a saida sobrescreva o arquivo.dat.
 * @return true se ambos existem e sao o mesmo arquivo. No POSIX compara
 *         dispositivo e inode; no Windows compara as strings.
 */
bool util_mesmo_arquivo(const char *a, const char *b);

/**
 * @brief Memoria RAM disponivel para novos processos, em bytes (campo
 *        MemAvailable de /proc/meminfo no Linux). Usada para nao criar um
 *        cache maior do que a maquina aguenta.
 * @return bytes disponiveis, ou 0 se nao for possivel saber (outros SOs).
 */
unsigned long long util_memoria_disponivel(void);

#endif

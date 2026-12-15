/*
 * filtros.h — Filtros de imagem aplicados direto no quadro yuv420p.
 *
 * Papel no projeto: funcionalidade extra do player (Fase 3). Os filtros
 * trabalham sobre os planos Y, U e V, sem converter para RGB, aproveitando
 * a separacao entre brilho (Y) e cor (U, V):
 *   - mexer so em U e V muda a cor sem mexer no brilho (cinza, sepia);
 *   - mexer so em Y muda o brilho/contraste ou a forma (bordas, desfoque).
 * A matematica de cada filtro esta comentada em filtros.c e explicada no
 * GUIA_DE_ESTUDO.md.
 *
 * O quadro original nunca e alterado: a saida vai para outro buffer, de
 * modo que o cache de quadros continua guardando o quadro como veio da
 * arvore e trocar de filtro com o video pausado e instantaneo.
 */
#ifndef FILTROS_H
#define FILTROS_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    FILTRO_NENHUM,
    FILTRO_CINZA,       /**< U = V = 128: remove a cor */
    FILTRO_NEGATIVO,    /**< 255 - valor em Y, U e V */
    FILTRO_SEPIA,       /**< brilho original + cor fixa marrom-amarelada */
    FILTRO_BORDAS,      /**< operador de Sobel no plano Y */
    FILTRO_DESFOQUE,    /**< media 13x13 no plano Y (caixa separavel) */
    FILTRO_N
} TipoFiltro;

/** Escolhas do usuario: um filtro mais ajustes de brilho e contraste. */
typedef struct {
    TipoFiltro tipo;
    int brilho;          /**< somado a Y, de -128 a +128 */
    double contraste;    /**< multiplica a distancia de Y ao cinza medio (128), de 0,25 a 3 */
} AjusteImagem;

typedef struct Filtros Filtros;

/** Cria o contexto (buffers auxiliares) para quadros largura x altura. */
Filtros *filtros_criar(int largura, int altura);
void filtros_destruir(Filtros *f);

/** Nome do filtro para exibir no HUD. */
const char *filtro_nome(TipoFiltro t);

/** Ajuste neutro: sem filtro, brilho 0, contraste 1. */
AjusteImagem ajuste_neutro(void);

/** true se o ajuste altera a imagem (senao o player usa o quadro original). */
bool ajuste_ativo(const AjusteImagem *a);

/**
 * @brief Aplica o filtro e depois brilho/contraste.
 * @param origem quadro yuv420p original; @param destino buffer do mesmo
 *        tamanho (diferente da origem).
 * @note O(L x A) para todos os filtros, inclusive o desfoque (somas
 *       acumuladas tornam o custo independente do raio).
 */
void filtros_aplicar(Filtros *f, const AjusteImagem *a, const uint8_t *origem, uint8_t *destino);

#endif

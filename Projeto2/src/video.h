/*
 * video.h — Constantes do video e o mapeamento "quadro -> chaves da arvore".
 *
 * Papel no projeto: concentra TODA a aritmetica que liga o video (quadros
 * yuv420p de 3840x2160) ao conteudo da arvore B+ (blocos de 1024 bytes com
 * chaves 0, 1, 2, ...). recuperar.c e fonte_video.c usam estas definicoes,
 * de modo que nenhuma conta de offset fica espalhada pelo codigo.
 *
 * Valores confirmados no arquivo.dat real (Fase 0): 3.645.000 chaves, todas
 * com tamanhoDados = 1024, total de 3.732.480.000 bytes = 300 quadros.
 */
#ifndef VIDEO_H
#define VIDEO_H

#include <stdint.h>

#define VIDEO_LARGURA 3840
#define VIDEO_ALTURA  2160
#define VIDEO_FPS     30

/* yuv420p: plano Y com 1 byte por pixel; U e V com 1 byte a cada bloco de
 * 2x2 pixels (subamostragem 4:2:0), ou seja, (L/2)*(A/2) bytes cada. */
#define VIDEO_TAM_Y      ((int64_t)VIDEO_LARGURA * VIDEO_ALTURA)              /* 8.294.400 */
#define VIDEO_TAM_UV     ((int64_t)(VIDEO_LARGURA / 2) * (VIDEO_ALTURA / 2))  /* 2.073.600 */
#define VIDEO_TAM_QUADRO (VIDEO_TAM_Y + 2 * VIDEO_TAM_UV)                     /* 12.441.600 */

/* Capacidade de dados de uma chave da arvore: sizeof(tItem.dados). Todas as
 * chaves, exceto possivelmente a ultima, estao cheias — e isso que torna o
 * mapeamento abaixo uma simples divisao. */
#define VIDEO_BYTES_POR_CHAVE 1024

/** Intervalo de chaves que contem os bytes de um quadro. */
typedef struct {
    int chave_inicial;   /**< primeira chave com bytes do quadro */
    int chave_final;     /**< ultima chave com bytes do quadro */
    int desloc_inicial;  /**< byte, dentro de chave_inicial, onde o quadro comeca */
    int bytes_finais;    /**< quantos bytes iniciais de chave_final sao do quadro */
} IntervaloQuadro;

/**
 * @brief Calcula quais chaves guardam o quadro n.
 *
 * O video e um fluxo de bytes: o quadro n ocupa os bytes
 * [n*F, n*F + F - 1], com F = VIDEO_TAM_QUADRO. Como a chave k guarda os
 * bytes [k*T, k*T + T - 1] (T = VIDEO_BYTES_POR_CHAVE), o byte b esta na
 * chave b / T, na posicao b % T dentro dela. Basta aplicar isso ao primeiro
 * e ao ultimo byte do quadro.
 *
 * Neste video F / T = 12150 exatamente, logo desloc_inicial = 0 e
 * bytes_finais = 1024 sempre; a formula geral fica aqui para que o codigo
 * continue correto se F nao fosse multiplo de T (quadro comecando no meio
 * de uma chave).
 *
 * @param n numero do quadro (0 = primeiro).
 * @return o intervalo de chaves. O(1).
 */
static inline IntervaloQuadro video_intervalo_do_quadro(long n)
{
    const int64_t T = VIDEO_BYTES_POR_CHAVE;
    int64_t primeiro_byte = (int64_t)n * VIDEO_TAM_QUADRO;
    int64_t ultimo_byte = primeiro_byte + VIDEO_TAM_QUADRO - 1;
    IntervaloQuadro r;
    r.chave_inicial = (int)(primeiro_byte / T);
    r.desloc_inicial = (int)(primeiro_byte % T);
    r.chave_final = (int)(ultimo_byte / T);
    r.bytes_finais = (int)(ultimo_byte % T) + 1;
    return r;
}

#endif

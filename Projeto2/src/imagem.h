/*
 * imagem.h — Gravacao de um quadro yuv420p como imagem BMP (captura, tecla S).
 *
 * Papel no projeto: funcionalidade extra (Fase 3). O BMP e escrito a mao,
 * sem biblioteca, porque o formato e simples (cabecalho de 54 bytes + pixels
 * BGR) e porque a conversao YUV -> RGB (BT.601) e justamente o que queremos
 * mostrar. Usado pelo player (tecla S) e pelo programa exportar (-b).
 */
#ifndef IMAGEM_H
#define IMAGEM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * @brief Converte um pixel YUV (BT.601, faixa limitada 16-235) para RGB.
 * Formulas inteiras (coeficientes multiplicados por 256):
 *   C = Y - 16, D = U - 128, E = V - 128
 *   R = (298 C + 409 E + 128) >> 8
 *   G = (298 C - 100 D - 208 E + 128) >> 8
 *   B = (298 C + 516 D + 128) >> 8
 * cada um saturado em 0..255. O(1).
 */
void imagem_yuv_para_rgb(int y, int u, int v, uint8_t *r, uint8_t *g, uint8_t *b);

/**
 * @brief Grava o quadro yuv420p (largura x altura, ambos pares) como BMP
 *        de 24 bits.
 * @return true em sucesso; em falha, a mensagem fica em erro.
 * @note O(L x A). Um quadro 4K gera um BMP de ~24,9 MB.
 */
bool imagem_salvar_bmp(const char *caminho, const uint8_t *yuv, int largura, int altura,
                       char *erro, size_t tam_erro);

#endif

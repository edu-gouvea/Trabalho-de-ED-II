/*
 * imagem.c — Gravacao de BMP a partir de yuv420p (ver imagem.h).
 *
 * Formato BMP usado (o mais simples que todo visualizador abre):
 *   - cabecalho de arquivo (14 bytes): "BM", tamanho total, offset dos pixels;
 *   - cabecalho de informacao BITMAPINFOHEADER (40 bytes): largura, altura,
 *     1 plano, 24 bits por pixel, sem compressao;
 *   - pixels de baixo para cima (a primeira linha gravada e a ultima da
 *     imagem), cada pixel em ordem B, G, R, cada linha completada com zeros
 *     ate um multiplo de 4 bytes.
 * Todos os inteiros sao little-endian; gravamos byte a byte para que o
 * resultado nao dependa da arquitetura da maquina.
 */
#include "imagem.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t saturar(int v)
{
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

void imagem_yuv_para_rgb(int y, int u, int v, uint8_t *r, uint8_t *g, uint8_t *b)
{
    int c = y - 16, d = u - 128, e = v - 128;
    *r = saturar((298 * c + 409 * e + 128) >> 8);
    *g = saturar((298 * c - 100 * d - 208 * e + 128) >> 8);
    *b = saturar((298 * c + 516 * d + 128) >> 8);
}

static void escrever_u16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void escrever_u32(uint8_t *p, uint32_t v)
{
    escrever_u16(p, v & 0xFFFF);
    escrever_u16(p + 2, v >> 16);
}

bool imagem_salvar_bmp(const char *caminho, const uint8_t *yuv, int largura, int altura,
                       char *erro, size_t tam_erro)
{
    if (largura <= 0 || altura <= 0 || largura % 2 || altura % 2) {
        snprintf(erro, tam_erro, "dimensoes invalidas %dx%d", largura, altura);
        return false;
    }
    const size_t bytes_linha = ((size_t)largura * 3 + 3) & ~(size_t)3;   /* multiplo de 4 */
    const uint64_t tam_pixels = (uint64_t)bytes_linha * (uint64_t)altura;
    if (tam_pixels + 54 > UINT32_MAX) {
        snprintf(erro, tam_erro, "imagem grande demais para BMP");
        return false;
    }

    uint8_t cab[54] = {0};
    cab[0] = 'B';
    cab[1] = 'M';
    escrever_u32(cab + 2, (uint32_t)(54 + tam_pixels));   /* tamanho do arquivo */
    escrever_u32(cab + 10, 54);                            /* onde comecam os pixels */
    escrever_u32(cab + 14, 40);                            /* tamanho do BITMAPINFOHEADER */
    escrever_u32(cab + 18, (uint32_t)largura);
    escrever_u32(cab + 22, (uint32_t)altura);              /* positivo = de baixo para cima */
    escrever_u16(cab + 26, 1);                             /* planos */
    escrever_u16(cab + 28, 24);                            /* bits por pixel */
    escrever_u32(cab + 34, (uint32_t)tam_pixels);
    escrever_u32(cab + 38, 2835);                          /* 72 dpi, so informativo */
    escrever_u32(cab + 42, 2835);

    FILE *f = fopen(caminho, "wb");
    if (!f) {
        snprintf(erro, tam_erro, "nao foi possivel criar %s: %s", caminho, strerror(errno));
        return false;
    }
    uint8_t *linha = calloc(1, bytes_linha);   /* calloc: o preenchimento fica zerado */
    bool ok = linha && fwrite(cab, 1, sizeof cab, f) == sizeof cab;

    const uint8_t *py = yuv;
    const uint8_t *pu = yuv + (size_t)largura * altura;
    const uint8_t *pv = pu + (size_t)(largura / 2) * (altura / 2);
    for (int lin = altura - 1; ok && lin >= 0; lin--) {
        /* No 4:2:0 cada amostra de U e V vale para um bloco 2x2 de pixels:
         * o pixel (x, lin) usa U e V da posicao (x/2, lin/2). */
        const uint8_t *y = py + (size_t)lin * largura;
        const uint8_t *u = pu + (size_t)(lin / 2) * (largura / 2);
        const uint8_t *v = pv + (size_t)(lin / 2) * (largura / 2);
        for (int x = 0; x < largura; x++) {
            uint8_t r, g, b;
            imagem_yuv_para_rgb(y[x], u[x / 2], v[x / 2], &r, &g, &b);
            linha[3 * x] = b;
            linha[3 * x + 1] = g;
            linha[3 * x + 2] = r;
        }
        ok = fwrite(linha, 1, bytes_linha, f) == bytes_linha;
    }
    free(linha);
    if (fclose(f) != 0)
        ok = false;
    if (!ok) {
        snprintf(erro, tam_erro, "falha ao gravar %s", caminho);
        remove(caminho);
    }
    return ok;
}

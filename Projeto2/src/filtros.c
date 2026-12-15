/*
 * filtros.c — Implementacao dos filtros (ver filtros.h).
 *
 * Layout do quadro (yuv420p): Y com L*A bytes, depois U e V com
 * (L/2)*(A/2) bytes cada. Y vai de preto (~16) a branco (~235); em U e V,
 * 128 significa "sem cor", valores acima/abaixo puxam para azul/amarelo (U)
 * e vermelho/verde-ciano (V).
 */
#include "filtros.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Raio do desfoque: janela de (2R+1) x (2R+1) = 13 x 13 pixels. Num video
 * 4K exibido numa janela de 1280 pixels, um desfoque 3x3 seria invisivel. */
#define RAIO_DESFOQUE 6

/* Cor da sepia em YUV. Partimos de um marrom-amarelado tipico,
 * RGB (162, 138, 101), e aplicamos as formulas de BT.601:
 *   U = 128 - 0,1687 R - 0,3313 G + 0,5 B      = 128 - 22,5 ~ 106
 *   V = 128 + 0,5 R - 0,4187 G - 0,0813 B      = 128 + 15,0 ~ 143
 * O brilho (Y) de cada pixel e mantido: so a cor passa a ser essa. */
#define SEPIA_U 106
#define SEPIA_V 143

struct Filtros {
    int largura, altura;
    uint8_t *anel;        /* 2R+1 linhas borradas na horizontal (desfoque) */
    int *somas;           /* somas por coluna na passada vertical do desfoque */
};

Filtros *filtros_criar(int largura, int altura)
{
    Filtros *f = calloc(1, sizeof *f);
    if (!f)
        return NULL;
    f->largura = largura;
    f->altura = altura;
    f->anel = malloc((size_t)largura * (2 * RAIO_DESFOQUE + 1));
    f->somas = malloc((size_t)largura * sizeof *f->somas);
    if (!f->anel || !f->somas) {
        filtros_destruir(f);
        return NULL;
    }
    return f;
}

void filtros_destruir(Filtros *f)
{
    if (!f)
        return;
    free(f->anel);
    free(f->somas);
    free(f);
}

const char *filtro_nome(TipoFiltro t)
{
    static const char *nomes[FILTRO_N] = {"NENHUM", "CINZA", "NEGATIVO", "SEPIA", "BORDAS (SOBEL)",
                                          "DESFOQUE"};
    return (t >= 0 && t < FILTRO_N) ? nomes[t] : "?";
}

AjusteImagem ajuste_neutro(void)
{
    return (AjusteImagem){FILTRO_NENHUM, 0, 1.0};
}

bool ajuste_ativo(const AjusteImagem *a)
{
    return a->tipo != FILTRO_NENHUM || a->brilho != 0 || a->contraste != 1.0;
}

static uint8_t saturar(int v)
{
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

/* ---- Filtros do plano Y (forma) ---- */

/*
 * Sobel: estima a derivada (variacao de brilho) em x e em y com as mascaras
 *
 *        | -1  0  +1 |            | -1  -2  -1 |
 *   Gx = | -2  0  +2 |       Gy = |  0   0   0 |
 *        | -1  0  +1 |            | +1  +2  +1 |
 *
 * Onde o brilho muda bruscamente (contorno de um objeto) |Gx| + |Gy| e
 * grande; em areas lisas e ~0. Usamos |Gx| + |Gy| como aproximacao barata
 * de sqrt(Gx^2 + Gy^2), saturada em 255. A borda de 1 pixel da imagem fica
 * preta (a mascara nao cabe la).
 */
static void sobel(const uint8_t *y, uint8_t *saida, int L, int A)
{
    memset(saida, 0, (size_t)L);
    memset(saida + (size_t)(A - 1) * L, 0, (size_t)L);
    for (int lin = 1; lin < A - 1; lin++) {
        const uint8_t *c = y + (size_t)(lin - 1) * L;   /* linha de cima */
        const uint8_t *m = c + L;                        /* linha do meio */
        const uint8_t *b = m + L;                        /* linha de baixo */
        uint8_t *s = saida + (size_t)lin * L;
        s[0] = s[L - 1] = 0;
        for (int x = 1; x < L - 1; x++) {
            int gx = (c[x + 1] + 2 * m[x + 1] + b[x + 1]) - (c[x - 1] + 2 * m[x - 1] + b[x - 1]);
            int gy = (b[x - 1] + 2 * b[x] + b[x + 1]) - (c[x - 1] + 2 * c[x] + c[x + 1]);
            int g = abs(gx) + abs(gy);
            s[x] = (uint8_t)(g > 255 ? 255 : g);
        }
    }
}

/*
 * Desfoque de caixa: cada pixel vira a media da janela (2R+1)x(2R+1) ao seu
 * redor. Duas ideias tornam isso rapido:
 *  1. separabilidade: a media 2D e igual a media horizontal seguida da
 *     media vertical, entao 169 somas por pixel viram 13 + 13;
 *  2. soma deslizante: ao andar um pixel, a janela ganha um valor e perde
 *     outro, entao cada passada custa O(1) por pixel, qualquer que seja R.
 * Nas bordas a janela e cortada e dividimos pelo numero de pixels que
 * realmente cabem nela.
 */
/* Passada horizontal numa linha de n pixels (n > 2R + 1).
 * O laco e dividido em tres trechos para que o miolo, onde a janela esta
 * inteira (cont = 2R + 1 fixo), nao tenha nenhum "if": a cada pixel entra
 * um valor e sai outro, e a divisao vira multiplicacao pelo inverso. */
static void media_linha(const uint8_t *in, uint8_t *out, int n)
{
    const int R = RAIO_DESFOQUE, J = 2 * RAIO_DESFOQUE + 1;
    const uint32_t inv_j = (65536u + J / 2) / J;
    int soma = 0, cont = 0;
    for (int i = 0; i < R; i++) {                    /* janela inicial: [0, R-1] */
        soma += in[i];
        cont++;
    }
    int i = 0;
    for (; i <= R; i++) {                            /* borda esquerda: janela crescendo */
        soma += in[i + R];
        cont++;
        out[i] = (uint8_t)((soma + cont / 2) / cont);
    }
    for (; i < n - R; i++) {                         /* miolo: janela completa */
        soma += in[i + R] - in[i - R - 1];
        out[i] = (uint8_t)(((uint32_t)soma * inv_j + 32768u) >> 16);
    }
    for (; i < n; i++) {                             /* borda direita: janela diminuindo */
        soma -= in[i - R - 1];
        cont = n - (i - R);
        out[i] = (uint8_t)((soma + cont / 2) / cont);
    }
}

/*
 * Passada vertical, fundida com a horizontal. A versao ingenua borraria a
 * imagem inteira na horizontal (8 MB num buffer temporario) e depois
 * releria esses 8 MB para a vertical. Aqui so guardamos as 2R+1 = 13 linhas
 * da janela vertical atual num ANEL (~50 KB, cabe na cache L2 da CPU):
 *
 *   - "somas[x]" e a soma da coluna x dentro da janela de linhas;
 *   - a cada linha de saida, a linha que sai da janela e subtraida e a que
 *     entra e borrada na horizontal, gravada no anel e somada;
 *   - a linha que sai e a que entra ocupam a MESMA posicao do anel
 *     (diferenca de 2R+1 linhas), por isso a subtracao vem antes.
 *
 * Todos os acessos sao sequenciais e o trafego de memoria cai de ~32 MB
 * para ~16 MB por quadro (ler Y e escrever a saida).
 */
static void desfoque(const uint8_t *y, uint8_t *anel, int *somas, uint8_t *saida, int L, int A)
{
    const int R = RAIO_DESFOQUE, J = 2 * RAIO_DESFOQUE + 1;
    int cont = 0;
    memset(somas, 0, (size_t)L * sizeof *somas);
    for (int lin = 0; lin < R && lin < A; lin++, cont++) {
        uint8_t *h = anel + (size_t)(lin % J) * L;
        media_linha(y + (size_t)lin * L, h, L);
        for (int x = 0; x < L; x++)
            somas[x] += h[x];
    }
    for (int lin = 0; lin < A; lin++) {
        int entra = lin + R, sai = lin - R - 1;
        if (sai >= 0) {
            const uint8_t *h = anel + (size_t)(sai % J) * L;
            for (int x = 0; x < L; x++)
                somas[x] -= h[x];
            cont--;
        }
        if (entra < A) {
            uint8_t *h = anel + (size_t)(entra % J) * L;
            media_linha(y + (size_t)entra * L, h, L);
            for (int x = 0; x < L; x++)
                somas[x] += h[x];
            cont++;
        }
        /* Dividir por "cont" em cada pixel e caro; como cont e o mesmo na
         * linha inteira, multiplicamos pelo inverso em ponto fixo
         * (2^16 / cont) e deslocamos 16 bits: soma/cont ~ (soma*inv) >> 16. */
        uint32_t inv = (65536u + (uint32_t)cont / 2) / (uint32_t)cont;
        uint8_t *o = saida + (size_t)lin * L;
        for (int x = 0; x < L; x++)
            o[x] = (uint8_t)(((uint32_t)somas[x] * inv + 32768u) >> 16);
    }
}

/* ---- Aplicacao ---- */

void filtros_aplicar(Filtros *f, const AjusteImagem *a, const uint8_t *origem, uint8_t *destino)
{
    const int L = f->largura, A = f->altura;
    const size_t tam_y = (size_t)L * A, tam_uv = tam_y / 4, tam = tam_y + 2 * tam_uv;
    const uint8_t *oy = origem, *ou = origem + tam_y, *ov = ou + tam_uv;
    uint8_t *dy = destino, *du = destino + tam_y, *dv = du + tam_uv;

    switch (a->tipo) {
    case FILTRO_CINZA:
        /* Cor = distancia de U e V ao neutro 128. Zerando essa distancia
         * sobra so o brilho: a imagem em tons de cinza. */
        memcpy(dy, oy, tam_y);
        memset(du, 128, 2 * tam_uv);
        break;
    case FILTRO_NEGATIVO:
        /* Em RGB o negativo e 255 - R, 255 - G, 255 - B. Como Y, U e V sao
         * combinacoes lineares de R, G e B (e U e V sao centrados em 128),
         * o mesmo resultado sai de 255 - Y, 255 - U, 255 - V. */
        for (size_t i = 0; i < tam; i++)
            destino[i] = (uint8_t)(255 - origem[i]);
        break;
    case FILTRO_SEPIA:
        memcpy(dy, oy, tam_y);
        memset(du, SEPIA_U, tam_uv);
        memset(dv, SEPIA_V, tam_uv);
        break;
    case FILTRO_BORDAS:
        sobel(oy, dy, L, A);
        memset(du, 128, 2 * tam_uv);   /* bordas brancas sobre preto, sem cor */
        break;
    case FILTRO_DESFOQUE:
        desfoque(oy, f->anel, f->somas, dy, L, A);
        memcpy(du, ou, tam_uv);
        memcpy(dv, ov, tam_uv);
        break;
    default:
        memcpy(destino, origem, tam);
        break;
    }

    if (a->brilho != 0 || a->contraste != 1.0) {
        /*
         * Brilho e contraste so mexem em Y:  Y' = (Y - 128) * c + 128 + b
         * O contraste estica (c > 1) ou encolhe (c < 1) a distancia de cada
         * pixel ao cinza medio; o brilho desloca tudo. O resultado e
         * saturado em 0..255. Como so ha 256 valores possiveis de Y, a conta
         * e feita uma vez por valor numa tabela (LUT) e cada pixel vira uma
         * simples consulta: lut[Y].
         */
        uint8_t lut[256];
        for (int v = 0; v < 256; v++)
            lut[v] = saturar((int)lround((v - 128) * a->contraste + 128 + a->brilho));
        for (size_t i = 0; i < tam_y; i++)
            dy[i] = lut[dy[i]];
    }
}

/*
 * hud.c — Fonte bitmap 5x7, paineis e barra de progresso (ver hud.h).
 */
#include "hud.h"

#include <ctype.h>
#include <string.h>

#define GL 5   /* largura do glifo */
#define GA 7   /* altura do glifo */

/* Cada glifo e desenhado "a mao": '#' = pixel aceso. Ficar legivel no
 * codigo facilita conferir e criar novos caracteres. */
typedef struct {
    char c;
    const char *linhas[GA];
} Glifo;

static const Glifo FONTE[] = {
    {' ', {".....", ".....", ".....", ".....", ".....", ".....", "....."}},
    {'0', {".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###."}},
    {'1', {"..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."}},
    {'2', {".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"}},
    {'3', {"#####", "...#.", "..#..", "...#.", "....#", "#...#", ".###."}},
    {'4', {"...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."}},
    {'5', {"#####", "#....", "####.", "....#", "....#", "#...#", ".###."}},
    {'6', {"..##.", ".#...", "#....", "####.", "#...#", "#...#", ".###."}},
    {'7', {"#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..."}},
    {'8', {".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."}},
    {'9', {".###.", "#...#", "#...#", ".####", "....#", "...#.", ".##.."}},
    {'A', {".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"}},
    {'B', {"####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."}},
    {'C', {".###.", "#...#", "#....", "#....", "#....", "#...#", ".###."}},
    {'D', {"###..", "#..#.", "#...#", "#...#", "#...#", "#..#.", "###.."}},
    {'E', {"#####", "#....", "#....", "####.", "#....", "#....", "#####"}},
    {'F', {"#####", "#....", "#....", "####.", "#....", "#....", "#...."}},
    {'G', {".###.", "#...#", "#....", "#.###", "#...#", "#...#", ".####"}},
    {'H', {"#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"}},
    {'I', {".###.", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."}},
    {'J', {"..###", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.."}},
    {'K', {"#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"}},
    {'L', {"#....", "#....", "#....", "#....", "#....", "#....", "#####"}},
    {'M', {"#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"}},
    {'N', {"#...#", "#...#", "##..#", "#.#.#", "#..##", "#...#", "#...#"}},
    {'O', {".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."}},
    {'P', {"####.", "#...#", "#...#", "####.", "#....", "#....", "#...."}},
    {'Q', {".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#"}},
    {'R', {"####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"}},
    {'S', {".####", "#....", "#....", ".###.", "....#", "....#", "####."}},
    {'T', {"#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."}},
    {'U', {"#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."}},
    {'V', {"#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.."}},
    {'W', {"#...#", "#...#", "#...#", "#.#.#", "#.#.#", "#.#.#", ".#.#."}},
    {'X', {"#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#"}},
    {'Y', {"#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."}},
    {'Z', {"#####", "....#", "...#.", "..#..", ".#...", "#....", "#####"}},
    {':', {".....", ".##..", ".##..", ".....", ".##..", ".##..", "....."}},
    {'.', {".....", ".....", ".....", ".....", ".....", ".##..", ".##.."}},
    {',', {".....", ".....", ".....", ".....", ".##..", "..#..", ".#..."}},
    {'/', {".....", "....#", "...#.", "..#..", ".#...", "#....", "....."}},
    {'%', {"##...", "##..#", "...#.", "..#..", ".#...", "#..##", "...##"}},
    {'-', {".....", ".....", ".....", "#####", ".....", ".....", "....."}},
    {'+', {".....", "..#..", "..#..", "#####", "..#..", "..#..", "....."}},
    {'(', {"...#.", "..#..", ".#...", ".#...", ".#...", "..#..", "...#."}},
    {')', {".#...", "..#..", "...#.", "...#.", "...#.", "..#..", ".#..."}},
    {'=', {".....", ".....", "#####", ".....", "#####", ".....", "....."}},
    {'>', {".#...", "..#..", "...#.", "....#", "...#.", "..#..", ".#..."}},
    {'<', {"...#.", "..#..", ".#...", "#....", ".#...", "..#..", "...#."}},
    {'[', {".###.", ".#...", ".#...", ".#...", ".#...", ".#...", ".###."}},
    {']', {".###.", "...#.", "...#.", "...#.", "...#.", "...#.", ".###."}},
    {'|', {"..#..", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."}},
    {'_', {".....", ".....", ".....", ".....", ".....", ".....", "#####"}},
    {'?', {".###.", "#...#", "....#", "...#.", "..#..", ".....", "..#.."}},
    {'!', {"..#..", "..#..", "..#..", "..#..", "..#..", ".....", "..#.."}},
    {'\'', {"..#..", "..#..", ".#...", ".....", ".....", ".....", "....."}},
    {'*', {".....", "..#..", "#.#.#", ".###.", "#.#.#", "..#..", "....."}},
    {'#', {".#.#.", ".#.#.", "#####", ".#.#.", "#####", ".#.#.", ".#.#."}},
};

/* Tabela ASCII -> glifo, montada na primeira chamada: indexar por caractere
 * e O(1), em vez de procurar na lista a cada letra. */
static const Glifo *tabela[128];

static const Glifo *glifo(unsigned char c)
{
    if (!tabela[' ']) {
        for (size_t i = 0; i < sizeof FONTE / sizeof FONTE[0]; i++)
            tabela[(unsigned char)FONTE[i].c] = &FONTE[i];
    }
    c = (unsigned char)toupper(c);
    if (c < 128 && tabela[c])
        return tabela[c];
    return tabela['?'];
}

/* Os pixels acesos sao acumulados e enviados em lotes: uma chamada
 * SDL_RenderFillRects para centenas de retangulos e muito mais barata que
 * uma chamada por retangulo. */
#define LOTE 4096
static SDL_Rect lote[LOTE];
static int n_lote;

static void descarregar(SDL_Renderer *r)
{
    if (n_lote > 0)
        SDL_RenderFillRects(r, lote, n_lote);
    n_lote = 0;
}

int hud_altura_linha(int escala)
{
    return (GA + 3) * escala;
}

int hud_largura_texto(const char *texto, int escala)
{
    size_t n = strlen(texto);
    return n ? (int)n * (GL + 1) * escala - escala : 0;
}

void hud_texto(SDL_Renderer *r, int x, int y, int escala, const char *texto)
{
    for (const unsigned char *p = (const unsigned char *)texto; *p; p++, x += (GL + 1) * escala) {
        const Glifo *g = glifo(*p);
        for (int lin = 0; lin < GA; lin++)
            for (int col = 0; col < GL; col++)
                if (g->linhas[lin][col] == '#') {
                    if (n_lote == LOTE)
                        descarregar(r);
                    lote[n_lote++] = (SDL_Rect){x + col * escala, y + lin * escala, escala, escala};
                }
    }
    descarregar(r);
}

void hud_painel(SDL_Renderer *r, int x, int y, int w, int h, uint8_t alfa)
{
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, 0, 0, 0, alfa);
    SDL_Rect ret = {x, y, w, h};
    SDL_RenderFillRect(r, &ret);
}

void hud_caixa_texto(SDL_Renderer *r, int x, int y, int escala,
                     const char *const *linhas, int n)
{
    int margem = 4 * escala, largura = 0;
    for (int i = 0; i < n; i++) {
        int w = hud_largura_texto(linhas[i], escala);
        if (w > largura)
            largura = w;
    }
    hud_painel(r, x, y, largura + 2 * margem, n * hud_altura_linha(escala) + 2 * margem - 3 * escala, 190);
    SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
    for (int i = 0; i < n; i++)
        hud_texto(r, x + margem, y + margem + i * hud_altura_linha(escala), escala, linhas[i]);
}

/* ---- Barra de progresso ---- */

#define BARRA_MARGEM_X 80
#define BARRA_ALTURA   28
#define BARRA_BASE     70    /* distancia da barra ate a borda de baixo */
#define BARRA_CLIQUE   90    /* margem vertical que ainda conta como clique */

SDL_Rect hud_area_barra(int largura, int altura)
{
    return (SDL_Rect){BARRA_MARGEM_X, altura - BARRA_BASE - BARRA_ALTURA,
                      largura - 2 * BARRA_MARGEM_X, BARRA_ALTURA};
}

/* x (logico) correspondente ao inicio do quadro q. */
static int x_do_quadro(SDL_Rect a, long total, long q)
{
    return a.x + (int)((double)q * a.w / (double)total);
}

bool hud_ponto_na_barra(SDL_Rect a, int x, int y)
{
    return x >= a.x - 20 && x <= a.x + a.w + 20
        && y >= a.y - BARRA_CLIQUE && y <= a.y + a.h + BARRA_CLIQUE;
}

long hud_quadro_no_ponto(SDL_Rect a, long total, int x)
{
    long q = (long)((double)(x - a.x) * (double)total / (double)a.w);
    return q < 0 ? 0 : q >= total ? total - 1 : q;
}

void hud_desenhar_barra(SDL_Renderer *r, const HudBarra *b, SDL_Rect a)
{
    if (b->total <= 0)
        return;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);

    hud_painel(r, a.x - 20, a.y - 24, a.w + 40, a.h + 48, 120);

    SDL_SetRenderDrawColor(r, 90, 90, 90, 220);           /* trilho */
    SDL_RenderFillRect(r, &a);

    SDL_Rect feito = a;                                     /* parte ja tocada */
    feito.w = x_do_quadro(a, b->total, b->atual + 1) - a.x;
    SDL_SetRenderDrawColor(r, 220, 40, 40, 255);
    SDL_RenderFillRect(r, &feito);

    if (b->marca_a >= 0 || b->marca_b >= 0) {             /* trecho A-B */
        long ini = b->marca_a >= 0 ? b->marca_a : b->marca_b;
        long fim = b->marca_b >= 0 ? b->marca_b : b->marca_a;
        if (ini > fim) { long t = ini; ini = fim; fim = t; }
        SDL_Rect ab = {x_do_quadro(a, b->total, ini), a.y - 10,
                       x_do_quadro(a, b->total, fim + 1) - x_do_quadro(a, b->total, ini), a.h + 20};
        SDL_SetRenderDrawColor(r, 250, 200, 0, 110);
        SDL_RenderFillRect(r, &ab);
    }

    if (b->em_cache) {                                      /* quadros no cache de quadros */
        SDL_SetRenderDrawColor(r, 0, 210, 120, 255);
        for (long q = 0; q < b->total; q++) {
            if (!b->em_cache[q])
                continue;
            long fim = q;
            while (fim + 1 < b->total && b->em_cache[fim + 1])
                fim++;                                      /* junta quadros vizinhos num retangulo so */
            SDL_Rect c = {x_do_quadro(a, b->total, q), a.y - 18,
                          x_do_quadro(a, b->total, fim + 1) - x_do_quadro(a, b->total, q), 10};
            if (c.w < 2) c.w = 2;
            SDL_RenderFillRect(r, &c);
            q = fim;
        }
    }

    SDL_SetRenderDrawColor(r, 255, 255, 255, 255);          /* cursor */
    SDL_Rect cur = {x_do_quadro(a, b->total, b->atual) - 6, a.y - 14, 12, a.h + 28};
    SDL_RenderFillRect(r, &cur);
}

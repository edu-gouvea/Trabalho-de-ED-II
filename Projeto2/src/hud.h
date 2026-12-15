/*
 * hud.h — Desenho de informacoes sobre o video: texto, paineis e a barra
 * de progresso.
 *
 * Papel no projeto: o player precisa escrever na tela (tempo, ajuda,
 * estatisticas), mas o SDL puro nao desenha texto e combinamos nao
 * adicionar dependencias (SDL_ttf). A solucao e uma fonte bitmap 5x7
 * embutida no codigo: cada letra e uma grade de 5x7 pixels, e cada pixel
 * aceso vira um retangulo preenchido (SDL_RenderFillRects).
 *
 * Todas as coordenadas sao as LOGICAS do renderer (3840x2160, ver
 * SDL_RenderSetLogicalSize no player): o SDL escala para a janela.
 */
#ifndef HUD_H
#define HUD_H

#include <SDL.h>
#include <stdbool.h>
#include <stdint.h>

/** Largura em pixels logicos de um texto desenhado com "escala". */
int hud_largura_texto(const char *texto, int escala);

/** Altura de uma linha de texto (glifo + espacamento). */
int hud_altura_linha(int escala);

/**
 * @brief Desenha texto com a cor atual do renderer. Minusculas viram
 *        maiusculas; caracteres sem glifo (acentos, por exemplo) viram '?'.
 * @param x, y canto superior esquerdo; @param escala tamanho de cada pixel do glifo.
 */
void hud_texto(SDL_Renderer *r, int x, int y, int escala, const char *texto);

/** Retangulo preto semitransparente (fundo de paineis). */
void hud_painel(SDL_Renderer *r, int x, int y, int w, int h, uint8_t alfa);

/** Painel com varias linhas de texto, ajustado ao conteudo. */
void hud_caixa_texto(SDL_Renderer *r, int x, int y, int escala,
                     const char *const *linhas, int n);

/** Dados para desenhar a barra de progresso. */
typedef struct {
    long total;               /**< quadros do video */
    long atual;               /**< quadro na tela */
    long marca_a, marca_b;    /**< trecho A-B (-1 = sem marca) */
    const uint8_t *em_cache;  /**< vetor [total]: 1 se o quadro esta no cache de quadros (ou NULL) */
} HudBarra;

/** Area da barra (inclui a margem clicavel) para uma tela logica L x A. */
SDL_Rect hud_area_barra(int largura, int altura);

/** Desenha a barra: fundo, parte reproduzida, trecho A-B, quadros em cache e o cursor. */
void hud_desenhar_barra(SDL_Renderer *r, const HudBarra *b, SDL_Rect area);

/** true se o ponto (logico) esta na barra ou perto dela (area clicavel). */
bool hud_ponto_na_barra(SDL_Rect area, int x, int y);

/** Converte uma coordenada x (logica) no quadro correspondente da barra. */
long hud_quadro_no_ponto(SDL_Rect area, long total, int x);

#endif

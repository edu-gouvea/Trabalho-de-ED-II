/*
 * testes.c — Testes unitarios dos modulos que nao dependem do arquivo.dat
 * nem de janela: tabela hash LRU, sequencia/reproducao, filtros e BMP.
 *
 * Rodar: make testes   (compila e executa; codigo de saida != 0 se falhar)
 *
 * Usamos um mini-"framework" de duas macros em vez de uma biblioteca de
 * testes para nao adicionar dependencias ao projeto. Os testes que usam a
 * arvore de verdade (video identico ao recuperado, trechos exportados) sao
 * feitos pelos proprios programas: ver README, secao "Validacao".
 */
#include "cache_hash.h"
#include "filtros.h"
#include "imagem.h"
#include "reproducao.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_testes, g_falhas;

#define VERIFICA(cond)                                                          \
    do {                                                                        \
        g_testes++;                                                             \
        if (!(cond)) {                                                          \
            g_falhas++;                                                         \
            fprintf(stderr, "FALHOU %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
        }                                                                       \
    } while (0)

#define IGUAL(a, b) VERIFICA((a) == (b))

/* ------------------------------------------------------------------ */
/* Tabela hash com LRU                                                 */
/* ------------------------------------------------------------------ */

/* Valores do cache: inteiros alocados; o callback conta as liberacoes. */
static void liberar_int(void *valor, void *ctx)
{
    (*(int *)ctx)++;
    free(valor);
}

static int *novo_int(int v)
{
    int *p = malloc(sizeof *p);
    if (!p)
        abort();
    *p = v;
    return p;
}

static void teste_cache_basico(void)
{
    int liberados = 0;
    CacheHash *c = cache_criar(3, 16, liberar_int, &liberados);   /* 3 entradas de tamanho 1 */
    VERIFICA(c != NULL);
    VERIFICA(cache_obter(c, 7) == NULL);                           /* falta */
    VERIFICA(cache_inserir(c, 7, novo_int(70), 1));
    int *v = cache_obter(c, 7);
    VERIFICA(v && *v == 70);                                       /* acerto */

    /* Substituir a mesma chave libera o valor antigo. */
    VERIFICA(cache_inserir(c, 7, novo_int(71), 1));
    IGUAL(liberados, 1);
    v = cache_obter(c, 7);
    VERIFICA(v && *v == 71);

    /* Valor maior que a capacidade: recusado, o chamador continua dono. */
    int *grande = novo_int(0);
    VERIFICA(!cache_inserir(c, 99, grande, 4));
    free(grande);

    CacheEstatisticas e;
    cache_estatisticas(c, &e);
    IGUAL(e.acertos, 2u);
    IGUAL(e.faltas, 1u);
    IGUAL(e.entradas, 1u);
    IGUAL(e.bytes_usados, 1u);
    cache_destruir(c);
    IGUAL(liberados, 2);   /* destruir libera o que restou */
}

static void teste_cache_lru(void)
{
    int liberados = 0;
    CacheHash *c = cache_criar(3, 16, liberar_int, &liberados);
    for (int k = 1; k <= 3; k++)
        cache_inserir(c, (uint64_t)k, novo_int(k), 1);   /* ordem de uso: 3 2 1 */
    VERIFICA(cache_obter(c, 1) != NULL);                  /* 1 vira o mais recente: 1 3 2 */
    VERIFICA(cache_contem(c, 2));                         /* consulta sem "usar": nao mexe na ordem */
    cache_inserir(c, 4, novo_int(4), 1);                  /* expulsa o menos recente: 2 */
    VERIFICA(!cache_contem(c, 2));
    VERIFICA(cache_contem(c, 1) && cache_contem(c, 3) && cache_contem(c, 4));
    cache_inserir(c, 5, novo_int(5), 2);                  /* precisa de 2: expulsa 3 e 1 */
    VERIFICA(!cache_contem(c, 3) && !cache_contem(c, 1));
    VERIFICA(cache_contem(c, 4) && cache_contem(c, 5));

    CacheEstatisticas e;
    cache_estatisticas(c, &e);
    IGUAL(e.remocoes_lru, 3u);
    IGUAL(e.bytes_usados, 3u);
    IGUAL(liberados, 3);

    cache_limpar(c);
    cache_estatisticas(c, &e);
    IGUAL(e.entradas, 0u);
    IGUAL(e.bytes_usados, 0u);
    cache_destruir(c);
    IGUAL(liberados, 5);
}

static void teste_cache_redimensiona(void)
{
    /* 16 baldes, fator de carga maximo 0,75: a 13a insercao redimensiona
     * para 32; com 1000 chaves chega a 2048 (1000/1024 > 0,75). */
    int liberados = 0;
    CacheHash *c = cache_criar(1u << 20, 16, liberar_int, &liberados);
    for (int k = 0; k < 1000; k++)
        cache_inserir(c, (uint64_t)k * 12150u, novo_int(k), 1);   /* chaves espacadas como os quadros */
    CacheEstatisticas e;
    cache_estatisticas(c, &e);
    IGUAL(e.entradas, 1000u);
    IGUAL(e.baldes, 2048u);
    IGUAL(e.redimensionamentos, 7u);   /* 16 -> 32 -> ... -> 2048 */
    VERIFICA((double)e.entradas / (double)e.baldes <= 0.75);
    VERIFICA(e.maior_cadeia <= 8);     /* hash de Fibonacci espalha bem chaves em progressao */
    bool todos = true;
    for (int k = 0; k < 1000; k++) {
        int *v = cache_obter(c, (uint64_t)k * 12150u);
        todos = todos && v && *v == k;
    }
    VERIFICA(todos);                   /* nada se perdeu no rehash */
    cache_destruir(c);
    IGUAL(liberados, 1000);
}

/* ------------------------------------------------------------------ */
/* Sequencia e reproducao                                              */
/* ------------------------------------------------------------------ */

static void teste_sequencia(void)
{
    Sequencia s = {.inicio = 8, .passo = 1, .lo = 0, .hi = 9, .loop = true};
    IGUAL(sequencia_quadro(&s, 0), 8);
    IGUAL(sequencia_quadro(&s, 2), 0);      /* 8, 9, 0: volta ao inicio */
    IGUAL(sequencia_ultima_posicao(&s), -1);

    s = (Sequencia){.inicio = 1, .passo = -1, .lo = 0, .hi = 9, .loop = true};
    IGUAL(sequencia_quadro(&s, 2), 9);      /* 1, 0, 9: de tras para frente com loop */

    s = (Sequencia){.inicio = 3, .passo = 4, .lo = 0, .hi = 9, .loop = false};
    IGUAL(sequencia_quadro(&s, 1), 7);
    IGUAL(sequencia_ultima_posicao(&s), 1); /* 3, 7 (11 ja passa do fim) */

    s = (Sequencia){.inicio = 5, .passo = -2, .lo = 2, .hi = 6, .loop = false};
    IGUAL(sequencia_ultima_posicao(&s), 1); /* 5, 3 */
}

static void teste_reproducao(void)
{
    Reproducao r;
    repro_iniciar(&r, 300, 30.0);
    IGUAL(repro_alvo(&r, 0.0), 0);          /* aguardando o primeiro quadro */
    repro_quadro_recebido(&r, 0, 0, 10.0);  /* relogio comeca em t = 10 s */
    IGUAL(repro_alvo(&r, 11.0), 30);        /* 1 s depois: posicao 30 */

    /* 2x: passo 2 mantendo 30 posicoes/s; 0,5x: passo 1 a 15 posicoes/s. */
    repro_mudar_velocidade(&r, +2, 11.0);
    VERIFICA(repro_velocidade(&r) == 2.0);
    IGUAL(r.seq.passo, 2);
    VERIFICA(r.taxa == 30.0);
    repro_mudar_velocidade(&r, -3, 11.0);
    VERIFICA(repro_velocidade(&r) == 0.5);
    IGUAL(r.seq.passo, 1);
    VERIFICA(r.taxa == 15.0);
    repro_mudar_velocidade(&r, -1, 11.0);
    repro_mudar_velocidade(&r, -1, 11.0);   /* nao passa do minimo */
    VERIFICA(repro_velocidade(&r) == 0.25);

    repro_inverter(&r, 11.0);
    IGUAL(r.seq.passo, -1);

    /* A-B marcado "ao contrario" (B antes de A) vira o trecho [10, 20]. */
    repro_ir_para(&r, 20, 12.0);
    repro_marcar_a(&r, 12.0);
    repro_ir_para(&r, 10, 12.0);
    repro_marcar_b(&r, 12.0);
    VERIFICA(repro_ab_ativo(&r));
    IGUAL(r.seq.lo, 10);
    IGUAL(r.seq.hi, 20);
    VERIFICA(r.seq.loop);
    repro_ir_para(&r, 200, 12.0);           /* pular para fora desfaz o A-B */
    VERIFICA(!repro_ab_ativo(&r));
    IGUAL(r.seq.hi, 299);

    /* Sem loop, para no ultimo quadro. */
    repro_inverter(&r, 13.0);
    repro_alternar_loop(&r, 13.0);
    VERIFICA(!r.seq.loop);
    repro_ir_para(&r, 298, 13.0);
    repro_quadro_recebido(&r, 0, 298, 13.0);
    VERIFICA(!r.no_fim);
    repro_quadro_recebido(&r, 1, 299, 17.0);   /* a 0,25x, 4 s por quadro */
    VERIFICA(r.no_fim && r.pausado);
}

/* ------------------------------------------------------------------ */
/* Filtros                                                             */
/* ------------------------------------------------------------------ */

enum { FL = 40, FA = 30, FTAM = FL * FA * 3 / 2 };

static void preencher_aleatorio(uint8_t *q, unsigned semente)
{
    for (int i = 0; i < FTAM; i++) {
        semente = semente * 1103515245u + 12345u;
        q[i] = (uint8_t)(semente >> 16);
    }
}

/* Desfoque de referencia, direto da definicao (media da janela, cortada
 * nas bordas, arredondada), sem nenhuma das otimizacoes de filtros.c. */
static void desfoque_ingenuo(const uint8_t *y, uint8_t *saida, int R)
{
    static uint8_t h[FL * FA];
    for (int lin = 0; lin < FA; lin++)
        for (int x = 0; x < FL; x++) {
            int soma = 0, n = 0;
            for (int k = x - R; k <= x + R; k++)
                if (k >= 0 && k < FL) { soma += y[lin * FL + k]; n++; }
            h[lin * FL + x] = (uint8_t)((soma + n / 2) / n);
        }
    for (int lin = 0; lin < FA; lin++)
        for (int x = 0; x < FL; x++) {
            int soma = 0, n = 0;
            for (int k = lin - R; k <= lin + R; k++)
                if (k >= 0 && k < FA) { soma += h[k * FL + x]; n++; }
            saida[lin * FL + x] = (uint8_t)((soma + n / 2) / n);
        }
}

static void teste_filtros(void)
{
    Filtros *f = filtros_criar(FL, FA);
    VERIFICA(f != NULL);
    static uint8_t orig[FTAM], out[FTAM], out2[FTAM], ref[FL * FA];
    preencher_aleatorio(orig, 42);
    AjusteImagem a = ajuste_neutro();
    VERIFICA(!ajuste_ativo(&a));

    a.tipo = FILTRO_CINZA;
    filtros_aplicar(f, &a, orig, out);
    VERIFICA(memcmp(out, orig, FL * FA) == 0);            /* brilho intacto */
    bool cinza = true;
    for (int i = FL * FA; i < FTAM; i++)
        cinza = cinza && out[i] == 128;
    VERIFICA(cinza);

    a.tipo = FILTRO_NEGATIVO;                             /* negativo duas vezes = original */
    filtros_aplicar(f, &a, orig, out);
    VERIFICA(out[0] == 255 - orig[0]);
    filtros_aplicar(f, &a, out, out2);
    VERIFICA(memcmp(out2, orig, FTAM) == 0);

    /* Sobel: imagem lisa -> sem bordas; degrau vertical -> borda na coluna do degrau. */
    static uint8_t liso[FTAM];
    memset(liso, 100, sizeof liso);
    a.tipo = FILTRO_BORDAS;
    filtros_aplicar(f, &a, liso, out);
    bool zero = true;
    for (int i = 0; i < FL * FA; i++)
        zero = zero && out[i] == 0;
    VERIFICA(zero);
    static uint8_t degrau[FTAM];
    memset(degrau, 128, sizeof degrau);
    for (int lin = 0; lin < FA; lin++)
        for (int x = FL / 2; x < FL; x++)
            degrau[lin * FL + x] = 138;                   /* salto de 10 */
    filtros_aplicar(f, &a, degrau, out);
    IGUAL(out[10 * FL + FL / 2], 40);                     /* |Gx| = (1+2+1)*10 */
    IGUAL(out[10 * FL + FL / 2 - 1], 40);
    IGUAL(out[10 * FL + 5], 0);                           /* longe do degrau */

    /* Desfoque: imagem lisa continua lisa; aleatoria = definicao (+-1 do ponto fixo). */
    a.tipo = FILTRO_DESFOQUE;
    filtros_aplicar(f, &a, liso, out);
    VERIFICA(memcmp(out, liso, FTAM) == 0);
    filtros_aplicar(f, &a, orig, out);
    desfoque_ingenuo(orig, ref, 6);
    int maior_dif = 0;
    for (int i = 0; i < FL * FA; i++) {
        int d = abs(out[i] - ref[i]);
        maior_dif = d > maior_dif ? d : maior_dif;
    }
    VERIFICA(maior_dif <= 1);
    VERIFICA(memcmp(out + FL * FA, orig + FL * FA, FTAM - FL * FA) == 0);   /* cor intacta */

    /* Brilho e contraste com saturacao: Y' = (Y-128)*c + 128 + b. */
    a = ajuste_neutro();
    a.brilho = 100;
    filtros_aplicar(f, &a, liso, out);
    IGUAL(out[0], 200);
    a.brilho = 0;
    a.contraste = 3.0;
    filtros_aplicar(f, &a, liso, out);
    IGUAL(out[0], 44);                                    /* (100-128)*3+128 */
    a.brilho = -128;
    filtros_aplicar(f, &a, liso, out);
    IGUAL(out[0], 0);                                     /* satura em 0 */
    IGUAL(out[FL * FA], 100);                             /* U intacto */
    filtros_destruir(f);
}

/* ------------------------------------------------------------------ */
/* BMP                                                                 */
/* ------------------------------------------------------------------ */

static uint32_t le_u32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void teste_imagem(void)
{
    uint8_t r, g, b;
    imagem_yuv_para_rgb(16, 128, 128, &r, &g, &b);        /* preto */
    VERIFICA(r == 0 && g == 0 && b == 0);
    imagem_yuv_para_rgb(235, 128, 128, &r, &g, &b);       /* branco */
    VERIFICA(r == 255 && g == 255 && b == 255);
    imagem_yuv_para_rgb(81, 90, 240, &r, &g, &b);         /* vermelho BT.601 */
    VERIFICA(r == 255 && g == 0 && b == 0);
    imagem_yuv_para_rgb(41, 240, 110, &r, &g, &b);        /* azul BT.601 */
    VERIFICA(r == 0 && g == 0 && b == 255);

    /* 6x2: linha de 18 bytes completada para 20; pixels de baixo para cima. */
    uint8_t yuv[6 * 2 + 3 + 3];
    memset(yuv, 128, sizeof yuv);
    memset(yuv, 16, 6);                                   /* linha de cima preta */
    memset(yuv + 6, 235, 6);                              /* linha de baixo branca */
    char erro[128];
    const char *caminho = "build/teste_imagem.bmp";
    VERIFICA(imagem_salvar_bmp(caminho, yuv, 6, 2, erro, sizeof erro));
    uint8_t arq[128];
    FILE *fp = fopen(caminho, "rb");
    size_t n = fp ? fread(arq, 1, sizeof arq, fp) : 0;
    if (fp)
        fclose(fp);
    remove(caminho);
    IGUAL(n, 54u + 2 * 20);
    VERIFICA(arq[0] == 'B' && arq[1] == 'M');
    IGUAL(le_u32(arq + 2), 94u);                          /* tamanho do arquivo */
    IGUAL(le_u32(arq + 10), 54u);                         /* inicio dos pixels */
    IGUAL(le_u32(arq + 18), 6u);
    IGUAL(le_u32(arq + 22), 2u);
    IGUAL(arq[54], 255);                                  /* 1a linha gravada = de baixo (branca) */
    IGUAL(arq[54 + 18], 0);                               /* preenchimento */
    IGUAL(arq[54 + 20], 0);                               /* 2a linha gravada = de cima (preta) */

    VERIFICA(!imagem_salvar_bmp(caminho, yuv, 5, 2, erro, sizeof erro));   /* largura impar */
}

int main(void)
{
    teste_cache_basico();
    teste_cache_lru();
    teste_cache_redimensiona();
    teste_sequencia();
    teste_reproducao();
    teste_filtros();
    teste_imagem();
    printf("%d verificacoes, %d falha(s)\n", g_testes, g_falhas);
    return g_falhas ? 1 : 0;
}

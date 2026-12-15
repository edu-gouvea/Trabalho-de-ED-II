/*
 * player.c — Player SDL que le os quadros DIRETAMENTE da arvore B+, pela
 * funcao de busca (nunca do arquivo recuperado). Fases 2 e 3.
 *
 * Arquitetura:
 *   - leitor.c: threads trabalhadoras chamam ler_quadro() (fonte_video.c),
 *     que faz 12.150 buscas na arvore por quadro, e deixam os quadros
 *     prontos numa fila circular;
 *   - reproducao.c: regras de pausa, pulos e relogio (sem SDL);
 *   - hud.c: texto, paineis e barra de progresso;
 *   - este arquivo: janela, eventos (teclado e mouse), textura e desenho.
 *
 * Temporizacao por relogio: o quadro que deveria estar na tela no instante
 * t e a posicao floor((t - t0) * taxa). A cada volta do laco pedimos ao
 * leitor o quadro pronto mais recente ate essa posicao. Se a leitura
 * atrasar, posicoes sao puladas (quadros descartados) e o video continua
 * sincronizado com o relogio, em vez de ficar em camera lenta.
 */
#include "hud.h"
#include "imagem.h"
#include "leitor.h"
#include "reproducao.h"
#include "util.h"
#include "video.h"

#include <SDL.h>
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JANELA_LARGURA 1280
#define JANELA_ALTURA   720
#define PULO_SEGUNDOS   5.0
#define MAX_ROTEIRO     128

typedef struct {
    const char *dados, *raiz;
    FonteBusca busca;
    int trabalhadoras;
    size_t cache_mb;
    double cache_quadros_mb; /* cache de quadros (hash LRU); 0 desliga */
    double fps;
    double duracao;          /* > 0: encerra sozinho apos N segundos (testes) */
    const char *roteiro;     /* acoes automaticas "t:tecla;t:clique@frac" (testes e demo) */
} Opcoes;

/* Uma acao do roteiro: no instante t (s desde o inicio), simula uma tecla
 * ou um clique na barra de progresso. */
typedef struct {
    double t;
    SDL_Keycode tecla;       /* SDLK_UNKNOWN se for clique */
    double fracao;           /* posicao do clique na barra (0..1) */
} AcaoRoteiro;

/** Tudo que o player precisa, num unico contexto passado por ponteiro. */
typedef struct {
    const Opcoes *o;
    SDL_Window *janela;
    SDL_Renderer *renderer;
    SDL_Texture *textura;
    Leitor *leitor;
    Reproducao repro;
    uint8_t *quadro;          /* quadro na tela (ja com o filtro, se houver) */
    bool tem_quadro;          /* ja exibiu ao menos um quadro */

    bool osd;                 /* mostra barra e linha de estado */
    bool arrastando;          /* botao do mouse pressionado sobre a barra */
    long quadro_arraste;      /* ultimo quadro pedido pelo mouse */

    bool capturar_janela;     /* F12: salvar a proxima imagem desenhada */
    bool mostrar_estat;       /* I: painel de estatisticas */
    bool mostrar_ajuda;       /* H: lista de teclas */
    AjusteImagem ajuste;      /* filtro, brilho e contraste escolhidos */
    uint8_t *em_cache;        /* [total]: quadros no cache de quadros (para a barra) */
    AcaoRoteiro roteiro[MAX_ROTEIRO];
    int n_roteiro, prox_roteiro;

    /* fps medido em janelas de ~1 s */
    double fps_medido;
    uint64_t exibidos_janela;
    double inicio_janela;
} Player;

/* Relogio de alta resolucao do SDL. */
static double relogio(void)
{
    static double freq = 0;
    if (freq == 0)
        freq = (double)SDL_GetPerformanceFrequency();
    return (double)SDL_GetPerformanceCounter() / freq;
}

/* ------------------------------------------------------------------ */
/* Linha de comando                                                    */
/* ------------------------------------------------------------------ */

static void uso(const char *p)
{
    fprintf(stderr,
            "Uso: %s [opcoes]\n"
            "  -d, --dados ARQ        arvore B+ (padrao arquivos/arquivo.dat)\n"
            "  -r, --raiz ARQ         raiz da arvore (padrao arquivos/raizABM.dat)\n"
            "  -t, --trabalhadoras N  threads de leitura (padrao 3)\n"
            "      --cache-mb MB      cache de nos por thread (padrao 32)\n"
            "      --cache-quadros-mb MB  cache de quadros, hash LRU (padrao 373 = 30 quadros; 0 desliga)\n"
            "      --busca-original   usa bmais_buscar sem cache (lento; para comparar)\n"
            "      --fps F            taxa de reproducao (padrao 30)\n"
            "      --duracao S        fecha sozinho apos S segundos (testes)\n"
            "      --roteiro R        acoes automaticas, ex.: \"2:Space;3:Right;4:clique@0.5;5:F12\"\n"
            "                         (nomes de tecla do SDL: Space, Left, Right, Home, End, R, L...)\n", p);
}

static bool ler_num(const char *s, double *v)
{
    char *fim;
    errno = 0;
    double x = strtod(s, &fim);
    if (errno || fim == s || *fim || !(x > 0))
        return false;
    *v = x;
    return true;
}

static int ler_opcoes(int argc, char **argv, Opcoes *o)
{
    *o = (Opcoes){"arquivos/arquivo.dat", "arquivos/raizABM.dat", FONTE_BUSCA_CACHE, 3, 32,
                  373, VIDEO_FPS, 0, NULL};
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        double x;
        if (!strcmp(a, "-h") || !strcmp(a, "--ajuda"))
            return -1;
        if (!strcmp(a, "--busca-original")) {
            o->busca = FONTE_BUSCA_ORIGINAL;
            continue;
        }
        if (i + 1 >= argc) {
            fprintf(stderr, "Opcao desconhecida ou sem valor: %s\n", a);
            return 1;
        }
        const char *v = argv[++i];
        if (!strcmp(a, "-d") || !strcmp(a, "--dados")) o->dados = v;
        else if (!strcmp(a, "-r") || !strcmp(a, "--raiz")) o->raiz = v;
        else if ((!strcmp(a, "-t") || !strcmp(a, "--trabalhadoras")) && ler_num(v, &x) && x <= 8)
            o->trabalhadoras = (int)x;
        else if (!strcmp(a, "--cache-mb") && ler_num(v, &x)) o->cache_mb = (size_t)x;
        else if (!strcmp(a, "--cache-quadros-mb") && (!strcmp(v, "0") || ler_num(v, &x)))
            o->cache_quadros_mb = strcmp(v, "0") ? x : 0;
        else if (!strcmp(a, "--fps") && ler_num(v, &x) && x <= 240) o->fps = x;
        else if (!strcmp(a, "--duracao") && ler_num(v, &x)) o->duracao = x;
        else if (!strcmp(a, "--roteiro")) o->roteiro = v;
        else {
            fprintf(stderr, "Opcao ou valor invalido: %s %s\n", a, v);
            return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Desenho                                                             */
/* ------------------------------------------------------------------ */

/* Envia o quadro (planos Y, U, V consecutivos) para a textura IYUV. */
static bool enviar_textura(Player *p, const uint8_t *yuv)
{
    const uint8_t *y = yuv;
    const uint8_t *u = y + VIDEO_TAM_Y;
    const uint8_t *v = u + VIDEO_TAM_UV;
    if (SDL_UpdateYUVTexture(p->textura, NULL, y, VIDEO_LARGURA,
                             u, VIDEO_LARGURA / 2, v, VIDEO_LARGURA / 2) != 0) {
        fprintf(stderr, "SDL_UpdateYUVTexture falhou: %s\n", SDL_GetError());
        return false;
    }
    return true;
}

/* Monta as linhas do painel de estatisticas (tecla I). As mesmas linhas
 * vao para a tela e para o terminal. Texto sem acentos: a fonte 5x7 so tem
 * ASCII. */
#define MAX_LINHAS_ESTAT 16
static int montar_estatisticas(Player *p, char linhas[][128])
{
    LeitorEstat e;
    leitor_estatisticas(p->leitor, &e);
    const Reproducao *r = &p->repro;
    int n = 0;

    snprintf(linhas[n++], 128, "ESTATISTICAS  (I fecha)");
    if (e.tem_cache_quadros) {
        const CacheEstatisticas *h = &e.quadros;
        uint64_t acessos = h->acertos + h->faltas;
        snprintf(linhas[n++], 128, "CACHE DE QUADROS (HASH + LRU, CHAVE = NUMERO DO QUADRO)");
        snprintf(linhas[n++], 128, "  ACERTOS %" PRIu64 "  FALTAS %" PRIu64 "  TAXA DE ACERTO %.1f%%",
                 h->acertos, h->faltas, acessos ? 100.0 * (double)h->acertos / (double)acessos : 0.0);
        snprintf(linhas[n++], 128, "  OCUPACAO %zu QUADROS (%.0f DE %.0f MB)  EXPULSOES LRU %" PRIu64,
                 h->entradas, (double)h->bytes_usados / 1048576.0,
                 (double)h->capacidade_bytes / 1048576.0, h->remocoes_lru);
        snprintf(linhas[n++], 128, "  BALDES %zu  FATOR DE CARGA %.2f  MAIOR CADEIA %zu",
                 h->baldes, h->baldes ? (double)h->entradas / (double)h->baldes : 0.0, h->maior_cadeia);
        snprintf(linhas[n++], 128, "  COLISOES %" PRIu64 "  REDIMENSIONAMENTOS %" PRIu64,
                 h->colisoes, h->redimensionamentos);
    } else {
        snprintf(linhas[n++], 128, "CACHE DE QUADROS DESLIGADO (--cache-quadros-mb 0)");
    }
    snprintf(linhas[n++], 128, "TEMPO PARA OBTER UM QUADRO");
    snprintf(linhas[n++], 128, "  DO CACHE: %.1f MS (%" PRIu64 " VEZES)   PELA ARVORE: %.1f MS (%" PRIu64 " VEZES)",
             e.ms_cache, e.obtidos_cache, e.ms_arvore, e.obtidos_arvore);
    if (e.fonte.tem_cache) {
        const CacheEstatisticas *h = &e.fonte.cache.hash;
        uint64_t acessos = h->acertos + h->faltas;
        snprintf(linhas[n++], 128, "CACHE DE NOS DA ARVORE (HASH + LRU, %d THREADS)", p->o->trabalhadoras);
        snprintf(linhas[n++], 128, "  ACERTO %.2f%%  NOS LIDOS DO DISCO %" PRIu64 " (%.0f MB)",
                 acessos ? 100.0 * (double)h->acertos / (double)acessos : 0.0,
                 e.fonte.cache.nos_lidos_disco, (double)e.fonte.cache.bytes_lidos_disco / 1048576.0);
    }
    if (e.filtrados)
        snprintf(linhas[n++], 128, "FILTRO: %.1f MS POR QUADRO (NAS THREADS DE LEITURA)", e.ms_filtro);
    snprintf(linhas[n++], 128, "REPRODUCAO");
    snprintf(linhas[n++], 128, "  EXIBIDOS %" PRIu64 "  DESCARTADOS %" PRIu64 "  FPS %.1f  BUSCAS NA ARVORE %" PRIu64,
             r->exibidos, r->descartados, p->fps_medido, e.fonte.buscas);
    return n;
}

static void imprimir_estatisticas(Player *p)
{
    char linhas[MAX_LINHAS_ESTAT][128];
    int n = montar_estatisticas(p, linhas);
    printf("\n");
    for (int i = 0; i < n; i++)
        printf("%s\n", linhas[i]);
}

static void desenhar_estatisticas(Player *p)
{
    char linhas[MAX_LINHAS_ESTAT][128];
    const char *ptr[MAX_LINHAS_ESTAT];
    int n = montar_estatisticas(p, linhas);
    for (int i = 0; i < n; i++)
        ptr[i] = linhas[i];
    hud_caixa_texto(p->renderer, 60, 60, 5, ptr, n);
}

static void desenhar_osd(Player *p)
{
    const Reproducao *r = &p->repro;
    char agora[16], total[16], linha[256];
    util_formatar_mmss(repro_segundos(r), agora, sizeof agora);
    util_formatar_mmss((double)r->total / r->fps, total, sizeof total);
    char ab[64] = "";
    if (repro_ab_ativo(r))
        snprintf(ab, sizeof ab, "   A-B %ld-%ld", r->seq.lo + 1, r->seq.hi + 1);
    else if (r->marca_a >= 0)
        snprintf(ab, sizeof ab, "   A EM %ld (FALTA B)", r->marca_a + 1);
    else if (r->marca_b >= 0)
        snprintf(ab, sizeof ab, "   B EM %ld (FALTA A)", r->marca_b + 1);
    char filtro[80] = "";
    if (ajuste_ativo(&p->ajuste))
        snprintf(filtro, sizeof filtro, "   FILTRO %s%s", filtro_nome(p->ajuste.tipo),
                 p->ajuste.brilho || p->ajuste.contraste != 1.0 ? " +AJUSTE" : "");
    snprintf(linha, sizeof linha, "%s / %s   QUADRO %ld/%ld   %s %gX%s%s%s%s",
             agora, total, r->quadro_atual + 1, r->total,
             r->direcao > 0 ? ">>" : "<<", repro_velocidade(r),
             r->loop ? "   LOOP" : "", ab, filtro,
             r->no_fim ? "   [FIM]" : r->pausado ? "   [PAUSADO]" : "");
    SDL_Rect barra = hud_area_barra(VIDEO_LARGURA, VIDEO_ALTURA);
    int escala = 5;
    int y = barra.y - 40 - hud_altura_linha(escala);
    hud_painel(p->renderer, barra.x - 20, y - 16,
               hud_largura_texto(linha, escala) + 40, hud_altura_linha(escala) + 16, 150);
    SDL_SetRenderDrawColor(p->renderer, 255, 255, 255, 255);
    hud_texto(p->renderer, barra.x, y, escala, linha);

    /* Linha extra com os valores de brilho/contraste, acima da de estado. */
    if (p->ajuste.brilho || p->ajuste.contraste != 1.0) {
        char aj[64];
        snprintf(aj, sizeof aj, "BRILHO %+d   CONTRASTE %.2f", p->ajuste.brilho, p->ajuste.contraste);
        int ya = y - hud_altura_linha(escala) - 20;
        hud_painel(p->renderer, barra.x - 20, ya - 16, hud_largura_texto(aj, escala) + 40,
                   hud_altura_linha(escala) + 16, 150);
        SDL_SetRenderDrawColor(p->renderer, 255, 255, 255, 255);
        hud_texto(p->renderer, barra.x, ya, escala, aj);
    }

    leitor_quadros_em_cache(p->leitor, p->em_cache, r->total);
    HudBarra b = {r->total, r->quadro_atual, r->marca_a, r->marca_b, p->em_cache};
    hud_desenhar_barra(p->renderer, &b, barra);
}

static void salvar_janela(Player *p);

/* Lista de teclas: a mesma tabela alimenta o painel (H) e o terminal. */
static const char *const AJUDA[] = {
    "TECLAS  (H FECHA)",
    "ESPACO         PAUSA / CONTINUA",
    "<- / ->        VOLTA / AVANCA 5 S",
    ",  /  .        QUADRO ANTERIOR / PROXIMO (PAUSA)",
    "HOME / END     INICIO / FIM",
    "CLIQUE/ARRASTE NA BARRA: PULA PARA O PONTO",
    "R              INVERTE A DIRECAO",
    "-  /  +        VELOCIDADE 0.25X A 4X",
    "L              LOOP LIGA/DESLIGA",
    "A / B / X      MARCA INICIO / FIM DO TRECHO, LIMPA",
    "1 A 5          CINZA, NEGATIVO, SEPIA, BORDAS, DESFOQUE",
    "CIMA / BAIXO   BRILHO",
    "PGUP / PGDN    CONTRASTE",
    "0              SEM FILTRO E SEM AJUSTES",
    "S              SALVA O QUADRO EM BMP (4K)",
    "F12            SALVA A JANELA (COM HUD)",
    "I              ESTATISTICAS (CACHE, TEMPOS)",
    "O              MOSTRA/ESCONDE A BARRA",
    "ESC / Q        SAIR",
};
#define N_AJUDA ((int)(sizeof AJUDA / sizeof AJUDA[0]))

static void imprimir_ajuda(void)
{
    printf("\n");
    for (int i = 0; i < N_AJUDA; i++)
        printf("  %s\n", AJUDA[i]);
    printf("\n");
    fflush(stdout);
}

static void desenhar_ajuda(Player *p)
{
    /* Canto superior direito, para nao cobrir o painel de estatisticas. */
    int escala = 5, larg = 0;
    for (int i = 0; i < N_AJUDA; i++) {
        int w = hud_largura_texto(AJUDA[i], escala);
        larg = w > larg ? w : larg;
    }
    hud_caixa_texto(p->renderer, VIDEO_LARGURA - larg - 100, 60, escala, AJUDA, N_AJUDA);
}

static void desenhar(Player *p)
{
    SDL_SetRenderDrawColor(p->renderer, 0, 0, 0, 255);
    SDL_RenderClear(p->renderer);
    /* Com SDL_RenderSetLogicalSize(3840x2160) o SDL escala para a janela
     * mantendo 16:9 e preenche o resto com barras pretas. */
    if (p->tem_quadro)
        SDL_RenderCopy(p->renderer, p->textura, NULL, NULL);
    if (p->osd)
        desenhar_osd(p);
    if (p->mostrar_estat)
        desenhar_estatisticas(p);
    if (p->mostrar_ajuda)
        desenhar_ajuda(p);
    if (p->capturar_janela) {
        salvar_janela(p);
        p->capturar_janela = false;
    }
    SDL_RenderPresent(p->renderer);
}

static void atualizar_titulo(Player *p)
{
    const Reproducao *r = &p->repro;
    char agora[16], total[16], titulo[256];
    util_formatar_mmss(repro_segundos(r), agora, sizeof agora);
    util_formatar_mmss((double)r->total / r->fps, total, sizeof total);
    snprintf(titulo, sizeof titulo,
             "Player B+ | quadro %ld/%ld | %s / %s | %gx %s | %.1f fps | descartados %" PRIu64 " | %s%s",
             r->quadro_atual + 1, r->total, agora, total, repro_velocidade(r),
             r->direcao > 0 ? ">>" : "<<", p->fps_medido, r->descartados,
             p->o->busca == FONTE_BUSCA_CACHE ? "busca c/ cache" : "busca original",
             r->pausado ? " | PAUSADO" : "");
    SDL_SetWindowTitle(p->janela, titulo);
}

/* ------------------------------------------------------------------ */
/* Reproducao                                                          */
/* ------------------------------------------------------------------ */

/* Uma volta da reproducao: repassa ao leitor uma sequencia nova (se houve
 * pulo), calcula a posicao do relogio e busca o quadro pronto mais recente.
 * Devolve true se um quadro novo chegou. */
static bool avancar(Player *p, double agora)
{
    Reproducao *r = &p->repro;
    if (r->reiniciar_leitor) {
        leitor_reiniciar(p->leitor, &r->seq);
        r->reiniciar_leitor = false;
    }
    int64_t alvo = repro_alvo(r, agora);
    if (alvo < 0)
        return false;
    leitor_definir_alvo(p->leitor, alvo, r->taxa);
    if (alvo <= r->ultima)
        return false;

    long quadro;
    int64_t pos;
    if (!leitor_obter(p->leitor, r->ultima, alvo, p->quadro, &quadro, &pos))
        return false;
    repro_quadro_recebido(r, pos, quadro, agora);
    p->exibidos_janela++;
    return true;
}

/* Quanto esperar por eventos antes da proxima verificacao do relogio. */
static int espera_ms(const Player *p, double agora)
{
    const Reproducao *r = &p->repro;
    if (r->aguardando)
        return 10;
    if (r->pausado)
        return 50;
    double proximo = r->t0 + (double)(r->ultima + 1) / r->taxa;
    double ms = (proximo - agora) * 1e3;
    if (ms <= 0)
        return 2;   /* atrasado: o evento do leitor acorda o laco quando o quadro ficar pronto */
    return ms > 50 ? 50 : (int)ms;
}

/* ------------------------------------------------------------------ */
/* Roteiro automatico e captura da janela (testes, documentacao, demo) */
/* ------------------------------------------------------------------ */

/* Le "t:acao;t:acao;...". Acao = nome de tecla do SDL ou clique@fracao. */
static bool ler_roteiro(Player *p, const char *texto)
{
    char buf[2048];
    if (strlen(texto) >= sizeof buf)
        return false;
    strcpy(buf, texto);
    for (char *item = strtok(buf, ";"); item; item = strtok(NULL, ";")) {
        char *dois_pontos = strchr(item, ':');
        if (!dois_pontos || p->n_roteiro == MAX_ROTEIRO)
            return false;
        *dois_pontos = '\0';
        AcaoRoteiro a = {atof(item), SDLK_UNKNOWN, 0};
        const char *acao = dois_pontos + 1;
        if (!strncmp(acao, "clique@", 7)) {
            a.fracao = atof(acao + 7);
        } else {
            a.tecla = SDL_GetKeyFromName(acao);
            if (a.tecla == SDLK_UNKNOWN) {
                fprintf(stderr, "Roteiro: tecla desconhecida '%s'\n", acao);
                return false;
            }
        }
        p->roteiro[p->n_roteiro++] = a;
    }
    return true;
}

/* Injeta na fila do SDL os eventos cuja hora chegou: o player os trata
 * exatamente como se viessem do teclado/mouse. */
static void executar_roteiro(Player *p, double desde_inicio)
{
    while (p->prox_roteiro < p->n_roteiro && p->roteiro[p->prox_roteiro].t <= desde_inicio) {
        const AcaoRoteiro *a = &p->roteiro[p->prox_roteiro++];
        SDL_Event ev;
        SDL_zero(ev);
        if (a->tecla != SDLK_UNKNOWN) {
            ev.type = SDL_KEYDOWN;
            ev.key.keysym.sym = a->tecla;
            SDL_PushEvent(&ev);
        } else {
            SDL_Rect b = hud_area_barra(VIDEO_LARGURA, VIDEO_ALTURA);
            ev.type = SDL_MOUSEBUTTONDOWN;
            ev.button.button = SDL_BUTTON_LEFT;
            ev.button.x = b.x + (int)(a->fracao * b.w);
            ev.button.y = b.y + b.h / 2;
            SDL_PushEvent(&ev);
            ev.type = SDL_MOUSEBUTTONUP;
            SDL_PushEvent(&ev);
        }
    }
}

/* Tecla S: grava o quadro atual em resolucao total (3840x2160), com o
 * filtro aplicado e sem o HUD, convertendo YUV -> RGB (BT.601) em imagem.c.
 * Roda na thread principal (~0,1-0,2 s para 25 MB); durante a reproducao
 * isso causa alguns descartes, o que e aceitavel para uma captura. */
static void capturar_quadro(Player *p)
{
    if (!p->tem_quadro)
        return;
    char nome[128], erro[256];
    if (p->ajuste.tipo != FILTRO_NENHUM || p->ajuste.brilho || p->ajuste.contraste != 1.0)
        snprintf(nome, sizeof nome, "saida/captura_q%03ld_%s.bmp", p->repro.quadro_atual + 1,
                 p->ajuste.tipo == FILTRO_NENHUM ? "ajuste" : filtro_nome(p->ajuste.tipo));
    else
        snprintf(nome, sizeof nome, "saida/captura_q%03ld.bmp", p->repro.quadro_atual + 1);
    for (char *c = nome; *c; c++)   /* "BORDAS (SOBEL)" -> nome de arquivo sem espacos */
        if (*c == ' ' || *c == '(' || *c == ')')
            *c = '_';
    if (!util_criar_diretorio_pai(nome)) {
        fprintf(stderr, "Falha ao criar o diretorio de %s\n", nome);
        return;
    }
    if (imagem_salvar_bmp(nome, p->quadro, VIDEO_LARGURA, VIDEO_ALTURA, erro, sizeof erro))
        printf("Quadro %ld salvo em %s\n", p->repro.quadro_atual + 1, nome);
    else
        fprintf(stderr, "Falha na captura: %s\n", erro);
}

/* Salva o que esta desenhado na janela (video + HUD) como BMP. Precisa ser
 * chamada depois de desenhar e ANTES de SDL_RenderPresent. */
static void salvar_janela(Player *p)
{
    int w, h;
    if (SDL_GetRendererOutputSize(p->renderer, &w, &h) != 0)
        return;
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!s)
        return;
    /* O tamanho logico faz o SDL interpretar retangulos em coordenadas
     * logicas; desligamos por um instante para ler a saida inteira. */
    SDL_RenderSetLogicalSize(p->renderer, 0, 0);
    int rc = SDL_RenderReadPixels(p->renderer, NULL, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch);
    SDL_RenderSetLogicalSize(p->renderer, VIDEO_LARGURA, VIDEO_ALTURA);
    char nome[128];
    snprintf(nome, sizeof nome, "saida/janela_q%03ld_%u.bmp", p->repro.quadro_atual, SDL_GetTicks());
    if (rc == 0 && util_criar_diretorio_pai(nome) && SDL_SaveBMP(s, nome) == 0)
        printf("Janela salva em %s\n", nome);
    else
        fprintf(stderr, "Falha ao salvar a janela: %s\n", SDL_GetError());
    SDL_FreeSurface(s);
}

/* ------------------------------------------------------------------ */
/* Eventos                                                             */
/* ------------------------------------------------------------------ */

/* Converte a posicao do mouse em quadro e pula para ele. Durante o
 * arraste so pula quando o quadro muda, para nao reiniciar o leitor a cada
 * pixel de movimento. */
static void pular_pelo_mouse(Player *p, int x, double agora)
{
    SDL_Rect barra = hud_area_barra(VIDEO_LARGURA, VIDEO_ALTURA);
    long q = hud_quadro_no_ponto(barra, p->repro.total, x);
    if (q != p->quadro_arraste) {
        p->quadro_arraste = q;
        repro_ir_para(&p->repro, q, agora);
    }
}

/* Teclas de filtro: 0 limpa tudo; 1-5 escolhem (ou desligam, se repetido);
 * setas cima/baixo = brilho; PageUp/PageDown = contraste. O leitor recebe o
 * ajuste novo e a sequencia recomeca no quadro atual para remonta-lo. */
static void mudar_filtro(Player *p, SDL_Keycode k, double agora)
{
    AjusteImagem *a = &p->ajuste;
    if (k == SDLK_0) {
        *a = ajuste_neutro();
    } else if (k >= SDLK_1 && k <= SDLK_5) {
        TipoFiltro t = (TipoFiltro)(FILTRO_CINZA + (k - SDLK_1));
        a->tipo = a->tipo == t ? FILTRO_NENHUM : t;
    } else if (k == SDLK_UP && a->brilho < 128) {
        a->brilho += 16;
    } else if (k == SDLK_DOWN && a->brilho > -128) {
        a->brilho -= 16;
    } else if (k == SDLK_PAGEUP && a->contraste < 3.0) {
        a->contraste += 0.25;
    } else if (k == SDLK_PAGEDOWN && a->contraste > 0.25) {
        a->contraste -= 0.25;
    } else {
        return;
    }
    leitor_definir_ajuste(p->leitor, a);
    repro_recarregar(&p->repro, agora);
}

/* Trata um evento. Devolve false se o usuario pediu para sair. */
static bool tratar_evento(Player *p, const SDL_Event *ev, bool *redesenhar)
{
    double agora = relogio();
    Reproducao *r = &p->repro;

    switch (ev->type) {
    case SDL_QUIT:
        return false;

    case SDL_WINDOWEVENT:
        *redesenhar = true;
        break;

    case SDL_MOUSEBUTTONDOWN:
        /* Com tamanho logico definido, o SDL ja converte o mouse para
         * coordenadas 3840x2160. */
        if (ev->button.button == SDL_BUTTON_LEFT && p->osd
            && hud_ponto_na_barra(hud_area_barra(VIDEO_LARGURA, VIDEO_ALTURA), ev->button.x, ev->button.y)) {
            p->arrastando = true;
            p->quadro_arraste = -1;
            pular_pelo_mouse(p, ev->button.x, agora);
        }
        break;
    case SDL_MOUSEMOTION:
        if (p->arrastando)
            pular_pelo_mouse(p, ev->motion.x, agora);
        break;
    case SDL_MOUSEBUTTONUP:
        if (ev->button.button == SDL_BUTTON_LEFT)
            p->arrastando = false;
        break;

    case SDL_KEYDOWN:
        *redesenhar = true;
        switch (ev->key.keysym.sym) {
        case SDLK_ESCAPE:
        case SDLK_q:      return false;
        case SDLK_SPACE:  repro_alternar_pausa(r, agora); break;
        case SDLK_RIGHT:  repro_avancar_segundos(r, +PULO_SEGUNDOS, agora); break;
        case SDLK_LEFT:   repro_avancar_segundos(r, -PULO_SEGUNDOS, agora); break;
        case SDLK_PERIOD: repro_passo_quadro(r, +1, agora); break;
        case SDLK_COMMA:  repro_passo_quadro(r, -1, agora); break;
        case SDLK_HOME:   repro_ir_para(r, 0, agora); break;
        case SDLK_END:    repro_ir_para(r, r->total - 1, agora); break;
        case SDLK_o:      p->osd = !p->osd; break;
        case SDLK_r:      repro_inverter(r, agora); break;
        case SDLK_s:      capturar_quadro(p); break;
        case SDLK_EQUALS:
        case SDLK_PLUS:
        case SDLK_KP_PLUS: repro_mudar_velocidade(r, +1, agora); break;
        case SDLK_MINUS:
        case SDLK_KP_MINUS: repro_mudar_velocidade(r, -1, agora); break;
        case SDLK_l:      repro_alternar_loop(r, agora); break;
        case SDLK_a:      repro_marcar_a(r, agora); break;
        case SDLK_b:      repro_marcar_b(r, agora); break;
        case SDLK_x:      repro_limpar_ab(r, agora); break;
        case SDLK_0: case SDLK_1: case SDLK_2: case SDLK_3: case SDLK_4: case SDLK_5:
        case SDLK_UP: case SDLK_DOWN: case SDLK_PAGEUP: case SDLK_PAGEDOWN:
            mudar_filtro(p, ev->key.keysym.sym, agora);
            break;
        case SDLK_F12:    p->capturar_janela = true; break;
        case SDLK_h:
            p->mostrar_ajuda = !p->mostrar_ajuda;
            if (p->mostrar_ajuda)
                imprimir_ajuda();
            break;
        case SDLK_i:
            p->mostrar_estat = !p->mostrar_estat;
            if (p->mostrar_estat)
                imprimir_estatisticas(p);
            break;
        default: break;
        }
        break;
    default:
        break;
    }
    return true;
}

static void imprimir_resumo(Player *p, double segundos)
{
    LeitorEstat e;
    leitor_estatisticas(p->leitor, &e);
    const Reproducao *r = &p->repro;
    printf("\n=== Resumo do player ===\n");
    printf("Busca             : %s, %d thread(s) de leitura\n",
           p->o->busca == FONTE_BUSCA_CACHE ? "com cache de nos" : "original (bmais_buscar)",
           p->o->trabalhadoras);
    printf("Tempo de execucao : %.1f s\n", segundos);
    printf("Quadros exibidos  : %" PRIu64 " (%.1f fps em media)\n", r->exibidos,
           segundos > 0 ? (double)r->exibidos / segundos : 0.0);
    printf("Quadros descartados (atraso): %" PRIu64 "\n", r->descartados);
    printf("Montagem de quadro: media %.1f ms, maximo %.1f ms (%" PRIu64 " montados)\n",
           e.ms_medio, e.ms_maximo, e.montados);
    printf("Buscas na arvore  : %" PRIu64 "\n", e.fonte.buscas);
    if (e.tem_cache_quadros) {
        uint64_t n = e.quadros.acertos + e.quadros.faltas;
        printf("Cache de quadros  : %.1f%% de acerto; obter quadro: %.1f ms do cache, %.1f ms pela arvore\n",
               n ? 100.0 * (double)e.quadros.acertos / (double)n : 0.0, e.ms_cache, e.ms_arvore);
    }
    if (e.fonte.tem_cache) {
        const CacheEstatisticas *h = &e.fonte.cache.hash;
        uint64_t n = h->acertos + h->faltas;
        printf("Cache de nos      : %.3f%% de acerto, %" PRIu64 " nos lidos do disco (%.0f MB)\n",
               n ? 100.0 * (double)h->acertos / (double)n : 0.0,
               e.fonte.cache.nos_lidos_disco, (double)e.fonte.cache.bytes_lidos_disco / 1048576.0);
    }
}

/* ------------------------------------------------------------------ */
/* Programa principal                                                  */
/* ------------------------------------------------------------------ */

int main(int argc, char **argv)
{
    Opcoes o;
    int st = ler_opcoes(argc, argv, &o);
    if (st) {
        uso(argv[0]);
        return st < 0 ? 0 : 1;
    }

    int ret = 1;
    Player p;
    memset(&p, 0, sizeof p);
    p.o = &o;
    p.osd = true;
    p.ajuste = ajuste_neutro();
    if (o.roteiro && !ler_roteiro(&p, o.roteiro)) {
        fprintf(stderr, "Roteiro invalido: %s\n", o.roteiro);
        return 1;
    }

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
        fprintf(stderr, "SDL_Init falhou: %s\n", SDL_GetError());
        return 1;
    }
    uint32_t evento_pronto = SDL_RegisterEvents(1);
    if (evento_pronto == (uint32_t)-1) {
        fprintf(stderr, "SDL_RegisterEvents falhou: %s\n", SDL_GetError());
        goto fim;
    }

    p.quadro = malloc(VIDEO_TAM_QUADRO);
    if (!p.quadro) {
        fprintf(stderr, "Sem memoria para o quadro.\n");
        goto fim;
    }

    /* Cache de quadros: respeita a memoria livre da maquina. O resto do
     * player usa ~(slots + 2) quadros + caches de nos; se o cache pedido
     * passar de metade da memoria disponivel, e reduzido. */
    size_t cq_bytes = (size_t)(o.cache_quadros_mb * 1048576.0);
    unsigned long long livre = util_memoria_disponivel();
    if (livre > 0 && cq_bytes > livre / 2) {
        size_t novo = (size_t)(livre / 2 / VIDEO_TAM_QUADRO) * (size_t)VIDEO_TAM_QUADRO;
        fprintf(stderr, "Aviso: cache de quadros reduzido de %.0f para %.0f MB (memoria livre: %.0f MB).\n",
                (double)cq_bytes / 1048576.0, (double)novo / 1048576.0, (double)livre / 1048576.0);
        cq_bytes = novo;
    }
    printf("Cache de quadros: %.0f MB (%zu quadros)\n", (double)cq_bytes / 1048576.0,
           cq_bytes / (size_t)VIDEO_TAM_QUADRO);

    LeitorConfig cfg = {o.dados, o.raiz, o.busca, o.cache_mb << 20, o.trabalhadoras,
                        2 * o.trabalhadoras + 4, cq_bytes, evento_pronto};
    char erro[256];
    p.leitor = leitor_criar(&cfg, erro, sizeof erro);
    if (!p.leitor) {
        fprintf(stderr, "Falha ao abrir o video na arvore: %s\n", erro);
        goto fim;
    }
    long total = leitor_total_quadros(p.leitor);
    p.em_cache = calloc((size_t)total, 1);
    if (!p.em_cache) {
        fprintf(stderr, "Sem memoria.\n");
        goto fim;
    }
    printf("Video na arvore: %ld quadros (%.1f s a %.0f fps)\n", total, total / o.fps, o.fps);
    printf("Pressione H na janela para ver as teclas.\n");
    repro_iniciar(&p.repro, total, o.fps);

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    p.janela = SDL_CreateWindow("Player B+", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                JANELA_LARGURA, JANELA_ALTURA, SDL_WINDOW_RESIZABLE);
    if (!p.janela) {
        fprintf(stderr, "SDL_CreateWindow falhou: %s\n", SDL_GetError());
        goto fim;
    }
    p.renderer = SDL_CreateRenderer(p.janela, -1, SDL_RENDERER_ACCELERATED);
    if (!p.renderer) {
        fprintf(stderr, "Renderer acelerado indisponivel (%s); usando software.\n", SDL_GetError());
        p.renderer = SDL_CreateRenderer(p.janela, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!p.renderer) {
        fprintf(stderr, "SDL_CreateRenderer falhou: %s\n", SDL_GetError());
        goto fim;
    }
    if (SDL_RenderSetLogicalSize(p.renderer, VIDEO_LARGURA, VIDEO_ALTURA) != 0)
        fprintf(stderr, "Aviso: SDL_RenderSetLogicalSize falhou: %s\n", SDL_GetError());
    p.textura = SDL_CreateTexture(p.renderer, SDL_PIXELFORMAT_IYUV, SDL_TEXTUREACCESS_STREAMING,
                                  VIDEO_LARGURA, VIDEO_ALTURA);
    if (!p.textura) {
        fprintf(stderr, "SDL_CreateTexture falhou: %s\n", SDL_GetError());
        goto fim;
    }

    double inicio = relogio(), ultimo_titulo = 0;
    p.inicio_janela = inicio;
    bool rodando = true, redesenhar = true;
    ret = 0;

    while (rodando) {
        executar_roteiro(&p, relogio() - inicio);
        SDL_Event ev;
        if (SDL_WaitEventTimeout(&ev, espera_ms(&p, relogio()))) {
            do {
                if (!tratar_evento(&p, &ev, &redesenhar))
                    rodando = false;
            } while (SDL_PollEvent(&ev));
        }

        double agora = relogio();
        if (avancar(&p, agora)) {
            if (!enviar_textura(&p, p.quadro)) {
                ret = 1;
                break;
            }
            p.tem_quadro = true;
            redesenhar = true;
        }
        static double ultimo_desenho = 0;
        if (p.mostrar_estat && agora - ultimo_desenho > 0.5)
            redesenhar = true;    /* estatisticas mudam mesmo sem quadro novo */
        if (redesenhar) {
            desenhar(&p);
            redesenhar = false;
            ultimo_desenho = agora;
        }

        if (agora - ultimo_titulo >= 0.25) {
            double dt = agora - p.inicio_janela;
            if (dt >= 1.0) {
                p.fps_medido = (double)p.exibidos_janela / dt;
                p.exibidos_janela = 0;
                p.inicio_janela = agora;
            }
            atualizar_titulo(&p);
            ultimo_titulo = agora;
        }

        char msg[256];
        if (leitor_falhou(p.leitor, msg, sizeof msg)) {
            fprintf(stderr, "Erro ao ler da arvore: %s\n", msg);
            ret = 1;
            break;
        }
        if (o.duracao > 0 && agora - inicio >= o.duracao)
            rodando = false;
    }
    imprimir_resumo(&p, relogio() - inicio);

fim:
    /* Ordem inversa da criacao. O leitor para as threads antes de liberar. */
    leitor_destruir(p.leitor);
    if (p.textura) SDL_DestroyTexture(p.textura);
    if (p.renderer) SDL_DestroyRenderer(p.renderer);
    if (p.janela) SDL_DestroyWindow(p.janela);
    free(p.quadro);
    free(p.em_cache);
    SDL_Quit();
    return ret;
}

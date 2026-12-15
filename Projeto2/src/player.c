/*
 * player.c — Fase 2 (8,0 pontos): player SDL que le os quadros DIRETAMENTE
 * da arvore B+, pela funcao de busca (nunca do arquivo recuperado).
 *
 * Arquitetura:
 *   - leitor.c: threads trabalhadoras chamam ler_quadro() (fonte_video.c),
 *     que faz 12.150 buscas na arvore por quadro, e deixam os quadros
 *     prontos numa fila circular;
 *   - esta thread (principal): eventos, relogio, textura e desenho.
 *
 * Temporizacao por relogio: o quadro que deveria estar na tela no instante
 * t e a posicao floor((t - t0) * fps). A cada volta do laco pedimos ao
 * leitor o quadro pronto mais recente ate essa posicao. Se a leitura
 * atrasar, posicoes sao puladas (quadros descartados) e o video continua
 * sincronizado com o relogio, em vez de ficar em camera lenta.
 *
 * Teclas (Fase 2): ESPACO pausa/continua; ESC ou Q sai.
 */
#include "leitor.h"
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

typedef struct {
    const char *dados, *raiz;
    FonteBusca busca;
    int trabalhadoras;
    size_t cache_mb;
    double fps;
    double duracao;          /* > 0: encerra sozinho apos N segundos (testes) */
} Opcoes;

/** Tudo que o player precisa, num unico contexto passado por ponteiro. */
typedef struct {
    SDL_Window *janela;
    SDL_Renderer *renderer;
    SDL_Texture *textura;
    Leitor *leitor;
    uint8_t *quadro;          /* quadro exibido (copiado da fila do leitor) */
    long total;

    /* Relogio de reproducao */
    double t0;                /* instante (s) em que a posicao 0 deveria aparecer */
    double taxa;              /* posicoes por segundo */
    int64_t ultima;           /* posicao exibida por ultimo (-1 = nenhuma) */
    long quadro_atual;
    bool aguardando_primeiro; /* relogio so comeca quando o 1o quadro chega */
    bool pausado;
    double inicio_pausa;

    /* Medidas */
    uint64_t exibidos;
    uint64_t descartados;     /* posicoes puladas entre dois quadros exibidos */
    double fps_medido;
    uint64_t exibidos_janela;
    double inicio_janela;
} Player;

/* Relogio pedido no enunciado do trabalho: contador de alta resolucao do SDL. */
static double relogio(void)
{
    static double freq = 0;
    if (freq == 0)
        freq = (double)SDL_GetPerformanceFrequency();
    return (double)SDL_GetPerformanceCounter() / freq;
}

static void uso(const char *p)
{
    fprintf(stderr,
            "Uso: %s [opcoes]\n"
            "  -d, --dados ARQ        arvore B+ (padrao arquivos/arquivo.dat)\n"
            "  -r, --raiz ARQ         raiz da arvore (padrao arquivos/raizABM.dat)\n"
            "  -t, --trabalhadoras N  threads de leitura (padrao 3)\n"
            "      --cache-mb MB      cache de nos por thread (padrao 64)\n"
            "      --busca-original   usa bmais_buscar sem cache (lento; para comparar)\n"
            "      --fps F            taxa de reproducao (padrao 30)\n"
            "      --duracao S        fecha sozinho apos S segundos (testes)\n"
            "Teclas: ESPACO pausa | ESC/Q sai\n", p);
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
    *o = (Opcoes){"arquivos/arquivo.dat", "arquivos/raizABM.dat", FONTE_BUSCA_CACHE, 3, 64,
                  VIDEO_FPS, 0};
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
        else if (!strcmp(a, "--fps") && ler_num(v, &x) && x <= 240) o->fps = x;
        else if (!strcmp(a, "--duracao") && ler_num(v, &x)) o->duracao = x;
        else {
            fprintf(stderr, "Opcao ou valor invalido: %s %s\n", a, v);
            return 1;
        }
    }
    return 0;
}

/* Envia o quadro (planos Y, U, V consecutivos) para a textura IYUV. */
static bool enviar_textura(Player *p)
{
    const uint8_t *y = p->quadro;
    const uint8_t *u = y + VIDEO_TAM_Y;
    const uint8_t *v = u + VIDEO_TAM_UV;
    if (SDL_UpdateYUVTexture(p->textura, NULL, y, VIDEO_LARGURA,
                             u, VIDEO_LARGURA / 2, v, VIDEO_LARGURA / 2) != 0) {
        fprintf(stderr, "SDL_UpdateYUVTexture falhou: %s\n", SDL_GetError());
        return false;
    }
    return true;
}

static void desenhar(Player *p)
{
    SDL_SetRenderDrawColor(p->renderer, 0, 0, 0, 255);
    SDL_RenderClear(p->renderer);
    /* Com SDL_RenderSetLogicalSize(3840x2160) o SDL escala para a janela
     * mantendo 16:9 e preenche o resto com barras pretas. */
    SDL_RenderCopy(p->renderer, p->textura, NULL, NULL);
    SDL_RenderPresent(p->renderer);
}

static void atualizar_titulo(Player *p, const Opcoes *o)
{
    char agora[16], total[16], titulo[256];
    util_formatar_mmss(p->quadro_atual / o->fps, agora, sizeof agora);
    util_formatar_mmss(p->total / o->fps, total, sizeof total);
    snprintf(titulo, sizeof titulo,
             "Player B+ | quadro %ld/%ld | %s / %s | %.1f fps | descartados %" PRIu64 " | %s%s",
             p->quadro_atual + 1, p->total, agora, total, p->fps_medido, p->descartados,
             o->busca == FONTE_BUSCA_CACHE ? "busca c/ cache" : "busca original",
             p->pausado ? " | PAUSADO" : "");
    SDL_SetWindowTitle(p->janela, titulo);
}

static void alternar_pausa(Player *p, double agora)
{
    if (p->aguardando_primeiro)
        return;
    if (!p->pausado) {
        p->pausado = true;
        p->inicio_pausa = agora;
    } else {
        /* Desloca o relogio pelo tempo parado: o video continua de onde
         * estava, sem "pular" o intervalo da pausa. */
        p->t0 += agora - p->inicio_pausa;
        p->pausado = false;
    }
}

/* Uma volta da reproducao: calcula a posicao do relogio e, se mudou, busca
 * o quadro pronto mais recente. Devolve true se um quadro novo chegou. */
static bool avancar(Player *p, double agora)
{
    if (p->pausado)
        return false;
    int64_t alvo = p->aguardando_primeiro ? 0 : (int64_t)floor((agora - p->t0) * p->taxa);
    leitor_definir_alvo(p->leitor, alvo, p->taxa);
    if (alvo <= p->ultima)
        return false;

    long quadro;
    int64_t pos;
    if (!leitor_obter(p->leitor, p->ultima, alvo, p->quadro, &quadro, &pos))
        return false;

    if (p->aguardando_primeiro) {
        p->aguardando_primeiro = false;
        p->t0 = agora;                       /* a posicao 0 aparece agora */
    } else {
        p->descartados += (uint64_t)(pos - p->ultima - 1);
    }
    p->ultima = pos;
    p->quadro_atual = quadro;
    p->exibidos++;
    p->exibidos_janela++;
    return true;
}

/* Quanto esperar por eventos antes da proxima verificacao do relogio. */
static int espera_ms(const Player *p, double agora)
{
    if (p->pausado)
        return 100;
    if (p->aguardando_primeiro)
        return 10;
    double proximo = p->t0 + (double)(p->ultima + 1) / p->taxa;
    double ms = (proximo - agora) * 1e3;
    if (ms <= 0)
        return 2;   /* atrasado: o quadro ainda nao ficou pronto; o evento do leitor acorda antes */
    return ms > 100 ? 100 : (int)ms;
}

static void imprimir_resumo(Player *p, const Opcoes *o, double segundos)
{
    LeitorEstat e;
    leitor_estatisticas(p->leitor, &e);
    printf("\n=== Resumo do player ===\n");
    printf("Busca             : %s, %d thread(s) de leitura\n",
           o->busca == FONTE_BUSCA_CACHE ? "com cache de nos" : "original (bmais_buscar)",
           o->trabalhadoras);
    printf("Tempo de execucao : %.1f s\n", segundos);
    printf("Quadros exibidos  : %" PRIu64 " (%.1f fps em media)\n", p->exibidos,
           segundos > 0 ? (double)p->exibidos / segundos : 0.0);
    printf("Quadros descartados (atraso): %" PRIu64 "\n", p->descartados);
    printf("Montagem de quadro: media %.1f ms, maximo %.1f ms (%" PRIu64 " montados)\n",
           e.ms_medio, e.ms_maximo, e.montados);
    printf("Buscas na arvore  : %" PRIu64 "\n", e.fonte.buscas);
    if (e.fonte.tem_cache) {
        const CacheEstatisticas *h = &e.fonte.cache.hash;
        uint64_t n = h->acertos + h->faltas;
        printf("Cache de nos      : %.3f%% de acerto, %" PRIu64 " nos lidos do disco (%.0f MB)\n",
               n ? 100.0 * (double)h->acertos / (double)n : 0.0,
               e.fonte.cache.nos_lidos_disco, (double)e.fonte.cache.bytes_lidos_disco / 1048576.0);
    }
}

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
    p.ultima = -1;
    p.aguardando_primeiro = true;
    p.taxa = o.fps;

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

    LeitorConfig cfg = {o.dados, o.raiz, o.busca, o.cache_mb << 20, o.trabalhadoras,
                        2 * o.trabalhadoras + 4, evento_pronto};
    char erro[256];
    p.leitor = leitor_criar(&cfg, erro, sizeof erro);
    if (!p.leitor) {
        fprintf(stderr, "Falha ao abrir o video na arvore: %s\n", erro);
        goto fim;
    }
    p.total = leitor_total_quadros(p.leitor);
    printf("Video na arvore: %ld quadros (%.1f s a %.0f fps)\n", p.total, p.total / o.fps, o.fps);
    leitor_reiniciar(p.leitor, 0, +1, true);   /* Fase 2: do inicio, para frente, em loop */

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
        SDL_Event ev;
        if (SDL_WaitEventTimeout(&ev, espera_ms(&p, relogio()))) {
            do {
                if (ev.type == SDL_QUIT) {
                    rodando = false;
                } else if (ev.type == SDL_KEYDOWN) {
                    SDL_Keycode k = ev.key.keysym.sym;
                    if (k == SDLK_ESCAPE || k == SDLK_q)
                        rodando = false;
                    else if (k == SDLK_SPACE)
                        alternar_pausa(&p, relogio());
                } else if (ev.type == SDL_WINDOWEVENT) {
                    redesenhar = true;    /* redimensionada/exposta: redesenha */
                }
                /* evento_pronto nao precisa de tratamento: so acorda o laco */
            } while (SDL_PollEvent(&ev));
        }

        double agora = relogio();
        if (avancar(&p, agora)) {
            if (!enviar_textura(&p)) {
                ret = 1;
                break;
            }
            redesenhar = true;
        }
        if (redesenhar && !p.aguardando_primeiro) {
            desenhar(&p);
            redesenhar = false;
        }

        if (agora - ultimo_titulo >= 0.25) {
            double dt = agora - p.inicio_janela;
            if (dt >= 1.0) {
                p.fps_medido = (double)p.exibidos_janela / dt;
                p.exibidos_janela = 0;
                p.inicio_janela = agora;
            }
            atualizar_titulo(&p, &o);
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
    imprimir_resumo(&p, &o, relogio() - inicio);

fim:
    /* Ordem inversa da criacao. O leitor para as threads antes de liberar. */
    leitor_destruir(p.leitor);
    if (p.textura) SDL_DestroyTexture(p.textura);
    if (p.renderer) SDL_DestroyRenderer(p.renderer);
    if (p.janela) SDL_DestroyWindow(p.janela);
    free(p.quadro);
    SDL_Quit();
    return ret;
}

/*
 * bmais.c — Arvore B+ em disco (COPIA da implementacao fornecida pelo professor).
 *
 * Papel no projeto: e a unica camada que conhece o formato do arquivo.dat.
 * O recuperador (recuperar.c) e o player (via fonte_video.c) acessam o video
 * exclusivamente pelas funcoes publicas declaradas em bmais.h.
 *
 * O arquivo.dat foi gerado por ESTE codigo, entao o layout do tNo e a logica
 * de busca NAO podem mudar. As unicas alteracoes em relacao ao original
 * (arquivos/bmais_c.zip) estao marcadas com "[ALTERADO]" ou "[NOVO]":
 *
 *  1. [ALTERADO] Offsets de 64 bits: posicao(), ler_no(), salvar_no() e
 *     novo_no() usavam long + fseek/ftell. No Linux/macOS de 64 bits o long
 *     tem 8 bytes e funciona, mas no Windows (modelo LLP64) o long tem 4 bytes
 *     e o offset estoura a partir do no 20.645 (~2 GB), sendo que o arquivo
 *     tem 7,58 GB. Agora usamos o tipo bmais_off_t com fseeko/ftello
 *     (ou _fseeki64/_ftelli64 no Windows). O valor calculado e o mesmo.
 *  2. [NOVO] bmais_abrir_leitura(): abre os dois arquivos em modo "rb".
 *     O bmais_abrir() original usa "r+b" e, se falhar, "w+b" — que CRIA ou
 *     TRUNCA o arquivo. Um caminho digitado errado criaria arquivos vazios;
 *     um caminho certo abriria o .dat com permissao de escrita sem necessidade.
 *  3. [NOVO] bmais_percorrer_folhas(): varredura sequencial pela lista
 *     encadeada de folhas (campo "proxima"), usada para comparar com a
 *     recuperacao chave a chave. Nao altera nada na arvore.
 *  4. [NOVO] Cache de nos (bmais_cache_* e bmais_buscar_cache), no fim do
 *     arquivo: a mesma descida da bmais_buscar, com os nos vindos de uma
 *     tabela hash LRU em vez de lidos inteiros do disco a cada busca.
 *
 * Todo o restante (insercao, remocao, busca) esta identico ao original.
 */
#include "bmais.h"
#include "pilha.h"

#include <string.h>

/* [ALTERADO] Tipo e funcoes de posicionamento com 64 bits em qualquer SO. */
#ifdef _WIN32
typedef long long bmais_off_t;
#define BMAIS_FSEEK _fseeki64
#define BMAIS_FTELL _ftelli64
#else
#include <sys/types.h>
typedef off_t bmais_off_t;          /* 64 bits com -D_FILE_OFFSET_BITS=64 */
#define BMAIS_FSEEK fseeko
#define BMAIS_FTELL ftello
#endif

#define NULO (-1)
#define MIN_FOLHA ((BMAIS_MAX + 1) / 2)
#define MIN_INTERNO (BMAIS_MAX / 2)

/* O arquivo de dados e apenas uma sequencia destas nos. */
typedef struct {
    bool eh_folha;
    int n;
    int proxima;
    int chaves[BMAIS_MAX];
    tItem itens[BMAIS_MAX];
    int filhos[BMAIS_MAX + 1];
} tNo;

/* A pilha guarda o caminho; o vetor guarda as nos ja lidas. */
typedef struct {
    Pilha pilha;
    tNo nos[PILHA_MAX];
} Caminho;

/* Endereco em bytes do no "numero": nos tem tamanho fixo e nao ha cabecalho,
 * entao o no i comeca em i * sizeof(tNo) = i * 104016 bytes.
 * [ALTERADO] long -> bmais_off_t (64 bits garantidos). */
static bmais_off_t posicao(int numero)
{
    return (bmais_off_t)numero * (bmais_off_t)sizeof(tNo);
}

/* Le o no inteiro (104016 bytes) do disco. Nao ha cache: cada chamada vai
 * ao arquivo. [ALTERADO] fseek -> BMAIS_FSEEK. */
static bool ler_no(BMais *a, int numero, tNo *p)
{
    return numero != NULO
        && BMAIS_FSEEK(a->dados, posicao(numero), SEEK_SET) == 0
        && fread(p, sizeof *p, 1, a->dados) == 1;
}

static bool salvar_no(BMais *a, int numero, const tNo *p)
{
    return BMAIS_FSEEK(a->dados, posicao(numero), SEEK_SET) == 0
        && fwrite(p, sizeof *p, 1, a->dados) == 1;
}

static int novo_no(BMais *a, const tNo *p)
{
    if (BMAIS_FSEEK(a->dados, 0, SEEK_END) != 0)
        return NULO;
    bmais_off_t bytes = BMAIS_FTELL(a->dados);
    if (bytes < 0 || bytes % (bmais_off_t)sizeof(tNo) != 0)
        return NULO;
    int numero = (int)(bytes / (bmais_off_t)sizeof(tNo));
    return fwrite(p, sizeof *p, 1, a->dados) == 1 ? numero : NULO;
}

static bool salvar_raiz(BMais *a)
{
    return fseek(a->arquivo_raiz, 0, SEEK_SET) == 0
        && fwrite(&a->raiz, sizeof a->raiz, 1, a->arquivo_raiz) == 1;
}

static void caminho_iniciar(Caminho *caminho)
{
    pilha_iniciar(&caminho->pilha);
}

static bool caminho_empilhar(Caminho *caminho, int pos,
                             int filho, const tNo *no)
{
    int i = pilha_tamanho(&caminho->pilha);
    if (i == PILHA_MAX)
        return false;
    caminho->nos[i] = *no;
    return pilha_empilhar(&caminho->pilha, (Passo){pos, filho});
}

static bool caminho_desempilhar(Caminho *caminho,
                                Passo *passo, tNo *no)
{
    if (!pilha_desempilhar(&caminho->pilha, passo))
        return false;
    *no = caminho->nos[pilha_tamanho(&caminho->pilha)];
    return true;
}

/* Cada pagina do caminho e lida uma vez e mantida no vetor do caminho. */
static int procurar_folha(BMais *a, int chave,
                          Caminho *caminho, tNo *no)
{
    int posAtual = a->raiz;
    caminho_iniciar(caminho);

    while (ler_no(a, posAtual, no)) {
        if (no->eh_folha)
            return posAtual;

        int iTeto = 0;
        while (iTeto < no->n && chave >= no->chaves[iTeto])
            iTeto++;
        if (!caminho_empilhar(caminho, posAtual, iTeto, no))
            return NULO;
        posAtual = no->filhos[iTeto];
    }
    return NULO;
}

/* Atualiza somente o primeiro ancestral que contem uma separadora. */
static bool atualizar_ancestral(BMais *a, Caminho *caminho, int menor)
{
    for (int i = pilha_tamanho(&caminho->pilha) - 1; i >= 0; i--) {
        Passo *passo = pilha_item(&caminho->pilha, i);
        if (passo->filho > 0) {
            tNo *pai = &caminho->nos[i];
            pai->chaves[passo->filho - 1] = menor;
            return salvar_no(a, passo->pagina, pai);
        }
    }
    return true;
}

static void inserir_entrada(tNo *p, int i, int chave, int filho)
{
    for (int j = p->n; j > i; j--) {
        p->chaves[j] = p->chaves[j - 1];
        p->filhos[j + 1] = p->filhos[j];
    }
    p->chaves[i] = chave;
    p->filhos[i + 1] = filho;
    p->n++;
}

/* Propaga o split subindo pelos pais que ja estao em memoria. */
static bool inserir_nos_pais(BMais *a, Caminho *caminho,
                             int esquerda, int chave, int direita)
{
    while (!pilha_vazia(&caminho->pilha)) {
        Passo passo;
        tNo pai;
        caminho_desempilhar(caminho, &passo, &pai);

        if (pai.n < BMAIS_MAX) {
            inserir_entrada(&pai, passo.filho, chave, direita);
            return salvar_no(a, passo.pagina, &pai);
        }

        int chaves[BMAIS_MAX + 1];
        int filhos[BMAIS_MAX + 2];
        for (int j = 0, k = 0; j < BMAIS_MAX + 1; j++)
            chaves[j] = (j == passo.filho) ? chave : pai.chaves[k++];
        for (int j = 0, k = 0; j < BMAIS_MAX + 2; j++)
            filhos[j] = (j == passo.filho + 1) ? direita : pai.filhos[k++];

        int meio = (BMAIS_MAX + 1) / 2;
        tNo nova = {.eh_folha = false, .n = BMAIS_MAX - meio,
                       .proxima = NULO};
        pai.n = meio;

        for (int j = 0; j < pai.n; j++)
            pai.chaves[j] = chaves[j];
        for (int j = 0; j <= pai.n; j++)
            pai.filhos[j] = filhos[j];
        for (int j = 0; j < nova.n; j++)
            nova.chaves[j] = chaves[meio + 1 + j];
        for (int j = 0; j <= nova.n; j++)
            nova.filhos[j] = filhos[meio + 1 + j];

        int posNovo = novo_no(a, &nova);
        if (posNovo == NULO || !salvar_no(a, passo.pagina, &pai))
            return false;
        esquerda = passo.pagina;
        chave = chaves[meio];
        direita = posNovo;
    }

    tNo raiz = {.eh_folha = false, .n = 1, .proxima = NULO};
    raiz.chaves[0] = chave;
    raiz.filhos[0] = esquerda;
    raiz.filhos[1] = direita;
    a->raiz = novo_no(a, &raiz);
    return a->raiz != NULO;
}

static void remover_entrada(tNo *pai, int chave_i, int filho_i)
{
    for (int j = chave_i; j < pai->n - 1; j++)
        pai->chaves[j] = pai->chaves[j + 1];
    for (int j = filho_i; j < pai->n; j++)
        pai->filhos[j] = pai->filhos[j + 1];
    pai->n--;
}

/* Corrige nos internos usando a pilha, sem procurar seus pais no arquivo. */
static bool corrigir_internos(BMais *a, Caminho *caminho,
                              int numero, tNo pagina,
                              bool menor_mudou, int novo_menor)
{
    for (;;) {
        if (numero == a->raiz) {
            if (pagina.n == 0)
                a->raiz = pagina.filhos[0];
            else if (!salvar_no(a, numero, &pagina))
                return false;
            return true;
        }

        if (pagina.n >= MIN_INTERNO) {
            if (!salvar_no(a, numero, &pagina))
                return false;
            return !menor_mudou
                || atualizar_ancestral(a, caminho, novo_menor);
        }

        Passo passo;
        tNo pai;
        caminho_desempilhar(caminho, &passo, &pai);
        int i = passo.filho;

        if (menor_mudou && i > 0) {
            pai.chaves[i - 1] = novo_menor;
            menor_mudou = false;
        }

        tNo esquerda, direita;
        bool tem_esquerda = i > 0
            && ler_no(a, pai.filhos[i - 1], &esquerda);

        if (tem_esquerda && esquerda.n > MIN_INTERNO) {
            for (int j = pagina.n; j > 0; j--)
                pagina.chaves[j] = pagina.chaves[j - 1];
            for (int j = pagina.n + 1; j > 0; j--)
                pagina.filhos[j] = pagina.filhos[j - 1];
            pagina.chaves[0] = pai.chaves[i - 1];
            pagina.filhos[0] = esquerda.filhos[esquerda.n];
            pai.chaves[i - 1] = esquerda.chaves[esquerda.n - 1];
            esquerda.n--;
            pagina.n++;
            return salvar_no(a, pai.filhos[i - 1], &esquerda)
                && salvar_no(a, numero, &pagina)
                && salvar_no(a, passo.pagina, &pai);
        }

        bool tem_direita = i < pai.n
            && ler_no(a, pai.filhos[i + 1], &direita);

        if (tem_direita && direita.n > MIN_INTERNO) {
            pagina.chaves[pagina.n] = pai.chaves[i];
            pagina.filhos[pagina.n + 1] = direita.filhos[0];
            pai.chaves[i] = direita.chaves[0];
            pagina.n++;
            for (int j = 0; j < direita.n - 1; j++)
                direita.chaves[j] = direita.chaves[j + 1];
            for (int j = 0; j < direita.n; j++)
                direita.filhos[j] = direita.filhos[j + 1];
            direita.n--;
            if (!salvar_no(a, numero, &pagina)
                || !salvar_no(a, pai.filhos[i + 1], &direita)
                || !salvar_no(a, passo.pagina, &pai))
                return false;
            return !menor_mudou
                || atualizar_ancestral(a, caminho, novo_menor);
        }

        /* Nenhum irmao pode emprestar: faz a fusao. */
        if (tem_esquerda) {
            int inicio = esquerda.n;
            esquerda.chaves[inicio] = pai.chaves[i - 1];
            for (int j = 0; j < pagina.n; j++)
                esquerda.chaves[inicio + 1 + j] = pagina.chaves[j];
            for (int j = 0; j <= pagina.n; j++)
                esquerda.filhos[inicio + 1 + j] = pagina.filhos[j];
            esquerda.n += pagina.n + 1;
            if (!salvar_no(a, pai.filhos[i - 1], &esquerda))
                return false;
            remover_entrada(&pai, i - 1, i);
            menor_mudou = false;
        } else {
            int inicio = pagina.n;
            pagina.chaves[inicio] = pai.chaves[i];
            for (int j = 0; j < direita.n; j++)
                pagina.chaves[inicio + 1 + j] = direita.chaves[j];
            for (int j = 0; j <= direita.n; j++)
                pagina.filhos[inicio + 1 + j] = direita.filhos[j];
            pagina.n += direita.n + 1;
            if (!salvar_no(a, numero, &pagina))
                return false;
            remover_entrada(&pai, i, i + 1);
        }

        numero = passo.pagina;
        pagina = pai;
    }
}

static bool corrigir_folha(BMais *a, Caminho *caminho,
                           int numero, tNo no, bool menor_mudou)
{
    if (numero == a->raiz || no.n >= MIN_FOLHA) {
        if (!salvar_no(a, numero, &no))
            return false;
        return !menor_mudou || no.n == 0
            || atualizar_ancestral(a, caminho, no.itens[0].chave);
    }

    Passo passo;
    tNo pai;
    caminho_desempilhar(caminho, &passo, &pai);
    int i = passo.filho;
    tNo esquerda, direita;
    bool tem_esquerda = i > 0
        && ler_no(a, pai.filhos[i - 1], &esquerda);

    if (tem_esquerda && esquerda.n > MIN_FOLHA) {
        for (int j = no.n; j > 0; j--)
            no.itens[j] = no.itens[j - 1];
        no.itens[0] = esquerda.itens[--esquerda.n];
        no.n++;
        pai.chaves[i - 1] = no.itens[0].chave;
        return salvar_no(a, pai.filhos[i - 1], &esquerda)
            && salvar_no(a, numero, &no)
            && salvar_no(a, passo.pagina, &pai);
    }

    bool tem_direita = i < pai.n
        && ler_no(a, pai.filhos[i + 1], &direita);

    if (tem_direita && direita.n > MIN_FOLHA) {
        no.itens[no.n++] = direita.itens[0];
        for (int j = 0; j < direita.n - 1; j++)
            direita.itens[j] = direita.itens[j + 1];
        direita.n--;
        pai.chaves[i] = direita.itens[0].chave;
        if (menor_mudou && i > 0) {
            pai.chaves[i - 1] = no.itens[0].chave;
            menor_mudou = false;
        }
        if (!salvar_no(a, numero, &no)
            || !salvar_no(a, pai.filhos[i + 1], &direita)
            || !salvar_no(a, passo.pagina, &pai))
            return false;
        return !menor_mudou
            || atualizar_ancestral(a, caminho, no.itens[0].chave);
    }

    if (tem_esquerda) {
        for (int j = 0; j < no.n; j++)
            esquerda.itens[esquerda.n + j] = no.itens[j];
        esquerda.n += no.n;
        esquerda.proxima = no.proxima;
        if (!salvar_no(a, pai.filhos[i - 1], &esquerda))
            return false;
        remover_entrada(&pai, i - 1, i);
        menor_mudou = false;
    } else {
        for (int j = 0; j < direita.n; j++)
            no.itens[no.n + j] = direita.itens[j];
        no.n += direita.n;
        no.proxima = direita.proxima;
        if (!salvar_no(a, numero, &no))
            return false;
        remover_entrada(&pai, i, i + 1);
        if (menor_mudou)
            menor_mudou = i == 0;
        if (!menor_mudou && i > 0)
            pai.chaves[i - 1] = no.itens[0].chave;
    }

    return corrigir_internos(a, caminho, passo.pagina, pai,
                             menor_mudou, no.itens[0].chave);
}

bool bmais_abrir(BMais *a, const char *dados, const char *raiz)
{
    if (strlen(dados) >= sizeof a->nome_dados)
        return false;
    strcpy(a->nome_dados, dados);

    a->dados = fopen(dados, "r+b");
    if (!a->dados)
        a->dados = fopen(dados, "w+b");
    if (!a->dados)
        return false;

    a->arquivo_raiz = fopen(raiz, "r+b");
    if (!a->arquivo_raiz) {
        a->arquivo_raiz = fopen(raiz, "w+b");
        a->raiz = NULO;
        if (!a->arquivo_raiz || !salvar_raiz(a)) {
            fclose(a->dados);
            return false;
        }
    } else if (fread(&a->raiz, sizeof a->raiz, 1, a->arquivo_raiz) != 1) {
        fclose(a->dados);
        fclose(a->arquivo_raiz);
        return false;
    }
    return true;
}

void bmais_fechar(BMais *a)
{
    if (a->dados)
        fclose(a->dados);
    if (a->arquivo_raiz)
        fclose(a->arquivo_raiz);
    a->dados = a->arquivo_raiz = NULL;
}

bool bmais_limpar(BMais *a)
{
    a->dados = freopen(a->nome_dados, "w+b", a->dados);
    a->raiz = NULO;
    return a->dados && salvar_raiz(a);
}

/* [NOVO] Abre somente para leitura. Diferente de bmais_abrir(), nunca cria
 * nem trunca arquivos: se algum nao existir, falha. */
bool bmais_abrir_leitura(BMais *a, const char *dados, const char *raiz)
{
    a->dados = NULL;
    a->arquivo_raiz = NULL;
    a->raiz = NULO;
    if (strlen(dados) >= sizeof a->nome_dados)
        return false;
    strcpy(a->nome_dados, dados);

    a->dados = fopen(dados, "rb");
    if (!a->dados)
        return false;

    a->arquivo_raiz = fopen(raiz, "rb");
    if (!a->arquivo_raiz
        || fread(&a->raiz, sizeof a->raiz, 1, a->arquivo_raiz) != 1) {
        bmais_fechar(a);
        return false;
    }
    return true;
}

/* [NOVO] Varredura sequencial: desce sempre pelo filho mais a esquerda ate a
 * primeira folha e depois segue o encadeamento "proxima" ate o fim (-1).
 * Cada folha e lida uma unica vez, entao o custo total e O(numero de nos
 * folha) leituras, contra O(n * altura) da recuperacao chave a chave. */
bool bmais_percorrer_folhas(BMais *a,
                            bool (*visitar)(const tItem *item, void *ctx),
                            void *ctx)
{
    /* static: o no tem ~104 KB; evita pesar na pilha e nao e reentrante
     * (aceitavel, a funcao so e usada por programas de uma thread). */
    static tNo no;
    int pos = a->raiz;

    while (ler_no(a, pos, &no) && !no.eh_folha)
        pos = no.filhos[0];
    if (pos == NULO || !no.eh_folha)
        return a->raiz == NULO; /* arvore vazia nao e erro */

    for (;;) {
        for (int i = 0; i < no.n; i++)
            if (!visitar(&no.itens[i], ctx))
                return false;
        pos = no.proxima;
        if (pos == NULO)
            return true;
        if (!ler_no(a, pos, &no) || !no.eh_folha)
            return false;
    }
}

/* Busca padrao da arvore B+ (INALTERADA). Em cada no interno avanca ate o
 * primeiro separador maior que a chave (chave >= separador vai para a
 * direita) e desce; na folha procura a chave exata. Altura h => h leituras
 * de no do disco por busca; aqui h = 4. */
bool bmais_buscar(BMais *a, int chave, tItem *item)
{
    tNo noAtual;
    int posAtual = a->raiz;

    while (ler_no(a, posAtual, &noAtual)) {
        int teto = 0;
        if (noAtual.eh_folha) {
            while (teto < noAtual.n && noAtual.itens[teto].chave < chave)
                teto++;
            if (teto < noAtual.n && noAtual.itens[teto].chave == chave) {
                if (item)
                    *item = noAtual.itens[teto];
                return true;
            }
            return false;
        }
        while (teto < noAtual.n && chave >= noAtual.chaves[teto])
            teto++;
        posAtual = noAtual.filhos[teto];
    }
    return false;
}

bool bmais_inserir(BMais *a, tItem item)
{
    if (a->raiz == NULO) {
        tNo no = {.eh_folha = true, .n = 1, .proxima = NULO};
        no.itens[0] = item;
        a->raiz = novo_no(a, &no);
        return a->raiz != NULO && salvar_raiz(a);
    }

    Caminho caminho;
    tNo no;
    int folha_num = procurar_folha(a, item.chave, &caminho, &no);
    if (folha_num == NULO)
        return false;

    int teto = 0;
    while (teto < no.n && no.itens[teto].chave < item.chave)
        teto++;
    if (teto < no.n && no.itens[teto].chave == item.chave) {
        no.itens[teto] = item;
        return salvar_no(a, folha_num, &no);
    }

    if (no.n < BMAIS_MAX) {
        for (int j = no.n; j > teto; j--)
            no.itens[j] = no.itens[j - 1];
        no.itens[teto] = item;
        no.n++;
        return salvar_no(a, folha_num, &no);
    }

    tItem temp[BMAIS_MAX + 1];
    for (int j = 0, k = 0; j < BMAIS_MAX + 1; j++)
        temp[j] = (j == teto) ? item : no.itens[k++];

    int total = BMAIS_MAX + 1;
    no.n = (total + 1) / 2;
    tNo direita = {.eh_folha = true, .n = total - no.n,
                       .proxima = no.proxima};
    for (int j = 0; j < no.n; j++)
        no.itens[j] = temp[j];
    for (int j = 0; j < direita.n; j++)
        direita.itens[j] = temp[no.n + j];

    int direita_num = novo_no(a, &direita);
    if (direita_num == NULO)
        return false;
    no.proxima = direita_num;
    int raiz_anterior = a->raiz;

    if (!salvar_no(a, folha_num, &no)
        || !inserir_nos_pais(a, &caminho, folha_num,
                             direita.itens[0].chave, direita_num))
        return false;
    return a->raiz == raiz_anterior || salvar_raiz(a);
}

bool bmais_remover(BMais *a, int chave)
{
    Caminho caminho;
    tNo eh_folha;
    int folha_num = procurar_folha(a, chave, &caminho, &eh_folha);
    if (folha_num == NULO)
        return false;

    int teto = 0;
    while (teto < eh_folha.n && eh_folha.itens[teto].chave < chave)
        teto++;
    if (teto == eh_folha.n || eh_folha.itens[teto].chave != chave)
        return false;

    bool menor_mudou = teto == 0;
    for (int j = teto; j < eh_folha.n - 1; j++)
        eh_folha.itens[j] = eh_folha.itens[j + 1];
    eh_folha.n--;

    int raiz_anterior = a->raiz;
    if (!corrigir_folha(a, &caminho, folha_num, eh_folha, menor_mudou))
        return false;
    return a->raiz == raiz_anterior || salvar_raiz(a);
}

/* ========================================================================
 * [NOVO] Cache de nos (Fase 2)
 * ======================================================================== */

#include <stddef.h>
#include <stdlib.h>

/* Inicio do registro em disco: eh_folha, n, proxima e chaves[]. Tem
 * exatamente o mesmo layout do comeco de tNo; o _Static_assert garante isso
 * em tempo de compilacao, em qualquer compilador ou plataforma. */
typedef struct {
    bool eh_folha;
    int n;
    int proxima;
    int chaves[BMAIS_MAX];
} tNoCabecalho;

_Static_assert(sizeof(tNoCabecalho) == offsetof(tNo, itens),
               "tNoCabecalho precisa coincidir com o inicio de tNo");

/* No como fica guardado no cache: so o que a busca usa. "itens" e um membro
 * de vetor flexivel (C99): a folha aloca exatamente n itens, o no interno 0. */
typedef struct {
    bool eh_folha;
    int n;
    int proxima;
    int chaves[BMAIS_MAX];
    int filhos[BMAIS_MAX + 1];
    tItem itens[];
} NoCompacto;

struct BMaisCache {
    CacheHash *hash;
    uint64_t nos_lidos_disco;
    uint64_t bytes_lidos_disco;
    bool erro;
};

static void liberar_no(void *valor, void *ctx)
{
    (void)ctx;
    free(valor);
}

BMaisCache *bmais_cache_criar(size_t capacidade_bytes)
{
    if (capacidade_bytes < (size_t)1 << 20)
        capacidade_bytes = (size_t)1 << 20;
    BMaisCache *c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    /* Estimativa de entradas para o tamanho inicial da hash: nos internos
     * sao pequenos e folhas ~53 KB; 4096 baldes evitam redimensionar logo. */
    c->hash = cache_criar(capacidade_bytes, 4096, liberar_no, NULL);
    if (!c->hash) {
        free(c);
        return NULL;
    }
    return c;
}

void bmais_cache_destruir(BMaisCache *c)
{
    if (!c)
        return;
    cache_destruir(c->hash);
    free(c);
}

bool bmais_cache_erro(const BMaisCache *c)
{
    return c->erro;
}

void bmais_cache_estatisticas(const BMaisCache *c, BMaisCacheEstat *e)
{
    e->nos_lidos_disco = c->nos_lidos_disco;
    e->bytes_lidos_disco = c->bytes_lidos_disco;
    cache_estatisticas(c->hash, &e->hash);
}

/*
 * Le do disco apenas as partes uteis do no "numero":
 *   1. o cabecalho (412 bytes no inicio do registro);
 *   2a. se for folha: os n itens, que vem logo em seguida (sem novo seek);
 *   2b. se for interno: os n+1 filhos, no fim do registro (offset 103.612).
 * n e validado antes de ser usado como tamanho: um arquivo corrompido nao
 * pode nos fazer ler alem dos vetores.
 */
static NoCompacto *ler_no_compacto(BMais *a, int numero, size_t *tamanho)
{
    tNoCabecalho cab;
    bmais_off_t base = posicao(numero);
    if (BMAIS_FSEEK(a->dados, base, SEEK_SET) != 0
        || fread(&cab, sizeof cab, 1, a->dados) != 1
        || cab.n < 0 || cab.n > BMAIS_MAX)
        return NULL;

    size_t n_itens = cab.eh_folha ? (size_t)cab.n : 0;
    *tamanho = sizeof(NoCompacto) + n_itens * sizeof(tItem);
    NoCompacto *no = malloc(*tamanho);
    if (!no)
        return NULL;
    no->eh_folha = cab.eh_folha;
    no->n = cab.n;
    no->proxima = cab.proxima;
    memcpy(no->chaves, cab.chaves, sizeof cab.chaves);

    bool ok;
    if (cab.eh_folha) {
        ok = n_itens == 0
            || fread(no->itens, sizeof(tItem), n_itens, a->dados) == n_itens;
    } else {
        size_t n_filhos = (size_t)cab.n + 1;
        ok = BMAIS_FSEEK(a->dados, base + (bmais_off_t)offsetof(tNo, filhos), SEEK_SET) == 0
            && fread(no->filhos, sizeof(int), n_filhos, a->dados) == n_filhos;
    }
    if (!ok) {
        free(no);
        return NULL;
    }
    return no;
}

/* Devolve o no pedido: do cache (acerto) ou do disco (falta, e entao o
 * guarda). O ponteiro vale ate a proxima chamada, que pode expulsa-lo. */
static const NoCompacto *obter_no(BMais *a, BMaisCache *c, int numero)
{
    if (numero == NULO)
        return NULL;
    NoCompacto *no = cache_obter(c->hash, (uint64_t)numero);
    if (no)
        return no;

    size_t tamanho = 0;
    no = ler_no_compacto(a, numero, &tamanho);
    if (!no) {
        c->erro = true;
        return NULL;
    }
    c->nos_lidos_disco++;
    c->bytes_lidos_disco += sizeof(tNoCabecalho)
        + (no->eh_folha ? (uint64_t)no->n * sizeof(tItem)
                        : (uint64_t)(no->n + 1) * sizeof(int));
    if (!cache_inserir(c->hash, (uint64_t)numero, no, tamanho)) {
        /* Nao coube (impossivel com capacidade >= 1 MB) ou faltou memoria. */
        free(no);
        c->erro = true;
        return NULL;
    }
    return no;
}

/* Mesma logica de bmais_buscar(), linha a linha: so trocamos
 * "ler_no(a, posAtual, &noAtual)" por "obter_no(a, c, posAtual)". */
bool bmais_buscar_cache(BMais *a, BMaisCache *c, int chave, tItem *item)
{
    const NoCompacto *noAtual;
    int posAtual = a->raiz;

    while ((noAtual = obter_no(a, c, posAtual)) != NULL) {
        int teto = 0;
        if (noAtual->eh_folha) {
            while (teto < noAtual->n && noAtual->itens[teto].chave < chave)
                teto++;
            if (teto < noAtual->n && noAtual->itens[teto].chave == chave) {
                if (item)
                    *item = noAtual->itens[teto];
                return true;
            }
            return false;
        }
        while (teto < noAtual->n && chave >= noAtual->chaves[teto])
            teto++;
        posAtual = noAtual->filhos[teto];
    }
    return false;
}

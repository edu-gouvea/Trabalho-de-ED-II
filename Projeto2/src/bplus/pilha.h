#ifndef PILHA_H
#define PILHA_H

#include <stdbool.h>

#define PILHA_MAX 64

typedef struct {
    int pagina;
    int filho;
} Passo;

typedef struct {
    Passo itens[PILHA_MAX];
    int tamanho;
} Pilha;

void pilha_iniciar(Pilha *pilha);
bool pilha_vazia(const Pilha *pilha);
int pilha_tamanho(const Pilha *pilha);
bool pilha_empilhar(Pilha *pilha, Passo passo);
bool pilha_desempilhar(Pilha *pilha, Passo *passo);
Passo *pilha_item(Pilha *pilha, int indice);

#endif

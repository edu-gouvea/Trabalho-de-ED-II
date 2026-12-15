#include "pilha.h"

void pilha_iniciar(Pilha *pilha)
{
    pilha->tamanho = 0;
}

bool pilha_vazia(const Pilha *pilha)
{
    return pilha->tamanho == 0;
}

int pilha_tamanho(const Pilha *pilha)
{
    return pilha->tamanho;
}

bool pilha_empilhar(Pilha *pilha, Passo passo)
{
    if (pilha->tamanho == PILHA_MAX)
        return false;
    pilha->itens[pilha->tamanho++] = passo;
    return true;
}

bool pilha_desempilhar(Pilha *pilha, Passo *passo)
{
    if (pilha_vazia(pilha))
        return false;
    *passo = pilha->itens[--pilha->tamanho];
    return true;
}

Passo *pilha_item(Pilha *pilha, int indice)
{
    if (indice < 0 || indice >= pilha->tamanho)
        return 0;
    return &pilha->itens[indice];
}

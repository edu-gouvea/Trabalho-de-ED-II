import random
from Projeto1.models import Pokemon

class Node:
    def __init__(self, key, pokemon: Pokemon, level):
        self.key = key
        self.pokemon = pokemon
        self.forward = [None] * (level + 1)

class SkipList:
    # ===== DIFERENCIAL DO PROJETO: "Nós Hub" por geração =====
    # IDs do primeiro Pokémon de cada geração (Bulbasaur, Chikorita, Treecko,
    # Turtwig, Victini, Chespin, Rowlet, Grookey, Sprigatito). Esses nós são
    # SEMPRE promovidos ao nível máximo (ver determine_level), então a camada
    # mais alta da skip list só contém esses "marcos" de geração.
    # Efeito na busca: no topo, em vez de saltos aleatórios, o ponteiro pula
    # direto de geração em geração (1 -> 152 -> 252 -> 387 ...) e só depois
    # desce de nível para refinar a busca dentro da geração correta.
    # Obs.: o CSV usado tem 808 Pokémon (gerações 1 a 7)
    GENERATION_STARTERS = frozenset({1, 152, 252, 387, 494, 650, 722})

    def __init__(self, max_level, p):
        self.max_level = max_level
        self.p = p
        self.header = self.create_node(self.max_level, -1, None)
        self.level = 0

    def create_node(self, lvl, key, pokemon):
        n = Node(key, pokemon, lvl)
        return n

    def determine_level(self, pokemon):
        # [DIFERENCIAL] Início de geração: nó hub vai para o nível máximo
        # (determinístico, sem sorteio). Como todos os hubs ocupam o topo, os
        # ponteiros forward[max_level] ligam hub -> hub, formando "saltos" entre
        # os primeiros Pokémon de cada geração. A busca (search) já aproveita isso
        # naturalmente: começa no nível mais alto e anda pelos hubs até o último
        # com chave < alvo, ou seja, a geração que contém o alvo.
        if pokemon.id in self.GENERATION_STARTERS:
            return self.max_level

        # Demais Pokémon: sorteio probabilístico (cara/coroa com prob. p) limitado
        # a max_level - 1. O teto garante que só os hubs alcancem o nível máximo;
        # os níveis intermediários criam atalhos dentro da mesma geração.
        lvl = 0
        while random.random() < self.p and lvl < self.max_level - 1:
            lvl += 1
        return lvl

    def insert(self, key, pokemon):
        update = [None] * (self.max_level + 1)
        current = self.header

        for i in range(self.level, -1, -1):
            while current.forward[i] and current.forward[i].key < key:
                current = current.forward[i]
            update[i] = current

        current = current.forward[0]

        if current is None or current.key != key:
            rlevel = self.determine_level(pokemon)

            # Como o primeiro hub (ID 1) é inserido logo de início com rlevel =
            # max_level, self.level já sobe ao topo e a camada de hubs passa a
            # existir desde o começo (o header liga ao hub 1 nesse nível).
            if rlevel > self.level:
                for i in range(self.level + 1, rlevel + 1):
                    update[i] = self.header
                self.level = rlevel

            n = self.create_node(rlevel, key, pokemon)

            for i in range(rlevel + 1):
                n.forward[i] = update[i].forward[i]
                update[i].forward[i] = n

    def search(self, key):
        current = self.header
        path = []
        update = [None] * (self.max_level + 1)
        iterations = 0

        for i in range(self.level, -1, -1):
            while current.forward[i] and current.forward[i].key < key:
                iterations += 1
                path.append({"level": i, "key": current.key, "pokemon_name": current.pokemon.name if current.pokemon else "header", "action": "right"})
                current = current.forward[i]
            
            iterations += 1
            # No nível 0 não há como descer: o próximo movimento é para a direita (até o alvo)
            action = "down" if i > 0 else "right"
            path.append({"level": i, "key": current.key, "pokemon_name": current.pokemon.name if current.pokemon else "header", "action": action})
            update[i] = current

        prev_node = current
        current = current.forward[0]
        iterations += 1

        if current and current.key == key:
            next_node = current.forward[0]
            path.append({"level": 0, "key": current.key, "pokemon_name": current.pokemon.name, "action": "found"})

            return {
                "found": True,
                "pokemon": current.pokemon.model_dump(),
                "path": path,
                "iterations": iterations,
                "prev": prev_node.pokemon.model_dump() if prev_node.pokemon else None,
                "next": next_node.pokemon.model_dump() if next_node and next_node.pokemon else None
            }

        return {"found": False, "path": path, "iterations": iterations}

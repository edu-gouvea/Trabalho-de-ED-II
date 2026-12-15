# Makefile — Recuperacao de video em arvore B+ (ED II)
#
# Alvos:
#   make / make all   compila todos os programas (bin/)
#   make recuperar    so o recuperador (Fase 1)
#   make player       so o player SDL (Fases 2 e 3)
#   make medir        ferramenta de medicao de desempenho da leitura de quadros
#   make exportar     exporta trecho .yuv ou quadro .bmp lidos da arvore (Fase 3)
#   make testes       compila e roda os testes unitarios (sem arquivo.dat)
#   make debug        recompila tudo com -g -fsanitize=address,undefined
#                     (ou MODO=debug em qualquer alvo, ex.: make MODO=debug testes)
#   make clean        apaga build/ e bin/
#
# -D_FILE_OFFSET_BITS=64: o arquivo.dat tem 7,58 GB, entao off_t/fseeko
# precisam de 64 bits (em sistemas de 32 bits isso nao e o padrao).

CC      ?= cc
MODO    ?= release

CPPFLAGS = -Isrc -Isrc/bplus -D_FILE_OFFSET_BITS=64 -D_POSIX_C_SOURCE=200809L
CFLAGS_BASE = -std=c11 -Wall -Wextra

ifeq ($(MODO),debug)
  CFLAGS  = $(CFLAGS_BASE) -g -O1 -fno-omit-frame-pointer -fsanitize=address,undefined
  LDFLAGS = -fsanitize=address,undefined
else
  CFLAGS  = $(CFLAGS_BASE) -O2
  LDFLAGS =
endif

# SDL2: tenta pkg-config e, se nao houver, sdl2-config. So o player usa.
SDL_CFLAGS := $(shell pkg-config --cflags sdl2 2>/dev/null || sdl2-config --cflags 2>/dev/null)
SDL_LIBS   := $(shell pkg-config --libs sdl2 2>/dev/null || sdl2-config --libs 2>/dev/null)

BUILD = build
BIN   = bin

# Marca do modo de compilacao. Os objetos dependem dela: ao trocar de
# release para debug (ou o contrario) a marca do outro modo e apagada, a
# nova e criada mais recente que os .o e tudo e recompilado. Sem isso,
# objetos com ASan de um "make debug" anterior entrariam no link de um
# alvo release (ex.: "make testes") e o link falharia.
MARCA = $(BUILD)/.modo-$(MODO)

# Objetos comuns aos programas
OBJ_BPLUS = $(BUILD)/bmais.o $(BUILD)/pilha.o
OBJ_UTIL  = $(BUILD)/util.o
OBJ_FONTE = $(BUILD)/fonte_video.o $(BUILD)/cache_hash.o $(OBJ_BPLUS) $(OBJ_UTIL)
OBJ_PLAYER = $(BUILD)/player.o $(BUILD)/leitor.o $(BUILD)/hud.o $(BUILD)/reproducao.o \
             $(BUILD)/filtros.o $(BUILD)/imagem.o $(OBJ_FONTE)

.PHONY: all recuperar player medir exportar testes debug clean

all: recuperar player medir exportar

recuperar: $(BIN)/recuperar
player: $(BIN)/player
medir: $(BIN)/medir
exportar: $(BIN)/exportar

# bmais.o depende de cache_hash.o (busca com cache), entao todo programa que
# usa a arvore tambem liga cache_hash.o.
$(BIN)/recuperar: $(BUILD)/recuperar.o $(OBJ_BPLUS) $(BUILD)/cache_hash.o $(OBJ_UTIL) | $(BIN)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

$(BIN)/medir: $(BUILD)/medir.o $(OBJ_FONTE) | $(BIN)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

$(BIN)/exportar: $(BUILD)/exportar.o $(BUILD)/filtros.o $(BUILD)/imagem.o $(OBJ_FONTE) | $(BIN)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS) -lm

# Testes unitarios (sem arquivo.dat e sem janela). Compila e executa.
testes: $(BIN)/testes
	./$(BIN)/testes

$(BIN)/testes: $(BUILD)/testes.o $(BUILD)/cache_hash.o $(BUILD)/reproducao.o $(BUILD)/filtros.o \
               $(BUILD)/imagem.o | $(BIN)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS) -lm

$(BUILD)/%.o: tests/%.c $(MARCA) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<

$(BIN)/player: $(OBJ_PLAYER) | $(BIN)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS) $(SDL_LIBS) -lm

# Arquivos que incluem SDL precisam das flags dele.
$(BUILD)/player.o $(BUILD)/leitor.o $(BUILD)/hud.o: CPPFLAGS += $(SDL_CFLAGS)

# Os filtros percorrem 12 MB por quadro em lacos simples: com -O3 o GCC
# vetoriza esses lacos (SIMD) e o Sobel cai de ~31 para ~7-10 ms.
ifneq ($(MODO),debug)
$(BUILD)/filtros.o: CFLAGS += -O3
endif

$(BUILD)/%.o: src/%.c $(MARCA) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<

$(BUILD)/%.o: src/bplus/%.c $(MARCA) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<

$(MARCA): | $(BUILD)
	rm -f $(BUILD)/.modo-*
	touch $@

$(BUILD) $(BIN):
	mkdir -p $@

debug:
	$(MAKE) clean
	$(MAKE) all MODO=debug

clean:
	rm -rf $(BUILD) $(BIN)

-include $(wildcard $(BUILD)/*.d)

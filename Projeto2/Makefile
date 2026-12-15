# Makefile — Recuperacao de video em arvore B+ (ED II)
#
# Alvos:
#   make / make all   compila todos os programas (bin/)
#   make recuperar    so o recuperador (Fase 1)
#   make debug        recompila tudo com -g -fsanitize=address,undefined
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

BUILD = build
BIN   = bin

# Objetos comuns aos programas
OBJ_BPLUS = $(BUILD)/bmais.o $(BUILD)/pilha.o
OBJ_UTIL  = $(BUILD)/util.o

.PHONY: all recuperar debug clean

all: recuperar

recuperar: $(BIN)/recuperar

$(BIN)/recuperar: $(BUILD)/recuperar.o $(OBJ_BPLUS) $(OBJ_UTIL) | $(BIN)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

$(BUILD)/%.o: src/%.c | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<

$(BUILD)/%.o: src/bplus/%.c | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<

$(BUILD) $(BIN):
	mkdir -p $@

debug:
	$(MAKE) clean
	$(MAKE) all MODO=debug

clean:
	rm -rf $(BUILD) $(BIN)

-include $(wildcard $(BUILD)/*.d)

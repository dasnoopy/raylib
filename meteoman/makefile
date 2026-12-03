CC      = gcc
TARGET  = meteoman
SRC     = meteoman.c

# Flag base C99 + avvisi + include locale (utile per raygui.h)
CFLAGS  = -std=c99 -Wall -Wextra -I.
LDFLAGS = -lraylib -lcurl -lcjson -lGL -lm -lpthread -ldl -lrt

# Target predefinito: compilazione standard
all: $(TARGET)

$(TARGET): $(SRC)
	$(CC) $(SRC) -o $(TARGET) $(CFLAGS) -O2 $(LDFLAGS)

# Compilazione con simboli di debug (per gdb/valgrind)
debug: $(SRC)
	$(CC) $(SRC) -o $(TARGET) $(CFLAGS) -g -O0 $(LDFLAGS)

# Compila ed esegue subito
run: $(TARGET)
	./$(TARGET)

# Rimuove l'eseguibile
clean:
	rm -f $(BUILD) $(TARGET)

# Rimuove eseguibile, stato salvato e cache dei repository
distclean: clean

.PHONY: all debug run clean distclean

CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -pedantic

TARGET := dump_gguf
SRC := main.c

.PHONY: all clean run

all: $(TARGET)

$(TARGET): $(SRC)
	$(CC) $(CFLAGS) -o $@ $(SRC)

run: $(TARGET)
	./$(TARGET) R1-Distill-1.5B.gguf

clean:
	rm -f $(TARGET)

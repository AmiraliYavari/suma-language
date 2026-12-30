CC ?= gcc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra

suma: src/*.c src/suma.h
	$(CC) $(CFLAGS) src/*.c -o suma -lm

clean:
	rm -f suma suma.exe

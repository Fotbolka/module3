CC=gcc
CFLAGS=-std=c11 -Wall -Wextra -Wpedantic -O2
all: app
app: main.c
	$(CC) $(CFLAGS) $< -o $@
clean:
	rm -f app
.PHONY: all clean

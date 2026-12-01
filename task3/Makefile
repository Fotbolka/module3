CC=gcc
CFLAGS=-std=c11 -Wall -Wextra -Wpedantic -O2
LDLIBS=-lrt
all: app
app: main.c
	$(CC) $(CFLAGS) $< -o $@ $(LDLIBS)
clean:
	rm -f app
.PHONY: all clean

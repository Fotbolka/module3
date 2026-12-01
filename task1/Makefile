CC=gcc
CFLAGS=-std=c11 -Wall -Wextra -Wpedantic -O2
all: task1
task1: main.c
	$(CC) $(CFLAGS) $< -o $@
clean:
	rm -f task1
.PHONY: all clean

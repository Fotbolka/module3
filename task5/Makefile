CC=gcc
CFLAGS=-DUSE_POSIX -std=c11 -Wall -Wextra -Wpedantic -O2
LDLIBS=-pthread -lrt
all: app
app: main.c
	$(CC) $(CFLAGS) $(EXTRA) $< -o $@ $(LDLIBS)
clean:
	rm -f app
.PHONY: all clean

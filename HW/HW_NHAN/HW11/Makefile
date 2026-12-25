CC = gcc
CFLAGS = -Wall -Wextra -O2
LDLIBS = -lcrypto

all: server client

server: server.c
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

client: client.c
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

clean:
	rm -f server client

.PHONY: all clean

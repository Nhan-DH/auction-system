CC = gcc
CFLAGS = -std=c11 -D_FILE_OFFSET_BITS=64 -Wall -Wextra -Werror -O2
LDLIBS = -lcrypto
all: server client
server: server.c common.c common.h
	$(CC) $(CFLAGS) -o $@ server.c common.c $(LDLIBS)
client: client.c common.c common.h
	$(CC) $(CFLAGS) -o $@ client.c common.c $(LDLIBS)
clean:
	rm -f server client
.PHONY: all clean

CC = gcc
CFLAGS = -Wall -Wextra -std=c99 -D_DEFAULT_SOURCE -D_GNU_SOURCE

NAME ?= NguyenKhacThanhLiem
MSSV ?= 20235764
ZIP_NAME = $(NAME)_$(MSSV)_HW5.zip

all: server client

server: server.c
	$(CC) $(CFLAGS) -o $@ $< -lcrypto

client: client.c
	$(CC) $(CFLAGS) -o $@ $<

clean:
	rm -f server client *.zip

zip: clean
	zip $(ZIP_NAME) *.c Makefile account.txt

.PHONY: all clean zip

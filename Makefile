CC ?= gcc
CFLAGS ?= -O2 -g
CFLAGS += -std=c17 -Wall -Wextra
GTK_CFLAGS ?= $(shell pkg-config --cflags gtk+-3.0)
GTK_LIBS ?= $(shell pkg-config --libs gtk+-3.0) -lm
JSON_LIBS ?= -ljansson
DB_LIBS ?= -lsqlite3 -lcrypto
ifeq ($(OS),Windows_NT)
SOCKET_LIBS = -lws2_32
EXE = .exe
CPPFLAGS += -D_WIN32_WINNT=0x0601
endif
CORE = src/auction.c src/storage.c
HEADERS = $(wildcard src/*.h)
.PHONY: all test clean
all: aura_server$(EXE) aura_client$(EXE) aura_import$(EXE)
aura_server$(EXE): src/server.c src/net.c $(CORE) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(filter %.c,$^) -o $@ $(JSON_LIBS) $(DB_LIBS) $(SOCKET_LIBS)
aura_client$(EXE): src/client.c src/net.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(GTK_CFLAGS) $(filter %.c,$^) -o $@ $(GTK_LIBS) $(JSON_LIBS) $(SOCKET_LIBS)
aura_import$(EXE): src/import.c $(CORE) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(filter %.c,$^) -o $@ $(JSON_LIBS) $(DB_LIBS)
test_engine$(EXE): tests/engine.c $(CORE) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Isrc $(filter %.c,$^) -o $@ $(JSON_LIBS) $(DB_LIBS)
test: all test_engine$(EXE)
	./test_engine$(EXE)
clean:
	$(RM) aura_server$(EXE) aura_client$(EXE) aura_import$(EXE) test_engine$(EXE) test_gui$(EXE) test_tcp$(EXE)
test_gui$(EXE): tests/desktop.c src/client.c src/net.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(GTK_CFLAGS) tests/desktop.c src/net.c -o $@ $(GTK_LIBS) $(JSON_LIBS) $(SOCKET_LIBS)
test_tcp$(EXE): tests/tcp.c src/net.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Isrc tests/tcp.c src/net.c -o $@ $(JSON_LIBS) $(SOCKET_LIBS)
test-network: aura_server$(EXE) test_tcp$(EXE)
	sh tests/run.sh test_tcp
test-desktop: all test_gui$(EXE)
	sh tests/run.sh test_gui

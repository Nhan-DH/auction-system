CC ?= gcc
CFLAGS ?= -O2 -g
CFLAGS += -std=c17 -Wall -Wextra
CPPFLAGS += -Icommon -Iserver -Iclient
GTK_CFLAGS ?= $(shell pkg-config --cflags gtk+-3.0)
GTK_LIBS ?= $(shell pkg-config --libs gtk+-3.0) -lm
JSON_LIBS ?= -ljansson
DB_LIBS ?= -lsqlite3 -lcrypto
ifeq ($(OS),Windows_NT)
SOCKET_LIBS = -lws2_32
EXE = .exe
CPPFLAGS += -D_WIN32_WINNT=0x0601
endif

PROTOCOL = common/protocol.c common/validation.c
NETWORK = common/network.c $(PROTOCOL)
CORE = server/auction.c server/auth.c server/database.c
SERVER = server/server.c server/handler.c $(CORE) $(NETWORK)
CLIENT = client/client_handler.c client/client_network.c client/client_state.c $(wildcard client/ui/*.c) $(NETWORK)
HEADERS = $(wildcard common/*.h server/*.h client/*.h client/ui/*.h)
.PHONY: all test test-network test-desktop clean
all: aura_server$(EXE) aura_client$(EXE) aura_import$(EXE)

aura_server$(EXE): server/main.c $(SERVER) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(filter %.c,$^) -o $@ $(JSON_LIBS) $(DB_LIBS) $(SOCKET_LIBS)
aura_client$(EXE): client/main.c $(CLIENT) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(GTK_CFLAGS) $(filter %.c,$^) -o $@ $(GTK_LIBS) $(JSON_LIBS) $(SOCKET_LIBS)
aura_import$(EXE): server/import.c $(CORE) common/validation.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(filter %.c,$^) -o $@ $(JSON_LIBS) $(DB_LIBS)
test_engine$(EXE): tests/engine.c $(CORE) common/validation.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(filter %.c,$^) -o $@ $(JSON_LIBS) $(DB_LIBS)
test_auth$(EXE): tests/auth.c server/handler.c $(CORE) $(PROTOCOL) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(filter %.c,$^) -o $@ $(JSON_LIBS) $(DB_LIBS)
test_gui$(EXE): tests/desktop.c $(CLIENT) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(GTK_CFLAGS) $(filter %.c,$^) -o $@ $(GTK_LIBS) $(JSON_LIBS) $(SOCKET_LIBS)
test_tcp$(EXE): tests/tcp.c $(NETWORK) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(filter %.c,$^) -o $@ $(JSON_LIBS) $(SOCKET_LIBS)
test: all test_engine$(EXE) test_auth$(EXE)
	./test_engine$(EXE)
	./test_auth$(EXE)
test-network: aura_server$(EXE) test_tcp$(EXE)
	sh tests/run.sh test_tcp
test-desktop: all test_gui$(EXE)
	sh tests/run.sh test_gui
clean:
	$(RM) aura_server$(EXE) aura_client$(EXE) aura_import$(EXE) test_engine$(EXE) test_auth$(EXE) test_gui$(EXE) test_tcp$(EXE)

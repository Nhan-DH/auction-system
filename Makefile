CC          = gcc
CFLAGS      = -Wall -Wextra -Werror -O2 -D_DEFAULT_SOURCE $(EXTRA_CFLAGS)
SERVER_LIBS = -lcrypto -lsqlite3
CLIENT_LIBS =
TEST_LIBS   = -lcrypto -lsqlite3

UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Darwin)
  OSSL := $(shell for d in /opt/homebrew/opt/openssl@3 /usr/local/opt/openssl@3 /opt/homebrew/opt/openssl /usr/local/opt/openssl; do \
                    if [ -f "$$d/include/openssl/evp.h" ]; then echo "$$d"; break; fi; \
                  done)
  ifneq ($(OSSL),)
    CFLAGS  += -I$(OSSL)/include
    LDFLAGS += -L$(OSSL)/lib
  endif
endif

COMMON_HDR  = src/common.h src/logger.h
SERVER_HDR  = $(COMMON_HDR) src/server.h src/db.h

SERVER_SRC  = src/server_main.c src/net.c src/logger.c src/state.c \
              src/db.c src/auth.c src/lobby.c src/auction.c
CLIENT_SRC  = src/client.c src/net.c src/logger.c
TEST_DB_SRC = tests/test_db.c src/net.c src/logger.c src/state.c src/db.c

all: auction_server auction_client

demo:
	$(MAKE) clean && $(MAKE) all EXTRA_CFLAGS="-DDEMO_MODE"

auction_server: $(SERVER_SRC) $(SERVER_HDR)
	$(CC) $(CFLAGS) -o $@ $(SERVER_SRC) $(LDFLAGS) $(SERVER_LIBS)

auction_client: $(CLIENT_SRC) $(COMMON_HDR)
	$(CC) $(CFLAGS) -o $@ $(CLIENT_SRC) $(CLIENT_LIBS)

test-db: $(TEST_DB_SRC) $(SERVER_HDR)
	$(CC) $(CFLAGS) -Isrc -DDEMO_MODE -o test_db $(TEST_DB_SRC) $(LDFLAGS) $(TEST_LIBS)
	./test_db

asan:
	$(MAKE) clean && $(MAKE) all EXTRA_CFLAGS="-g -O1 -DDEMO_MODE -fsanitize=address,undefined"

clean:
	rm -f auction_server auction_client test_db test_db_asan

.PHONY: all demo test-db asan clean

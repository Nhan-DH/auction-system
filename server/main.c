#include "server.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    char *end;
    long port = strtol(argc > 1 ? argv[1] : "5050", &end, 10);
    if (*end || port < 1 || port > 65535) {
        fprintf(stderr, "Usage: aura_server [port] [database] [IPv4]\n");
        return 1;
    }
    return serve(argc > 3 ? argv[3] : "127.0.0.1", (int)port, argc > 2 ? argv[2] : "aura.db");
}

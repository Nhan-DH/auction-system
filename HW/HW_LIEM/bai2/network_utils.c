#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "network_utils.h"

int check_internet_connection() {
    const char *dns[] = {"8.8.8.8", "1.1.1.1"};
    for (int i = 0; i < 2; i++) {

        struct sockaddr_in sa = {.sin_family = AF_INET, .sin_port = htons(53)};

        int s = socket(AF_INET, SOCK_STREAM, 0), ok;

        inet_pton(AF_INET, dns[i], &sa.sin_addr);

        ok = ((s >= 0) && connect(s, (struct sockaddr *)&sa, sizeof sa) == 0);

        if (s >= 0) close(s);

        if (ok) return 1;
    }
    return 0;
}

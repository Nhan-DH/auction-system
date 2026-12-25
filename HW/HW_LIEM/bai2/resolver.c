#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netdb.h>
#include <arpa/inet.h>
#include "resolver.h"

void resolve_domain(const char *domain_name) {

    struct addrinfo hints, *res, *p;
    int status;
    char ipstr[INET6_ADDRSTRLEN];

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    status = getaddrinfo(domain_name, NULL, &hints, &res);
    if (status != 0) {

        printf("Not found information\n");
        return;
    }

    if (res != NULL) {
        struct sockaddr_in *ipv = (struct sockaddr_in *)res->ai_addr;
        inet_ntop(res->ai_family, &(ipv->sin_addr), ipstr, sizeof ipstr);
        printf("Official IP: %s\n", ipstr);
    }

    if (res != NULL && res->ai_next != NULL) {
        printf("Alias IP:\n");

        for (p = res->ai_next; p != NULL; p = p->ai_next) {
            struct sockaddr_in *ipv = (struct sockaddr_in *)p->ai_addr;
            inet_ntop(p->ai_family, &(ipv->sin_addr), ipstr, sizeof ipstr);
            printf("%s\n", ipstr);
        }
    }

    freeaddrinfo(res);
}

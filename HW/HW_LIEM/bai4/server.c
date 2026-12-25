#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <signal.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define BUFF_SIZE 1024
#define MAX_CLIENTS 2
#define CONNECT_MSG "__CONNECT__"

struct sockaddr_in cl[MAX_CLIENTS];
int active[MAX_CLIENTS];

void reply(int sockfd, struct sockaddr_in *to, const char *msg) {

    if (sendto(sockfd, msg, strlen(msg), 0, (struct sockaddr *)to, sizeof(*to)) < 0)
        perror("Error: ");
}

int main(int argc, char *argv[]) {
    int sockfd, rcvBytes, i, idx, other;
    socklen_t len;

    char buff[BUFF_SIZE + 1], out[BUFF_SIZE + 32], *end, *p;
    long port;
    struct sockaddr_in servaddr, cliaddr;

    if (argc != 2 || (port = strtol(argv[1], &end, 10)) < 1 || port > 65535 || *end) {
        fprintf(stderr, "Usage: %s PortNumber\n", argv[0]);
        return 1;
    }
    signal(SIGINT, SIG_DFL);

    if ((sockfd = socket(AF_INET, SOCK_DGRAM, 0)) < 0) {
        perror("Error: ");
        return 1;
    }

    bzero(&servaddr, sizeof(servaddr));
    servaddr.sin_family = AF_INET;
    servaddr.sin_addr.s_addr = htonl(INADDR_ANY);
    servaddr.sin_port = htons(port);

    if (bind(sockfd, (struct sockaddr *)&servaddr, sizeof(servaddr))) {
        perror("Error: ");
        return 1;
    }
    printf("Server started.\n");
    fflush(stdout);

    for (;;) {
        len = sizeof(cliaddr);

        rcvBytes = recvfrom(sockfd, buff, BUFF_SIZE, 0, (struct sockaddr *)&cliaddr, &len);
        if (rcvBytes < 0) {
            perror("Error: ");
            return 1;
        }
        buff[rcvBytes] = '\0';

        idx = -1;
        for (i = 0; i < MAX_CLIENTS; i++)
            if (active[i] && cl[i].sin_addr.s_addr == cliaddr.sin_addr.s_addr && cl[i].sin_port == cliaddr.sin_port)
                idx = i;

        if (!strcmp(buff, CONNECT_MSG)) {
            for (i = 0; i < MAX_CLIENTS && idx < 0; i++){
                if (!active[i]) { active[i] = 1; cl[i] = cliaddr; idx = i; }
            }
            if (idx < 0) reply(sockfd, &cliaddr, "Error: Server is full.");
            continue;
        }

        if (idx < 0) { reply(sockfd, &cliaddr, "Error: You are not connected."); continue; }
        if (!*buff) continue;

        other = 1 - idx;

        if (!strcmp(buff, "@") || !strcmp(buff, "#")) {
            active[idx] = 0;
            if (active[other]) reply(sockfd, &cl[other], "[Server] The other client has disconnected.");
            continue;
        }

        for (p = buff; *p && isalnum((unsigned char)*p); p++);
        if (*p) {
            reply(sockfd, &cliaddr, "Error: Only letters and digits are allowed.");
            continue;
        }

        printf("[Client %d (%s:%d)]: %s\n", idx + 1, inet_ntoa(cliaddr.sin_addr), ntohs(cliaddr.sin_port), buff);
        fflush(stdout);

        if (!active[other]) {
            reply(sockfd, &cliaddr, "Info: No other client is connected yet.");
        } else {
            snprintf(out, sizeof(out), "[%s:%d]: %s", inet_ntoa(cliaddr.sin_addr), ntohs(cliaddr.sin_port), buff);
            reply(sockfd, &cl[other], out);
        }
    }
}

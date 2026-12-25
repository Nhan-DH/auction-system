#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define BUFF_SIZE 1024
#define CONNECT_MSG "__CONNECT__"

int main(int argc, char *argv[]) {
    int sockfd, rcvBytes;
    char buff[BUFF_SIZE + 1], *end;
    long port;
    fd_set fds;
    struct sockaddr_in servaddr;

    if (argc != 3 || (port = strtol(argv[2], &end, 10)) < 1 || port > 65535 || *end) {
        fprintf(stderr, "Usage: %s IPAddress PortNumber\n", argv[0]);
        return 1;
    }

    if ((sockfd = socket(AF_INET, SOCK_DGRAM, 0)) < 0) {
        perror("Error: ");
        return 1;
    }

    bzero(&servaddr, sizeof(servaddr));
    servaddr.sin_family = AF_INET;
    servaddr.sin_port = htons(port);
    if (inet_pton(AF_INET, argv[1], &servaddr.sin_addr) != 1) {
        fprintf(stderr, "Error: Invalid IP address '%s'\n", argv[1]);
        return 1;
    }

    if (connect(sockfd, (struct sockaddr *)&servaddr, sizeof(servaddr))) {
        perror("Error: ");
        return 1;
    }

    send(sockfd, CONNECT_MSG, strlen(CONNECT_MSG), 0);

    for (;;) {
        FD_ZERO(&fds);
        FD_SET(0, &fds);
        FD_SET(sockfd, &fds);
        if (select(sockfd + 1, &fds, NULL, NULL, NULL) < 0) {
            perror("Error: ");
            return 1;
        }
        if (FD_ISSET(sockfd, &fds)) {
            if ((rcvBytes = recv(sockfd, buff, BUFF_SIZE, 0)) < 0) {
                perror("Error: ");
                return 1;
            }
            buff[rcvBytes] = '\0';
            printf("%s\n", buff);
            fflush(stdout);
        }

        if (FD_ISSET(0, &fds)) {
            if (!fgets(buff, BUFF_SIZE, stdin)) strcpy(buff, "@");
            buff[strcspn(buff, "\r\n")] = '\0';
            if (!*buff) continue;
            send(sockfd, buff, strlen(buff), 0);
            if (!strcmp(buff, "@") || !strcmp(buff, "#")) break;
        }
    }
    close(sockfd);
    return 0;
}

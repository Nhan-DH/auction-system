#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define BUFF_SIZE 1024

int sockfd;

void ask(const char *msg, char *buff) {
    int rcvBytes;

    if (send(sockfd, msg, strlen(msg), 0) < 0 || (rcvBytes = recv(sockfd, buff, BUFF_SIZE, 0)) < 0) {
        perror("Error: ");
        exit(1);
    }
    buff[rcvBytes] = '\0';
    printf("%s\n", buff);
    fflush(stdout);
}

int input(const char *prompt, char *line) {
    printf("%s", prompt);
    fflush(stdout);

    if (!fgets(line, BUFF_SIZE, stdin)) return 0;

    line[strcspn(line, "\r\n")] = '\0';
    return 1;
}

int main(int argc, char *argv[]) {
    char buff[BUFF_SIZE + 1], line[BUFF_SIZE + 1], *end;
    long port;
    struct sockaddr_in servaddr;

    if (argc != 3 || (port = strtol(argv[2], &end, 10)) < 1 || port > 65535 || *end) {
        fprintf(stderr, "Usage: %s IPAddress PortNumber\n", argv[0]);
        return 1;
    }

    if ((sockfd = socket(AF_INET, SOCK_DGRAM, 0)) < 0) { perror("Error: "); return 1; }

    bzero(&servaddr, sizeof(servaddr));
    servaddr.sin_family = AF_INET;
    servaddr.sin_port = htons(port);

    if (inet_pton(AF_INET, argv[1], &servaddr.sin_addr) != 1) {
        fprintf(stderr, "Error: Invalid IP address '%s'\n", argv[1]);
        return 1;
    }

    if (connect(sockfd, (struct sockaddr *)&servaddr, sizeof(servaddr))) { perror("Error: "); return 1; }

    do {

        if (!input("username: ", line)) return 0;
        ask(line, buff);
        if (!input("password: ", line)) return 0;
        ask(line, buff);
    } while (strcmp(buff, "OK"));

    while (input("", line) && *line && strcmp(line, "bye")) ask(line, buff);

    ask("bye", buff);
    close(sockfd);
    return 0;
}

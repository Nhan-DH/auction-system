#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <openssl/evp.h>

#define BUFF_SIZE 1024
#define MAX_SESSIONS 64
#define FILE_NAME "account.txt"

typedef struct User {
    char name[50],
    pass[50];
    int status, fails;
    struct User *next;
} User;

typedef struct {
    struct sockaddr_in addr;
    int used, logged;
    User *user;
} Session;

User *head = NULL;
Session ses[MAX_SESSIONS];
int sockfd;

User *find_user(const char *name) {
    User *t = head;
    while (t && strcmp(t->name, name)) t = t->next;
    return t;
}

void load() {
    char n[50], p[50];
    int st;
    FILE *f = fopen(FILE_NAME, "r");
    if (!f) { perror("Error: "); exit(1); }

    while (fscanf(f, " %49s %49s %d", n, p, &st) == 3) {
        User *u = calloc(1, sizeof(User));
        if (!u) break;
        strcpy(u->name, n); strcpy(u->pass, p); u->status = st;
        u->next = head; head = u;
    }
    fclose(f);
}

void save() {
    FILE *f = fopen(FILE_NAME, "w");
    User *t;
    if (!f) { perror("Error: "); return; }
    for (t = head; t; t = t->next) fprintf(f, "%s %s %d\n", t->name, t->pass, t->status);
    fclose(f);
}

void sha256_hex(const char *s, char hex[65]) {
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int len = 0, i;
    EVP_Digest(s, strlen(s), md, &len, EVP_sha256(), NULL);
    for (i = 0; i < len; i++) snprintf(hex + 2 * i, 3, "%02x", md[i]);
}

void reply(struct sockaddr_in *to, const char *msg) {
    if (sendto(sockfd, msg, strlen(msg), 0, (struct sockaddr *)to, sizeof(*to)) < 0) perror("Error: ");
}

int main(int argc, char *argv[]) {
    int rcvBytes, i;
    socklen_t len;
    char buff[BUFF_SIZE + 1], out[BUFF_SIZE], hex[65], *end, *p;
    long port;
    struct sockaddr_in servaddr, cliaddr;
    Session *s;
    User *u;

    if (argc != 2 || (port = strtol(argv[1], &end, 10)) < 1 || port > 65535 || *end) {
        fprintf(stderr, "Usage: %s PortNumber\n", argv[0]);
        return 1;
    }
    load();

    if ((sockfd = socket(AF_INET, SOCK_DGRAM, 0)) < 0) { perror("Error: "); return 1; }

    bzero(&servaddr, sizeof(servaddr));
    servaddr.sin_family = AF_INET;
    servaddr.sin_addr.s_addr = htonl(INADDR_ANY);
    servaddr.sin_port = htons(port);
    if (bind(sockfd, (struct sockaddr *)&servaddr, sizeof(servaddr))) { perror("Error: "); return 1; }

    for (;;) {
        len = sizeof(cliaddr);

        if ((rcvBytes = recvfrom(sockfd, buff, BUFF_SIZE, 0, (struct sockaddr *)&cliaddr, &len)) < 0) { perror("Error: "); return 1; }

        buff[rcvBytes] = '\0';
        buff[strcspn(buff, "\r\n")] = '\0';

        s = NULL;
        for (i = 0; i < MAX_SESSIONS; i++)
            if (ses[i].used && ses[i].addr.sin_addr.s_addr == cliaddr.sin_addr.s_addr && ses[i].addr.sin_port == cliaddr.sin_port)
                s = &ses[i];

        if (!s) {
            for (i = 0; i < MAX_SESSIONS && !s; i++)
                if (!ses[i].used) s = &ses[i];
            if (!s) { reply(&cliaddr, "Error"); continue; }

            s->used = 1; s->logged = 0; s->addr = cliaddr; s->user = find_user(buff);
            reply(&cliaddr, "Insert password");
        } else if (!s->logged) {
            u = s->user;
            s->used = 0;

            if (u && u->status == 0) {
                reply(&cliaddr, "Account not ready");
            } else if (u && !strcmp(u->pass, buff)) {
                u->fails = 0; s->used = s->logged = 1;
                reply(&cliaddr, "OK");
            } else if (u && ++u->fails >= 3) {
                u->status = 0; save();
                reply(&cliaddr, "Account is blocked");
            } else {
                reply(&cliaddr, "Not OK");
            }
        } else if (!*buff || !strcmp(buff, "bye")) {
            snprintf(out, sizeof(out), "Goodbye %s", s->user->name);
            s->used = 0;
            reply(&cliaddr, out);
        } else {
            for (p = buff; isalnum((unsigned char)*p); p++);
            if (*p) { reply(&cliaddr, "Error"); continue; }
            sha256_hex(buff, hex);
            reply(&cliaddr, hex);
        }
    }
}

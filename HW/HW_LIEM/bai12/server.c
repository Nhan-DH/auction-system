#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAX_MEMBERS 50
#define BUFF_SIZE 1024
#define W(s) (void)!write(1, s, sizeof(s) - 1)

int sockfd;
int n_members = 0;
int sigio_cnt = 0;
struct sockaddr_in members[MAX_MEMBERS];

void write_int(int v) {
  char t[16];
  int i = 0;

  do {
    t[i++] ='0' +(v % 10);
    v /= 10;
  } while (v > 0);

  while (i--)
    (void)!write(1, &t[i], 1);
}

void sigio_handler(int signo) {
  (void)signo;
  char buf[BUFF_SIZE];
  struct sockaddr_in cli;
  socklen_t len;
  ssize_t n;
  int count = 0;

  while (1) {
    len = sizeof(cli);

    n = recvfrom(sockfd, buf, sizeof(buf), 0, (struct sockaddr *)&cli, &len);
    if (n < 0)
      break;
    if (n == 0)
      continue;
    count++;

    int idx = -1;
    for (int i = 0; i < n_members; i++)
      if (members[i].sin_addr.s_addr == cli.sin_addr.s_addr && members[i].sin_port == cli.sin_port) {
        idx = i;
        break;
      }

    if (n == 5 && memcmp(buf, "/quit", 5) == 0) {
      if (idx >= 0)
        members[idx] = members[--n_members];
      continue;
    }

    if (idx < 0) {
      if (n_members >= MAX_MEMBERS) {
        sendto(sockfd, "phong day", 9, 0, (struct sockaddr *)&cli, len);
        continue;
      }
      members[idx = n_members++] = cli;
    }

    (void)!write(1, buf, (size_t)n);
    W("\n");

    for (int i = 0; i < n_members; i++)
      if (i != idx)
        sendto(sockfd, buf, (size_t)n, 0, (struct sockaddr *)&members[i],
               sizeof(members[i]));
  }

  if (count > 0) {
    W("[SIGIO] lan #");
    write_int(++sigio_cnt);
    W(": doc ");
    write_int(count);
    W(" goi\n");
  }
}

int main(int argc, char *argv[]) {
  if (argc != 2)
    return 1;
  int port = atoi(argv[1]);

  sockfd = socket(AF_INET, SOCK_DGRAM, 0);

  struct sockaddr_in serv = {0};
  serv.sin_family = AF_INET;
  serv.sin_addr.s_addr =
      htonl(INADDR_ANY);

  serv.sin_port =
      htons(port);

  if (bind(sockfd, (struct sockaddr *)&serv, sizeof(serv)) < 0)
    return 1;

  printf("Chat server dang chay o cong %d (toi da %d thanh vien)\n", port,
         MAX_MEMBERS);
  fflush(stdout);

  signal(SIGIO, sigio_handler);

  fcntl(sockfd, F_SETOWN, getpid());

  int flags = fcntl(sockfd, F_GETFL, 0);
  fcntl(sockfd, F_SETFL, flags | O_ASYNC | O_NONBLOCK);

  while (1)
    pause();
}

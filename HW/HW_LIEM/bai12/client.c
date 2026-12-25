#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define BUFF_SIZE 1024

int sockfd;

void sigio_handler(int signo) {
  (void)signo;
  char buf[BUFF_SIZE];
  ssize_t n;

  while (1) {

    n = recvfrom(sockfd, buf, sizeof(buf), 0, NULL, NULL);
    if (n < 0)
      break;
    if (n == 0)
      continue;

    (void)!write(1, buf, (size_t)n);
    (void)!write(1, "\n", 1);
    }
  }

int main(int argc, char *argv[]) {
  if (argc != 4)
    return 1;
  const char *nick = argv[3];

  sockfd = socket(AF_INET, SOCK_DGRAM, 0);

  struct sockaddr_in serv = {0};
  serv.sin_family = AF_INET;
  serv.sin_port =
      htons(atoi(argv[2]));
  inet_pton(
      AF_INET, argv[1],
      &serv.sin_addr);

  signal(SIGIO, sigio_handler);

  fcntl(sockfd, F_SETOWN, getpid());

  int flags = fcntl(sockfd, F_GETFL, 0);
  fcntl(sockfd, F_SETFL, flags | O_ASYNC | O_NONBLOCK);

  char line[BUFF_SIZE - 128];

  char
      msg[BUFF_SIZE];

  snprintf(msg, sizeof(msg), "* %.64s vao phong", nick);
  sendto(sockfd, msg, strlen(msg), 0, (struct sockaddr *)&serv, sizeof(serv));

  while (fgets(line, sizeof(line), stdin)) {
    line[strcspn(line, "\r\n")] = '\0';

    if (!line[0])
      continue;
    if (strcmp(line, "/quit") == 0)
      break;

    snprintf(msg, sizeof(msg), "%.64s: %s", nick, line);
    sendto(sockfd, msg, strlen(msg), 0, (struct sockaddr *)&serv, sizeof(serv));
  }

  snprintf(msg, sizeof(msg), "* %.64s roi phong", nick);
  sendto(sockfd, msg, strlen(msg), 0, (struct sockaddr *)&serv, sizeof(serv));
  sendto(sockfd, "/quit", 5, 0, (struct sockaddr *)&serv, sizeof(serv));

  close(sockfd);
  return 0;
}

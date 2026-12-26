/* Chu file: Trinh Duc Trung (20235854) — xem plans/plan-trung.md
 * Loi mang TCP phia Client cho GUI qua pipe stdin/stdout (line-buffered).
 *
 * Tai su dung HW cua Trung (KHONG dung HW7/HW8, KHONG fork/pthread):
 * - HW1/main.c: trim_newline() -> clean_cr().
 * - HW2/resolver.c & HW3/resolver.c: inet_pton(), inet_ntop(), TCP connect().
 * - HW4/server.c & HW5/server.c: handle_sigint() -> on_stop_signal() (nang cap sigaction).
 * - HW5/client.c & HW6/server.c: get_port(), send_all(), setvbuf(stdout, _IOLBF), SIGPIPE.
 * - HW6/client.c & HW11/client.c: khung ket noi IPv4 TCP, trim_line().
 * - HW11/server.c: parse_int_arg(), memchr()+memmove(), kiem tra FD_SETSIZE.
 * - Slide Lec03 (getaddrinfo), Lec06 (select tren {STDIN_FILENO, sockfd}),
 *   Lec07 (alarm(5) voi sigaction KHONG SA_RESTART).
 *
 * QUY TAC QUAN TRONG:
 * - stdout CHI xuat cac dong giao thuc tu server (PONG bi nuot).
 * - Moi log debug/loi chi ghi qua log_msg("CLIENT", ...) -> stderr + logs/client_*.log.
 */
#include "common.h"
#include "logger.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

static volatile sig_atomic_t g_running = 1;
static volatile sig_atomic_t g_alarmed = 0;

static void on_stop_signal(int sig) {
    (void)sig;
    g_running = 0;
}

static void on_alarm(int sig) {
    (void)sig;
    g_alarmed = 1;
}

/* Doi ky tu '\r' le loi thanh dau cach, GIU NGUYEN '\t' phan tach cot giao thuc. */
static void clean_cr(char *s) {
    for (; *s; s++) {
        if (*s == '\r') *s = ' ';
    }
}

/* Log lenh TX khi -v, bat buoc che mat khau voi REGISTER/LOGIN/PASSWD. */
static void log_tx_verbose(const char *line) {
    if (!log_is_verbose() || !line) return;
    if (strncmp(line, "REGISTER\t", 9) == 0 ||
        strncmp(line, "LOGIN\t", 6) == 0 ||
        strncmp(line, "PASSWD\t", 7) == 0) {
        const char *tab = strchr(line, '\t');
        int cmd_len = tab ? (int)(tab - line) : (int)strlen(line);
        log_msg("CLIENT", "TX %.*s pass=***", cmd_len, line);
    } else {
        log_msg("CLIENT", "TX %s", line);
    }
}

/* Phan giai IPv4 (uu tien inet_pton, du phong getaddrinfo) va connect() co timeout 5s. */
static int connect_to_server(const char *host, const char *port_str, int port,
                             char resolved_ip[INET_ADDRSTRLEN]) {
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);

    if (inet_pton(AF_INET, host, &addr.sin_addr) == 1) {
        inet_ntop(AF_INET, &addr.sin_addr, resolved_ip, INET_ADDRSTRLEN);
    } else {
        struct addrinfo hints, *res = NULL;
        memset(&hints, 0, sizeof(hints));
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;

        int gai = getaddrinfo(host, port_str, &hints, &res);
        if (gai != 0 || !res) {
            log_msg("CLIENT", "ERR: getaddrinfo(%s:%s): %s",
                    host, port_str, gai_strerror(gai));
            return -1;
        }
        memcpy(&addr, res->ai_addr, sizeof(addr));
        inet_ntop(AF_INET, &addr.sin_addr, resolved_ip, INET_ADDRSTRLEN);
        freeaddrinfo(res);
    }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        log_msg("CLIENT", "ERR: socket(): %s", strerror(errno));
        return -1;
    }
    if (fd >= FD_SETSIZE) {
        log_msg("CLIENT", "ERR: sockfd=%d >= FD_SETSIZE (%d)", fd, FD_SETSIZE);
        close(fd);
        return -1;
    }

    /* Dang ky SIGALRM KHONG co SA_RESTART de alarm() thuc su ngat connect() (Lec07 p.19) */
    struct sigaction sa_new, sa_old;
    memset(&sa_new, 0, sizeof(sa_new));
    sa_new.sa_handler = on_alarm;
    sa_new.sa_flags = 0;
    sigemptyset(&sa_new.sa_mask);
    sigaction(SIGALRM, &sa_new, &sa_old);

    g_alarmed = 0;
    alarm(CONNECT_TIMEOUT_SEC);
    int rc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
    int saved_errno = errno;
    alarm(0);
    sigaction(SIGALRM, &sa_old, NULL);

    if (rc < 0) {
        if (g_alarmed || saved_errno == EINTR) {
            log_msg("CLIENT", "ERR: connect(%s:%d) timeout sau %ds",
                    resolved_ip, port, CONNECT_TIMEOUT_SEC);
        } else {
            log_msg("CLIENT", "ERR: connect(%s:%d): %s",
                    resolved_ip, port, strerror(saved_errno));
        }
        close(fd);
        return -1;
    }

    int on = 1;
    struct timeval snd_tv = {0, SEND_TIMEOUT_MS * 1000};
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &snd_tv, sizeof(snd_tv));
    return fd;
}

/* Xu ly du lieu nhan tu server: ghep dong bang memchr()+memmove(), nuot PONG. */
static int handle_sock_readable(int sockfd, char buf[IN_BUF_SIZE], int *len_p,
                                long long *last_rx_ms) {
    ssize_t n = recv(sockfd, buf + *len_p, (size_t)(IN_BUF_SIZE - *len_p), 0);
    if (n == 0) {
        log_msg("CLIENT", "disconnected (server closed)");
        return -1;
    }
    if (n < 0) {
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) return 0;
        log_msg("CLIENT", "ERR: recv(): %s", strerror(errno));
        return -1;
    }

    *last_rx_ms = now_mono_ms();
    *len_p += (int)n;

    while (1) {
        char *nl = memchr(buf, '\n', (size_t)*len_p);
        if (!nl) {
            if (*len_p == IN_BUF_SIZE) {
                log_msg("CLIENT", "ERR: server line overflow (>%dB)", IN_BUF_SIZE - 1);
                return -1;
            }
            break;
        }

        int line_len = (int)(nl - buf);
        char line[IN_BUF_SIZE];
        memcpy(line, buf, (size_t)line_len);
        line[line_len] = '\0';
        trim_line(line);

        int consumed = line_len + 1;
        int remain = *len_p - consumed;
        if (remain > 0) memmove(buf, buf + consumed, (size_t)remain);
        *len_p = remain;

        if (line[0] == '\0') continue;

        if (strcmp(line, "PONG") == 0) {
            if (log_is_verbose()) log_heartbeat("CLIENT", "RX PONG");
            continue;
        }

        fputs(line, stdout);
        fputc('\n', stdout);
        fflush(stdout);

        if (strncmp(line, "EVT\t", 4) == 0 || log_is_verbose()) {
            log_msg("CLIENT", "RX %s", line);
        }
    }
    return 0;
}

/* Doc lenh tu stdin pipe va chuyen xuong server. Tra 1 khi EOF, -1 khi loi gui. */
static int handle_stdin_readable(int sockfd, char buf[IN_BUF_SIZE], int *len_p,
                                 int *dropping) {
    ssize_t n = read(STDIN_FILENO, buf + *len_p, (size_t)(IN_BUF_SIZE - *len_p));
    if (n == 0) {
        log_msg("CLIENT", "stdin EOF, closing connection");
        return 1;
    }
    if (n < 0) {
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) return 0;
        log_msg("CLIENT", "ERR: read(stdin): %s", strerror(errno));
        return -1;
    }

    *len_p += (int)n;
    while (1) {
        char *nl = memchr(buf, '\n', (size_t)*len_p);
        if (!nl) {
            if (*len_p == IN_BUF_SIZE) {
                log_msg("CLIENT", "ERR: stdin line overflow, dropping");
                *len_p = 0;
                *dropping = 1;
            }
            break;
        }

        int line_len = (int)(nl - buf);
        char line[IN_BUF_SIZE];
        memcpy(line, buf, (size_t)line_len);
        line[line_len] = '\0';

        int consumed = line_len + 1;
        int remain = *len_p - consumed;
        if (remain > 0) memmove(buf, buf + consumed, (size_t)remain);
        *len_p = remain;

        if (*dropping) {
            *dropping = 0;
            continue;
        }

        trim_line(line);
        clean_cr(line);
        if (line[0] == '\0') continue;

        if (send_line(sockfd, line) != 0) {
            log_msg("CLIENT", "ERR: send_line(): %s", strerror(errno));
            return -1;
        }
        log_tx_verbose(line);
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 3 || argc > 4) {
        fprintf(stderr, "Usage: %s <host_or_ip> <port> [-v]\n", argv[0]);
        return 1;
    }

    int port = 0;
    if (parse_int_range(argv[2], 1, 65535, &port) != 0) {
        fprintf(stderr, "Error: Invalid port '%s' (must be 1..65535)\n", argv[2]);
        return 1;
    }

    int verbose = 0;
    if (argc == 4) {
        if (strcmp(argv[3], "-v") == 0) {
            verbose = 1;
        } else {
            fprintf(stderr, "Usage: %s <host_or_ip> <port> [-v]\n", argv[0]);
            return 1;
        }
    }

    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa_stop;
    memset(&sa_stop, 0, sizeof(sa_stop));
    sa_stop.sa_handler = on_stop_signal;
    sigemptyset(&sa_stop.sa_mask);
    sigaction(SIGINT, &sa_stop, NULL);
    sigaction(SIGTERM, &sa_stop, NULL);

    setvbuf(stdout, NULL, _IOLBF, 0);
    log_init_client(argv[1], port, verbose);

    char resolved_ip[INET_ADDRSTRLEN] = "";
    int sockfd = connect_to_server(argv[1], argv[2], port, resolved_ip);
    if (sockfd < 0) {
        log_close();
        return 1;
    }
    log_msg("CLIENT", "connected %s:%d (ip=%s) log=%s",
            argv[1], port, resolved_ip, log_file_path());

    char sock_buf[IN_BUF_SIZE], stdin_buf[IN_BUF_SIZE];
    int sock_len = 0, stdin_len = 0, stdin_dropping = 0;
    long long last_ping_ms = now_mono_ms();
    long long last_rx_ms = last_ping_ms;
    int exit_code = 0;

    while (g_running) {
        long long now_mono = now_mono_ms();

        if (now_mono - last_ping_ms >= PING_INTERVAL_MS) {
            if (send_line(sockfd, "PING") != 0) {
                log_msg("CLIENT", "ERR: gui PING that bai: %s", strerror(errno));
                exit_code = 2;
                break;
            }
            last_ping_ms = now_mono;
            if (log_is_verbose()) log_heartbeat("CLIENT", "TX PING");
        }

        if (now_mono - last_rx_ms > IDLE_TIMEOUT_MS) {
            log_msg("CLIENT", "ERR: server timeout (>%lldms khong phan hoi)",
                    IDLE_TIMEOUT_MS);
            exit_code = 2;
            break;
        }

        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(STDIN_FILENO, &rfds);
        FD_SET(sockfd, &rfds);
        int maxfd = (sockfd > STDIN_FILENO) ? sockfd : STDIN_FILENO;

        struct timeval tv = {0, SELECT_TIMEOUT_US};
        int n = select(maxfd + 1, &rfds, NULL, NULL, &tv);
        if (n < 0) {
            if (errno == EINTR) continue;
            log_msg("CLIENT", "ERR: select(): %s", strerror(errno));
            exit_code = 2;
            break;
        }
        if (n == 0) continue;

        if (FD_ISSET(sockfd, &rfds)) {
            if (handle_sock_readable(sockfd, sock_buf, &sock_len, &last_rx_ms) != 0) {
                exit_code = 2;
                break;
            }
        }

        if (FD_ISSET(STDIN_FILENO, &rfds)) {
            int rc = handle_stdin_readable(sockfd, stdin_buf, &stdin_len, &stdin_dropping);
            if (rc == 1) {
                exit_code = 0;
                break;
            }
            if (rc < 0) {
                exit_code = 2;
                break;
            }
        }
    }

    close(sockfd);
    log_close();
    return exit_code;
}

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <ctype.h>
#include <sys/stat.h>
#include <stdint.h>
#include <errno.h>
#include <signal.h>
#include <openssl/evp.h>
#include <sys/ioctl.h>
#include <time.h>

#define BACKLOG 128
#define BUF_SIZE 1024
#define MAX_STR_LEN   1024
#define MAX_LINE      1280
#define MD5_HEX_LEN   32
#define CHUNK_SIZE    8192
#define MAX_FILE_SIZE (10 * 1024 * 1024)
#define SAVE_DIR      "received_files"

#define STATE_HEADER  0
#define STATE_FILE    1

typedef struct {
    char ip[INET_ADDRSTRLEN];
    unsigned port;
    char tag[64];
    char buf[CHUNK_SIZE + MAX_LINE];
    size_t buf_len;
    int state;
    FILE *fp;
    char path[MAX_LINE + 128];
    unsigned long long size;
    unsigned long long remaining;
    int is_text;
} ClientState;

static int set_nonblocking(int fd)
{
    int on = 1;

    if (ioctl(fd, FIONBIO, (char *)&on) < 0) {
        perror("ioctl FIONBIO");
        return -1;
    }

    return 0;
}

static int send_all(int fd, const void *buf, size_t n)
{
    const char *p = buf;

    while (n > 0) {
        ssize_t k = send(fd, p, n, MSG_NOSIGNAL);
        if (k < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        p += k;
        n -= (size_t)k;
    }
    return 0;
}

static int send_line(int fd, const char *s)
{

    char tmp[MAX_LINE + 2];
    size_t n = strlen(s);

    if (n + 1 <= sizeof(tmp)) {
        memcpy(tmp, s, n);
        tmp[n] = '\n';
        return send_all(fd, tmp, n + 1);
    }
    if (send_all(fd, s, n) < 0)
        return -1;
    return send_all(fd, "\n", 1);
}

static void to_hex(const unsigned char *d, char *out)
{
    for (int i = 0; i < 16; i++)
        sprintf(out + 2 * i, "%02X", d[i]);
}

static int md5_buffer_hex(const void *data, size_t len, char *out)
{
    unsigned char d[16];
    unsigned int n;

    if (EVP_Digest(data, len, d, &n, EVP_md5(), NULL) != 1)
        return -1;
    to_hex(d, out);
    return 0;
}

static int md5_file_hex(const char *path, char *out)
{
    unsigned char buf[CHUNK_SIZE], d[16];
    unsigned int n;
    size_t k;
    FILE *fp = fopen(path, "rb");
    EVP_MD_CTX *c;

    if (fp == NULL)
        return -1;
    c = EVP_MD_CTX_new();
    EVP_DigestInit_ex(c, EVP_md5(), NULL);
    while ((k = fread(buf, 1, sizeof(buf), fp)) > 0)
        EVP_DigestUpdate(c, buf, k);
    EVP_DigestFinal_ex(c, d, &n);
    EVP_MD_CTX_free(c);
    fclose(fp);
    to_hex(d, out);
    return 0;
}

static void split_md5(const char *md5, char *letters, char *digits)
{
    int l = 0, d = 0;

    for (int i = 0; md5[i] != '\0'; i++) {
        if (md5[i] >= '0' && md5[i] <= '9')
            digits[d++] = md5[i];
        else
            letters[l++] = md5[i];
    }
    letters[l] = '\0';
    digits[d] = '\0';
}

static void print_file_content(const char* path)
{
    char buf[BUF_SIZE];
    size_t n;
    int last = '\n';
    FILE* fp = fopen(path, "rb");

    puts("    ----------------------- FILE CONTENT -----------------------");
    while (fp != NULL && (n = fread(buf, 1, sizeof(buf), fp)) > 0) {
        fwrite(buf, 1, n, stdout);
        last = buf[n - 1];
    }
    if (fp != NULL) {
        fclose(fp);
    }
    if (last != '\n') {
        putchar('\n');
    }
    puts("    ----------------------- END CONTENT ------------------------");
}

static int handle_string(int fd, const char* tag, const char* str, size_t len)
{
    char md5[MD5_HEX_LEN + 1], letters[MD5_HEX_LEN + 1], digits[MD5_HEX_LEN + 1];
    const char* err = NULL;

    if (len == 0) {
        err = "Error: Empty string";
    }
    for (size_t i = 0; i < len && err == NULL; i++) {
        if (!isalnum((unsigned char)str[i])) {
            err = "Error: String contains non-alphanumeric characters";
        }
    }
    if (err == NULL && md5_buffer_hex(str, len, md5) < 0) {
        err = "Error: Cannot compute MD5";
    }
    if (err != NULL) {
        printf("[%s] Received string: \"%s\"\n    -> %s. Error message sent.\n", tag, str, err);
        fflush(stdout);
        return send_line(fd, err);
    }

    split_md5(md5, letters, digits);
    printf("[%s] Received string: \"%s\"\n"
           "MD5          : %s\n"
           "Letters      : %s\n"
           "Digits       : %s\n", tag, str, md5, letters, digits);
    fflush(stdout);

    if (send_line(fd, letters) < 0) {
        return -1;
    }
    return send_line(fd, digits);
}

static int finish_file(int fd, ClientState *st)
{
    char md5[MD5_HEX_LEN + 1];

    fclose(st->fp);
    st->fp = NULL;
    st->state = STATE_HEADER;

    if (md5_file_hex(st->path, md5) < 0) {
        send_line(fd, "Error: Cannot compute MD5");
        return 0;
    }
    printf("    Saved at    : %s\n    File size   : %llu bytes\n", st->path, st->size);
    if (st->is_text) {
        print_file_content(st->path);
    }
    printf("    MD5         : %s\n", md5);
    fflush(stdout);
    return send_line(fd, md5);
}

static int process_client(int fd, ClientState *st)
{
    while (st->buf_len > 0) {

        if (st->state == STATE_HEADER) {
            char *nl = memchr(st->buf, '\n', st->buf_len);

            if (nl == NULL) {
                if (st->buf_len >= MAX_LINE) {
                    send_line(fd, "Error: Header too long");
                    return -1;
                }
                break;
            }

            size_t line_len = (size_t)(nl - st->buf);

            if (line_len >= MAX_LINE) {
                send_line(fd, "Error: Header too long");
                return -1;
            }

            char header[MAX_LINE];
            memcpy(header, st->buf, line_len);

            while (line_len > 0 && header[line_len - 1] == '\r')
                line_len--;
            header[line_len] = '\0';

            size_t consumed = (size_t)(nl - st->buf) + 1;

            if (line_len == 0) {
                memmove(st->buf, st->buf + consumed, st->buf_len - consumed);
                st->buf_len -= consumed;
                continue;
            }

            if (strncmp(header, "STR ", 4) == 0) {
                const char *p = header + 4;
                char *endp;
                while (*p == ' ')
                    p++;
                if (!isdigit((unsigned char)*p)) {
                    send_line(fd, "Error: Bad STR header");
                    return -1;
                }
                errno = 0;
                unsigned long long len = strtoull(p, &endp, 10);

                if (errno == ERANGE) {
                    send_line(fd, "Error: Invalid string length");
                    return -1;
                }

                while (*endp == ' ')
                    endp++;

                if (*endp != '\0') {
                    send_line(fd, "Error: Bad STR header");
                    return -1;
                }

                if (len > MAX_STR_LEN) {
                    send_line(fd, "Error: String too long");
                    return -1;
                }
                if (st->buf_len < consumed + (size_t)len) {
                    break;
                }

                char str[MAX_STR_LEN + 1];
                memcpy(str, st->buf + consumed, (size_t)len);
                str[len] = '\0';

                size_t total = consumed + (size_t)len;
                memmove(st->buf, st->buf + total, st->buf_len - total);
                st->buf_len -= total;

                if (handle_string(fd, st->tag, str, (size_t)len) < 0) {
                    return -1;
                }
            } else if (strncmp(header, "FILE ", 5) == 0) {
                const char *p = header + 5;
                char *endp;
                while (*p == ' ')
                    p++;
                if (!isdigit((unsigned char)*p)) {
                    send_line(fd, "Error: Bad FILE header");
                    return -1;
                }
                errno = 0;
                unsigned long long size = strtoull(p, &endp, 10);

                if (errno == ERANGE) {
                    send_line(fd, "Error: Invalid file size");
                    return -1;
                }

                if (*endp != ' ') {
                    send_line(fd, "Error: Bad FILE header");
                    return -1;
                }
                while (*endp == ' ')
                    endp++;
                if (*endp == '\0') {
                    send_line(fd, "Error: Bad FILE header");
                    return -1;
                }

                const char *base = strrchr(endp, '/');
                base = (base != NULL) ? base + 1 : endp;

                printf("[%s] Received file: \"%s\"\n", st->tag, base);
                if (*base == '\0' || size >= (unsigned long long)MAX_FILE_SIZE) {
                    printf("    -> Error: Invalid file name or size. Error message sent.\n");
                    fflush(stdout);
                    send_line(fd, "Error: File size must be less than 10MB");
                    return -1;
                }

                mkdir(SAVE_DIR, 0755);
                snprintf(st->path, sizeof(st->path), "%s/%s_%u_%s", SAVE_DIR, st->ip, st->port, base);
                st->fp = fopen(st->path, "wb");
                if (st->fp == NULL) {
                    send_line(fd, "Error: Cannot save file on server");
                    return -1;
                }

                memmove(st->buf, st->buf + consumed, st->buf_len - consumed);
                st->buf_len -= consumed;

                st->size = size;
                st->remaining = size;
                st->is_text = 1;
                st->state = STATE_FILE;

                if (st->remaining == 0 && finish_file(fd, st) < 0) {
                    return -1;
                }
            } else {
                send_line(fd, "Error: Unknown command");
                return -1;
            }
        }
        else {
            size_t want = (st->remaining < st->buf_len) ? (size_t)st->remaining : st->buf_len;
            for (size_t k = 0; k < want && st->is_text; k++) {
                unsigned char ch = (unsigned char)st->buf[k];
                if (ch == '\0' || (ch < 32 && ch != '\n' && ch != '\r' && ch != '\t') || ch == 127) {
                    st->is_text = 0;
                }
            }
            fwrite(st->buf, 1, want, st->fp);
            memmove(st->buf, st->buf + want, st->buf_len - want);
            st->buf_len -= want;
            st->remaining -= want;

            if (st->remaining == 0 && finish_file(fd, st) < 0) {
                return -1;
            }
        }
    }
    return 0;
}

int main(int argc, char *argv[])
{
    signal(SIGPIPE, SIG_IGN);

    if (argc != 2 && argc != 3) {
        fprintf(stderr, "Usage: %s <port> [IdleSec]\n", argv[0]);
        exit(EXIT_FAILURE);
    }

    char *endp;
    long port_val = strtol(argv[1], &endp, 10);

    if (*argv[1] == '\0' || *endp != '\0' || port_val < 1 || port_val > 65535) {
        fprintf(stderr, "Invalid port: %s\n", argv[1]);
        exit(EXIT_FAILURE);
    }
    int port = (int)port_val;

    long idle_sec = 180;

    if (argc == 3) {
        idle_sec = strtol(argv[2], &endp, 10);

        if (*argv[2] == '\0' || *endp != '\0' ||
            idle_sec < 1 || idle_sec > 3600) {
            fprintf(stderr, "Invalid IdleSec\n");
            exit(EXIT_FAILURE);
        }
    }

    int listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) {
        perror("socket");
        exit(EXIT_FAILURE);
    }

    if (set_nonblocking(listen_fd) < 0) {
        close(listen_fd);
        exit(EXIT_FAILURE);
    }

    int opt = 1;
    setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in serv_addr;
    memset(&serv_addr, 0, sizeof(serv_addr));
    serv_addr.sin_family      = AF_INET;
    serv_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    serv_addr.sin_port        = htons(port);

    if (bind(listen_fd, (struct sockaddr *)&serv_addr, sizeof(serv_addr)) < 0) {
        perror("bind");
        close(listen_fd);
        exit(EXIT_FAILURE);
    }

    if (listen(listen_fd, BACKLOG) < 0) {
        perror("listen");
        close(listen_fd);
        exit(EXIT_FAILURE);
    }
    printf("[select-server] Dang lang nghe tai cong %d ...\n", port);

    int client[FD_SETSIZE];
    ClientState *cstate[FD_SETSIZE];
    for (int i = 0; i < FD_SETSIZE; i++) {
        client[i] = -1;
        cstate[i] = NULL;
    }

    fd_set allset, rset;

    FD_ZERO(&allset);
    FD_SET(listen_fd, &allset);
    int maxfd = listen_fd;
    int maxi  = -1;
    time_t last_activity = time(NULL);

    for (;;) {
        rset = allset;

        time_t now = time(NULL);
        long elapsed = (long)(now - last_activity);
        long remaining = idle_sec - elapsed;

        if (remaining < 0)
            remaining = 0;

        struct timeval tv;

        tv.tv_sec = remaining;
        tv.tv_usec = 0;

        int nready = select(maxfd + 1, &rset, NULL, NULL, &tv);

        if (nready == 0) {
            printf("Server idle timeout.\n");
            fflush(stdout);

            for (int i = 0; i < FD_SETSIZE; i++) {
                if (client[i] >= 0) {

                    if (cstate[i] != NULL) {

                        printf("[%s] Client disconnected.\n", cstate[i]->tag);

                        if (cstate[i]->fp != NULL) {
                            fclose(cstate[i]->fp);
                            remove(cstate[i]->path);
                        }

                        free(cstate[i]);
                        cstate[i] = NULL;
                    }

                    close(client[i]);
                    client[i] = -1;
                }
            }

            fflush(stdout);

            close(listen_fd);

            return 0;
        }

        if (nready < 0) {
            if (errno == EINTR)
                continue;

            perror("select");
            exit(EXIT_FAILURE);
        }

        if (FD_ISSET(listen_fd, &rset)) {

            while (1) {
                struct sockaddr_in cli_addr;
                socklen_t cli_len = sizeof(cli_addr);

                int conn_fd = accept(
                    listen_fd,
                    (struct sockaddr *)&cli_addr,
                    &cli_len
                );

                if (conn_fd < 0) {
                    if (errno == EINTR)
                        continue;

                    if (errno == EWOULDBLOCK || errno == EAGAIN)
                        break;

                    perror("accept");
                    break;
                }

                last_activity = time(NULL);

                if (conn_fd >= FD_SETSIZE) {
                    close(conn_fd);
                    continue;
                }

                if (set_nonblocking(conn_fd) < 0) {
                    close(conn_fd);
                    continue;
                }

                char ip[INET_ADDRSTRLEN];
                unsigned cport = ntohs(cli_addr.sin_port);

                inet_ntop(AF_INET, &cli_addr.sin_addr, ip, sizeof(ip));

                int i;
                for (i = 0; i < FD_SETSIZE; i++) {
                    if (client[i] < 0)
                        break;
                }

                if (i == FD_SETSIZE) {
                    close(conn_fd);
                    continue;
                }

                ClientState *st = calloc(1, sizeof(ClientState));

                if (st == NULL) {
                    close(conn_fd);
                    continue;
                }

                strcpy(st->ip, ip);
                st->port = cport;

                snprintf(st->tag, sizeof(st->tag),
                        "%s:%u", ip, cport);

                st->state = STATE_HEADER;

                client[i] = conn_fd;
                cstate[i] = st;

                FD_SET(conn_fd, &allset);

                if (conn_fd > maxfd)
                    maxfd = conn_fd;

                if (i > maxi)
                    maxi = i;

                printf("[%s] Client connected.\n", st->tag);
                fflush(stdout);
            }

            if (--nready <= 0)
                continue;
        }

        for (int i = 0; i <= maxi; i++) {
            int fd = client[i];
            if (fd < 0)
                continue;

            if (FD_ISSET(fd, &rset)) {
                ClientState *st = cstate[i];
                int disconnect = 0;

                while (1) {
                    size_t space = sizeof(st->buf) - st->buf_len;

                    if (space == 0) {
                        disconnect = 1;
                        break;
                    }

                    ssize_t n = recv(fd, st->buf + st->buf_len, space, 0);

                    if (n > 0) {

                        last_activity = time(NULL);

                        st->buf_len += (size_t)n;

                        if (process_client(fd, st) < 0) {
                            disconnect = 1;
                            break;
                        }

                        continue;
                    }

                    if (n == 0) {

                        disconnect = 1;
                        break;
                    }

                    if (errno == EINTR) {

                        continue;
                    }

                    if (errno == EAGAIN || errno == EWOULDBLOCK) {

                        break;
                    }

                    perror("recv");
                    disconnect = 1;
                    break;
                }

                if (disconnect) {
                    if (st->state == STATE_FILE && st->fp != NULL) {
                        fclose(st->fp);
                        st->fp = NULL;
                        remove(st->path);
                        printf("    -> Connection lost while receiving file. Partial file removed.\n");
                    }

                    printf("[%s] Client disconnected.\n", st->tag);
                    fflush(stdout);

                    free(st);
                    cstate[i] = NULL;

                    close(fd);
                    FD_CLR(fd, &allset);
                    client[i] = -1;
                }

                if (--nready <= 0)
                    break;
            }
        }
    }

    for (int i = 0; i <= maxi; i++) {
        if (client[i] >= 0) {
            if (cstate[i] != NULL) {
                if (cstate[i]->fp != NULL)
                    fclose(cstate[i]->fp);
                free(cstate[i]);
            }
            close(client[i]);
        }
    }
    close(listen_fd);
    return 0;
}

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include "proto.h"

#define SAVE_DIR "received_files"
#define ERR_STR "Error: String contains non-alphanumeric characters"
#define ERR_NAME "Error: Invalid file name"
#define MAX_TEXT 65536 /* file text khong qua 64KB thi in noi dung */

static uint32_t buf_chunks = DEFAULT_BUF; /* B: so o cua bo dem nhan */
static int drain_ms = 0, ack_loss = 0;

/* Trang thai nhan mot file */
typedef struct {
    int sock, out;                 /* socket va file dang ghi */
    uint8_t *ring, *have;          /* bo dem vong B o; have[i] = 1 neu o i dang chua mot chunk */
    md5_t *md5;
    uint64_t size;
    uint32_t total;                /* tong so chunk */
    uint32_t expected, next_write; /* chunk dau tien chua nhan, chunk dau tien chua ghi xuong dia */
    int last_wnd;                  /* cua so da cong bo gan nhat */
    uint32_t held, peak, dup, ooo, bad_crc, outside, acks, ack_drop, zero; /* thong ke */
} xfer_t;

static uint32_t chunk_len(const xfer_t *x, uint32_t s)
{
    uint64_t left = x->size - (uint64_t)s * CHUNK_SIZE;
    return left < CHUNK_SIZE ? (uint32_t)left : CHUNK_SIZE;
}

/* ACK tich luy: seq = expected, wnd = so o con trong. Co the bi bo (gia lap) tru ACK dau tien */
static void send_ack(xfer_t *x, int can_drop)
{
    uint16_t wnd = (uint16_t)(x->next_write + buf_chunks - x->expected);

    x->last_wnd = wnd;
    if (can_drop && chance(ack_loss)) {
        x->ack_drop++;
        return;
    }
    if (send_frame(x->sock, T_ACK, wnd, x->expected, NULL, 0) == 0) x->acks++;
    if (wnd == 0) x->zero++;
}

/* Ghi chunk next_write xuong file, cap nhat MD5 dan dan, giai phong o cua no */
static int write_one(xfer_t *x)
{
    uint32_t s = x->next_write, k = chunk_len(x, s), slot = s % buf_chunks;
    const uint8_t *p = x->ring + (size_t)slot * CHUNK_SIZE;

    if (write(x->out, p, k) != (ssize_t)k) return -1;
    md5_update(x->md5, p, k);
    x->have[slot] = 0;
    x->next_write++;
    x->held--;
    return 0;
}

/* Nhan mot khung DATA: loai neu trung / ngoai cua so, nguoc lai luu vao o s mod B; roi luon gui ACK */
static void on_data(xfer_t *x, const frame_hdr_t *h, const uint8_t *p)
{
    uint32_t s = h->seq, slot = s % buf_chunks;

    if (s >= x->total || h->len != chunk_len(x, s)) return; /* khung la, bo qua */
    if (s < x->expected) {
        x->dup++;
    } else if (s >= x->next_write + buf_chunks) {
        x->outside++;
    } else if (x->have[slot]) {
        x->dup++;
    } else {
        memcpy(x->ring + (size_t)slot * CHUNK_SIZE, p, h->len);
        x->have[slot] = 1;
        if (++x->held > x->peak) x->peak = x->held;
        if (s > x->expected) x->ooo++;
        while (x->expected < x->total && x->expected < x->next_write + buf_chunks &&
               x->have[x->expected % buf_chunks])
            x->expected++; /* lap day cho trong: chunk nam san trong bo dem cung duoc tinh */
    }
    send_ack(x, 1);
}

static void print_text(const char *path, uint64_t size)
{
    static uint8_t t[MAX_TEXT];
    FILE *f;
    size_t n;

    if (size == 0 || size > MAX_TEXT || (f = fopen(path, "rb")) == NULL) return;
    n = fread(t, 1, sizeof(t), f);
    fclose(f);
    if (n == 0 || memchr(t, 0, n) != NULL) return; /* co byte 0 -> khong phai file text */
    printf("----------------------- FILE CONTENT -----------------------\n");
    fwrite(t, 1, n, stdout);
    if (t[n - 1] != '\n') printf("\n");
    printf("------------------------ END CONTENT -----------------------\n");
}

static int valid_name(const uint8_t *n, uint32_t len)
{
    uint32_t i;

    if (len < 1 || len > MAX_NAME) return 0;
    for (i = 0; i < len; i++)
        if (n[i] == '/' || n[i] == '\\' || n[i] == 0) return 0;
    return !(len == 1 && n[0] == '.') && !(len == 2 && n[0] == '.' && n[1] == '.');
}

/* Nhan mot file sau khung FBEGIN. Tra ve 0 neu xong (hoac bi tu choi), -1 neu phai dong ket noi */
static int recv_file(int sock, const char *tag, const char *who, const uint8_t *p, uint32_t len)
{
    xfer_t x;
    frame_hdr_t h;
    uint8_t pl[MAX_PAYLOAD + 1];
    char name[MAX_NAME + 1], path[512], md5[33], why[128];
    long long now, next_drain = 0, last_rx = now_ms();
    struct pollfd pfd = {sock, POLLIN, 0};
    int r, t;

    if (len < 8 || !valid_name(p + 8, len - 8)) {
        printf("%s -> %s. Error message sent.\n", tag, ERR_NAME);
        return send_frame(sock, T_ERR, 0, 0, ERR_NAME, strlen(ERR_NAME));
    }
    memcpy(name, p + 8, len - 8);
    name[len - 8] = '\0';
    memset(&x, 0, sizeof(x));
    x.sock = sock;
    x.size = get64(p);
    x.total = (uint32_t)((x.size + CHUNK_SIZE - 1) / CHUNK_SIZE);
    mkdir(SAVE_DIR, 0755);
    snprintf(path, sizeof(path), SAVE_DIR "/%s_%s", who, name);
    x.out = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    x.ring = malloc((size_t)buf_chunks * CHUNK_SIZE);
    x.have = calloc(buf_chunks, 1);
    if (x.out < 0 || x.ring == NULL || x.have == NULL) {
        perror("Error: ");
        if (x.out >= 0) close(x.out);
        free(x.ring);
        free(x.have);
        return send_frame(sock, T_ERR, 0, 0, "Error: Cannot create file", 25);
    }
    x.md5 = md5_new();
    printf("%s Receiving file: \"%s\" (%llu bytes, %u chunks, buffer %u chunks)\n", tag, name,
           (unsigned long long)x.size, x.total, buf_chunks);
    send_ack(&x, 0); /* dong y nhan: seq = 0, wnd = B */

    for (;;) {
        /* 1. Ghi cac chunk da nhan du thu tu xuong dia, moi chunk cach nhau it nhat DrainMs */
        now = now_ms();
        while (x.next_write < x.expected && now >= next_drain) {
            if (write_one(&x) < 0) {
                snprintf(why, sizeof(why), "Transfer aborted at chunk %u/%u: disk write failed.", x.expected, x.total);
                goto fail;
            }
            next_drain = now + drain_ms;
        }
        if (x.last_wnd == 0 && x.next_write + buf_chunks > x.expected) send_ack(&x, 1); /* cua so vua mo lai */

        /* 2. Cho khung moi bang poll(): toi da den luc ghi chunk ke tiep hoac het 30 giay im lang */
        t = (int)(IDLE_MS - (now - last_rx));
        if (x.next_write < x.expected && next_drain - now < t) t = (int)(next_drain - now);
        if (t < 0) t = 0;
        r = poll(&pfd, 1, t);
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) {
            snprintf(why, sizeof(why), "Transfer aborted at chunk %u/%u: %s.", x.expected, x.total, strerror(errno));
            goto fail;
        }
        if (r == 0) {
            if (now_ms() - last_rx >= IDLE_MS) {
                snprintf(why, sizeof(why), "Transfer timed out (no data for 30 s).");
                goto fail;
            }
            continue;
        }
        r = recv_frame(sock, &h, pl);
        if (r == RF_EOF || r == RF_ERR || r == RF_PROTO) {
            snprintf(why, sizeof(why), "Transfer aborted at chunk %u/%u: connection lost.", x.expected, x.total);
            goto fail;
        }
        last_rx = now_ms();
        if (r == RF_CRC) { /* sai CRC: da doc het payload, loai im lang, khong ACK */
            x.bad_crc++;
        } else if (h.type == T_DATA) {
            on_data(&x, &h, pl);
        } else if (h.type == T_PROBE) {
            send_ack(&x, 1);
        } else if (h.type == T_FEND && h.seq == x.total && x.expected == x.total) {
            while (x.next_write < x.expected) /* ghi not phan con lai, bo qua DrainMs */
                if (write_one(&x) < 0) {
                    snprintf(why, sizeof(why), "Transfer aborted at chunk %u/%u: disk write failed.", x.expected, x.total);
                    goto fail;
                }
            break;
        }
    }

    md5_final_hex(x.md5, md5);
    close(x.out);
    if (send_frame(sock, T_FMD5, 0, 0, md5, 32) < 0) {
        free(x.ring);
        free(x.have);
        return -1;
    }
    printf("%s Received file: \"%s\"\nSaved at : %s\nFile size : %llu bytes\n", tag, name, path,
           (unsigned long long)x.size);
    print_text(path, x.size);
    printf("MD5 : %s\n", md5);
    printf("Chunks : %u total, %u duplicate, %u out-of-order, %u bad CRC, %u outside window\n", x.total, x.dup,
           x.ooo, x.bad_crc, x.outside);
    printf("ACKs : %u sent, %u dropped (simulated)\n", x.acks, x.ack_drop);
    printf("Buffer : %u chunks, peak %u, zero window advertised %u times\n", buf_chunks, x.peak, x.zero);
    free(x.ring);
    free(x.have);
    return 0;

fail: /* ket noi mat / het gio / loi ghi dia: xoa file do dang */
    printf("%s %s\n", tag, why);
    close(x.out);
    unlink(path);
    printf("%s Partial file removed.\n", tag);
    md5_final_hex(x.md5, md5); /* giai phong ctx */
    free(x.ring);
    free(x.have);
    return -1;
}

/* Che do 1 (nhu HW6): kiem tra chu/so, MD5 in hoa, tach chu cai / chu so, gui 2 khung LETTERS va DIGITS */
static int handle_string(int fd, const char *tag, const uint8_t *p, uint32_t len)
{
    char str[MAX_STR + 1], md5[33], letters[33], digits[33];
    uint32_t i;

    if (len > MAX_STR) return -1;
    memcpy(str, p, len);
    str[len] = '\0';
    printf("%s Received string: \"%s\"\n", tag, str);
    for (i = 0; i < len && isalnum(p[i]); i++);
    if (i < len || len == 0) {
        printf("%s -> %s. Error message sent.\n", tag, ERR_STR);
        return send_frame(fd, T_ERR, 0, 0, ERR_STR, strlen(ERR_STR));
    }
    md5_buf_hex(str, len, md5);
    split_md5(md5, letters, digits);
    printf("MD5 : %s\nLetters : %s\nDigits : %s\n", md5, letters, digits);
    if (send_frame(fd, T_LETTERS, 0, 0, letters, strlen(letters)) < 0) return -1;
    return send_frame(fd, T_DIGITS, 0, 0, digits, strlen(digits));
}

/* Tien trinh con phuc vu rieng mot client */
static void serve(int fd, const struct sockaddr_in *a)
{
    char tag[64], who[40];
    uint8_t pl[MAX_PAYLOAD + 1];
    frame_hdr_t h;
    int r;

    snprintf(who, sizeof(who), "%s_%u", inet_ntoa(a->sin_addr), ntohs(a->sin_port));
    snprintf(tag, sizeof(tag), "[%s:%u]", inet_ntoa(a->sin_addr), ntohs(a->sin_port));
    printf("%s Client connected.\n", tag);
    for (;;) {
        r = recv_frame(fd, &h, pl);
        if (r == RF_CRC) continue;
        if (r != RF_OK) break;
        if (h.type == T_STR && handle_string(fd, tag, pl, h.len) < 0) break;
        if (h.type == T_FBEGIN && recv_file(fd, tag, who, pl, h.len) < 0) break;
    }
    printf("%s Client disconnected.\n", tag);
}

/* Doc so nguyen trong [lo, hi]; tra ve -1 neu sai */
static long parse_num(const char *s, long lo, long hi)
{
    char *end;
    long v = strtol(s, &end, 10);

    return (*s != '\0' && *end == '\0' && v >= lo && v <= hi) ? v : -1;
}

int main(int argc, char *argv[])
{
    int listenfd, connfd, opt = 1;
    long port, v;
    socklen_t len;
    struct sockaddr_in servaddr, cliaddr;

    if (argc < 2 || argc > 5) {
        fprintf(stderr, "Usage: %s PortNumber [BufferChunks] [DrainMs] [AckLoss%%]\nExample: %s 5500\n", argv[0], argv[0]);
        return 1;
    }
    if ((port = parse_num(argv[1], 1, 65535)) < 0) {
        fprintf(stderr, "Error: Invalid port number '%s' (must be 1 - 65535)\n", argv[1]);
        return 1;
    }
    if (argc > 2) {
        if ((v = parse_num(argv[2], 1, 4096)) < 0) { fprintf(stderr, "Error: BufferChunks must be 1 - 4096\n"); return 1; }
        buf_chunks = (uint32_t)v;
    }
    if (argc > 3) {
        if ((drain_ms = (int)parse_num(argv[3], 0, 10000)) < 0) { fprintf(stderr, "Error: DrainMs must be 0 - 10000\n"); return 1; }
    }
    if (argc > 4) {
        if ((ack_loss = (int)parse_num(argv[4], 0, 90)) < 0) { fprintf(stderr, "Error: AckLoss%% must be 0 - 90\n"); return 1; }
    }

    setvbuf(stdout, NULL, _IOLBF, 0);
    signal(SIGCHLD, SIG_IGN); /* tien trinh con ket thuc la duoc don ngay, khong de zombie */
    if ((listenfd = socket(AF_INET, SOCK_STREAM, 0)) < 0) { perror("socket"); return 1; }
    setsockopt(listenfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    memset(&servaddr, 0, sizeof(servaddr));
    servaddr.sin_family = AF_INET;
    servaddr.sin_addr.s_addr = htonl(INADDR_ANY);
    servaddr.sin_port = htons((uint16_t)port);
    if (bind(listenfd, (struct sockaddr *)&servaddr, sizeof(servaddr)) < 0) { perror("bind"); return 1; }
    if (listen(listenfd, 10) < 0) { perror("listen"); return 1; }
    printf("TCP server started at port %ld. Waiting for clients...\n", port);

    for (;;) {
        len = sizeof(cliaddr);
        if ((connfd = accept(listenfd, (struct sockaddr *)&cliaddr, &len)) < 0) {
            if (errno != EINTR) perror("accept");
            continue;
        }
        setsockopt(connfd, IPPROTO_TCP, TCP_NODELAY, &opt, sizeof(opt)); /* ACK chi 16 byte, khong cho gop goi */
        switch (fork()) {
        case -1:
            perror("fork");
            break;
        case 0: /* tien trinh con */
            close(listenfd);
            srand((unsigned)getpid());
            serve(connfd, &cliaddr);
            close(connfd);
            exit(0);
        }
        close(connfd); /* tien trinh cha chi tiep tuc accept */
    }
}

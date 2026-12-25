#include <errno.h>
#include <fcntl.h>
#include <poll.h>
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

#define LINE_MAX_LEN 4096
#define MENU "\nMENU\n-----------------------------------\n1. Send any string\n2. Send file content\n3. Exit\nYour choice: "

static int sockfd;
static uint8_t pl[MAX_PAYLOAD + 1]; /* payload cua khung vua nhan */
static int loss = 0, corrupt = 0;   /* Loss% va Corrupt% */
/* Thong ke truyen file */
static struct { uint32_t tx, retx, timeouts, fast, dropped, corrupted, probes; } S;

static void die(void)
{
    printf("Error: Connection to server lost.\n");
    exit(1);
}

/* Hien loi nhac, doc 1 dong tu ban phim; tra ve do dai dong, -1 neu het du lieu (Ctrl+D) */
static int readline(const char *prompt, char *line)
{
    printf("%s", prompt);
    fflush(stdout);
    if (!fgets(line, LINE_MAX_LEN, stdin)) return -1;
    line[strcspn(line, "\r\n")] = '\0';
    return (int)strlen(line);
}

/* Che do 1 (nhu HW6): lap den khi nhap xau rong (tra ve 0 -> ve MENU); -1 neu het du lieu */
static int send_string(void)
{
    char line[LINE_MAX_LEN], r1[64], r2[64], md5[33], letters[33], digits[33];
    frame_hdr_t h;
    int n;

    while ((n = readline("Enter string: ", line)) > 0) {
        if (n > MAX_STR) {
            printf("Error: String too long (max %d characters)\n", MAX_STR);
            continue;
        }
        if (send_frame(sockfd, T_STR, 0, 0, line, (uint32_t)n) < 0 || recv_frame(sockfd, &h, pl) != RF_OK) die();
        pl[h.len] = '\0';
        if (h.type == T_ERR) {
            printf("%s\n", pl);
            continue;
        }
        snprintf(r1, sizeof(r1), "%.32s", pl); /* khung LETTERS */
        if (recv_frame(sockfd, &h, pl) != RF_OK) die();
        pl[h.len] = '\0';
        snprintf(r2, sizeof(r2), "%.32s", pl); /* khung DIGITS */
        md5_buf_hex(line, (size_t)n, md5); /* tu bam lai, tach chu/so roi doi chieu */
        split_md5(md5, letters, digits);
        printf("Letters: %s\nDigits : %s\nCheck : %s\n", r1, r2, !strcmp(r1, letters) && !strcmp(r2, digits) ? "Match" : "Mismatch");
    }
    return n;
}

/* Doc chunk i tu file (pread), dung khung DATA va gui. Co the bi bo / lam hong de gia lap loi */
static void send_chunk(int fd, uint32_t i)
{
    uint8_t f[HDR_LEN + CHUNK_SIZE];
    ssize_t k = pread(fd, f + HDR_LEN, CHUNK_SIZE, (off_t)i * CHUNK_SIZE);
    size_t n;

    if (k < 0) {
        perror("pread");
        exit(1);
    }
    n = build_frame(f, T_DATA, 0, i, f + HDR_LEN, (uint32_t)k);
    S.tx++;
    if (chance(loss)) { /* bo gui nhung van tinh la mot lan truyen */
        S.dropped++;
        return;
    }
    if (k > 0 && chance(corrupt)) { /* doi 1 byte payload SAU khi da tinh CRC */
        f[HDR_LEN] ^= 0xFF;
        S.corrupted++;
    }
    if (send_all(sockfd, f, n) < 0) die();
}

/* Cua so truot. Tra ve 0 neu server tra MD5 (vao md5s), -1 neu bi tu choi hoac loi */
static int upload(int fd, uint64_t size, const char *name, char md5s[33])
{
    uint8_t buf[8 + LINE_MAX_LEN];
    frame_hdr_t h;
    struct pollfd pfd = {sockfd, POLLIN, 0};
    uint32_t total = (uint32_t)((size + CHUNK_SIZE - 1) / CHUNK_SIZE);
    uint32_t base = 0, next = 0, edge, e, dup = 0; /* chunk dau chua ACK, chunk ke tiep gui lan dau, bien cua so, so ACK trung */
    long long now, rtx = 0, probe = 0, due;     /* hen gio truyen lai va hen gio PROBE (0 = khong hen) */
    int rto = RTO_INIT_MS, t, r;
    size_t nlen = strlen(name);

    /* 1. FBEGIN, cho ACK hoac ERR toi da 5 giay */
    put64(buf, size);
    memcpy(buf + 8, name, nlen);
    if (send_frame(sockfd, T_FBEGIN, 0, 0, buf, (uint32_t)(8 + nlen)) < 0) die();
    if (poll(&pfd, 1, 5000) <= 0) {
        printf("Error: No response from server.\n");
        return -1;
    }
    if (recv_frame(sockfd, &h, pl) != RF_OK) die();
    if (h.type == T_ERR) {
        pl[h.len] = '\0';
        printf("%s\n", pl);
        return -1;
    }
    if (h.type != T_ACK) die();
    edge = h.seq + h.wnd; /* chi duoc gui chunk co chi so < edge */

    /* 2. Gui theo cua so cho den khi moi chunk duoc ACK */
    while (base < total) {
        now = now_ms();
        while (next < total && next < edge && next < base + MAX_INFLIGHT) send_chunk(fd, next++);
        if (base < next && !rtx) rtx = now + rto;
        if (base == next && next < total) { /* cua so dong: khong con gi dang bay, cu 200 ms hoi lai bang PROBE */
            if (!probe) probe = now + PERSIST_MS;
        } else {
            probe = 0;
        }
        due = (rtx && (!probe || rtx < probe)) ? rtx : probe;
        t = due ? (int)(due - now) : 1000;
        r = poll(&pfd, 1, t < 0 ? 0 : t); /* moi thoi gian cho deu la poll voi timeout toi hen gio gan nhat */
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) {
            perror("poll");
            return -1;
        }
        now = now_ms();
        if (rtx && now >= rtx) { /* het gio: gui lai chunk dau tien chua ACK, RTO nhan doi */
            send_chunk(fd, base);
            S.retx++;
            S.timeouts++;
            rto = rto * 2 > RTO_MAX_MS ? RTO_MAX_MS : rto * 2;
            rtx = now + rto;
        }
        if (probe && now >= probe) {
            if (send_frame(sockfd, T_PROBE, 0, 0, NULL, 0) < 0) die();
            S.probes++;
            probe = now + PERSIST_MS;
        }
        if (r == 0) continue;
        if (recv_frame(sockfd, &h, pl) != RF_OK) die();
        if (h.type != T_ACK || h.seq < base || h.seq > next) continue; /* ACK cu hoac khong hop le */
        e = h.seq + h.wnd;
        if (h.seq > base) { /* ACK tien len: truot cua so, dat lai RTO */
            base = h.seq;
            dup = 0;
            rto = RTO_INIT_MS;
            rtx = base < next ? now + rto : 0;
        } else if (e == edge && next > base && ++dup == 3) { /* 3 ACK trung lien tiep: truyen lai nhanh */
            send_chunk(fd, base);
            S.retx++;
            S.fast++;
        }
        edge = e;
    }

    /* 3. FEND, nhan FMD5 */
    if (send_frame(sockfd, T_FEND, 0, total, NULL, 0) < 0) die();
    for (;;) {
        if (poll(&pfd, 1, 10000) <= 0) {
            printf("Error: No MD5 from server.\n");
            return -1;
        }
        if (recv_frame(sockfd, &h, pl) != RF_OK) die();
        if (h.type == T_FMD5 && h.len == 32) break; /* bo qua cac ACK con sot lai */
    }
    memcpy(md5s, pl, 32);
    md5s[32] = '\0';
    printf("Sent %llu bytes of file '%s' to server.\n", (unsigned long long)size, name);
    printf("MD5: %s\n", md5s);
    return 0;
}

/* Che do 2: kiem tra file, tinh MD5 cuc bo, gui bang upload(), doi chieu MD5 */
static int send_file(void)
{
    char path[LINE_MAX_LEN], md5[33], srv[33], *base;
    struct stat st;
    long long t0;
    double sec;
    int n = readline("Enter file path: ", path), fd;

    if (n < 0) return -1;
    if (n == 0) {
        printf("Empty path, returning to menu.\n");
        return 0;
    }
    if (stat(path, &st) < 0) { printf("Error: File '%s' not found.\n", path); return 0; }
    if (!S_ISREG(st.st_mode)) { printf("Error: '%s' is not a regular file.\n", path); return 0; }
    if ((fd = open(path, O_RDONLY)) < 0) { printf("Error: Cannot open '%s': %s.\n", path, strerror(errno)); return 0; }
    if (md5_fd_hex(fd, md5) < 0) { /* MD5 cuc bo, doc theo khoi */
        printf("Error: Cannot read '%s': %s.\n", path, strerror(errno));
        close(fd);
        return 0;
    }
    base = strrchr(path, '/');
    base = base ? base + 1 : path;
    printf("Sending '%s' (%llu bytes, %llu chunks of %d bytes)...\n", base, (unsigned long long)st.st_size,
           (unsigned long long)(((uint64_t)st.st_size + CHUNK_SIZE - 1) / CHUNK_SIZE), CHUNK_SIZE);
    memset(&S, 0, sizeof(S));
    t0 = now_ms();
    if (upload(fd, (uint64_t)st.st_size, base, srv) == 0) {
        sec = (now_ms() - t0) / 1000.0;
        printf("Check: %s\n", strcmp(srv, md5) == 0 ? "Match" : "Mismatch");
        printf("\n--- Transfer statistics ---\n");
        printf("Chunks : %llu\n", (unsigned long long)(((uint64_t)st.st_size + CHUNK_SIZE - 1) / CHUNK_SIZE));
        printf("Transmissions : %u (retransmitted %u: %u timeout, %u fast retransmit)\n", S.tx, S.retx, S.timeouts, S.fast);
        printf("Simulated faults : %u dropped, %u corrupted\n", S.dropped, S.corrupted);
        printf("Zero-window probes: %u\n", S.probes);
        printf("Elapsed : %.2f s\n", sec);
        printf("Throughput : %.2f MB/s\n", sec > 0 ? (double)st.st_size / 1048576.0 / sec : 0.0);
    }
    close(fd);
    return 0;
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
    char choice[LINE_MAX_LEN];
    int opt = 1;
    long port;
    struct sockaddr_in servaddr;

    if (argc < 3 || argc > 5) {
        fprintf(stderr, "Usage: %s IPAddress PortNumber [Loss%%] [Corrupt%%]\n", argv[0]);
        return 1;
    }
    if ((port = parse_num(argv[2], 1, 65535)) < 0) {
        fprintf(stderr, "Error: Invalid port number '%s' (must be 1 - 65535)\n", argv[2]);
        return 1;
    }
    if (argc > 3 && (loss = (int)parse_num(argv[3], 0, 90)) < 0) {
        fprintf(stderr, "Error: Loss%% must be 0 - 90\n");
        return 1;
    }
    if (argc > 4 && (corrupt = (int)parse_num(argv[4], 0, 90)) < 0) {
        fprintf(stderr, "Error: Corrupt%% must be 0 - 90\n");
        return 1;
    }
    memset(&servaddr, 0, sizeof(servaddr));
    servaddr.sin_family = AF_INET;
    servaddr.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, argv[1], &servaddr.sin_addr) != 1) {
        fprintf(stderr, "Error: Invalid IP address '%s'\n", argv[1]);
        return 1;
    }
    srand((unsigned)getpid());
    if ((sockfd = socket(AF_INET, SOCK_STREAM, 0)) < 0) { perror("socket"); return 1; }
    setsockopt(sockfd, IPPROTO_TCP, TCP_NODELAY, &opt, sizeof(opt));
    if (connect(sockfd, (struct sockaddr *)&servaddr, sizeof(servaddr)) < 0) { perror("connect"); return 1; }

    while (readline(MENU, choice) >= 0 && strcmp(choice, "3")) {
        if (!strcmp(choice, "1") && send_string() < 0) break;
        else if (!strcmp(choice, "2") && send_file() < 0) break;
        else if (strcmp(choice, "1") && strcmp(choice, "2") && *choice) printf("Invalid choice.\n");
    }
    printf("Connection closed. Goodbye!\n");
    close(sockfd);
    return 0;
}

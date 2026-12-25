/* Chu file: Do Hong Nhan (20235797) — truyen dong TCP & tien ich dung chung
 * Tai su dung HW cua Nhan:
 * - HW6/code/common.c: send_all() (MSG_NOSIGNAL + EINTR), send_line(), valid_port().
 * - HW5/protocol.c: parse_port() -> parse_ll() / parse_int_range().
 * - POSIX <time.h> (clock_gettime) & <ifaddrs.h> (getifaddrs) theo Slide Lec02, Lec04, Lec06.
 */
#include "common.h"

#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <limits.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0 /* macOS: ket hop signal(SIGPIPE, SIG_IGN) */
#endif

/* Theo Nhan HW6/code/common.c: gui du byte, xu ly EINTR */
int send_all(int fd, const char *s, size_t len) {
    if (fd < 0) return -1;
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, s + sent, len - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1;
        sent += (size_t)n;
    }
    return 0;
}

int send_line(int fd, const char *line) {
    if (fd < 0 || !line) return -1;
    size_t len = strlen(line);
    if (send_all(fd, line, len) != 0) return -1;
    if (len == 0 || line[len - 1] != '\n') {
        if (send_all(fd, "\n", 1) != 0) return -1;
    }
    return 0;
}

/* Dong ho wall-clock Unix epoch ms: lich phien, luu SQLite, dong bo client */
long long now_epoch_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (long long)ts.tv_sec * 1000LL + (long long)(ts.tv_nsec / 1000000LL);
}

/* Dong ho don dieu ms: PING 10s, IDLE_TIMEOUT 30s (khong nhay khi NTP chinh gio) */
long long now_mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + (long long)(ts.tv_nsec / 1000000LL);
}

void trim_line(char *s) {
    if (!s) return;
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r')) {
        s[--len] = '\0';
    }
}

void sanitize_field(char *s) {
    if (!s) return;
    for (; *s; s++) {
        if (*s == '\t' || *s == '\r' || *s == '\n') {
            *s = ' ';
        }
    }
}

int parse_ll(const char *s, long long *out) {
    if (!s || !out || s[0] == '\0') return -1;
    errno = 0;
    char *end = NULL;
    long long v = strtoll(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0') return -1;
    *out = v;
    return 0;
}

int parse_int_range(const char *s, int min_v, int max_v, int *out) {
    long long v = 0;
    if (parse_ll(s, &v) != 0) return -1;
    if (v < min_v || v > max_v || v < INT_MIN || v > INT_MAX) return -1;
    if (out) *out = (int)v;
    return 0;
}

/* Liet ke cac dia chi IPv4 LAN dang UP de in ra luc khoi dong server */
void print_lan_ips(char *out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    out[0] = '\0';

    struct ifaddrs *ifaddr = NULL;
    if (getifaddrs(&ifaddr) != 0) {
        snprintf(out, out_sz, "unknown");
        return;
    }

    size_t used = 0;
    for (struct ifaddrs *ifa = ifaddr; ifa != NULL; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
        if (!(ifa->ifa_flags & IFF_UP) || (ifa->ifa_flags & IFF_LOOPBACK)) continue;

        char ip[INET_ADDRSTRLEN];
        struct sockaddr_in *sa = (struct sockaddr_in *)ifa->ifa_addr;
        if (!inet_ntop(AF_INET, &sa->sin_addr, ip, sizeof(ip))) continue;

        int n = snprintf(out + used, out_sz - used, "%s%s", used ? "," : "", ip);
        if (n < 0 || (size_t)n >= out_sz - used) break;
        used += (size_t)n;
    }
    freeifaddrs(ifaddr);

    if (used == 0) {
        snprintf(out, out_sz, "127.0.0.1");
    }
}

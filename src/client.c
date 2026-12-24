/* Chu file: Trinh Duc Trung (20235854) — xem plans/plan-trung.md */
#include "common.h"
#include "logger.h"

#include <signal.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    /* TODO (Trung — xem plans/plan-trung.md):
     * 1. Parse <host_or_ip> <port> [-v].
     * 2. setvbuf(stdout, NULL, _IOLBF, 0); chi xuat dong giao thuc ra stdout (cho pipe GUI).
     *    Moi log debug ghi qua log_msg("CLIENT", ...) (stderr + logs/client_<ts>_pid<pid>.log).
     * 3. Phan giai inet_pton() + fallback getaddrinfo(AF_INET, SOCK_STREAM).
     * 4. connect() blocking (tuy chon alarm(CONNECT_TIMEOUT_SEC) bang sigaction KHONG SA_RESTART)
     *    + TCP_NODELAY.
     * 5. Vong lap select() tren {STDIN_FILENO, sockfd}:
     *    - Ghep dong TCP bang memchr() + memmove().
     *    - Tu gui PING moi PING_INTERVAL_MS (now_mono_ms()), chan nuot PONG.
     *    - Neu qua IDLE_TIMEOUT_MS (30s) khong nhan PONG/du lieu tu server -> thoat de GUI reconnect.
     */
    if (argc < 3) {
        fprintf(stderr, "Usage: %s <host_or_ip> <port> [-v]\n", argv[0]);
        return 1;
    }
    int verbose = (argc >= 4 && strcmp(argv[3], "-v") == 0) ? 1 : 0;

    signal(SIGPIPE, SIG_IGN);
    setvbuf(stdout, NULL, _IOLBF, 0);

    log_init("client", 1, verbose);
    log_msg("CLIENT", "stub target=%s:%s log=%s", argv[1], argv[2], log_file_path());
    log_msg("CLIENT", "TODO: cai dat connect/select theo plans/plan-trung.md");
    log_close();
    return 0;
}

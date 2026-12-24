/* Chu file: Do Hong Nhan (20235797) — xem plans/plan-nhan.md */
#include "db.h"
#include "logger.h"
#include "server.h"

#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

Conn g_conns[MAX_CLIENTS];
int  g_active_clients = 0;

static volatile sig_atomic_t g_server_running = 1;

static void stop_server(int sig) {
    (void)sig;
    g_server_running = 0;
}

int reply_ok(int fd, const char *cmd, const char *fmt, ...) {
    char payload[2048];
    payload[0] = '\0';
    if (fmt && fmt[0] != '\0') {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(payload, sizeof(payload), fmt, ap);
        va_end(ap);
    }

    char line[2200];
    if (payload[0] != '\0') {
        snprintf(line, sizeof(line), "OK\t%s\t%s", cmd, payload);
    } else {
        snprintf(line, sizeof(line), "OK\t%s", cmd);
    }
    return send_line(fd, line);
}

int reply_err(int fd, const char *cmd, int code, const char *msg) {
    char clean[512];
    snprintf(clean, sizeof(clean), "%s", msg ? msg : "Loi");
    sanitize_field(clean);

    char line[640];
    snprintf(line, sizeof(line), "ERR\t%s\t%d\t%s", cmd, code, clean);
    return send_line(fd, line);
}

void disconnect_conn(Conn *c, const char *reason) {
    if (!c || c->fd < 0) return;
    log_msg("NET", "[%s:%d] Client disconnected (fd=%d reason=%s)",
            c->ip, c->port, c->fd, reason ? reason : "closed");
    if (c->user_id > 0) {
        User *u = find_user(c->user_id);
        if (u && (u->conn_idx >= 0 && &g_conns[u->conn_idx] == c)) {
            u->conn_idx = -1;
        }
    }
    close(c->fd);
    c->fd = -1;
    c->in_len = 0;
    c->user_id = -1;
    if (g_active_clients > 0) g_active_clients--;
}

int main(int argc, char **argv) {
    /* TODO (Nhan — xem plans/plan-nhan.md):
     * 1. Parse <port> [db_path] [-v] (check port 1..65535).
     * 2. Tao listening socket INADDR_ANY, SO_REUSEADDR, ioctl(FIONBIO), listen(LISTEN_BACKLOG).
     * 3. Vong lap select() timeout SELECT_TIMEOUT_US (200ms):
     *    - tick_idle(now_mono);       // ngat client im lang > IDLE_TIMEOUT_MS (30s)
     *    - tick_lobby(now_epoch);     // nhac 5p/30s + mo phien dung gio
     *    - tick_auction(now_epoch);   // canh bao 15s + dong phien + qua han xac nhan
     *    - on_readable() dung memchr() + memmove(), chan > 4095B, kiem tra c->fd < 0 sau moi lenh.
     *    - accept_client() sau cung: kiem tra FD_SETSIZE & MAX_CLIENTS, TAT FIONBIO tren conn_fd,
     *      dat SO_SNDTIMEO = SEND_TIMEOUT_MS va TCP_NODELAY.
     * 4. dispatch_line(): PING -> PONG, sau do goi handle_auth_cmd / handle_lobby_cmd / handle_auction_cmd.
     * 5. Don sach socket khi thoat vong lap, goi db_close() va log_close().
     */
    int port = (argc >= 2) ? atoi(argv[1]) : 5500;
    const char *db_path = DEFAULT_DB_PATH;
    int verbose = 0;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-v") == 0) verbose = 1;
        else db_path = argv[i];
    }

    for (int i = 0; i < MAX_CLIENTS; i++) {
        g_conns[i].fd = -1;
        g_conns[i].user_id = -1;
    }

    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = stop_server;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    log_init("server", 0, verbose);
    if (db_init(db_path, now_epoch_ms()) != 0) {
        log_close();
        return 1;
    }

    char lan_ips[128];
    print_lan_ips(lan_ips, sizeof(lan_ips));
#ifdef DEMO_MODE
    const char *mode = "DEMO";
#else
    const char *mode = "PROD";
#endif
    log_msg("BOOT", "stub server 0.0.0.0:%d lan=%s mode=%s db=%s log=%s",
            port, lan_ips, mode, db_path, log_file_path());
    log_msg("BOOT", "TODO: cai dat socket/select theo plans/plan-nhan.md");

    (void)g_server_running;
    db_close();
    log_close();
    return 0;
}

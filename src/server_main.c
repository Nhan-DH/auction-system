/* Chu file: Do Hong Nhan (20235797) — xem plans/plan-nhan.md
 * Module server chinh: khoi tao TCP socket, vong lap I/O multiplexing select(),
 * ghep dong giao thuc text theo \n va dinh tuyen lenh toi auth / lobby / auction.
 */
#include "db.h"
#include "logger.h"
#include "server.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

/* Mang ket noi TCP tinh (fd == -1 nghia la slot trong) */
Conn g_conns[MAX_CLIENTS];
int  g_active_clients = 0;

/* Co dung vong lap chinh an toan voi signal handler (SIGINT / SIGTERM) */
static volatile sig_atomic_t g_server_running = 1;

static void stop_server(int sig) {
    (void)sig;
    g_server_running = 0;
}

/* Gui phan hoi thanh cong theo dinh dang: OK\t<cmd>[\t<payload>]\n */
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

/* Gui phan hoi loi theo dinh dang: ERR\t<cmd>\t<code>\t<msg>\n */
int reply_err(int fd, const char *cmd, int code, const char *msg) {
    char clean[512];
    snprintf(clean, sizeof(clean), "%s", msg ? msg : "Loi");
    sanitize_field(clean);

    char line[640];
    snprintf(line, sizeof(line), "ERR\t%s\t%d\t%s", cmd, code, clean);
    return send_line(fd, line);
}

/* Dong ket noi client, go lien ket user->conn_idx nhung giu nguyen room_id de reconnect */
void disconnect_conn(Conn *c, const char *reason) {
    if (!c || c->fd < 0) return;
    log_msg("NET", "[%s:%d] Client disconnected (fd=%d reason=%s)",
            c->ip, c->port, c->fd, reason ? reason : "closed");
    if (c->user_id > 0) {
        User *u = find_user(c->user_id);
        /* Chi xoa conn_idx neu user van dang tro dung vao ket noi nay */
        if (u && u->conn_idx == (int)(c - g_conns)) {
            u->conn_idx = -1;
        }
    }
    close(c->fd);
    c->fd = -1;
    c->in_len = 0;
    c->user_id = -1;
    if (g_active_clients > 0) g_active_clients--;
}

/* Tach ten lenh dau tien bang '\t' va chuyen tiep toi module xu ly tuong ung */
static void dispatch_line(Conn *c, char *line, long long now_epoch) {
    char *p = line;
    char *cmd = strsep(&p, "\t");
    if (!cmd || cmd[0] == '\0') return;

    /* Heartbeat giu ket noi: PING -> PONG */
    if (strcmp(cmd, "PING") == 0) {
        if (log_is_verbose()) {
            log_msg("NET", "[%s:%d] PING->PONG", c->ip, c->port);
        }
        if (send_line(c->fd, "PONG") != 0) {
            disconnect_conn(c, "send_failed");
        }
        return;
    }

    /* Dinh tuyen tuan tu: auth -> lobby -> auction */
    if (handle_auth_cmd(c, cmd, p, now_epoch)) return;
    if (handle_lobby_cmd(c, cmd, p, now_epoch)) return;
    if (handle_auction_cmd(c, cmd, p, now_epoch)) return;

    if (reply_err(c->fd, cmd, 400, "Lenh khong hop le") != 0) {
        disconnect_conn(c, "send_failed");
    }
}

/* Doc du lieu TCP tu client, ghep dong theo '\n' bang memchr() + memmove() */
static void on_readable(Conn *c, long long now_epoch, long long now_mono) {
    ssize_t n = recv(c->fd, c->in + c->in_len,
                     (size_t)(IN_BUF_SIZE - c->in_len), 0);
    if (n == 0) {
        disconnect_conn(c, "eof");
        return;
    }
    if (n < 0) {
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) return;
        disconnect_conn(c, strerror(errno));
        return;
    }

    /* Cap nhat moc hoat dong gan nhat (monotonic) de kiem tra idle timeout */
    c->last_seen_ms = now_mono;
    c->in_len += (int)n;

    /* Xu ly tat ca cac dong hoan chinh dang co trong bo dem c->in */
    while (1) {
        char *nl = memchr(c->in, '\n', (size_t)c->in_len);
        if (!nl) {
            /* Bo dem day nhung khong co '\n' -> dong qua dai, ngat ket noi */
            if (c->in_len == IN_BUF_SIZE) {
                log_msg("NET", "[%s:%d] ERR: line overflow", c->ip, c->port);
                disconnect_conn(c, "line_overflow");
            }
            break;
        }

        int line_len = (int)(nl - c->in);
        *nl = '\0';

        /* Sao chep dong ra buffer tam va bo '\r' cuoi dong (neu co) */
        char line[IN_BUF_SIZE];
        memcpy(line, c->in, (size_t)(line_len + 1));
        trim_line(line);

        /* Don phan byte du (cua dong ke tiep) ve dau c->in */
        int consumed = line_len + 1;
        int remain = c->in_len - consumed;
        if (remain > 0) {
            memmove(c->in, c->in + consumed, (size_t)remain);
        }
        c->in_len = remain;

        if (line[0] != '\0') {
            dispatch_line(c, line, now_epoch);
        }
        /* Dung ngay neu lenh vua chay da dong ket noi (vd: bi kick hoac loi gui) */
        if (c->fd < 0) break;
    }
}

/* Chap nhan het cac ket noi dang cho trong hang doi cua listenfd (non-blocking) */
static void accept_client(int listenfd, long long now_mono) {
    while (1) {
        struct sockaddr_in cli_addr;
        socklen_t cli_len = sizeof(cli_addr);
        int cfd = accept(listenfd, (struct sockaddr *)&cli_addr, &cli_len);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            if (errno == EWOULDBLOCK || errno == EAGAIN) break;
            log_msg("NET", "ERR: accept() %s", strerror(errno));
            break;
        }

        char ip[46];
        if (!inet_ntop(AF_INET, &cli_addr.sin_addr, ip, sizeof(ip))) {
            snprintf(ip, sizeof(ip), "unknown");
        }
        int port = (int)ntohs(cli_addr.sin_port);

        /* Bao ve FD_SETSIZE cua select() va gioi han MAX_CLIENTS */
        if (cfd >= FD_SETSIZE || g_active_clients >= MAX_CLIENTS) {
            log_msg("NET", "[%s:%d] ERR: tu choi ket noi (fd=%d active=%d)",
                    ip, port, cfd, g_active_clients);
            close(cfd);
            continue;
        }

        /* Tim slot trong trong mang g_conns */
        int slot = -1;
        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (g_conns[i].fd == -1) {
                slot = i;
                break;
            }
        }
        if (slot < 0) {
            log_msg("NET", "[%s:%d] ERR: tu choi ket noi (fd=%d active=%d)",
                    ip, port, cfd, g_active_clients);
            close(cfd);
            continue;
        }

        /* Tat non-blocking tren cfd (tranh macOS/BSD ke thua O_NONBLOCK tu listenfd),
         * dat timeout gui SO_SNDTIMEO va TCP_NODELAY de giam do tre goi tin nho. */
        int off = 0, on = 1;
        ioctl(cfd, FIONBIO, &off);
        struct timeval snd_tv = {0, SEND_TIMEOUT_MS * 1000};
        setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &snd_tv, sizeof(snd_tv));
        setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));

        Conn *c = &g_conns[slot];
        c->fd = cfd;
        snprintf(c->ip, sizeof(c->ip), "%s", ip);
        c->port = port;
        c->in_len = 0;
        c->user_id = -1;
        c->last_seen_ms = now_mono;
        g_active_clients++;

        log_msg("NET", "[%s:%d] Client connected (fd=%d active=%d)",
                c->ip, c->port, c->fd, g_active_clients);
    }
}

static void print_usage(const char *prog) {
    fprintf(stderr, "Usage: %s <port> [db_path] [-v]\n", prog);
}

int main(int argc, char **argv) {
    /* 1. Doc va kiem tra tham so dong lenh: <port> [db_path] [-v] */
    int port = 0;
    if (argc < 2 || parse_int_range(argv[1], 1, 65535, &port) != 0) {
        print_usage(argv[0]);
        return 1;
    }

    const char *db_path = DEFAULT_DB_PATH;
    int db_path_set = 0;
    int verbose = 0;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-v") == 0) {
            verbose = 1;
        } else if (!db_path_set) {
            db_path = argv[i];
            db_path_set = 1;
        } else {
            print_usage(argv[0]);
            return 1;
        }
    }

    /* Khoi tao toan bo slot ket noi ve trang thai trong */
    for (int i = 0; i < MAX_CLIENTS; i++) {
        g_conns[i].fd = -1;
        g_conns[i].in_len = 0;
        g_conns[i].user_id = -1;
        g_conns[i].last_seen_ms = 0;
    }

    /* 2. Bo qua SIGPIPE va dang ky dung sach khi nhan SIGINT / SIGTERM */
    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = stop_server;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    /* 3. Khoi tao logger va CSDL SQLite (nap trang thai len RAM) */
    log_init("server", 0, verbose);
    if (db_init(db_path, now_epoch_ms()) != 0) {
        log_close();
        return 1;
    }

    /* 4. Tao listening socket IPv4 TCP */
    int listenfd = socket(AF_INET, SOCK_STREAM, 0);
    if (listenfd < 0) {
        log_msg("NET", "ERR: socket() %s", strerror(errno));
        db_close();
        log_close();
        return 1;
    }

    if (listenfd >= FD_SETSIZE) {
        log_msg("NET", "ERR: listenfd=%d >= FD_SETSIZE (%d)", listenfd, FD_SETSIZE);
        close(listenfd);
        db_close();
        log_close();
        return 1;
    }

    int on = 1;
    if (setsockopt(listenfd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on)) < 0) {
        log_msg("NET", "ERR: setsockopt(SO_REUSEADDR) %s", strerror(errno));
        close(listenfd);
        db_close();
        log_close();
        return 1;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)port);

    if (bind(listenfd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        log_msg("NET", "ERR: bind(0.0.0.0:%d) %s", port, strerror(errno));
        close(listenfd);
        db_close();
        log_close();
        return 1;
    }

    /* Chi bat non-blocking tren listenfd de accept_client() khong bi treo */
    if (ioctl(listenfd, FIONBIO, &on) < 0) {
        log_msg("NET", "ERR: ioctl(FIONBIO) %s", strerror(errno));
        close(listenfd);
        db_close();
        log_close();
        return 1;
    }

    if (listen(listenfd, LISTEN_BACKLOG) < 0) {
        log_msg("NET", "ERR: listen() %s", strerror(errno));
        close(listenfd);
        db_close();
        log_close();
        return 1;
    }

    /* 5. In thong tin khoi dong kem dia chi IPv4 LAN */
    char lan_ips[128];
    print_lan_ips(lan_ips, sizeof(lan_ips));
#ifdef DEMO_MODE
    const char *mode = "DEMO";
#else
    const char *mode = "PROD";
#endif
    log_msg("BOOT", "server 0.0.0.0:%d lan=%s mode=%s db=%s log=%s",
            port, lan_ips, mode, db_path, log_file_path());

    /* 6. Vong lap su kien chinh dung select() voi chu ky tick 200 ms */
    while (g_server_running) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(listenfd, &rfds);
        int maxfd = listenfd;

        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (g_conns[i].fd >= 0) {
                FD_SET(g_conns[i].fd, &rfds);
                if (g_conns[i].fd > maxfd) maxfd = g_conns[i].fd;
            }
        }

        /* Nap lai timeval truoc moi lan goi vi Linux select() ghi de struct nay */
        struct timeval tv = {0, SELECT_TIMEOUT_US};
        int n = select(maxfd + 1, &rfds, NULL, NULL, &tv);
        if (n < 0) {
            if (errno == EINTR) continue;
            log_msg("NET", "ERR: select() %s", strerror(errno));
            break;
        }

        /* Tach rieng 2 dong ho: epoch cho lich/SQLite, monotonic cho idle timeout */
        long long now_epoch = now_epoch_ms();
        long long now_mono = now_mono_ms();

        /* Xu ly deadline/hen gio truoc khi xu ly lenh tu client */
        tick_lobby(now_epoch);
        tick_auction(now_epoch, now_mono);

        if (n == 0) continue;

        /* Doc lenh tu cac client dang ket noi */
        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (g_conns[i].fd >= 0 && FD_ISSET(g_conns[i].fd, &rfds)) {
                on_readable(&g_conns[i], now_epoch, now_mono);
            }
        }

        /* Chap nhan ket noi moi sau cung */
        if (FD_ISSET(listenfd, &rfds)) {
            accept_client(listenfd, now_mono);
        }
    }

    /* 7. Don dep sach se toan bo ket noi, listening socket, DB va file log */
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (g_conns[i].fd >= 0) {
            disconnect_conn(&g_conns[i], "server_shutdown");
        }
    }
    close(listenfd);
    db_close();
    log_close();
    return 0;
}

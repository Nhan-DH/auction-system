/* Chủ file: Đỗ Hồng Nhân (20235797) — xem plans/plan-nhan.md
 * Module server chính: khởi tạo TCP socket, vòng lặp I/O multiplexing select(),
 * tick_idle(), ghép dòng giao thức text theo '\n' và định tuyến lệnh.
 * Tái sử dụng HW của Nhân (KHÔNG dùng HW7/HW8, KHÔNG chép wset/queue/write_client):
 * - HW4/server.c & HW5/server.c: stop_server() (sigaction + volatile sig_atomic_t).
 * - HW6/code/common.c: send_all(), send_line().
 * - HW11/server.c: select(), nonblock (ioctl FIONBIO), SO_REUSEADDR, SIGPIPE,
 *   listen(256), kiểm tra FD_SETSIZE, while(1) accept(), consume(), log [IP:port].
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

/* Mảng kết nối TCP tĩnh (fd == -1 nghĩa là slot trống) */
Conn g_conns[MAX_CLIENTS];
int  g_active_clients = 0;

/* Cờ dừng vòng lặp chính, an toàn với signal handler (SIGINT / SIGTERM) */
static volatile sig_atomic_t g_server_running = 1;

/* Signal handler chỉ đổi cờ an toàn với tín hiệu; main sẽ đóng socket và DB sau vòng lặp. */
static void stop_server(int sig) {
    (void)sig;
    g_server_running = 0;
}

/* Gửi phản hồi thành công theo định dạng: OK\t<cmd>[\t<payload>]\n */
/* Định dạng payload tùy chọn rồi gửi như một dòng giao thức hoàn chỉnh qua send_line(). */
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

/* Gửi phản hồi lỗi theo định dạng: ERR\t<cmd>\t<code>\t<msg>\n */
/* Sao chép và làm sạch thông báo để tab/newline không phá cấu trúc phản hồi gửi về client. */
int reply_err(int fd, const char *cmd, int code, const char *msg) {
    char clean[512];
    snprintf(clean, sizeof(clean), "%s", msg ? msg : "Loi");
    sanitize_field(clean);

    char line[640];
    snprintf(line, sizeof(line), "ERR\t%s\t%d\t%s", cmd, code, clean);
    return send_line(fd, line);
}

/* Đóng kết nối client, gỡ liên kết user->conn_idx nhưng giữ nguyên room_id để reconnect */
/* Chỉ gỡ liên kết nếu user vẫn trỏ đúng slot này; sau đó đóng fd và đặt slot về trạng thái trống. */
void disconnect_conn(Conn *c, const char *reason) {
    if (!c || c->fd < 0) return;
    log_msg("NET", "[%s:%d] Client disconnected (fd=%d reason=%s)",
            c->ip, c->port, c->fd, reason ? reason : "closed");
    if (c->user_id > 0) {
        User *u = find_user(c->user_id);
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

/* Ngắt các kết nối im lặng > IDLE_TIMEOUT_MS (30s) theo đồng hồ monotonic */
/* Duyệt các kết nối đang hoạt động, so thời điểm nhận dữ liệu gần nhất và dùng chung hàm ngắt. */
static void tick_idle(long long now_mono) {
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (g_conns[i].fd >= 0 &&
            now_mono - g_conns[i].last_seen_ms > IDLE_TIMEOUT_MS) {
            disconnect_conn(&g_conns[i], "idle_timeout");
        }
    }
}

/* Tách tên lệnh đầu tiên bằng '\t' và chuyển tiếp tới module xử lý tương ứng */
/* Xử lý PING tại server; các lệnh còn lại lần lượt được chuyển cho auth, lobby rồi auction. */
static void dispatch_line(Conn *c, char *line, long long now_epoch) {
    char *p = line;
    char *cmd = strsep(&p, "\t");
    if (!cmd || cmd[0] == '\0') return;

    /* Heartbeat giữ kết nối: PING -> PONG (tách riêng file 02_server_heartbeat.log) */
    if (strcmp(cmd, "PING") == 0) {
        if (log_is_verbose()) {
            log_heartbeat("NET", "[%s:%d] PING->PONG", c->ip, c->port);
        }
        if (send_line(c->fd, "PONG") != 0) {
            disconnect_conn(c, "send_failed");
        }
        return;
    }

    if (handle_auth_cmd(c, cmd, p, now_epoch)) return;
    if (handle_lobby_cmd(c, cmd, p, now_epoch)) return;
    if (handle_auction_cmd(c, cmd, p, now_epoch)) return;

    if (reply_err(c->fd, cmd, 400, "Lenh khong hop le") != 0) {
        disconnect_conn(c, "send_failed");
    }
}

/* Đọc dữ liệu TCP từ client, ghép dòng theo '\n' bằng memchr() + memmove() */
/* Giữ dữ liệu chưa đủ dòng trong Conn; xử lý mọi dòng đã hoàn tất trong cùng một lần recv(). */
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

    c->last_seen_ms = now_mono;
    c->in_len += (int)n;

    while (1) {
        char *nl = memchr(c->in, '\n', (size_t)c->in_len);
        if (!nl) {
            if (c->in_len == IN_BUF_SIZE) {
                log_msg("NET", "[%s:%d] ERR: line overflow", c->ip, c->port);
                disconnect_conn(c, "line_overflow");
            }
            break;
        }

        int line_len = (int)(nl - c->in);
        *nl = '\0';

        char line[IN_BUF_SIZE];
        memcpy(line, c->in, (size_t)(line_len + 1));
        trim_line(line);

        int consumed = line_len + 1;
        int remain = c->in_len - consumed;
        if (remain > 0) {
            memmove(c->in, c->in + consumed, (size_t)remain);
        }
        c->in_len = remain;

        if (line[0] != '\0') {
            dispatch_line(c, line, now_epoch);
        }
        if (c->fd < 0) break;
    }
}

/* Đặt cfd về blocking + timeout gửi + TCP_NODELAY (tránh macOS kế thừa O_NONBLOCK) */
/* Socket nghe vẫn non-blocking; socket client được cấu hình riêng trước khi gửi phản hồi. */
static void configure_conn_socket(int cfd) {
    int off = 0, on = 1;
    ioctl(cfd, FIONBIO, &off);
    struct timeval snd_tv = {0, SEND_TIMEOUT_MS * 1000};
    setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &snd_tv, sizeof(snd_tv));
    setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
}

/* Chấp nhận hết các kết nối đang chờ trong hàng đợi của listenfd (non-blocking) */
/* Kiểm tra giới hạn fd/số client, tìm slot trống, lưu IP-cổng peer và tăng bộ đếm hoạt động. */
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

        /* Tắt non-blocking & đặt SO_SNDTIMEO trước khi gửi bất kỳ phản hồi nào */
        configure_conn_socket(cfd);

        if (cfd >= FD_SETSIZE || g_active_clients >= MAX_CLIENTS) {
            log_msg("NET", "[%s:%d] ERR: tu choi ket noi (fd=%d active=%d)",
                    ip, port, cfd, g_active_clients);
            reply_err(cfd, "CONNECT", 503, "Server da day");
            close(cfd);
            continue;
        }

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
            reply_err(cfd, "CONNECT", 503, "Server da day");
            close(cfd);
            continue;
        }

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

/* In cú pháp và các đối số tùy chọn khi tham số khởi chạy server không hợp lệ. */
static void print_usage(const char *prog) {
    fprintf(stderr, "Usage: %s <port> [db_path] [-v]\n", prog);
}

/* Khởi tạo cấu hình, DB và TCP listener; chạy event loop rồi đóng toàn bộ tài nguyên khi dừng. */
int main(int argc, char **argv) {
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

    for (int i = 0; i < MAX_CLIENTS; i++) {
        g_conns[i].fd = -1;
        g_conns[i].in_len = 0;
        g_conns[i].user_id = -1;
        g_conns[i].last_seen_ms = 0;
    }

    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = stop_server;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    log_init_server(port, verbose);
    if (db_init(db_path, now_epoch_ms()) != 0) {
        log_close();
        return 1;
    }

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

    char lan_ips[128];
    print_lan_ips(lan_ips, sizeof(lan_ips));
#ifdef DEMO_MODE
    const char *mode = "DEMO";
#else
    const char *mode = "PROD";
#endif
    log_msg("BOOT", "server 0.0.0.0:%d lan=%s mode=%s db=%s log=%s",
            port, lan_ips, mode, db_path, log_file_path());
    log_msg("BOOT", "limits max_clients=%d fd_setsize=%d max_users=%d session_per_user=1",
            MAX_CLIENTS, FD_SETSIZE, MAX_USERS);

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

        struct timeval tv = {0, SELECT_TIMEOUT_US};
        int n = select(maxfd + 1, &rfds, NULL, NULL, &tv);
        if (n < 0) {
            if (errno == EINTR) continue;
            log_msg("NET", "ERR: select() %s", strerror(errno));
            break;
        }

        long long now_epoch = now_epoch_ms();
        long long now_mono = now_mono_ms();

        /* Ngắt kết nối idle quá hạn theo đồng hồ monotonic. */
        tick_idle(now_mono);
        /* Gửi nhắc lịch và tự mở các phiên đến giờ bắt đầu. */
        tick_lobby(now_epoch);
        /* Cảnh báo, kết thúc phiên đấu giá và xử lý hạn xác nhận giải. */
        tick_auction(now_epoch);

        if (n == 0) continue;

        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (g_conns[i].fd >= 0 && FD_ISSET(g_conns[i].fd, &rfds)) {
                on_readable(&g_conns[i], now_epoch, now_mono);
            }
        }

        if (FD_ISSET(listenfd, &rfds)) {
            accept_client(listenfd, now_mono);
        }
    }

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

/* Chu file: Do Hong Nhan (20235797) — ghi log rieng theo tung lan chay
 * Tai su dung HW cua Nhan:
 * - HW11/server.c: setvbuf(stdout, NULL, _IOLBF, 0), dinh dang log theo su kien [IP:port].
 */
#include "logger.h"
#include "common.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static FILE *g_log_fp = NULL;
static FILE *g_hb_fp = NULL;
static FILE *g_console_fp = NULL;
static int g_verbose = 0;
static char g_log_path[640] = "";
static char g_hb_path[640] = "";

/* Tạo thư mục nếu chưa có; ghi lỗi khởi tạo vào stderr khi thất bại. */
static int ensure_dir(const char *path) {
    if (mkdir(path, 0755) != 0 && errno != EEXIST) {
        fprintf(stderr, "[BOOT] ERR: mkdir(%s): %s\n", path, strerror(errno));
        return -1;
    }
    return 0;
}

/* Chuyển tên host thành thành phần tên tệp an toàn, thay ký tự khác bằng '_'. */
static void sanitize_token(const char *src, char *dst, size_t dst_sz) {
    if (dst_sz == 0) return;
    if (!src || src[0] == '\0') {
        snprintf(dst, dst_sz, "unknown");
        return;
    }
    size_t i = 0;
    for (; src[i] != '\0' && i + 1 < dst_sz; i++) {
        unsigned char ch = (unsigned char)src[i];
        if (isalnum(ch) || ch == '.' || ch == '-' || ch == '_') {
            dst[i] = (char)ch;
        } else {
            dst[i] = '_';
        }
    }
    dst[i] = '\0';
}

/* Tạo tiền tố thời gian và nhãn cho một dòng log. */
static void format_log_header(char *header, size_t header_sz, const char *tag) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tmv;
    localtime_r(&ts.tv_sec, &tmv);

    snprintf(header, header_sz, "[%02d:%02d:%02d.%03ld] [%s] ",
             tmv.tm_hour, tmv.tm_min, tmv.tm_sec, (long)(ts.tv_nsec / 1000000L),
             (tag && tag[0]) ? tag : "LOG");
}

/* Mở tệp log chính đã được chọn trong g_log_path. */
static int open_main_log(void) {
    g_log_fp = fopen(g_log_path, "w");
    if (!g_log_fp) {
        fprintf(stderr, "[BOOT] ERR: khong mo duoc tep log %s: %s\n",
                g_log_path, strerror(errno));
        g_log_path[0] = '\0';
        return -1;
    }
    return 0;
}

/* Khởi tạo log thông thường, chọn console và tạo tên tệp theo thời điểm chạy. */
int log_init(const char *prefix, int to_stderr, int verbose) {
    log_close();
    if (prefix == NULL || prefix[0] == '\0') {
        prefix = "app";
    }
    g_verbose = verbose ? 1 : 0;
    g_console_fp = to_stderr ? stderr : stdout;

    if (!to_stderr) {
        setvbuf(stdout, NULL, _IOLBF, 0);
    }

    ensure_dir(DEFAULT_LOG_DIR);

    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);

    char ts[32];
    strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", &tmv);

    if (to_stderr) {
        snprintf(g_log_path, sizeof(g_log_path), "%s/%s_%s_pid%ld.log",
                 DEFAULT_LOG_DIR, prefix, ts, (long)getpid());
    } else {
        snprintf(g_log_path, sizeof(g_log_path), "%s/%s_%s.log",
                 DEFAULT_LOG_DIR, prefix, ts);
    }
    g_hb_path[0] = '\0';
    return open_main_log();
}

/* Tạo thư mục log riêng cho server, cùng các đường dẫn sự kiện và heartbeat. */
int log_init_server(int port, int verbose) {
    log_close();
    g_verbose = verbose ? 1 : 0;
    g_console_fp = stdout;
    setvbuf(stdout, NULL, _IOLBF, 0);

    ensure_dir(DEFAULT_LOG_DIR);

    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);

    char ts[32];
    strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", &tmv);

    char run_name[96];
    snprintf(run_name, sizeof(run_name), "run_%s_port%d", ts, port);

    char run_dir[256];
    snprintf(run_dir, sizeof(run_dir), "%s/%s", DEFAULT_LOG_DIR, run_name);
    ensure_dir(run_dir);

    char clients_dir[300];
    snprintf(clients_dir, sizeof(clients_dir), "%s/clients", run_dir);
    ensure_dir(clients_dir);

    /* Luu thu muc run hien tai de client cung may tu dong xep log vao dung folder */
    char marker_path[128];
    snprintf(marker_path, sizeof(marker_path), "%s/.current_run_port%d",
             DEFAULT_LOG_DIR, port);
    FILE *mfp = fopen(marker_path, "w");
    if (mfp) {
        fprintf(mfp, "%s\n", run_dir);
        fclose(mfp);
    }

    /* Cap nhat symlink logs/latest -> run_YYYYMMDD_HHMMSS_port<port> (bo qua neu he tep khong ho tro) */
    char latest_link[128];
    snprintf(latest_link, sizeof(latest_link), "%s/latest", DEFAULT_LOG_DIR);
    unlink(latest_link);
    if (symlink(run_name, latest_link) != 0) {
        /* bo qua neu he tep khong ho tro symlink */
    }

    snprintf(g_log_path, sizeof(g_log_path), "%s/01_server_events.log", run_dir);
    snprintf(g_hb_path, sizeof(g_hb_path), "%s/02_server_heartbeat.log", run_dir);
    return open_main_log();
}

/* Chọn thư mục log cho client và giữ stdout sạch để truyền dữ liệu cho GUI. */
int log_init_client(const char *host, int port, int verbose) {
    log_close();
    g_verbose = verbose ? 1 : 0;
    g_console_fp = stderr;

    ensure_dir(DEFAULT_LOG_DIR);

    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);

    char safe_host[64];
    sanitize_token(host, safe_host, sizeof(safe_host));

    /* Thu doc thu muc run hien tai cua server cung may theo port */
    char target_dir[320] = "";
    int matched_run = 0;
    char marker_path[128];
    snprintf(marker_path, sizeof(marker_path), "%s/.current_run_port%d",
             DEFAULT_LOG_DIR, port);
    FILE *mfp = fopen(marker_path, "r");
    if (mfp) {
        char run_dir[256];
        if (fgets(run_dir, sizeof(run_dir), mfp)) {
            size_t len = strlen(run_dir);
            while (len > 0 && (run_dir[len - 1] == '\n' || run_dir[len - 1] == '\r')) {
                run_dir[--len] = '\0';
            }
            if (len > 0) {
                char cand[320];
                snprintf(cand, sizeof(cand), "%s/clients", run_dir);
                struct stat st;
                if (stat(cand, &st) == 0 && S_ISDIR(st.st_mode)) {
                    snprintf(target_dir, sizeof(target_dir), "%s", cand);
                    matched_run = 1;
                }
            }
        }
        fclose(mfp);
    }

    char ts[32];
    if (matched_run) {
        strftime(ts, sizeof(ts), "%H%M%S", &tmv);
    } else {
        snprintf(target_dir, sizeof(target_dir), "%s/clients_lan", DEFAULT_LOG_DIR);
        ensure_dir(target_dir);
        strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", &tmv);
    }

    snprintf(g_log_path, sizeof(g_log_path), "%s/client_%s_pid%ld_%s_%d.log",
             target_dir, ts, (long)getpid(), safe_host, port);
    snprintf(g_hb_path, sizeof(g_hb_path), "%s/client_%s_pid%ld_%s_%d.heartbeat.log",
             target_dir, ts, (long)getpid(), safe_host, port);
    return open_main_log();
}

/* Định dạng một sự kiện rồi ghi đồng thời ra console và tệp log chính. */
void log_msg(const char *tag, const char *fmt, ...) {
    char header[128];
    format_log_header(header, sizeof(header), tag);

    char body[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);

    FILE *console = g_console_fp ? g_console_fp : stderr;
    fputs(header, console);
    fputs(body, console);
    fputc('\n', console);
    fflush(console);

    if (g_log_fp) {
        fputs(header, g_log_fp);
        fputs(body, g_log_fp);
        fputc('\n', g_log_fp);
        fflush(g_log_fp);
    }
}

/* Ghi heartbeat vào tệp riêng; chỉ tạo tệp khi có heartbeat đầu tiên. */
void log_heartbeat(const char *tag, const char *fmt, ...) {
    if (g_hb_path[0] == '\0') return;
    if (!g_hb_fp) {
        g_hb_fp = fopen(g_hb_path, "w");
        if (!g_hb_fp) return;
    }

    char header[128];
    format_log_header(header, sizeof(header), tag);

    char body[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);

    fputs(header, g_hb_fp);
    fputs(body, g_hb_fp);
    fputc('\n', g_hb_fp);
    fflush(g_hb_fp);
}

/* Trả về trạng thái bật/tắt chế độ log chi tiết. */
int log_is_verbose(void) {
    return g_verbose;
}

/* Trả về đường dẫn tệp log chính hiện tại. */
const char *log_file_path(void) {
    return g_log_path;
}

/* Đẩy dữ liệu còn lại và đóng tệp log sự kiện cùng tệp heartbeat. */
void log_close(void) {
    if (g_log_fp) {
        fflush(g_log_fp);
        fclose(g_log_fp);
        g_log_fp = NULL;
    }
    if (g_hb_fp) {
        fflush(g_hb_fp);
        fclose(g_hb_fp);
        g_hb_fp = NULL;
    }
    g_hb_path[0] = '\0';
}

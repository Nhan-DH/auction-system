/* Chu file: Do Hong Nhan (20235797) — ghi log rieng theo tung lan chay
 * Tai su dung HW cua Nhan:
 * - HW11/server.c: setvbuf(stdout, NULL, _IOLBF, 0), dinh dang log theo su kien [IP:port].
 */
#include "logger.h"
#include "common.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static FILE *g_log_fp = NULL;
static FILE *g_console_fp = NULL;
static int g_verbose = 0;
static char g_log_path[256] = "";

int log_init(const char *prefix, int to_stderr, int verbose) {
    if (prefix == NULL || prefix[0] == '\0') {
        prefix = "app";
    }
    g_verbose = verbose ? 1 : 0;
    g_console_fp = to_stderr ? stderr : stdout;

    /* Server dung line-buffered stdout de log hien ngay khi demo */
    if (!to_stderr) {
        setvbuf(stdout, NULL, _IOLBF, 0);
    }

    if (mkdir(DEFAULT_LOG_DIR, 0755) != 0 && errno != EEXIST) {
        fprintf(stderr, "[BOOT] ERR: mkdir(%s): %s\n", DEFAULT_LOG_DIR, strerror(errno));
    }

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

    g_log_fp = fopen(g_log_path, "w");
    if (!g_log_fp) {
        fprintf(stderr, "[BOOT] ERR: khong mo duoc tep log %s: %s\n",
                g_log_path, strerror(errno));
        g_log_path[0] = '\0';
        return -1;
    }
    return 0;
}

void log_msg(const char *tag, const char *fmt, ...) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tmv;
    localtime_r(&ts.tv_sec, &tmv);

    char header[64];
    snprintf(header, sizeof(header), "[%02d:%02d:%02d.%03ld] [%s] ",
             tmv.tm_hour, tmv.tm_min, tmv.tm_sec, ts.tv_nsec / 1000000L,
             (tag && tag[0]) ? tag : "LOG");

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

int log_is_verbose(void) {
    return g_verbose;
}

const char *log_file_path(void) {
    return g_log_path;
}

void log_close(void) {
    if (g_log_fp) {
        fflush(g_log_fp);
        fclose(g_log_fp);
        g_log_fp = NULL;
    }
}

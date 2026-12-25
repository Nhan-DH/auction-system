/* Chu file: Do Hong Nhan (20235797) — ghi log rieng theo tung lan chay */
#ifndef LOGGER_H
#define LOGGER_H

/* Mo tep log moi theo tung lan chay trong DEFAULT_LOG_DIR.
 * Server: log_init("server", 0, verbose) -> stdout (_IOLBF) + logs/server_<ts>.log
 * Client: log_init("client", 1, verbose) -> stderr + logs/client_<ts>_pid<pid>.log
 * (KHONG ghi log vao stdout cua client de tranh hong pipe GUI.) */
int log_init(const char *prefix, int to_stderr, int verbose);

/* Ghi 1 dong log dang: [HH:MM:SS.mmm] [TAG] <msg>\n va fflush ngay. */
void log_msg(const char *tag, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

int log_is_verbose(void);
const char *log_file_path(void);
void log_close(void);

#endif

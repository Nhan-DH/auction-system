/* Chu file: Do Hong Nhan (20235797) — ghi log rieng theo tung lan chay */
#ifndef LOGGER_H
#define LOGGER_H

/* Mo tep log don le (giu tuong thich cho unit test, vd test_db.c). */
int log_init(const char *prefix, int to_stderr, int verbose);

/* Server: tao thu muc rieng logs/run_YYYYMMDD_HHMMSS_port<port>/
 *   - 01_server_events.log     (su kien nghiep vu + stdout _IOLBF)
 *   - 02_server_heartbeat.log  (chi PING->PONG, mo khi co ban ghi dau tien)
 *   - clients/                 (chua log cac client cung may ket noi toi port)
 * Dong thoi cap nhat logs/.current_run_port<port> va symlink logs/latest. */
int log_init_server(int port, int verbose);

/* Client: neu co logs/.current_run_port<port> hop le thi luu vao <run_dir>/clients/;
 * nguoc lai (may LAN khac) luu vao logs/clients_lan/.
 * Console chi ghi stderr (KHONG ghi vao stdout cua client de tranh hong pipe GUI). */
int log_init_client(const char *host, int port, int verbose);

/* Ghi 1 dong log dang: [HH:MM:SS.mmm] [TAG] <msg>\n va fflush ngay. */
void log_msg(const char *tag, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

/* Ghi heartbeat (PING/PONG) vao tep .heartbeat.log rieng, KHONG lam roi log chinh/console. */
void log_heartbeat(const char *tag, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

int log_is_verbose(void);
const char *log_file_path(void);
void log_close(void);

#endif

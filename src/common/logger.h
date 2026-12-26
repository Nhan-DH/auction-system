/* Chu file: Do Hong Nhan (20235797) — ghi log rieng theo tung lan chay */
#ifndef LOGGER_H
#define LOGGER_H

/* Khởi tạo một tệp log đơn, dùng chung cho ứng dụng và các bài kiểm thử. */
int log_init(const char *prefix, int to_stderr, int verbose);

/* Khởi tạo log server trong thư mục riêng theo thời điểm chạy và cổng.
 * Tách sự kiện, heartbeat và log client; đồng thời cập nhật đường dẫn lần chạy gần nhất. */
int log_init_server(int port, int verbose);

/* Khởi tạo log client trong thư mục của server cùng máy hoặc logs/clients_lan.
 * Ghi console vào stderr để không làm lẫn giao thức stdout của GUI. */
int log_init_client(const char *host, int port, int verbose);

/* Ghi log có thời gian và nhãn; đẩy nội dung ra console và tệp ngay lập tức. */
void log_msg(const char *tag, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

/* Ghi heartbeat PING/PONG vào tệp riêng, không làm lẫn log sự kiện hoặc console. */
void log_heartbeat(const char *tag, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

/* Cho biết chế độ ghi log chi tiết có đang được bật hay không. */
int log_is_verbose(void);

/* Trả về đường dẫn tệp log chính của lần chạy hiện tại. */
const char *log_file_path(void);

/* Đẩy dữ liệu còn lại và đóng các tệp log đang mở. */
void log_close(void);

#endif

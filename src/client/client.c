/**
 * @file client.c
 * @author Trịnh Đức Trung (20235854)
 * @brief Tiến trình TCP Client lõi giao tiếp với server đấu giá qua pipe stdin/stdout.
 * @details
 * File này triển khai client dòng lệnh theo cơ chế ghép kênh I/O đơn luồng bằng `select()`,
 * đóng vai trò cầu nối giữa giao diện người dùng (Web GUI bridge hoặc terminal) và server TCP.
 *
 * Nguyên tắc thiết kế:
 * - `stdout` (line-buffered) chỉ xuất nguyên văn các dòng giao thức nhận từ server (riêng
 *   `PONG` của cơ chế heartbeat được nuốt nội bộ để không làm nhiễu tầng giao diện).
 * - Toàn bộ log kết nối, lỗi và thông tin debug `-v` đều đi qua `log_msg()` / `log_heartbeat()`
 *   ra `stderr` và tệp log riêng.
 * - Mật khẩu trong các lệnh `REGISTER`, `LOGIN`, `PASSWD` luôn được che thành `***` khi ghi log.
 */
#include "common.h"
#include "logger.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

/** @brief Cờ điều khiển vòng lặp chính; về 0 khi nhận `SIGINT` hoặc `SIGTERM`. */
static volatile sig_atomic_t g_running = 1;
/** @brief Cờ đánh dấu `SIGALRM` đã kích hoạt khi chờ `connect()` quá thời gian cho phép. */
static volatile sig_atomic_t g_alarmed = 0;

/**
 * @brief Xử lý tín hiệu dừng tiến trình (`SIGINT`, `SIGTERM`).
 * @details Chỉ gán `g_running = 0` (thao tác an toàn trong signal handler với `sig_atomic_t`)
 * để vòng lặp `select()` thoát có kiểm soát, đóng socket và log sạch sẽ.
 * @param sig Mã tín hiệu POSIX nhận được (không sử dụng).
 */
static void on_stop_signal(int sig) {
  /* Bỏ qua mã tín hiệu và chỉ gán sig_atomic_t (an toàn trong signal handler). */
  (void)sig;
  g_running = 0;
}

/**
 * @brief Xử lý tín hiệu hết giờ kết nối (`SIGALRM`).
 * @details Đặt cờ `g_alarmed = 1` để `connect_to_server()` phân biệt lỗi timeout
 * với các lỗi ngắt lời gọi hệ thống khác.
 * @param sig Mã tín hiệu POSIX nhận được (không sử dụng).
 */
static void on_alarm(int sig) {
  /* Bỏ qua mã tín hiệu và bật cờ timeout để caller kiểm tra sau khi connect() bị ngắt. */
  (void)sig;
  g_alarmed = 1;
}

/**
 * @brief Thay thế ký tự `'\r'` lẻ loi trong chuỗi thành khoảng trắng.
 * @details Giúp chuẩn hóa dữ liệu nhập từ terminal/Windows mà vẫn bảo toàn ký tự `'\t'`
 * dùng làm dấu phân cách cột trong giao thức.
 * @param s Chuỗi kết thúc bằng `'\0'` cần làm sạch tại chỗ.
 */
static void clean_cr(char *s) {
  /* Duyệt từng byte cho tới '\0': chỉ đổi '\r' sang khoảng trắng, giữ nguyên '\t'. */
  for (; *s; s++) {
    if (*s == '\r')
      *s = ' ';
  }
}

/**
 * @brief Ghi log lệnh gửi đi (TX) khi bật chế độ `-v`, có che mật khẩu.
 * @details
 * Kiểm tra tiền tố lệnh `REGISTER\t`, `LOGIN\t` hoặc `PASSWD\t`: nếu khớp thì chỉ in
 * tên lệnh kèm `pass=***` để tránh lộ mật khẩu rõ trong log/stderr; các lệnh khác
 * được ghi nguyên văn.
 * @param line Dòng lệnh giao thức chuẩn bị hoặc vừa gửi tới server.
 */
static void log_tx_verbose(const char *line) {
  /* Chỉ ghi log TX khi đang bật chế độ chi tiết (-v) và chuỗi không NULL. */
  if (!log_is_verbose() || !line)
    return;
  /* Nhận diện 3 lệnh mang mật khẩu để che phần tham số phía sau dấu '\t' đầu tiên. */
  if (strncmp(line, "REGISTER\t", 9) == 0 || strncmp(line, "LOGIN\t", 6) == 0 ||
      strncmp(line, "PASSWD\t", 7) == 0) {
    /* Tìm vị trí '\t' đầu tiên nhằm chỉ lấy đúng tên lệnh đưa vào log. */
    const char *tab = strchr(line, '\t');
    int cmd_len = tab ? (int)(tab - line) : (int)strlen(line);
    log_msg("CLIENT", "TX %.*s pass=***", cmd_len, line);
  } else {
    /* Các lệnh không chứa thông tin nhạy cảm được ghi nguyên văn để dễ debug. */
    log_msg("CLIENT", "TX %s", line);
  }
}

/**
 * @brief Phân giải địa chỉ IPv4/hostname và mở kết nối TCP tới server có giới hạn timeout.
 * @details
 * Quy trình triển khai:
 * 1. Thử phân giải trực tiếp địa chỉ IPv4 bằng `inet_pton()`; nếu không phải IP dạng số
 *    thì dự phòng bằng `getaddrinfo()` giới hạn `AF_INET` / `SOCK_STREAM`.
 * 2. Tạo socket TCP và kiểm tra `fd < FD_SETSIZE` để an toàn khi dùng với `fd_set`/`select()`.
 * 3. Đăng ký handler `SIGALRM` không bật `SA_RESTART`, đặt `alarm(CONNECT_TIMEOUT_SEC)`
 *    rồi gọi `connect()`; ngay sau đó hủy `alarm(0)` và khôi phục handler cũ.
 * 4. Nếu kết nối thành công, bật `TCP_NODELAY` (giảm độ trễ gói lệnh nhỏ) và đặt
 *    `SO_SNDTIMEO` theo `SEND_TIMEOUT_MS`.
 * @param host Chuỗi địa chỉ IPv4 hoặc tên miền của server.
 * @param port_str Chuỗi cổng dùng cho `getaddrinfo()`.
 * @param port Số cổng TCP đã kiểm tra hợp lệ trong khoảng `[1, 65535]`.
 * @param[out] resolved_ip Bộ đệm nhận địa chỉ IPv4 đã phân giải ở dạng chuỗi.
 * @return Socket descriptor hợp lệ nếu thành công, `-1` nếu lỗi hoặc quá thời gian chờ.
 */
static int connect_to_server(const char *host, const char *port_str, int port,
                             char resolved_ip[INET_ADDRSTRLEN]) {
  /* Bước 1: Khởi tạo cấu trúc địa chỉ IPv4 và chuyển cổng sang network byte order. */
  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons((uint16_t)port);

  /* Ưu tiên parse trực tiếp nếu host là chuỗi IPv4; ngược lại dùng getaddrinfo(). */
  if (inet_pton(AF_INET, host, &addr.sin_addr) == 1) {
    inet_ntop(AF_INET, &addr.sin_addr, resolved_ip, INET_ADDRSTRLEN);
  } else {
    /* Giới hạn chỉ phân giải IPv4 TCP (AF_INET + SOCK_STREAM). */
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    int gai = getaddrinfo(host, port_str, &hints, &res);
    if (gai != 0 || !res) {
      log_msg("CLIENT", "ERR: getaddrinfo(%s:%s): %s", host, port_str,
              gai_strerror(gai));
      return -1;
    }
    /* Lấy địa chỉ đầu tiên trả về, định dạng lại chuỗi IP để ghi log rồi giải phóng bộ nhớ. */
    memcpy(&addr, res->ai_addr, sizeof(addr));
    inet_ntop(AF_INET, &addr.sin_addr, resolved_ip, INET_ADDRSTRLEN);
    freeaddrinfo(res);
  }

  /* Bước 2: Tạo TCP socket và đảm bảo descriptor nằm trong giới hạn FD_SETSIZE của select(). */
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) {
    log_msg("CLIENT", "ERR: socket(): %s", strerror(errno));
    return -1;
  }
  if (fd >= FD_SETSIZE) {
    log_msg("CLIENT", "ERR: sockfd=%d >= FD_SETSIZE (%d)", fd, FD_SETSIZE);
    close(fd);
    return -1;
  }

  /* Bước 3: Đăng ký SIGALRM không có SA_RESTART để alarm() thực sự ngắt connect() khi timeout. */
  struct sigaction sa_new, sa_old;
  memset(&sa_new, 0, sizeof(sa_new));
  sa_new.sa_handler = on_alarm;
  sa_new.sa_flags = 0;
  sigemptyset(&sa_new.sa_mask);
  sigaction(SIGALRM, &sa_new, &sa_old);

  /* Bọc connect() trong bộ đếm alarm(), lưu errno ngay sau đó rồi khôi phục signal cũ. */
  g_alarmed = 0;
  alarm(CONNECT_TIMEOUT_SEC);
  int rc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
  int saved_errno = errno;
  alarm(0);
  sigaction(SIGALRM, &sa_old, NULL);

  /* Bước 4: Phân loại lỗi timeout (g_alarmed hoặc EINTR) với các lỗi mạng khác. */
  if (rc < 0) {
    if (g_alarmed || saved_errno == EINTR) {
      log_msg("CLIENT", "ERR: connect(%s:%d) timeout sau %ds", resolved_ip,
              port, CONNECT_TIMEOUT_SEC);
    } else {
      log_msg("CLIENT", "ERR: connect(%s:%d): %s", resolved_ip, port,
              strerror(saved_errno));
    }
    close(fd);
    return -1;
  }

  /* Bước 5: Tắt thuật toán Nagle (TCP_NODELAY) để đẩy gói lệnh ngay và đặt timeout gửi (SO_SNDTIMEO). */
  int on = 1;
  struct timeval snd_tv = {0, SEND_TIMEOUT_MS * 1000};
  setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &snd_tv, sizeof(snd_tv));
  return fd;
}

/**
 * @brief Đọc dữ liệu đến từ socket server, tách từng dòng giao thức và đẩy ra `stdout`.
 * @details
 * Quy trình triển khai:
 * 1. Đọc tiếp vào phần trống còn lại của bộ đệm tích lũy `buf` bằng `recv()`.
 *    Bỏ qua các lỗi tạm thời (`EINTR`, `EAGAIN`, `EWOULDBLOCK`); trả `-1` khi EOF hoặc lỗi thật.
 * 2. Cập nhật mốc thời gian nhận dữ liệu gần nhất `*last_rx_ms` để phục vụ kiểm tra idle timeout.
 * 3. Lặp tìm `'\n'` bằng `memchr()`; nếu đầy bộ đệm mà vẫn không có `'\n'` thì báo tràn dòng.
 *    Với mỗi dòng hoàn chỉnh: sao chép ra mảng tạm, cắt ký tự thừa bằng `trim_line()`,
 *    và dồn phần dữ liệu dư về đầu `buf` bằng `memmove()`.
 * 4. Nếu dòng là `"PONG"` thì nuốt nội bộ (chỉ ghi heartbeat log khi `-v`).
 *    Các dòng giao thức khác được ghi ngay ra `stdout` kèm `fflush(stdout)`.
 *    Tất cả sự kiện `EVT\t` (hoặc mọi dòng khi `-v`) đều được ghi vào log client.
 * @param sockfd Socket đang kết nối tới server.
 * @param[in,out] buf Bộ đệm ghép dòng cho luồng nhận TCP.
 * @param[in,out] len_p Số byte hợp lệ đang nằm trong `buf`.
 * @param[out] last_rx_ms Mốc thời gian monotonic (ms) của lần nhận dữ liệu gần nhất.
 * @return `0` nếu tiếp tục bình thường, `-1` nếu mất kết nối, lỗi socket hoặc tràn dòng.
 */
static int handle_sock_readable(int sockfd, char buf[IN_BUF_SIZE], int *len_p,
                                long long *last_rx_ms) {
  /* Bước 1: Đọc tiếp dữ liệu vào phần trống còn lại của bộ đệm tích lũy. */
  ssize_t n = recv(sockfd, buf + *len_p, (size_t)(IN_BUF_SIZE - *len_p), 0);
  if (n == 0) {
    /* Server đã đóng kết nối TCP (EOF). */
    log_msg("CLIENT", "disconnected (server closed)");
    return -1;
  }
  if (n < 0) {
    /* Bỏ qua tín hiệu ngắt hoặc chưa có dữ liệu; các lỗi socket khác thì báo mất kết nối. */
    if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
      return 0;
    log_msg("CLIENT", "ERR: recv(): %s", strerror(errno));
    return -1;
  }

  /* Bước 2: Cập nhật mốc thời gian nhận dữ liệu gần nhất để reset idle timeout và cộng dồn độ dài. */
  *last_rx_ms = now_mono_ms();
  *len_p += (int)n;

  /* Bước 3: Lặp tách toàn bộ các dòng hoàn chỉnh kết thúc bằng '\n' trong bộ đệm. */
  while (1) {
    char *nl = memchr(buf, '\n', (size_t)*len_p);
    if (!nl) {
      /* Đầy cứng bộ đệm mà vẫn không có '\n' -> dòng server vượt giới hạn, hủy kết nối để tránh kẹt. */
      if (*len_p == IN_BUF_SIZE) {
        log_msg("CLIENT", "ERR: server line overflow (>%dB)", IN_BUF_SIZE - 1);
        return -1;
      }
      break;
    }

    /* Sao chép dòng ra mảng tạm, kết thúc chuỗi và cắt khoảng trắng/'\r' dư thừa. */
    int line_len = (int)(nl - buf);
    char line[IN_BUF_SIZE];
    memcpy(line, buf, (size_t)line_len);
    line[line_len] = '\0';
    trim_line(line);

    /* Dồn phần dữ liệu chưa xử lý về đầu buf để ghép tiếp ở lượt đọc sau. */
    int consumed = line_len + 1;
    int remain = *len_p - consumed;
    if (remain > 0)
      memmove(buf, buf + consumed, (size_t)remain);
    *len_p = remain;

    /* Bước 4: Bỏ qua dòng rỗng sau khi trim. */
    if (line[0] == '\0')
      continue;

    /* Nuốt phản hồi heartbeat "PONG" nội bộ, tuyệt đối không in ra stdout làm nhiễu GUI. */
    if (strcmp(line, "PONG") == 0) {
      if (log_is_verbose())
        log_heartbeat("CLIENT", "RX PONG");
      continue;
    }

    /* Xuất nguyên văn dòng giao thức ra stdout và flush ngay cho tiến trình cha đọc qua pipe. */
    fputs(line, stdout);
    fputc('\n', stdout);
    fflush(stdout);

    /* Luôn ghi log mọi sự kiện đẩy từ server (EVT\t), và ghi mọi dòng khi bật -v. */
    if (strncmp(line, "EVT\t", 4) == 0 || log_is_verbose()) {
      log_msg("CLIENT", "RX %s", line);
    }
  }
  return 0;
}

/**
 * @brief Đọc lệnh từ `stdin` (pipe GUI hoặc bàn phím), tách dòng và gửi sang server.
 * @details
 * Quy trình triển khai:
 * 1. Đọc dữ liệu từ `STDIN_FILENO` vào bộ đệm tích lũy `buf`; trả `1` khi gặp EOF để đóng sạch,
 *    bỏ qua `EINTR`/`EAGAIN`/`EWOULDBLOCK`, trả `-1` khi lỗi đọc.
 * 2. Tách dòng theo `'\n'` bằng `memchr()` và dồn phần dư bằng `memmove()`.
 *    Nếu một dòng dài hơn `IN_BUF_SIZE` chưa kết thúc bởi `'\n'`, bật cờ `*dropping = 1`
 *    để loại bỏ toàn bộ phần còn lại của dòng lỗi đó cho tới khi gặp `'\n'` tiếp theo.
 * 3. Làm sạch dòng bằng `trim_line()` và `clean_cr()`, bỏ qua dòng rỗng, gửi xuống server
 *    qua `send_line()` và ghi log TX (có che mật khẩu) bằng `log_tx_verbose()`.
 * @param sockfd Socket đang kết nối tới server.
 * @param[in,out] buf Bộ đệm ghép dòng cho luồng nhập `stdin`.
 * @param[in,out] len_p Số byte hợp lệ đang nằm trong `buf`.
 * @param[in,out] dropping Cờ trạng thái đang bỏ qua phần đuôi của một dòng quá dài.
 * @return `0` nếu thành công, `1` nếu `stdin` EOF (đóng kết nối bình thường), `-1` nếu lỗi đọc/gửi.
 */
static int handle_stdin_readable(int sockfd, char buf[IN_BUF_SIZE], int *len_p,
                                 int *dropping) {
  /* Bước 1: Đọc thêm byte từ stdin vào phần còn trống của buf. */
  ssize_t n = read(STDIN_FILENO, buf + *len_p, (size_t)(IN_BUF_SIZE - *len_p));
  if (n == 0) {
    /* Pipe/stdin đóng (EOF) -> trả 1 để main() thoát bình thường với exit code 0. */
    log_msg("CLIENT", "stdin EOF, closing connection");
    return 1;
  }
  if (n < 0) {
    /* Bỏ qua lỗi tạm thời; các lỗi đọc khác trả -1. */
    if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
      return 0;
    log_msg("CLIENT", "ERR: read(stdin): %s", strerror(errno));
    return -1;
  }

  /* Bước 2: Tách lần lượt từng dòng lệnh kết thúc bằng '\n'. */
  *len_p += (int)n;
  while (1) {
    char *nl = memchr(buf, '\n', (size_t)*len_p);
    if (!nl) {
      /* Nếu đầy bộ đệm mà chưa gặp '\n': xóa đệm và bật cờ dropping để nuốt hết phần đuôi dòng lỗi. */
      if (*len_p == IN_BUF_SIZE) {
        log_msg("CLIENT", "ERR: stdin line overflow, dropping");
        *len_p = 0;
        *dropping = 1;
      }
      break;
    }

    /* Trích nội dung dòng hiện tại và dồn phần dữ liệu dư về đầu buf. */
    int line_len = (int)(nl - buf);
    char line[IN_BUF_SIZE];
    memcpy(line, buf, (size_t)line_len);
    line[line_len] = '\0';

    int consumed = line_len + 1;
    int remain = *len_p - consumed;
    if (remain > 0)
      memmove(buf, buf + consumed, (size_t)remain);
    *len_p = remain;

    /* Bước 3: Nếu vừa gặp '\n' kết thúc của một dòng quá dài, hủy bỏ dòng này rồi tắt cờ dropping. */
    if (*dropping) {
      *dropping = 0;
      continue;
    }

    /* Bước 4: Chuẩn hóa đầu/cuối dòng và đổi '\r' lẻ thành khoảng trắng, bỏ qua dòng rỗng. */
    trim_line(line);
    clean_cr(line);
    if (line[0] == '\0')
      continue;

    /* Gửi dòng lệnh xuống server qua socket TCP và ghi log TX (có che mật khẩu khi -v). */
    if (send_line(sockfd, line) != 0) {
      log_msg("CLIENT", "ERR: send_line(): %s", strerror(errno));
      return -1;
    }
    log_tx_verbose(line);
  }
  return 0;
}

/**
 * @brief Điểm vào chính của `auction_client`: khởi tạo kết nối và chạy vòng lặp `select()`.
 * @details
 * Quy trình triển khai:
 * 1. Kiểm tra tham số dòng lệnh `<host_or_ip> <port> [-v]`, xác thực cổng trong `[1, 65535]`.
 * 2. Bỏ qua `SIGPIPE` để lỗi ghi socket không giết tiến trình; gắn `on_stop_signal()`
 *    cho `SIGINT`/`SIGTERM`; đặt `stdout` ở chế độ `_IOLBF` (line-buffered).
 * 3. Khởi tạo tệp log client và kết nối TCP qua `connect_to_server()`.
 * 4. Trong vòng lặp chính:
 *    - Định kỳ mỗi `PING_INTERVAL_MS` gửi `"PING"` để duy trì kết nối và ghi heartbeat log.
 *    - Nếu quá `IDLE_TIMEOUT_MS` không nhận dữ liệu nào từ server thì thoát với mã `2`.
 *    - Chờ đồng thời `STDIN_FILENO` và `sockfd` bằng `select()` với chu kỳ `SELECT_TIMEOUT_US`.
 *    - Gọi `handle_sock_readable()` và `handle_stdin_readable()` khi descriptor sẵn sàng.
 * 5. Đóng socket, đóng log và trả về mã thoát tương ứng.
 * @param argc Số lượng tham số dòng lệnh.
 * @param argv Mảng tham số dòng lệnh (`host`, `port`, tùy chọn `-v`).
 * @return `0` nếu thoát bình thường (`stdin` EOF hoặc tín hiệu dừng),
 *         `1` nếu sai tham số hoặc không kết nối được ban đầu,
 *         `2` nếu đứt kết nối/timeout/lỗi `select()` hoặc gửi thất bại khi đang chạy.
 */
int main(int argc, char **argv) {
  /* Bước 1: Kiểm tra cú pháp tham số dòng lệnh <host_or_ip> <port> [-v]. */
  if (argc < 3 || argc > 4) {
    fprintf(stderr, "Usage: %s <host_or_ip> <port> [-v]\n", argv[0]);
    return 1;
  }

  /* Ép kiểu và kiểm tra cổng hợp lệ trong khoảng TCP [1, 65535]. */
  int port = 0;
  if (parse_int_range(argv[2], 1, 65535, &port) != 0) {
    fprintf(stderr, "Error: Invalid port '%s' (must be 1..65535)\n", argv[2]);
    return 1;
  }

  /* Bật chế độ log chi tiết khi tham số thứ 3 là "-v". */
  int verbose = 0;
  if (argc == 4) {
    if (strcmp(argv[3], "-v") == 0) {
      verbose = 1;
    } else {
      fprintf(stderr, "Usage: %s <host_or_ip> <port> [-v]\n", argv[0]);
      return 1;
    }
  }

  /* Bước 2: Bỏ qua SIGPIPE để lỗi ghi socket trả EPIPE thay vì kết thúc đột ngột tiến trình. */
  signal(SIGPIPE, SIG_IGN);
  struct sigaction sa_stop;
  memset(&sa_stop, 0, sizeof(sa_stop));
  sa_stop.sa_handler = on_stop_signal;
  sigemptyset(&sa_stop.sa_mask);
  sigaction(SIGINT, &sa_stop, NULL);
  sigaction(SIGTERM, &sa_stop, NULL);

  /* Đặt stdout ở chế độ line-buffered (_IOLBF) và khởi tạo tệp log riêng cho client. */
  setvbuf(stdout, NULL, _IOLBF, 0);
  log_init_client(argv[1], port, verbose);

  /* Bước 3: Kết nối tới server TCP (có timeout CONNECT_TIMEOUT_SEC). */
  char resolved_ip[INET_ADDRSTRLEN] = "";
  int sockfd = connect_to_server(argv[1], argv[2], port, resolved_ip);
  if (sockfd < 0) {
    log_close();
    return 1;
  }
  log_msg("CLIENT", "connected %s:%d (ip=%s) log=%s", argv[1], port,
          resolved_ip, log_file_path());

  /* Bước 4: Khởi tạo bộ đệm tách dòng cho socket/stdin và các mốc giám sát heartbeat. */
  char sock_buf[IN_BUF_SIZE], stdin_buf[IN_BUF_SIZE];
  int sock_len = 0, stdin_len = 0, stdin_dropping = 0;
  long long last_ping_ms = now_mono_ms();
  long long last_rx_ms = last_ping_ms;
  int exit_code = 0;

  /* Vòng lặp ghép kênh I/O chính bằng select() cho tới khi nhận tín hiệu dừng hoặc lỗi/EOF. */
  while (g_running) {
    long long now_mono = now_mono_ms();

    /* Định kỳ gửi PING giữ kết nối sống và phát hiện đường truyền hỏng. */
    if (now_mono - last_ping_ms >= PING_INTERVAL_MS) {
      if (send_line(sockfd, "PING") != 0) {
        log_msg("CLIENT", "ERR: gui PING that bai: %s", strerror(errno));
        exit_code = 2;
        break;
      }
      last_ping_ms = now_mono;
      if (log_is_verbose())
        log_heartbeat("CLIENT", "TX PING");
    }

    /* Nếu server im lặng quá IDLE_TIMEOUT_MS thì coi như mất kết nối và thoát mã lỗi 2. */
    if (now_mono - last_rx_ms > IDLE_TIMEOUT_MS) {
      log_msg("CLIENT", "ERR: server timeout (>%lldms khong phan hoi)",
              IDLE_TIMEOUT_MS);
      exit_code = 2;
      break;
    }

    /* Chuẩn bị tập descriptor cần theo dõi đồng thời: stdin và socket server. */
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(STDIN_FILENO, &rfds);
    FD_SET(sockfd, &rfds);
    int maxfd = (sockfd > STDIN_FILENO) ? sockfd : STDIN_FILENO;

    /* Chờ tối đa SELECT_TIMEOUT_US để vẫn kịp chạy kiểm tra PING/timeout ở vòng kế tiếp. */
    struct timeval tv = {0, SELECT_TIMEOUT_US};
    int n = select(maxfd + 1, &rfds, NULL, NULL, &tv);
    if (n < 0) {
      /* Bị ngắt bởi signal (ví dụ SIGINT): quay lại đầu vòng lặp để kiểm tra g_running. */
      if (errno == EINTR)
        continue;
      log_msg("CLIENT", "ERR: select(): %s", strerror(errno));
      exit_code = 2;
      break;
    }
    if (n == 0)
      continue;

    /* Xử lý dữ liệu phản hồi/sự kiện từ server trước khi đọc lệnh mới từ stdin. */
    if (FD_ISSET(sockfd, &rfds)) {
      if (handle_sock_readable(sockfd, sock_buf, &sock_len, &last_rx_ms) != 0) {
        exit_code = 2;
        break;
      }
    }

    /* Xử lý lệnh từ stdin: rc == 1 là EOF (thoát sạch mã 0), rc < 0 là lỗi (mã 2). */
    if (FD_ISSET(STDIN_FILENO, &rfds)) {
      int rc =
          handle_stdin_readable(sockfd, stdin_buf, &stdin_len, &stdin_dropping);
      if (rc == 1) {
        exit_code = 0;
        break;
      }
      if (rc < 0) {
        exit_code = 2;
        break;
      }
    }
  }

  /* Bước 5: Giải phóng socket, đóng tệp log và trả mã thoát tương ứng. */
  close(sockfd);
  log_close();
  return exit_code;
}

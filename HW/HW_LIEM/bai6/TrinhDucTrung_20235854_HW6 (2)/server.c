#include <arpa/inet.h>   // inet_ntop, ntohs
#include <ctype.h>       // isalpha, isdigit, isalnum
#include <errno.h>       // errno, EINTR, ERANGE
#include <netinet/in.h>  // struct sockaddr_in, htons, htonl, INADDR_ANY
#include <openssl/md5.h> // MD5, MD5_CTX, MD5_Init, MD5_Update, MD5_Final
#include <signal.h>      // signal, sigaction, SIGPIPE, SIGCHLD, SIG_IGN
#include <stdio.h>       // printf, perror, fprintf, snprintf, sprintf, sscanf
#include <stdlib.h>      // exit, strtol, strtoll, malloc, free
#include <string.h>      // memset, strlen, strncmp, strrchr, memcpy
#include <sys/socket.h>  // socket, setsockopt, bind, listen, accept, recv, send
#include <sys/stat.h>    // mkdir
#include <sys/types.h>   // các kiểu dữ liệu hệ thống: ssize_t, pid_t
#include <sys/wait.h>    // waitpid, WNOHANG
#include <unistd.h>      // close, fork

#define BACKLOG 10                       // độ dài hàng đợi các kết nối đã hoàn tất bắt tay 3 bước
#define BUF_SIZE 8192                    // kích thước bộ đệm đọc/ghi dữ liệu (8KB)
#define MAX_FILE_SIZE (10 * 1024 * 1024) // giới hạn kích thước tệp tối đa (< 10MB)

/**
 * @brief Kiểm tra và chuyển chuỗi tham số cổng sang số nguyên trong miền [1, 65535].
 *
 * Hàm kiểm tra chuỗi đầu vào không rỗng, bắt đầu bằng chữ số thập phân,
 * chuyển đổi bằng `strtol()` không dư ký tự lạ, không tràn số và nằm
 * trong khoảng cổng hợp lệ của TCP.
 *
 * @param[in] s  Chuỗi chứa số hiệu cổng cần kiểm tra (lấy từ `argv[1]`).
 *
 * @return Giá trị cổng hợp lệ (1..65535); trả về `-1` nếu chuỗi rỗng, chứa ký
 *         tự không phải chữ số hoặc nằm ngoài dải hợp lệ.
 */
static int get_port(const char *s) {
  if (!s || !isdigit((unsigned char)*s))
    return -1; // Phải bắt đầu bằng chữ số (chặn chuỗi rỗng, dấu âm, khoảng trắng)
  char *endptr = NULL; // con trỏ cuối chuỗi
  errno = 0; // set lại biến lỗi 
  long port = strtol(s, &endptr, 10);
  if (errno == ERANGE || *endptr != '\0' || port < 1 || port > 65535)
    return -1; // Lỗi tràn số, dư ký tự lạ hoặc ngoài khoảng 1..65535
  return (int)port;
}

/**
 * @brief Tính giá trị băm MD5 của một khối dữ liệu và chuyển thành chuỗi hexa
 * in hoa.
 *
 * Hàm sử dụng hàm băm MD5 từ thư viện OpenSSL để tạo ra giá trị băm 16 byte nhị
 * phân, sau đó chuyển đổi từng byte thành hai ký tự thập lục phân (hexadecimal)
 * viết hoa và thêm ký tự kết thúc chuỗi '\0'.
 *
 * @param[in]  data  Con trỏ tới mảng dữ liệu nhị phân cần tính băm MD5.
 * @param[in]  len   Độ dài tính theo byte của khối dữ liệu cần băm.
 * @param[out] out   Bộ đệm ký tự (cần kích thước tối thiểu 33 byte) nhận chuỗi
 * hexa MD5 kết quả.
 *
 * @return Hàm không trả về giá trị (void). Chuỗi kết quả được ghi vào tham số
 * `out`.
 */
static void calc_md5(const unsigned char *data, size_t len, char *out) {
  unsigned char digest[16]; // mảng chứa 16byte nhị phân kết quả sau khi băm MD5
  MD5(data, len, digest);   // băm data
  for (int i = 0; i < 16; i++) {
    sprintf(out + (i * 2), "%02X",
            digest[i]); // 1 byte (8bit) nhị phân cần 2 kí tự hex (4x2 bit) nên
                        // phải nhảy offset = 2 mỗi kí tự
  }
  out[32] = '\0';
}

/**
 * @brief Tách chuỗi băm MD5 thành hai chuỗi riêng biệt gồm các chữ cái và các
 * chữ số.
 *
 * Hàm duyệt qua từng ký tự của chuỗi băm `md5`, sử dụng `isalpha()` để phân
 * loại: nếu là ký tự chữ cái (A-F) sẽ ghi vào mảng `letters`, ngược lại (0-9)
 * sẽ ghi vào mảng `digits`. Cả hai chuỗi kết quả đều được gắn ký tự kết thúc
 * chuỗi '\0'.
 *
 * @param[in]  md5      Chuỗi hexa MD5 đầu vào (32 ký tự).
 * @param[out] letters  Bộ đệm nhận các ký tự chữ cái được tách ra từ chuỗi MD5.
 * @param[out] digits   Bộ đệm nhận các ký tự chữ số được tách ra từ chuỗi MD5.
 *
 * @return Hàm không trả về giá trị (void). Kết quả trả về qua hai con trỏ
 * `letters` và `digits`.
 */
static void split_md5(const char *md5, char *letters, char *digits) {
  int l = 0, d = 0;
  for (int i = 0; md5[i]; i++) {
    if (isalpha((unsigned char)md5[i])) { // check từng kí tự từ kết quả băm md5
                                          // có phải chữ cái k
      letters[l++] = md5[i];
    } else {
      digits[d++] = md5[i];
    }
  }
  letters[l] = '\0';
  digits[d] = '\0';
}

/**
 * @brief Kiểm tra xem một khối dữ liệu có phải là văn bản ASCII thông thường
 * hay không.
 *
 * Hàm quét từng byte trong bộ đệm `data`. Nếu phát hiện ký tự điều khiển lạ
 * (mã ASCII < 9, trong khoảng 14 đến 31, hoặc ký tự 127), khối dữ liệu được xem
 * là nhị phân. Các ký tự như Tab (9), Xuống dòng (10, 13) và ký tự in được (>=
 * 32) được coi là hợp lệ.
 *
 * @param[in]  data  Con trỏ tới mảng byte dữ liệu cần kiểm tra.
 * @param[in]  len   Số lượng byte trong mảng dữ liệu.
 *
 * @return Trạng thái phân loại dữ liệu (int):
 *         - `1`: Dữ liệu là văn bản thuần túy (text).
 *         - `0`: Dữ liệu chứa ký tự nhị phân (binary).
 */
static int is_text_data(const unsigned char *data, size_t len) {
  for (size_t i = 0; i < len; i++) {
    unsigned char c = data[i];

    // Từ chối byte 0..8 (như NUL 0x00), byte 14..31, và 127 (DEL);
    // chỉ cho phép Tab (9), các ký tự xuống dòng/phân trang (10..13), và ký tự
    // in được (32..126, >= 128).
    if (c < 9 || (c > 13 && c < 32) || c == 127)
      return 0;
  }
  return 1;
}

/**
 * @brief Trích xuất tên tệp tin gốc từ một đường dẫn đầy đủ.
 *
 * Hàm tìm vị trí xuất hiện cuối cùng của ký tự gạch chéo ('/') trong chuỗi
 * đường dẫn `path`. Nếu tìm thấy, hàm trả về con trỏ tới phần tử ngay sau dấu
 * gạch chéo đó (tên file); nếu không có dấu gạch chéo, toàn bộ chuỗi được coi
 * là tên tệp tin.
 *
 * @param[in]  path  Chuỗi đường dẫn tệp tin đầu vào.
 *
 * @return Con trỏ trỏ tới chuỗi chứa tên tệp tin (const char*).
 */
static const char *get_basename(const char *path) {
  const char *p = strrchr(path, '/');
  return p ? p + 1
           : path; // nếu thấy / thì trả về phần tên đứng ngay sau nó (p + 1)
                   //  k có thì trả về nguyên path
}

/**
 * @brief Cắt bỏ các ký tự xuống dòng ('\r', '\n') ở cuối chuỗi.
 *
 * Hàm duyệt ngược từ cuối chuỗi `s` về trước, thay thế các ký tự `\r` và `\n`
 * bằng ký tự kết thúc chuỗi `\0` cho đến khi gặp ký tự văn bản đầu tiên hoặc
 * hết chuỗi.
 *
 * @param[in,out] s  Chuỗi ký tự cần cắt bỏ ký tự xuống dòng.
 *
 * @return Hàm không trả về giá trị (void). Chuỗi `s` được biến đổi trực tiếp.
 */
static void trim_line(char *s) {
  size_t n = strlen(s); // độ dài chuỗi htai
  while (
      n > 0 &&
      (s[n - 1] == '\r' ||
       s[n - 1] == '\n')) { // dừng lại khi còn kí tự và kí tự cuối là \r or \n
    s[--n] =
        '\0'; // set kí tự ở s[n-1] là \0 (hiện tại có thể đang là \r hoặc \n),
              // sau đó lùi dần về cho đến khi hết \r \n (đến phần nội dung)
  }
}

/**
 * @brief Bộ xử lý tín hiệu SIGCHLD để thu dọn toàn bộ tiến trình con đã thoát,
 * tránh zombie.
 *
 * Hàm bảo toàn biến lỗi hệ thống `errno` của tiến trình cha, sau đó lặp gọi
 * `waitpid(-1, NULL, WNOHANG)` để thu hồi trạng thái của tất cả tiến trình con
 * đã kết thúc mà không làm chặn tiến trình cha.
 *
 * @param[in] signo  Số hiệu tín hiệu nhận được (`SIGCHLD`).
 *
 * @return Hàm không trả về giá trị (void).
 */
static void sigchld_handler(int signo) {
  (void)signo;
  int saved_errno = errno; // Lưu lại errno để tránh làm ảnh hưởng tiến trình cha
  while (waitpid(-1, NULL, WNOHANG) > 0) {
    // Thu dọn mọi tiến trình con đã kết thúc mà không gây chặn
  }
  errno = saved_errno; // khôi phục lại error
}

/**
 * @brief Đảm bảo gửi đủ chính xác `len` byte dữ liệu trên luồng TCP, tự thử lại
 * khi gặp `EINTR`.
 *
 * Vì một lần gọi `send()` trên socket TCP có thể chỉ đẩy được một phần dữ liệu
 * vào bộ đệm nhân hệ điều hành, hàm này lặp cho tới khi toàn bộ `len` byte
 * được gửi hoàn tất.
 *
 * @param[in] sockfd  File descriptor của socket đang kết nối.
 * @param[in] buf     Con trỏ tới bộ đệm chứa dữ liệu cần gửi.
 * @param[in] len     Tổng số byte cần gửi.
 *
 * @return Tổng số byte đã gửi thành công (`>= 0`); trả về `-1` nếu gặp lỗi kết
 *         nối.
 */
static ssize_t send_all(int sockfd, const void *buf, size_t len) {
  size_t total_sent = 0;               // tổng byte gửi đi
  const char *ptr = (const char *)buf; 

// Lặp gửi cho đến khi đẩy hết toàn bộ len byte vào socket
  while (total_sent < len) {
    ssize_t sent = send(sockfd, ptr + total_sent, len - total_sent, 0); // gửi byte thiếu
    if (sent <= 0) {
      if (sent < 0 && errno == EINTR)
        continue; // Bị ngắt bởi tín hiệu -> thử gửi lại
      return -1;
    }
    total_sent += (size_t)sent;
  }
  return (ssize_t)total_sent;
}

/**
 * @brief Đảm bảo nhận đủ chính xác `len` byte dữ liệu trên luồng TCP, tự thử
 * lại khi gặp `EINTR`.
 *
 * Hàm lặp gọi `recv()` cho đến khi thu đủ đúng `len` byte yêu cầu, xử lý
 * trường hợp dữ liệu TCP bị chia nhỏ thành nhiều gói tin trên đường truyền.
 *
 * @param[in]  sockfd  File descriptor của socket đang kết nối.
 * @param[out] buf     Bộ đệm nhận dữ liệu.
 * @param[in]  len     Số byte chính xác cần nhận.
 *
 * @return Tổng số byte đã nhận (`len`) nếu thành công; `0` nếu client đóng kết
 *         nối (EOF); `-1` nếu xảy ra lỗi mạng.
 */
static ssize_t recv_all(int sockfd, void *buf, size_t len) {
  size_t total_recvd = 0;  /* Tổng số byte đã nhận được */
  char *ptr = (char *)buf; /* Con trỏ byte tới vị trí ghi tiếp theo trong buf */

// Lặp đọc cho đến khi gom đủ đúng len byte (tránh tình trạng gói TCP bị chia nhỏ)
  while (total_recvd < len) {
    ssize_t recvd = recv(sockfd, ptr + total_recvd, len - total_recvd, 0); // đọc byte thiếu
    if (recvd <= 0) {
      if (recvd < 0 && errno == EINTR)
        continue; // Bị ngắt bởi tín hiệu -> đọc tiếp
      return (recvd == 0) ? 0 : -1;
    }
    total_recvd += (size_t)recvd;
  }
  return (ssize_t)total_recvd;
}

/**
 * @brief Đọc một dòng tiêu đề kết thúc bằng '\n' từ socket TCP.
 *
 * Hàm đọc từng byte một từ socket `sockfd` bằng `recv()` cho đến khi gặp ký tự
 * xuống dòng `'\n'` hoặc chạm giới hạn bộ đệm `max_len - 1`. Cách đọc từng byte
 * giúp tránh đọc lẹm sang phần dữ liệu (payload) nằm ngay sau tiêu đề trên luồng
 * TCP.
 *
 * @param[in]  sockfd   File descriptor của socket đang kết nối.
 * @param[out] buf      Bộ đệm chứa dòng đọc được (luôn kết thúc bằng '\0').
 * @param[in]  max_len  Kích thước tối đa của bộ đệm `buf`.
 *
 * @return Số byte đọc được (`> 0`); `0` nếu client đóng kết nối sạch sẽ ở đầu
 *         dòng; `-1` nếu lỗi mạng hoặc dòng vượt quá `max_len`.
 */
static int recv_line(int sockfd, char *buf, size_t max_len) {
  size_t i = 0; // Vị trí ghi ký tự hiện tại trong bộ đệm buf 
  // Đọc từng byte một để dừng đúng lúc gặp '\n', không đọc lẹm sang phần dữ liệu phía sau
  while (i + 1 < max_len) {
    char c;
    ssize_t n = recv(sockfd, &c, 1, 0); // đọc từng byte
    if (n == 0) {
      buf[i] = '\0';
      return (i == 0) ? 0 : -1; // EOF ở đầu dòng -> đóng sạch; EOF giữa dòng -> lỗi
    }
    if (n < 0) {
      if (errno == EINTR)
        continue; /* Thử lại nếu gặp tín hiệu ngắt */
      return -1;  /* Lỗi đọc từ socket */
    }
    buf[i++] = c; /* Lưu ký tự vừa đọc vào bộ đệm */
    if (c == '\n')
      break; /* Gặp ký tự kết thúc dòng tiêu đề */
  }
  buf[i] = '\0'; /* Gắn ký tự kết thúc chuỗi */
  if (i + 1 >= max_len && (i == 0 || buf[i - 1] != '\n'))
    return -1; /* Dòng tiêu đề quá dài vượt kích thước bộ đệm */
  return (int)i;
}

/**
 * @brief Vòng lặp phục vụ toàn bộ phiên làm việc của một Client trong tiến trình con.
 *
 * @param[in] conn_fd      File descriptor của socket kết nối với client.
 * @param[in] client_ip    Chuỗi địa chỉ IPv4 của client.
 * @param[in] client_port  Số hiệu cổng nguồn của client.
 *
 * @return Hàm không trả về giá trị (void).
 */
static void handle_client(int conn_fd, const char *client_ip, int client_port) {
  char header[1024];

  while (1) {
    // Đọc dòng tiêu đề lệnh ("STR <len>" hoặc "FILE <size> <filename>")
    if (recv_line(conn_fd, header, sizeof(header)) <= 0) {
      break; // Client ngắt kết nối hoặc lỗi đường truyền
    }
    trim_line(header);

    // ---- TRƯỜNG HỢP 1: Client gửi xâu ký tự (STR <length>) ----
    if (strncmp(header, "STR ", 4) == 0) {
      char *p = header + 4;
      while (*p == ' ')
        p++; // Bỏ qua dấu cách thừa

      char *endptr = NULL;
      errno = 0;
      long len_val = strtol(p, &endptr, 10);
      if (errno == ERANGE || endptr == p || *endptr != '\0' || len_val < 0 ||
          len_val > MAX_FILE_SIZE) {
        send_all(conn_fd, "Error: Invalid header\n", 22);
        break;
      }

      size_t str_len = (size_t)len_val;
      char *str_buf = malloc(str_len + 1);
      if (!str_buf)
        break;

      // Nhận đủ str_len byte nội dung chuỗi từ client
      if (str_len > 0 && recv_all(conn_fd, str_buf, str_len) <= 0) {
        free(str_buf);
        break;
      }
      str_buf[str_len] = '\0';

      // Kiểm tra chuỗi khác rỗng và chỉ chứa chữ cái hoặc chữ số
      int valid = (str_len > 0) ? 1 : 0;
      for (size_t i = 0; i < str_len; i++) {
        if (!isalnum((unsigned char)str_buf[i])) {
          valid = 0;
          break;
        }
      }
      if (!valid) {
        /* In log lỗi trên server và gửi thông báo từ chối về client (giữ nguyên kết nối) */
        printf("[%s:%d] Received string: \"%s\"\n", client_ip, client_port,
               str_buf);
        printf("-> Error: String contains non-alphanumeric characters. Error "
               "message sent.\n");
        fflush(stdout);

        const char *err_msg =
            "Error: String contains non-alphanumeric characters\n";
        if (send_all(conn_fd, err_msg, strlen(err_msg)) < 0) {
          free(str_buf);
          break;
        }
      } else {
        /* Chuỗi hợp lệ: tính MD5 in hoa và tách thành 2 chuỗi chữ cái / chữ số */
        char md5[33], letters[33], digits[33];
        calc_md5((unsigned char *)str_buf, str_len, md5); /* Băm MD5 in hoa */
        split_md5(md5, letters, digits);                  /* Tách chữ cái và chữ số */

        printf("[%s:%d] Received string: \"%s\"\n", client_ip, client_port,
               str_buf);
        printf("MD5     : %s\n", md5);
        printf("Letters : %s\n", letters);
        printf("Digits  : %s\n", digits);
        fflush(stdout);

        char msg_letters[64], msg_digits[64];
        snprintf(msg_letters, sizeof(msg_letters), "%s\n", letters);
        snprintf(msg_digits, sizeof(msg_digits), "%s\n", digits);

        /* Gửi 2 xâu về client bằng 2 lần gọi send riêng biệt */
        if (send_all(conn_fd, msg_letters, strlen(msg_letters)) < 0 ||
            send_all(conn_fd, msg_digits, strlen(msg_digits)) < 0) {
          free(str_buf);
          break;
        }
      }
      free(str_buf); /* Giải phóng vùng nhớ chuỗi sau khi xử lý xong */

    /* ---- TRƯỜNG HỢP 2: Client gửi tệp tin (FILE <size> <filename>) ---- */
    } else if (strncmp(header, "FILE ", 5) == 0) {
      char *p = header + 5; /* Dịch con trỏ qua tiền tố "FILE " */
      while (*p == ' ')
        p++; /* Bỏ qua khoảng trắng thừa trước kích thước tệp */

      char size_str[64] = {0};
      int offset = 0;
      if (sscanf(p, "%63s%n", size_str, &offset) != 1) {
        send_all(conn_fd, "Error: Invalid header\n", 22); /* Không đọc được kích thước tệp */
        break;
      }

      char *name_ptr = p + offset; /* Dịch tới vị trí ngay sau chuỗi kích thước */
      while (*name_ptr == ' ')
        name_ptr++; /* Lấy phần tên file (hỗ trợ cả tên có dấu cách) */

      char *endptr = NULL;
      errno = 0;
      long long file_sz = strtoll(size_str, &endptr, 10); /* Chuyển kích thước tệp sang số nguyên 64-bit */
      if (errno == ERANGE || endptr == size_str || *endptr != '\0' ||
          file_sz < 0 || file_sz >= MAX_FILE_SIZE || *name_ptr == '\0') {
        send_all(conn_fd, "Error: Invalid file header\n", 27); /* Kích thước >= 10MB hoặc thiếu tên tệp */
        break;
      }

      const char *base_name = get_basename(name_ptr); /* Lọc lấy tên tệp gốc */
      mkdir("received_files", 0777);                  /* Đảm bảo thư mục lưu tệp tồn tại */

      char saved_path[1200];
      snprintf(saved_path, sizeof(saved_path), "received_files/%s_%d_%.255s",
               client_ip, client_port, base_name); /* Tạo đường dẫn lưu theo mẫu <IP>_<port>_<filename> */

      FILE *fp = fopen(saved_path, "wb"); /* Mở tệp mới trên đĩa ở chế độ ghi nhị phân */
      if (!fp) {
        perror("fopen");
        send_all(conn_fd, "Error: Cannot save file on server\n", 34);
        break;
      }

      MD5_CTX md5_ctx;
      MD5_Init(&md5_ctx); /* Khởi tạo ngữ cảnh tính MD5 theo từng khối */

      size_t total_size = (size_t)file_sz; /* Tổng số byte cần nhận của tệp */
      size_t received = 0;                 /* Số byte đã nhận được tính tới hiện tại */
      int is_text = 1;                     /* Giả định ban đầu là tệp văn bản */
      char *text_buf = NULL;               /* Chỉ cấp phát nếu xác nhận chunk là văn bản */
      unsigned char buf[BUF_SIZE];         /* Bộ đệm nhận từng khối 8KB */
      int transfer_ok = 1;                 /* Cờ theo dõi quá trình truyền tệp thành công */

      while (received < total_size) {
        size_t rem = total_size - received;                       /* Số byte còn lại chưa nhận */
        size_t to_read = (rem < sizeof(buf)) ? rem : sizeof(buf); /* Kích thước khối đọc lần này */

        if (recv_all(conn_fd, buf, to_read) <= 0) {
          transfer_ok = 0; /* Mất kết nối giữa chừng khi đang nhận tệp */
          break;
        }
        if (fwrite(buf, 1, to_read, fp) != to_read) {
          transfer_ok = 0; /* Lỗi ghi dữ liệu xuống đĩa */
          break;
        }
        MD5_Update(&md5_ctx, buf, to_read); /* Cập nhật mã băm MD5 cho khối vừa nhận */

        /* Kiểm tra tệp văn bản để in nội dung; nếu gặp byte nhị phân thì giải phóng ngay */
        if (is_text) {
          if (!is_text_data(buf, to_read)) {
            is_text = 0;    /* Xác định là tệp nhị phân -> không in nội dung ra màn hình */
            free(text_buf); /* Giải phóng vùng nhớ tạm nếu đã cấp phát */
            text_buf = NULL;
          } else {
            if (text_buf == NULL)
              text_buf = malloc(total_size + 1); /* Cấp phát bộ đệm chứa toàn bộ nội dung text */
            if (text_buf != NULL)
              memcpy(text_buf + received, buf, to_read); /* Nối khối văn bản vừa nhận vào đệm */
          }
        }
        received += to_read; /* Cập nhật tổng số byte đã nhận */
      }
      fclose(fp); /* Đóng tệp trên đĩa sau khi ghi xong */

      if (!transfer_ok) {
        free(text_buf);
        break; /* Thoát phiên nếu nhận tệp thất bại */
      }

      unsigned char digest[16];
      MD5_Final(digest, &md5_ctx); /* Kết thúc tính MD5 cho toàn bộ tệp */
      char md5[33];
      for (int i = 0; i < 16; i++) {
        sprintf(md5 + (i * 2), "%02X", digest[i]); /* Định dạng 32 ký tự hex in hoa */
      }
      md5[32] = '\0';

      /* In thông tin tệp đã nhận ra màn hình server */
      printf("[%s:%d] Received file: \"%s\"\n", client_ip, client_port,
             base_name);
      printf("Saved at : %s\n", saved_path);
      printf("File size : %zu bytes\n", total_size);

      /* Nếu là tệp văn bản thì hiển thị toàn bộ nội dung ra console */
      if (is_text && text_buf != NULL && total_size > 0) {
        text_buf[total_size] = '\0';
        printf(
            "-----------------------\nFILE CONTENT\n-----------------------\n");
        printf("%s", text_buf);
        if (text_buf[total_size - 1] != '\n')
          printf("\n"); /* Đảm bảo xuống dòng trước nhãn END CONTENT */
        printf(
            "-----------------------\nEND CONTENT\n------------------------\n");
      }
      printf("MD5 : %s\n", md5);
      fflush(stdout);
      free(text_buf); /* Giải phóng bộ đệm nội dung văn bản */

      /* Gửi lại mã băm MD5 in hoa (không tách xâu) về cho client đối chiếu */
      char md5_resp[64];
      snprintf(md5_resp, sizeof(md5_resp), "%s\n", md5);
      if (send_all(conn_fd, md5_resp, strlen(md5_resp)) < 0) {
        break;
      }

    /* ---- TRƯỜNG HỢP 3: Tiêu đề không hợp lệ ---- */
    } else {
      send_all(conn_fd, "Error: Invalid header\n", 22); /* Từ chối lệnh lạ và kết thúc phiên */
      break;
    }
  }

  printf("[%s:%d] Client disconnected.\n", client_ip, client_port); /* Ghi nhận client ngắt kết nối */
  fflush(stdout);
}

/**
 * @brief Điểm khởi nhập chính của TCP Server đa tiến trình (`fork()`).
 *
 * Chương trình khởi tạo socket TCP lắng nghe trên cổng chỉ định, cấu hình
 * xử lý tín hiệu `SIGPIPE` và `SIGCHLD`, sau đó chạy vòng lặp vô tận chấp nhận
 * kết nối (`accept()`) và rẽ nhánh tiến trình con (`fork()`) để phục vụ đồng
 * thời nhiều client.
 *
 * @param[in] argc  Số tham số dòng lệnh (yêu cầu `argc == 2`).
 * @param[in] argv  Mảng tham số (`argv[1]`: số hiệu cổng 1..65535).
 *
 * @return `0` khi kết thúc bình thường; `EXIT_FAILURE` khi lỗi tham số hoặc lỗi
 *         socket.
 */
int main(int argc, char *argv[]) {
  setvbuf(stdout, NULL, _IOLBF,
          0); /* Đẩy log theo từng dòng khi chạy qua pipe chấm tự động */

  /* ---- 0. Kiểm tra tham số dòng lệnh: ./server <PortNumber> ---- */
  int port = (argc == 2) ? get_port(argv[1]) : -1;
  if (port < 0) {
    fprintf(stderr, "Usage: %s <PortNumber> (1-65535)\n", argv[0]);
    exit(EXIT_FAILURE);
  }

  /* Bỏ qua SIGPIPE để tránh sập tiến trình nếu client đột ngột đóng kết nối */
  signal(SIGPIPE, SIG_IGN);

  /* Đăng ký bộ xử lý SIGCHLD với SA_RESTART để tự động thu dọn tiến trình con */
  struct sigaction sa;
  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = sigchld_handler; /* Gắn hàm thu dọn tiến trình con */
  sigemptyset(&sa.sa_mask);        /* Không chặn thêm tín hiệu khác khi xử lý */
  sa.sa_flags = SA_RESTART;        /* Tự khởi động lại các lời gọi bị ngắt (như accept) */
  if (sigaction(SIGCHLD, &sa, NULL) < 0) {
    perror("sigaction");
    exit(EXIT_FAILURE);
  }

  /* ---- 1. Tạo socket TCP lắng nghe (IPv4, SOCK_STREAM) ---- */
  int listen_fd = socket(AF_INET, SOCK_STREAM, 0);
  if (listen_fd < 0) {
    perror("socket");
    exit(EXIT_FAILURE);
  }

  /* ---- 2. Bật SO_REUSEADDR để tái sử dụng cổng đang ở trạng thái TIME_WAIT ---- */
  int opt = 1;
  setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

  /* ---- 3. Gắn địa chỉ IP (INADDR_ANY) và số cổng vào socket ---- */
  struct sockaddr_in serv_addr;
  memset(&serv_addr, 0, sizeof(serv_addr));
  serv_addr.sin_family = AF_INET;                /* Họ địa chỉ IPv4 */
  serv_addr.sin_addr.s_addr = htonl(INADDR_ANY); /* Lắng nghe trên mọi giao diện mạng */
  serv_addr.sin_port = htons((uint16_t)port);    /* Chuyển số cổng sang Network Byte Order */

  if (bind(listen_fd, (struct sockaddr *)&serv_addr, sizeof(serv_addr)) < 0) {
    perror("bind");
    close(listen_fd);
    exit(EXIT_FAILURE);
  }

  /* ---- 4. Chuyển socket sang trạng thái lắng nghe kết nối ---- */
  if (listen(listen_fd, BACKLOG) < 0) {
    perror("listen");
    close(listen_fd);
    exit(EXIT_FAILURE);
  }

  printf("TCP server started at port %d. Waiting for clients...\n", port);
  fflush(stdout); /* Đẩy bộ đệm stdout trước khi gọi fork() */

  /* ---- 5. Vòng lặp chính: accept() và gọi fork() phục vụ đồng thời nhiều client ---- */
  while (1) {
    struct sockaddr_in cli_addr;
    socklen_t cli_len = sizeof(cli_addr);
    int conn_fd = accept(listen_fd, (struct sockaddr *)&cli_addr, &cli_len); /* Chấp nhận kết nối mới */
    if (conn_fd < 0) {
      if (errno == EINTR)
        continue; /* Bị ngắt bởi tín hiệu -> gọi lại accept() */
      perror("accept");
      continue;
    }

    char client_ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &cli_addr.sin_addr, client_ip, sizeof(client_ip)); /* Chuyển IP sang chuỗi đọc được */
    int client_port = ntohs(cli_addr.sin_port); /* Chuyển cổng client về Host Byte Order */

    pid_t pid = fork(); /* Tạo tiến trình con phục vụ riêng client mới kết nối */
    if (pid < 0) {
      perror("fork");
      close(conn_fd);
      continue;
    }

    if (pid == 0) {
      /* Tiến trình con: đóng listen_fd và xử lý riêng client này */
      close(listen_fd);
      printf("[%s:%d] Client connected.\n", client_ip, client_port);
      fflush(stdout);

      handle_client(conn_fd, client_ip, client_port); /* Phục vụ các yêu cầu của client */

      close(conn_fd);     /* Đóng socket kết nối của client sau khi hoàn tất */
      exit(EXIT_SUCCESS); /* Kết thúc tiến trình con an toàn */
    } else {
      /* Tiến trình cha: đóng bản sao conn_fd để tránh rò rỉ FD, quay lại chờ client mới */
      close(conn_fd);
    }
  }

  close(listen_fd);
  return 0;
}
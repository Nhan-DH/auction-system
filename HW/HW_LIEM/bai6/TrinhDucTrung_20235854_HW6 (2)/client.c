/*
 * client.c - TCP client đơn giản để thử nghiệm select_server / poll_server
 *
 * Client cũng dùng select() để theo dõi ĐỒNG THỜI 2 nguồn:
 *   - bàn phím (STDIN_FILENO): người dùng gõ dòng chữ cần gửi
 *   - socket: dữ liệu server gửi về (echo)
 * Nhờ vậy client không bị chặn ở scanf/fgets khi server gửi dữ liệu tới.
 *
 * Biên dịch: gcc -Wall -o client client.c -lcrypto
 * Chạy:      ./client 127.0.0.1 5500
 * Thoát:     gõ Ctrl+D (EOF) hoặc "quit"
 */

#include <arpa/inet.h>   /* inet_pton */
#include <ctype.h>       /* isalpha, isdigit */
#include <netinet/in.h>  /* struct sockaddr_in, htons */
#include <openssl/md5.h> /* MD5, MD5_Init, MD5_Update, MD5_Final */
#include <stdio.h>       /* printf, perror, fprintf */
#include <stdlib.h>      /* exit, atoi */
#include <string.h>      /* memset, strncmp */
#include <sys/select.h>  /* select, fd_set, FD_* */
#include <sys/socket.h>  /* socket, connect, send, recv */
#include <sys/stat.h>    /* stat, S_ISREG */
#include <sys/types.h>
#include <unistd.h> /* close, STDIN_FILENO */

#define BUF_SIZE 1024 /* kích thước bộ đệm gửi/nhận */
#define MAX_FILE_SIZE (10 * 1024 * 1024)
#define CHUNK_SIZE 8192

/**
 * @brief Xóa bỏ các ký tự xuống dòng ('\\r', '\\n') ở cuối chuỗi.
 *
 * Hàm duyệt lùi từ cuối chuỗi `s` và cắt bỏ các ký tự kết thúc dòng `\\r`
 * (Carriage Return) hoặc `\\n` (Line Feed) bằng cách gán ký tự kết thúc chuỗi
 * `\\0`.
 *
 * @param[in,out] s  Chuỗi ký tự cần cắt bỏ ký tự xuống dòng.
 *
 * @return Hàm không trả về giá trị (void). Chuỗi `s` được cập nhật tại chỗ.
 */
static void trim_line(char *s) {
  size_t n = strlen(s);
  while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == '\n')) {
    s[--n] = '\0';
  }
}

/**
 * @brief Lấy tên tệp tin gốc từ một đường dẫn tập tin.
 *
 * Hàm tìm kiếm vị trí ký tự '/' cuối cùng trong chuỗi `path`. Nếu tìm thấy dấu
 * gạch chéo, con trỏ trả về trỏ tới ký tự ngay sau dấu gạch chéo đó; ngược lại
 * nếu không có '/', toàn bộ chuỗi được xem là tên tệp tin.
 *
 * @param[in]  path  Đường dẫn tệp tin đầu vào.
 *
 * @return Con trỏ trỏ tới chuỗi chứa tên tệp tin (const char*).
 */
static const char *get_basename(const char *path) {
  const char *p = strrchr(path, '/');
  return p ? p + 1 : path;
}

/**
 * @brief Tính giá trị băm MD5 cho một khối dữ liệu và chuyển thành chuỗi thập
 * lục phân in hoa.
 *
 * Hàm gọi hàm `MD5()` của thư viện OpenSSL để tạo ra mã băm 16 byte nhị phân,
 * sau đó duyệt từng byte và định dạng thành 2 ký tự hexa viết hoa (0-9, A-F)
 * bằng `sprintf()`, thêm ký tự kết thúc chuỗi `\\0` ở vị trí 32.
 *
 * @param[in]  data  Con trỏ tới khối dữ liệu nhị phân cần tính băm MD5.
 * @param[in]  len   Độ dài theo byte của khối dữ liệu.
 * @param[out] out   Bộ đệm ký tự nhận chuỗi băm MD5 32 ký tự (yêu cầu kích
 * thước >= 33 byte).
 *
 * @return Hàm không trả về giá trị (void). Kết quả lưu vào bộ đệm `out`.
 */
static void calc_md5(const unsigned char *data, size_t len, char *out) {
  unsigned char digest[16];
  MD5(data, len, digest);
  for (int i = 0; i < 16; i++) {
    sprintf(out + (i * 2), "%02X", digest[i]);
  }
  out[32] = '\0';
}

/**
 * @brief Phân tách chuỗi băm MD5 thành 2 chuỗi riêng biệt gồm chữ cái và chữ
 * số.
 *
 * Duyệt qua 32 ký tự của chuỗi băm `md5`:
 *  - Ký tự là chữ cái (A-F): đưa vào chuỗi `letters`.
 *  - Ký tự là chữ số (0-9): đưa vào chuỗi `digits`.
 * Cả hai chuỗi đầu ra đều được kết thúc bằng ký tự `\\0`.
 *
 * @param[in]  md5      Chuỗi băm MD5 đầu vào (32 ký tự).
 * @param[out] letters  Bộ đệm nhận chuỗi chứa toàn bộ các chữ cái được tách ra.
 * @param[out] digits   Bộ đệm nhận chuỗi chứa toàn bộ các chữ số được tách ra.
 *
 * @return Hàm không trả về giá trị (void). Kết quả ghi trực tiếp vào `letters`
 * và `digits`.
 */
static void split_md5(const char *md5, char *letters, char *digits) {
  int l = 0, d = 0;
  for (int i = 0; md5[i]; i++) {
    if (isalpha((unsigned char)md5[i])) {
      letters[l++] = md5[i];
    } else {
      digits[d++] = md5[i];
    }
  }
  letters[l] = '\0';
  digits[d] = '\0';
}

/**
 * @brief Nhận một dòng dữ liệu từ socket TCP cho đến khi gặp ký tự xuống dòng
 * '\\n'.
 *
 * Đọc từng byte một từ socket `fd` bằng `recv()`. Quá trình đọc dừng lại khi:
 *  - Gặp ký tự xuống dòng `\\n`.
 *  - Đạt tới giới hạn bộ đệm `max_len - 1`.
 *  - Đối phương đóng kết nối (EOF) hoặc gặp lỗi mạng.
 * Chuỗi nhận được luôn được đảm bảo kết thúc bằng `\\0`.
 *
 * @param[in]  fd       File descriptor của socket TCP đang kết nối.
 * @param[out] buf      Bộ đệm nhận chuỗi ký tự.
 * @param[in]  max_len  Kích thước tối đa của bộ đệm `buf`.
 *
 * @return Số lượng byte đọc được vào bộ đệm (int):
 *         - `> 0`: Đọc thành công một dòng (bao gồm hoặc không bao gồm `\\n`).
 *         - `<= 0`: Socket bị đóng hoặc gặp lỗi khi đọc byte đầu tiên.
 */
static int recv_line(int fd, char *buf, size_t max_len) {
  size_t i = 0;
  while (i + 1 < max_len) {
    char c;
    if (recv(fd, &c, 1, 0) <= 0)
      break;
    buf[i++] = c;
    if (c == '\n')
      break;
  }
  buf[i] = '\0';
  return (int)i;
}

/**
 * @brief Xử lý Chế độ 1: Gửi xâu ký tự lên máy chủ và nhận kết quả phân tích.
 *
 * Cho phép người dùng nhập xâu ký tự liên tục từ bàn phím:
 *  - Đóng gói theo giao thức `STR <length>\\n<string>` và gửi sang server.
 *  - Đọc phản hồi từ máy chủ: nếu gặp thông báo lỗi (`Error...`), in ra màn
 * hình; nếu thành công, đọc 2 dòng gồm chuỗi chữ và chuỗi số.
 *  - Tự tính toán giá trị băm MD5 cục bộ tại client để so sánh đối chiếu
 * (Match/Mismatch).
 *  - Người dùng nhấn Enter khi xâu rỗng sẽ thoát khỏi chế độ và quay lại menu
 * chính.
 *
 * @param[in]  sock  File descriptor của socket đã kết nối tới máy chủ.
 *
 * @return Hàm không trả về giá trị (void).
 */
static void handle_mode_string(int sock) {
  char str[8192];
  while (1) {
    printf("Enter string: ");
    fflush(stdout);

    if (!fgets(str, sizeof(str), stdin)) {
      exit(0);
    }
    trim_line(str);

    if (strlen(str) == 0) {
      break;
    }

    char header[64];
    sprintf(header, "STR %zu\n", strlen(str));

    send(sock, header, strlen(header), 0);
    send(sock, str, strlen(str), 0);

    char line1[256];
    if (recv_line(sock, line1, sizeof(line1)) <= 0)
      exit(1);
    trim_line(line1);

    if (strncmp(line1, "Error", 5) == 0) {
      printf("%s\n", line1);
    } else {
      char line2[256];
      if (recv_line(sock, line2, sizeof(line2)) <= 0)
        exit(1);
      trim_line(line2);

      printf("Letters: %s\nDigits : %s\n", line1, line2);

      char local_md5[33], loc_l[33], loc_d[33];
      calc_md5((unsigned char *)str, strlen(str), local_md5);
      split_md5(local_md5, loc_l, loc_d);

      if (strcmp(line1, loc_l) == 0 && strcmp(line2, loc_d) == 0) {
        printf("Check  : Match\n");
      } else {
        printf("Check  : Mismatch\n");
      }
    }
  }
}

/**
 * @brief Xử lý Chế độ 2: Gửi nội dung tệp tin lên máy chủ và kiểm tra tính toàn
 * vẹn.
 *
 * Yêu cầu người dùng nhập đường dẫn tệp tin:
 *  - Kiểm tra tệp tin có tồn tại không bằng hàm `stat()`.
 *  - Kiểm tra tệp có phải là file thông thường (S_ISREG) hay không.
 *  - Kiểm tra kích thước tệp tin so với giới hạn `MAX_FILE_SIZE` (10MB).
 *  - Mở tệp, gửi tiêu đề `FILE <size> <filename>\\n`.
 *  - Đọc và gửi từng khối nhị phân 8KB (`CHUNK_SIZE`), đồng thời cập nhật ngữ
 * cảnh tính MD5 cục bộ.
 *  - Chờ nhận chuỗi băm MD5 phản hồi từ máy chủ và in kết quả kiểm tra đối
 * chiếu (Match/Mismatch).
 *
 * @param[in]  sock  File descriptor của socket đã kết nối tới máy chủ.
 *
 * @return Hàm không trả về giá trị (void).
 */
static void handle_mode_file(int sock) {
  char path[1024];
  printf("Enter file path: ");
  fflush(stdout);

  if (!fgets(path, sizeof(path), stdin)) {
    exit(0);
  }
  trim_line(path);

  struct stat st;
  if (stat(path, &st) != 0) {
    printf("Error: File not found: %s\n", path);
    return;
  }
  if (!S_ISREG(st.st_mode)) {
    printf("Error: Not a regular file: %s\n", path);
    return;
  }
  if (st.st_size >= MAX_FILE_SIZE) {
    printf("Error: File size exceeds 10MB: %s\n", path);
    return;
  }

  FILE *fp = fopen(path, "rb");
  if (!fp) {
    printf("Error: Cannot open file: %s\n", path);
    return;
  }

  const char *base_name = get_basename(path);
  char header[512];
  sprintf(header, "FILE %lld %s\n", (long long)st.st_size, base_name);
  send(sock, header, strlen(header), 0);

  MD5_CTX local_ctx;
  MD5_Init(&local_ctx);

  char chunk[CHUNK_SIZE];
  size_t sent = 0;
  while (sent < (size_t)st.st_size) {
    size_t n = fread(chunk, 1, sizeof(chunk), fp);
    if (n <= 0)
      break;

    MD5_Update(&local_ctx, chunk, n);
    send(sock, chunk, n, 0);
    sent += n;
  }
  fclose(fp);

  unsigned char digest[16];
  MD5_Final(digest, &local_ctx);
  char local_md5[33];
  for (int i = 0; i < 16; i++) {
    sprintf(local_md5 + (i * 2), "%02X", digest[i]);
  }
  local_md5[32] = '\0';

  char resp[256];
  if (recv_line(sock, resp, sizeof(resp)) <= 0)
    exit(1);
  trim_line(resp);

  if (strncmp(resp, "Error", 5) == 0) {
    printf("%s\n", resp);
  } else {
    printf("Sent %lld bytes of file '%s' to server.\n", (long long)st.st_size,
           base_name);
    printf("MD5: %s\n", resp);
    if (strcmp(resp, local_md5) == 0) {
      printf("Check: Match\n");
    } else {
      printf("Check: Mismatch\n");
    }
  }
}

/**
 * @brief Điểm khởi nhập chính của chương trình TCP Client.
 *
 * Kiểm tra các tham số dòng lệnh (IP máy chủ và số cổng), khởi tạo socket TCP,
 * thực hiện kết nối `connect()` tới máy chủ. Sau khi kết nối thành công, hiển
 * thị Menu tương tác cho người dùng chọn chức năng (1: Gửi chuỗi, 2: Gửi file,
 * 3: Thoát).
 *
 * @param[in] argc  Số lượng tham số dòng lệnh (yêu cầu argc = 3).
 * @param[in] argv  Mảng các chuỗi tham số (argv[1]: IP máy chủ, argv[2]: số
 * hiệu cổng).
 *
 * @return Mã kết thúc tiến trình (int):
 *         - `0` (EXIT_SUCCESS): Kết thúc chương trình bình thường khi chọn Exit
 * hoặc nhận EOF.
 *         - `1` (EXIT_FAILURE): Lỗi tham số đầu vào, sai định dạng IP hoặc
 * không thể kết nối tới server.
 */
int main(int argc, char *argv[]) {
  /* ---- 0. Kiểm tra tham số: cần IP và cổng của server ---- */
  if (argc != 3) {
    fprintf(stderr, "Usage: %s <server_ip> <port>\n", argv[0]);
    exit(EXIT_FAILURE);
  }

  int port = atoi(argv[2]);
  if (port <= 0 || port > 65535) {
    fprintf(stderr, "Invalid port number: %s\n", argv[2]);
    exit(EXIT_FAILURE);
  }

  /* ---- 1. Tạo socket TCP (IPv4, SOCK_STREAM) ---- */
  int sock = socket(AF_INET, SOCK_STREAM, 0);
  if (sock < 0) {
    perror("socket");
    exit(EXIT_FAILURE);
  }

  /* ---- 2. Điền địa chỉ server cần kết nối ---- */
  struct sockaddr_in serv_addr;
  memset(&serv_addr, 0, sizeof(serv_addr)); /* xóa struct về 0 */
  serv_addr.sin_family = AF_INET;           /* IPv4 */
  serv_addr.sin_port = htons(port); /* cổng, đổi sang network byte order */
  /* inet_pton: đổi chuỗi "a.b.c.d" sang dạng nhị phân; trả về 1 nếu hợp lệ */
  if (inet_pton(AF_INET, argv[1], &serv_addr.sin_addr) != 1) {
    fprintf(stderr, "Dia chi IP khong hop le: %s\n", argv[1]);
    close(sock);
    exit(EXIT_FAILURE);
  }

  /* ---- 3. connect(): thực hiện bắt tay 3 bước với server ---- */
  if (connect(sock, (struct sockaddr *)&serv_addr, sizeof(serv_addr)) < 0) {
    perror("connect");
    close(sock);
    exit(EXIT_FAILURE);
  }
  printf("Da ket noi toi %s:%s. Go chu roi Enter de gui (Ctrl+D de thoat)\n",
         argv[1], argv[2]);

  /* ---- 4. Vòng lặp: chờ đồng thời bàn phím và socket ---- */
  char choice[256];
  while (1) {
    printf("MENU\n-----------------------------------\n1. Send any string\n2. "
           "Send file content\n3. Exit\nYour choice: ");
    fflush(stdout);

    if (!fgets(choice, sizeof(choice), stdin)) {
      break;
    }
    trim_line(choice);

    if (strcmp(choice, "1") == 0) {
      handle_mode_string(sock);
    } else if (strcmp(choice, "2") == 0) {
      handle_mode_file(sock);
    } else if (strcmp(choice, "3") == 0) {
      printf("Connection closed. Goodbye!\n");
      break;
    } else {
      printf("Invalid choice. Please choose 1, 2, or 3.\n");
    }
  }

  /* ---- 5. Đóng socket, gửi FIN cho server ---- */
  close(sock);
  return 0;
}

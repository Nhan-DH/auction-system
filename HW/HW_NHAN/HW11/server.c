/*
 * select_server.c - TCP echo server đa client dùng select() (I/O Multiplexing)
 *
 * Ý tưởng: chỉ 1 tiến trình, 1 luồng nhưng phục vụ được nhiều client cùng lúc.
 * Thay vì blocking ở accept() hoặc recv() của 1 socket, ta nhờ kernel theo dõi
 * TẬP HỢP nhiều socket bằng select(); khi có ít nhất 1 socket "sẵn sàng"
 * (có kết nối mới / có dữ liệu để đọc / client đóng) select() mới trả về.
 *
 * Chạy: ./server 5500 [IdleSec] (mặc định 180 giây)
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <ctype.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <signal.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <openssl/evp.h>

#define CHUNK 8192               // mỗi lần nhận recv() nhận tối đa 8192 byte
#define LIMIT (10 * 1024 * 1024) // file tối đa 10 MiB
#define HEADER_MAX 512           // Header tối đa 512 byte
#define STRING_MAX 4096          // payload chuỗi tối đa 4096 byte

/* =========================================================================
 * Step 1: trạng thái kết nối của từng client
 * state = 0: cho header; 1: nhan chuoi; 2: nhan file.
 * TCP truyen theo dong byte nen can ghep du lieu qua nhieu lan recv().
 * ========================================================================= */
typedef struct
{
    int fd, port, state, closing, text_file; // fd : File descriptor của socket Client
    char ip[INET_ADDRSTRLEN];                // mảng ký tự lưu địa chỉ IPv4
    char header[HEADER_MAX], text[STRING_MAX + 1], path[1024];
    size_t header_len, want, received;
    FILE *file;
    EVP_MD_CTX *md5;
    char *out;
    size_t out_len, out_sent;
} Client;
static Client *clients[FD_SETSIZE];

// dùng ioctl(FIONBIO) để chuyển socket sang non-blocking.
// mode = 1: bật non-blocking. Trả về 1 nếu thành công, 0 nếu lỗi.
static int nonblock(int fd)
{
    int mode = 1;
    return ioctl(fd, FIONBIO, &mode) == 0;
}

// chuyển mã MD5 sang chuỗi 32 ký tự HEX
static void md5_hex(EVP_MD_CTX *ctx, char hex[33])
{
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int n = 0;
    EVP_DigestFinal_ex(ctx, digest, &n); // hàm của thư viện OpenSSL
    for (unsigned int i = 0; i < n; i++)
        sprintf(hex + 2 * i, "%02X", digest[i]);
    hex[32] = 0;
}

// thêm dữ liệu vào hàng đợi gửi cho client, và gửi khi select() báo có thể wr
static int queue(Client *c, const char *s)
{
    size_t n = strlen(s);
    if (c->out_sent == c->out_len)
    {
        free(c->out);
        c->out = NULL;
        c->out_len = c->out_sent = 0;
    }
    if (n > 1048576 || c->out_len > 1048576 - n)
        return -1;
    char *p = realloc(c->out, c->out_len + n);
    if (!p)
        return -1;
    c->out = p;
    memcpy(p + c->out_len, s, n);
    c->out_len += n;
    return 0;
}

// tạo thông báo lỗi cho client hoặc đóng kết nối
//  close_after = 1: đóng kết nối sau khi gửi lỗi.
// close_after = 0: giữ kết nối để nhận yêu cầu tiếp theo.
static int error_reply(Client *c, const char *why, int close_after)
{
    char msg[256];
    snprintf(msg, sizeof(msg), "Error: %s\n", why);
    if (queue(c, msg) < 0)
        return -1;
    if (close_after)
        c->closing = 1; // Danh dau dong sau khi gui het phan hoi
    return 0;
}

// rêset trạng thái cảu client để nhận yêu cầu tiếp , vẫn giữ kết nối
// đóng file, giải phóng bộ nhớ, giải phóng context MD5
static void reset_request(Client *c)
{
    c->state = 0;
    c->header_len = c->want = c->received = 0;
    if (c->file)
    {
        fclose(c->file);
        c->file = NULL;
    }
    if (c->md5)
    {
        EVP_MD_CTX_free(c->md5);
        c->md5 = NULL;
    }
}

// Đống kết nối với client, giải phóng bộ nhớ , xóa khỏi mảng clients đang theo dõi

static void close_client(int fd)
{
    Client *c = clients[fd];
    if (!c)
        return;
    printf("[%s:%d] Client disconnected.\n", c->ip, c->port);
    reset_request(c);
    free(c->out);
    close(fd);
    free(c);
    clients[fd] = NULL;
}

// hàm xử lí chuổi khi đã nhận đủ dữ liệu
// 1. kiển tra chuổi có phải chữ cái và số
// 2. Nếu có ký tự không hợp lệ thì gửi thông báo lỗi về Client.
// 3. Nếu hợp lệ thì sử dụng hàm EVP_DigestUpdate() để tính MD5 của chuỗi.
// 4. Tách kết quả MD5 thành hai phần: chữ cái và chữ số.
// 5. Đưa hai chuỗi kết quả vào bộ đệm để gửi về Client.

// Trả về 0 nếu success , về -1 nếu lỗi
static int finish_string(Client *c)
{
    c->text[c->want] = 0; // thêm ký tự null để

    printf("[%s:%d] Received string: \"%s\"\n", c->ip, c->port, c->text);
    for (size_t i = 0; i < c->want; ++i)
    {
        unsigned char x = (unsigned char)c->text[i];
        if (!((x >= 'A' && x <= 'Z') || (x >= 'a' && x <= 'z') || (x >= '0' && x <= '9')))
        {
            puts("Error: String contains non-alphanumeric characters");
            reset_request(c); // Đặt lại trạng thái cho client để nhận yêu cầu tiếp theo
            return error_reply(c, "String contains non-alphanumeric characters", 0);
        }
    }
    // EVP_DigestInit_ex(): khởi tạo thuật toán MD5.
    // EVP_DigestUpdate(): đưa dữ liệu chuỗi vào quá trình tính MD5.
    // Các hàm OpenSSL trả về 1 khi thực hiện thành công.
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    if (!ctx || EVP_DigestInit_ex(ctx, EVP_md5(), NULL) != 1 ||
        EVP_DigestUpdate(ctx, c->text, c->want) != 1)
    {
        EVP_MD_CTX_free(ctx);
        return -1;
    }

    // Lấy kết quả MD5 và chuyển thành chuỗi HEX in hoa.
    char hex[33], letters[34] = {0}, digits[34] = {0};
    md5_hex(ctx, hex);
    EVP_MD_CTX_free(ctx);
    size_t a = 0, b = 0;
    for (int i = 0; i < 32; ++i)
        if (isalpha((unsigned char)hex[i]))
            letters[a++] = hex[i];
        else
            digits[b++] = hex[i];

    printf("MD5: %s\nLetters: %s\nDigits: %s\n", hex, letters, digits);
    strcat(letters, "\n");
    strcat(digits, "\n");
    if (queue(c, letters) < 0 || queue(c, digits) < 0)
        return -1;
    reset_request(c);
    return 0;
}

// Hoàn tất quá trình nhận file từ Client
// 1. Tính toán MD5 của file đã nhận.
// 2. Gửi kết quả MD5 về client.
// 3. Đặt lại trạng thái của client để nhận yêu cầu tiếp theo.
// Trả về 0 nếu thành công, -1 nếu có lỗi.
static int finish_file(Client *c)
{
    char hex[33], response[34];
    md5_hex(c->md5, hex);
    if (c->text_file)
        puts("\n---------------- END CONTENT ----------------");
    printf("Saved at: %s\nFile size: %zu bytes\nMD5: %s\n", c->path, c->want, hex);
    snprintf(response, sizeof(response), "%s\n", hex);
    if (queue(c, response) < 0)
        return -1;
    reset_request(c);
    return 0;
}

// phân tích header của client để xác định và chuỗi hay gửi file.
// Tham số c: Con trỏ lưu thông tin và trạng thái của Client.
// Trả về 0 nếu thành công, -1 nếu có lỗi.
static int parse_header(Client *c)
{
    c->header[c->header_len] = 0; // Thêm ký tự kết thúc chuỗi và lấy vị trí bắt đầu header.
    char *h = c->header;
    // Bỏ qua ký tự \r ở đầu và các dòng trống
    while (*h == '\r')
        ++h;
    if (!*h)
    {
        c->header_len = 0;
        return 0;
    } /* bo qua dong trong */

    if (!strncmp(h, "STR ", 4))
    {
        char *end;
        errno = 0;
        unsigned long length = strtoul(h + 4, &end, 10);
        // Kiểm tra độ dài chuỗi có hợp lệ và vượt giới hạn hay không
        if (errno || end == h + 4 || *end || !length || length > STRING_MAX || h[4] == '-')
            return error_reply(c, "Invalid STR header", 1);
        c->want = length;
        c->received = 0;
        c->state = 1; // chuyển sang trạng thái nhận chuỗi
    }
    else if (!strncmp(h, "FILE ", 5))
    {
        char *end;
        errno = 0;
        unsigned long length = strtoul(h + 5, &end, 10); // Lấy kích thước file từ header
        if (errno || end == h + 5 || *end != ' ' || h[5] == '-')
            return error_reply(c, "Invalid FILE header", 1);
        if (length >= LIMIT)
            return error_reply(c, "File size must be less than 10MB", 1);
        const char *name = end + 1;
        // Lấy tên file và kiểm tra các ký tự không hợp lệ
        if (!*name || strchr(name, '/') || strchr(name, '\\') ||
            !strcmp(name, ".") || !strcmp(name, ".."))
        {
            return error_reply(c, "Invalid filename", 1);
        }
        for (const char *p = name; *p; ++p)
        {
            // Chỉ cho phép chữ, số, dấu chấm, gạch ngang và gạch dưới
            if (!isalnum((unsigned char)*p) && *p != '.' && *p != '-' && *p != '_')
                return error_reply(c, "Invalid filename", 1);
        }
        // Tạo đường dẫn lưu file theo IP, cổng và tên file của Client
        int n = snprintf(c->path, sizeof(c->path), "received_files/%s_%d_%s", c->ip, c->port, name);
        if (n < 0 || (size_t)n >= sizeof(c->path))
            return error_reply(c, "Filename too long", 1);
        c->file = fopen(c->path, "wb");
        c->md5 = EVP_MD_CTX_new();
        if (!c->file || !c->md5 || EVP_DigestInit_ex(c->md5, EVP_md5(), NULL) != 1)
            return -1;
        c->want = length;
        c->received = 0;
        c->state = 2; // chuyển sang trạng thái nhận file
        size_t namelen = strlen(name);
        // Kiểm tra đuôi .txt hoặc .c để quyết định có in nội dung file
        c->text_file = (namelen >= 4 && !strcmp(name + namelen - 4, ".txt")) ||
                       (namelen >= 2 && !strcmp(name + namelen - 2, ".c"));
        printf("[%s:%d] Received file: \"%s\"\n", c->ip, c->port, name);
        if (c->text_file)
            puts("---------------- FILE CONTENT ----------------");
    }
    else
        return error_reply(c, "Unknown command", 1);
    c->header_len = 0; // đặt lai header_len để nhận header tiếp theo
    if (c->state == 2 && c->want == 0)
        return finish_file(c); // nếu rỗng dưungf luôn
    return 0;
}

// Xử lý dữ liệu nhận được từ Client qua TCP.
// Dựa vào state để xác định đang nhận header, chuỗi hay file.
// do TCP truyền theo dòng byte nên dữ liệu có thể đến nhiều lần.
// c: Lưu trạng thái Client đang xử lý.
// buf: Chứa dữ liệu vừa nhận từ TCP.
// n: Số byte dữ liệu trong buf.
// Cập nhật header, trạng thái và số byte đã nhận của Client.
// Nếu nhận chuỗi: lưu vào c->text.
// Nếu nhận file: ghi dữ liệu xuống file và cập nhật MD5
// Trả về 0 nếu xử lý thành công, -1 nếu có lỗi nội bộ.
static int consume(Client *c, const unsigned char *buf, size_t n)
{
    size_t pos = 0; // đọc từ vị trí đầu tiên trong bộ đệm
    while (pos < n && !c->closing)
    {
        if (c->state == 0)
        { // state = 0 là vẫn đang nhận header
            unsigned char ch = buf[pos++];
            if (ch == '\n')
            {
                // nếu header kết thúc bằng \r thì bỏ
                if (c->header_len && c->header[c->header_len - 1] == '\r')
                    c->header_len--;
                if (parse_header(c) < 0)
                    return -1;
            }
            else
            {
                // kiểm tra len header
                if (c->header_len >= HEADER_MAX - 1)
                    return error_reply(c, "Header too long", 1);
                // Lưu byte hiện tại vào header và tăng độ dài đã nhận.
                c->header[c->header_len++] = (char)ch;
            }
        }
        else
        {
            // số byte còn thiếu để hoàn thành yêu cầu
            size_t take = c->want - c->received;
            // Không xử lý nhiều hơn số byte còn lại trong buf
            if (take > n - pos)
                take = n - pos;

            if (c->state == 1)
                memcpy(c->text + c->received, buf + pos, take);
            else
            {
                if (fwrite(buf + pos, 1, take, c->file) != take ||
                    EVP_DigestUpdate(c->md5, buf + pos, take) != 1)
                    return -1;
                if (c->text_file)
                    fwrite(buf + pos, 1, take, stdout);
            }
            // Tăng vị trí đã xử lý trong bộ đệm hiện tại và số byte đã nhận của client
            pos += take;
            c->received += take;
            // received bằng want dừng
            if (c->received == c->want)
            {
                if ((c->state == 1 ? finish_string(c) : finish_file(c)) < 0)
                    return -1;
            }
        }
    }
    return 0;
}

// Đọc dữ liệu từ socket của Client.
// vào là c lưu trạng thái client đang xxửlis
// Đọc dữ liệu từ socket và chuyển cho consume() xử lý.
// Cập nhật trạng thái Client thông qua consume().
// Trả về 0 nếu xử lý xong dữ liệu hiện có hoặc cần chờ thêm.
// Trả về -1 nếu Client ngắt kết nối hoặc xảy ra lỗi.
static int read_client(Client *c)
{
    unsigned char buf[CHUNK];
    while (1)
    {
        // recv() nhận dữ liệu từ socket c->fd và lưu vào buf
        // sizeof(buf): số byte tối đa có thể nhận trong một lần
        // Tham số 0: sử dụng chế độ nhận dữ liệu thông thường
        ssize_t n = recv(c->fd, buf, sizeof(buf), 0);
        if (n > 0)
        {
            if (consume(c, buf, (size_t)n) < 0)
                return -1;
            // client đóng thì dừng đọc
            if (c->closing)
                return 0;
        }
        else if (n == 0)
            return -1;
        // EINTR: recv() bị gián đoạn bởi tín hiệu (signal).
        else if (errno == EINTR)
            continue;
        // EAGAIN: Socket non-blocking hiện chưa có dữ liệu để đọc.
        // EWOULDBLOCK: Thao tác đọc sẽ phải chờ nếu tiếp tục thực hiện.
        else if (errno == EAGAIN || errno == EWOULDBLOCK)
            return 0;
        else
            return -1;
    }
}
// gửi dữ liệu phản hồi từ Server về Client.
//  vào là c lưu trạng thái client đang xử lí
//  Gửi dữ liệu trong c->out qua socket bằng send().
//  Cập nhật số byte đã gửi trong c->out_sent.
// Trả về 0 nếu thành công hoặc cần chờ gửi tiếp.
//  Trả về -1 nếu có lỗi hoặc cần đóng kết nối.
static int write_client(Client *c)
{
    while (c->out_sent < c->out_len)
    {
        // send() gửi dữ liệu từ Server đến Client.
        // c->out + c->out_sent: vị trí bắt đầu phần chưa gửi.
        // c->out_len - c->out_sent: số byte còn phải gửi.
        // MSG_NOSIGNAL: tránh tín hiệu SIGPIPE khi phía nhận đã đóng.
        ssize_t n = send(c->fd, c->out + c->out_sent, c->out_len - c->out_sent, MSG_NOSIGNAL);
        if (n > 0)
            c->out_sent += (size_t)n; // nếu gửi ok, cộng số byte vừa gửi vào out_sent

        else if (n < 0 && errno == EINTR)
            continue;
        else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return 0;
        else
            return -1;
    }
    free(c->out);                 // giải phóng vùng nhớ
    c->out = NULL;                // đặt con trỏ về null để không trỏ vào vùng nhớ đã giải phóng
    c->out_len = c->out_sent = 0; // Đặt lại các bộ đếm để chuẩn bị cho phản hồi tiếp theo
    return c->closing ? -1 : 0;   // nếu đóng trả về -1 , đừng luôn
}

/* ---- 0. kiểm tra tham số cổng và IdleSec (tùy chọn) ---- */
int main(int argc, char **argv)
{
    if (argc != 2 && argc != 3)
    {
        fprintf(stderr, "Usage: %s <PortNumber> [IdleSec]\n", argv[0]);
        return 1;
    }
    char *end;
    errno = 0;
    long port = strtol(argv[1], &end, 10); // Chuyển số cổng từ chuỗi sang số nguyên hệ thập phân
    if (errno || *end || port < 1 || port > 65535)
    {
        fprintf(stderr, "Error: Invalid port\n");
        return 1;
    }
    // IdleSec hợp lệ 1..3600; nếu không nhập thì mặc định 180 giây.
    long idle_sec = 180;
    if (argc == 3)
    {
        errno = 0;
        idle_sec = strtol(argv[2], &end, 10);
        if (errno || *end || idle_sec < 1 || idle_sec > 3600)
        {
            fprintf(stderr, "Error: Invalid IdleSec (must be 1 - 3600)\n");
            return 1;
        }
    }
    // Bỏ qua SIGPIPE để send() không làm Server kết thúc
    // khi Client đóng kết nối bất ngờ.
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stdout, NULL, _IONBF, 0); // Tắt bộ đệm stdout để thông báo được in ra ngay.

    /* ---- Bước 1: Tạo socket lắng nghe ---- */

    // socket(): Tạo socket TCP sử dụng địa chỉ IPv4.
    // AF_INET: IPv4; SOCK_STREAM: TCP; 0: giao thức mặc định.
    // Thành công trả về fd >= 0, thất bại trả về -1.
    int listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0)
    {
        perror("socket");
        return 1;
    }

    /* ---- Bước 1.1: bật non-blocking bằng ioctl TRƯỚC khi bind() ---- */
    if (!nonblock(listen_fd))
    {
        perror("ioctl(FIONBIO)");
        close(listen_fd);
        return 1;
    }

    /* ---- Bước 2 : Bật  SO_REUSEADDR ---- */

    // Cho phép tái sử dụng địa chỉ cục bộ trong các trường hợp
    // hệ điều hành cho phép, giúp khởi động lại Server thuận tiện hơn.
    int opt = 1;
    setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    /* ---- Bước 3. Chuẩn bị địa chỉ server ---- */
    struct sockaddr_in serv_addr;             // serv_addr lưu địa chỉ IP và cổng mà Server sử dụng
    memset(&serv_addr, 0, sizeof(serv_addr)); // Khởi tạo toàn bộ cấu trúc địa chỉ về 0
    // INADDR_ANY: Lắng nghe trên tất cả địa chỉ IPv4 cục bộ
    // htonl(): Chuyển số 32-bit sang thứ tự byte mạng
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    serv_addr.sin_port = htons((uint16_t)port); // htons(): Chuyển số cổng 16-bit sang thứ tự byte mạng

    /* ---- 4. bind(): gắn socket với địa chỉ IP + cổng ---- */
    if (bind(listen_fd, (struct sockaddr *)&serv_addr, sizeof(serv_addr)) < 0)
    {
        perror("bind");
        close(listen_fd);
        return 1;
    }

    /* ---- 5. listen(): chuyển socket sang trạng thái lắng nghe ----
      kernel tự hoàn tất bắt tay 3 bước và xếp kết nối vào hàng đợi*/
    // listen(): Chuyển socket sang chế độ lắng nghe TCP.
    // 256 là giá trị backlog yêu cầu cho hàng đợi kết nối.
    // listen_fd đã được chuyển sang non-blocking bằng ioctl trước bind().
    if (listen(listen_fd, 256) < 0)
    {
        perror("listen");
        close(listen_fd);
        return 1;
    }
    // select() sử dụng fd_set nên fd phải nhỏ hơn FD_SETSIZE
    if (listen_fd >= FD_SETSIZE)
    {
        close(listen_fd);
        return 1;
    }
    // Tạo thư mục để lưu các file nhận từ Client
    mkdir("received_files", 0755);
    printf("TCP server started at port %ld. Waiting for clients...\n", port);

    /* ---- 6. Chuẩn bị dữ liệu cho select() ----
     * client[]  : mảng lưu các socket của client đang kết nối; -1 nghĩa là ô trống.
     * maxfd     : giá trị fd lớn nhất đang theo dõi (select cần maxfd + 1).
     * allset    : tập "gốc" chứa mọi fd cần theo dõi (không bị select sửa).
     * rset      : bản sao của allset đưa vào select, vì select SẼ GHI ĐÈ tập này
     *             (chỉ giữ lại các fd sẵn sàng) => mỗi vòng lặp phải copy lại từ allset.
     * wset      : tập theo dõi những client đang có dữ liệu cần gửi. */
    int client[FD_SETSIZE];
    for (int i = 0; i < FD_SETSIZE; ++i)
        client[i] = -1;

    // allset la tap goc; rset va wset la tap giao cho select().
    fd_set allset, rset, wset;
    FD_ZERO(&allset);
    FD_SET(listen_fd, &allset);
    int maxfd = listen_fd, maxi = -1;

    /* ----Vòng lặp chính của server ---- */
    while (1)
    {
        rset = allset; // Sao chép tập socket đọc vì select() sẽ thay đổi tập được truyền vào
        FD_ZERO(&wset);

        // Chỉ theo dõi ghi khi Client còn dữ liệu chưa gửi hết
        for (int i = 0; i <= maxi; ++i)
        {
            int fd = client[i];
            if (fd < 0)
                continue;
            Client *c = clients[fd];
            if (c && c->out_sent < c->out_len)
                FD_SET(fd, &wset);
            if (c && c->closing)
                FD_CLR(fd, &rset); // Không tiếp tục nhận dữ liệu từ Client đang chờ đóng
        }
        // maxfd + 1: Phạm vi fd cần kiểm tra.
        // rset: Theo dõi đọc; wset: Theo dõi ghi.
        //  đặt lại timeval MỖI vòng để tính thời gian rảnh từ sự kiện gần nhất.
        // Khi select hết IdleSec giây mà không có sự kiện, server kết thúc bình thường.
        struct timeval timeout;
        timeout.tv_sec = idle_sec;
        timeout.tv_usec = 0;
        int nready = select(maxfd + 1, &rset, &wset, NULL, &timeout);
        if (nready < 0)
        {
            if (errno == EINTR)
                continue; // EINTR: select() bị ngắt bởi tín hiệu nên thử lại
            perror("select");
            break;
        }
        if (nready == 0)
        {
            // Không có socket nào sẵn sàng trong IdleSec giây.
            // Các client và listen_fd được đóng tại phần dọn dẹp cuối main().
            puts("Server idle timeout.");
            break;
        }

        /* ---- Chấp nhận kết nối mới ----*/
        // FD_ISSET(): Kiểm tra listening socket có kết nối đang chờ không
        if (FD_ISSET(listen_fd, &rset))
        {
            // Nhận lần lượt các kết nối đang chờ.
            while (1)
            {
                struct sockaddr_in cli_addr;
                socklen_t cli_len = sizeof(cli_addr);
                /* accept(): lấy 1 kết nối đã hoàn tất khỏi hàng đợi, tạo socket mới conn_fd
                 * dành riêng cho client này. */
                int conn_fd = accept(listen_fd, (struct sockaddr *)&cli_addr, &cli_len);
                if (conn_fd < 0)
                {
                    if (errno == EINTR)
                        continue;
                    if (errno != EAGAIN && errno != EWOULDBLOCK)
                        perror("accept");
                    break;
                }
                // socket accept() trả về cũng phải dùng ioctl(FIONBIO)
                if (conn_fd >= FD_SETSIZE || !nonblock(conn_fd))
                {
                    close(conn_fd);
                    continue;
                }
                // Tìm vị trí trống để lưu socket của Client
                int i;
                for (i = 0; i < FD_SETSIZE; i++)
                    if (client[i] < 0)
                        break;
                if (i == FD_SETSIZE)
                {
                    close(conn_fd);
                    continue;
                }

                // Cấp phát và khởi tạo thông tin cho Client mới
                Client *c = calloc(1, sizeof(*c));
                if (!c)
                {
                    close(conn_fd);
                    continue;
                }
                c->fd = conn_fd;

                // Lấy địa chỉ IP và số cổng của Client
                inet_ntop(AF_INET, &cli_addr.sin_addr, c->ip, sizeof(c->ip));
                c->port = ntohs(cli_addr.sin_port);
                // Lưu Client và thêm socket vào tập theo dõi đọc
                clients[conn_fd] = c;
                client[i] = conn_fd;
                FD_SET(conn_fd, &allset);
                // Cập nhật fd và chỉ số mảng lớn nhất
                if (conn_fd > maxfd)
                    maxfd = conn_fd;
                if (i > maxi)
                    maxi = i;
                printf("[%s:%d] Client connected.\n", c->ip, c->port);
            }
        }

        /* ----  Duyệt các client xem socket nào có dữ liệu ---- */
        for (int i = 0; i <= maxi; ++i)
        {
            int fd = client[i];
            if (fd < 0)
                continue;
            Client *c = clients[fd];
            int remove = 0; // remove = 1 nếu Client cần được đóng và loại bỏ

            // recv() lấy dữ liệu hiện có. Nếu header/file chưa đủ, đợi vòng sau.
            if (FD_ISSET(fd, &rset) && read_client(c) < 0)
                remove = 1;
            // send() chỉ thực hiện khi select thông báo socket có thể ghi.
            if (!remove && FD_ISSET(fd, &wset) && write_client(c) < 0)
                remove = 1;
            // Đóng kết nối khi đã gửi hết phản hồi và có yêu cầu đóng
            if (!remove && c->closing && c->out_sent == c->out_len)
                remove = 1;
            if (remove)
            {
                // Giải phóng Client và loại socket khỏi danh sách
                close_client(fd);
                FD_CLR(fd, &allset);
                client[i] = -1;
            }
        }
    }

    /* ---- 8. Dọn dẹp socket trước khi kết thúc ---- */
    for (int i = 0; i <= maxi; i++)
        if (client[i] >= 0)
        {
            FD_CLR(client[i], &allset);
            close_client(client[i]);
        }
    FD_CLR(listen_fd, &allset);
    close(listen_fd);
    return 0;
}

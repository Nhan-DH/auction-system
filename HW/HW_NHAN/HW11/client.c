/*
 * client.c - TCP client gửi chuỗi và file tới server dùng select()
 *
 * Client hiển thị menu cho người dùng chọn gửi chuỗi hoặc gửi file.
 * Sau khi nhận phản hồi từ server, client tự tính MD5 để đối chiếu.
 *
 * Biên dịch: make
 * Chạy:      ./client 127.0.0.1 5500
 * Thoát:     chọn 3 hoặc Ctrl+D (EOF)
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <arpa/inet.h>
#include <openssl/evp.h>
#define CHUNK 8192 // mỗi lần nhận send() tối đa 8192 byte
#define LIMIT (10 * 1024 * 1024)

/* ---- 0. Hàm gửi đủ số byte qua TCP ----
 * send() trả về số byte thực sự gửi, có thể nhỏ hơn số byte yêu cầu.
 * Vì vậy cần lặp cho tới khi gửi hết hoặc gặp lỗi. */

static int send_all(int fd, const void *data, size_t n) {
    const unsigned char *p = data; // p trỏ đến vị trí bắt đầu của dữ liệu cần gửi
    // send(): Gửi tối đa n byte từ p qua socket fd
    // MSG_NOSIGNAL: Tránh tín hiệu SIGPIPE nếu kết nối bị đóng
    while (n) {
        ssize_t k = send(fd, p, n, MSG_NOSIGNAL);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return -1;
        // Dịch con trỏ đến phần dữ liệu chưa gửi
        // Giảm n theo số byte đã gửi thành công
        p += k; n -= (size_t)k;
    }
    return 0;
}

/* ---- 1. Nhận một dòng phản hồi từ server ----
 * recv() đọc từng byte tới ký tự '\n'; trả về -1 khi mất kết nối/lỗi.
 * Ký tự '\0' được thêm cuối chuỗi để in và so sánh. */
//   fd  : Socket đã kết nối với Server.
//   out : Mảng ký tự để lưu dữ liệu nhận được từ Server.
//   cap : Kích thước tối đa của mảng out
static int recv_line(int fd, char *out, size_t cap) {
    size_t n = 0;
    while (n + 1 < cap) {
        char ch;
        ssize_t k = recv(fd, &ch, 1, 0);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return -1;
        if (ch == '\n') { out[n] = 0; return 0; }  // Gặp '\n' là nhận đủ một dòng phản hồi
        out[n++] = ch; // Lưu ký tự vào out tại vị trí n, sau đó tăng n
    }
    return -1;
}

/* ---- 2. Chuyển mã MD5 sang chuỗi 32 ký tự HEX in hoa ----
 * EVP_DigestFinal_ex: lấy mã băm nhị phân; %02X: in mỗi byte thành 2 ký tự. */
static void md5_hex(EVP_MD_CTX *ctx, char hex[33]) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int n = 0;
    EVP_DigestFinal_ex(ctx, digest, &n);
    for (unsigned int i = 0; i < n; ++i) sprintf(hex + i*2, "%02X", digest[i]);
    hex[32] = 0;
}

/* ---- 3. Chức năng gửi chuỗi (Send any string) ----
 * Nhập chuỗi, gửi header "STR <length>\n" rồi gửi nội dung.
 * Nhận 2 dòng Letters/Digits và tự tính MD5 để kiểm tra Match/Mismatch.
 * Nhấn Enter khi chuỗi rỗng để quay lại menu, giữ nguyên kết nối TCP. */
//   fd: Socket TCP đã kết nối với Server.
//   text: Chuỗi do người dùng nhập từ bàn phím.
//   Nhập chuỗi -> gửi STR -> nhận phản hồi -> tính MD5 -> so sánh.
//   Nếu nhập chuỗi rỗng thì quay lại menu.
static void send_string(int fd) {
    char text[4098], header[64], letters[128], digits[128];
    while (1) {
        printf("Enter string: "); fflush(stdout);
        if (!fgets(text, sizeof(text), stdin)) return;
        // độ dài chuỗi n, loại bỏ ký tự '\n' ở cuối nếu có
        size_t n = strlen(text);
        if (n && text[n-1] == '\n') text[--n] = 0;
        else if (n >= sizeof(text) - 1) {
            int ch; while ((ch = getchar()) != '\n' && ch != EOF) {}
            puts("Error: String too long"); continue;
        }
        // Người dùng chỉ nhấn Enter thì quay lại menu
        if (!n) return;

        // Tạo header theo giao thức: STR <length>\n.
        snprintf(header, sizeof(header), "STR %zu\n", n);
        // Gửi header và nội dung chuỗi đến Server.
        // Sau đó nhận dòng phản hồi letter đầu tiên.
        // Nếu truyền nhận thất bại thì báo mất kết nối.
        if (send_all(fd, header, strlen(header)) < 0 || send_all(fd, text, n) < 0 ||
            recv_line(fd, letters, sizeof(letters)) < 0) 
            { 
                puts("Error: Connection lost"); return; 
            }
        if (!strncmp(letters, "Error", 5)) 
        { 
                puts(letters); continue; 
            }
        if (recv_line(fd, digits, sizeof(digits)) < 0) 
        { 
            puts("Error: Connection lost"); return; }

        // Tạo ngữ cảnh MD5 và tính MD5 của chuỗi vừa gửi
        EVP_MD_CTX *ctx = EVP_MD_CTX_new();
        EVP_DigestInit_ex(ctx, EVP_md5(), NULL);
        EVP_DigestUpdate(ctx, text, n);
        // hex: Lưu mã MD5 gồm 32 ký tự HEX.
        // a: Lưu các chữ cái A-F trong mã MD5.
        // b: Lưu các chữ số 0-9 trong mã MD5.
        char hex[33], a[33] = {0}, b[33] = {0};
        md5_hex(ctx, hex); EVP_MD_CTX_free(ctx);
        int ia = 0, ib = 0;
        for (int i = 0; i < 32; ++i)
            if (hex[i] >= 'A' && hex[i] <= 'F') a[ia++] = hex[i];
            else b[ib++] = hex[i];
        printf("Letters: %s\nDigits : %s\nCheck: %s\n", letters, digits,
               !strcmp(a, letters) && !strcmp(b, digits) ? "Match" : "Mismatch");
    }
}

/* ---- 4. Chức năng gửi file (Send file content) ----
 * stat() kiểm tra file tồn tại, là file thường và kích thước < 10MB.
 * fopen()/fread(): mở và đọc từng khối 8KB để gửi qua TCP.
 * EVP_DigestUpdate(): cập nhật MD5 theo từng khối đã đọc.
 * Nhận MD5 của server và so sánh với MD5 tính tại client. */
//   fd   : Socket TCP đã kết nối với Server.
//   path : Đường dẫn file do người dùng nhập từ bàn phím.
// Output
//   Gửi header FILE và toàn bộ nội dung file đến Server.
//   Nhận mã MD5 từ Server và so sánh với MD5 tự tính.
//   In kết quả Match nếu trùng, Mismatch nếu khác.
//   Hàm không trả về giá trị (void).
// Cách xử lý
//   Nhập đường dẫn -> kiểm tra file -> mở file -> gửi dữ liệu.
//   Tính MD5 theo từng khối -> nhận MD5 từ Server -> so sánh.
static void send_file(int fd) {
    // path: Đường dẫn file cần gửi.
    // header: Lưu header FILE gồm kích thước và tên file.
    // reply: Lưu kết quả MD5 do Server trả về.
    char path[2048], header[2300], reply[128];
    printf("Enter file path: "); fflush(stdout);

    if (!fgets(path, sizeof(path), stdin)) return;
    path[strcspn(path, "\n")] = 0;
    // Xóa ký tự xuống dòng '\n' ở cuối đường dẫn
    if (!*path) { puts("Empty path, returning to menu."); return; }
    /* ---- Step 1: Kiểm tra file trước khi gửi ---- */

    // st: Cấu trúc lưu thông tin file như kích thước và loại file
    struct stat st;
    if (stat(path, &st) != 0) {
         printf("Error: File '%s' not found.\n", path); return; }
    if (!S_ISREG(st.st_mode)) { 
        puts("Error: Not a regular file"); return; }
    if (st.st_size >= LIMIT) { 
        puts("Error: File size must be less than 10MB"); return; }

     /* ---- Step 2: Mở file và lấy tên file ---- */

    // fopen(): Mở file ở chế độ đọc nhị phân "rb".
    // fp: Con trỏ dùng để đọc dữ liệu từ file. 
    FILE *fp = fopen(path, "rb");
    if (!fp) { 
        perror("Error: fopen"); return; }


    const char *name = strrchr(path, '/');
    name = name ? name + 1 : path;
    if (strchr(name, ' ') || strlen(name) > 200) {
         puts("Error: Invalid filename"); fclose(fp); return; }

        /* ---- Step 3: Gửi header FILE đến Server ---- */

    // Tạo header theo giao thức: FILE <length> <filename>\n.
    // Ví dụ: FILE 100 test.txt\n.
    snprintf(header, sizeof(header), "FILE %lld %s\n", (long long)st.st_size, name);
    if (send_all(fd, header, strlen(header)) < 0) { 
        fclose(fp); return; }

    /* ---- Step 4: Khởi tạo MD5 và gửi nội dung file ---- */
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(ctx, EVP_md5(), NULL);
    unsigned char buf[CHUNK];
    size_t n, sent = 0;
    int failed = 0;
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) {
        if (send_all(fd, buf, n) < 0) { failed = 1; break; }
        EVP_DigestUpdate(ctx, buf, n);
        sent += n;
    }
    /* ---- Step 5: Kiểm tra quá trình gửi file ---- */
    if (ferror(fp)) failed = 1;
    fclose(fp);
    // Kiểm tra có lỗi hoặc số byte đã gửi khác kích thước file
    if (failed || sent != (size_t)st.st_size) {
        puts("Error: File transfer failed"); EVP_MD_CTX_free(ctx); return;
    }
    /* ---- Step 6: Tính MD5 và nhận phản hồi ---- */
    char local[33];
    md5_hex(ctx, local); EVP_MD_CTX_free(ctx);
    // Nhận một dòng MD5 phản hồi từ Server.
    if (recv_line(fd, reply, sizeof(reply)) < 0) { 
        puts("Error: Connection lost"); return; }
    if (!strncmp(reply, "Error", 5)) { 
        puts(reply); return; }
    
    // In kết quả
    

    printf("Sent %zu bytes of file '%s' to server.\nMD5: %s\nCheck: %s\n",
           sent, name, reply, !strcmp(local, reply) ? "Match" : "Mismatch");
}

/* ---- 0. Kiểm tra tham số: cần IP và cổng của server ---- */
int main(int argc, char *argv[]) {
    if (argc != 3) {
        fprintf(stderr, "Usage: %s <server_ip> <port>\n", argv[0]);
        return 1;
    }
    char *end;
    errno = 0;
    long port = strtol(argv[2], &end, 10);
    if (errno || *end || port < 1 || port > 65535) {
        fprintf(stderr, "Error: Invalid port\n"); return 1;
    }

    /* ---- 1. Tạo socket TCP (IPv4, SOCK_STREAM) ---- */
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) { perror("socket"); return 1; }
    /* ---- 2. Điền địa chỉ server cần kết nối ---- */
    struct sockaddr_in serv_addr;
    memset(&serv_addr, 0, sizeof(serv_addr));
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, argv[1], &serv_addr.sin_addr) != 1) {
        fprintf(stderr, "Error: Invalid IP\n"); close(sock); return 1;
    }

    /* ---- 3. connect(): thực hiện bắt tay 3 bước với server ---- */
    if (connect(sock, (struct sockaddr *)&serv_addr, sizeof(serv_addr)) < 0) {
        perror("connect"); close(sock); return 1;
    }

    /* ---- 4. Menu: chọn chức năng gửi chuỗi, gửi file hoặc thoát ---- */
    char choice[32];
    for (;;) {
        printf("\nMENU\n-----------------------------------\n"
               "1. Send any string\n2. Send file content\n3. Exit\nYour choice: ");
        fflush(stdout);
        if (!fgets(choice, sizeof(choice), stdin)) break;  /* Ctrl+D / EOF: thoát menu */
        if (choice[0] == '1') send_string(sock);
        else if (choice[0] == '2') send_file(sock);
        else if (choice[0] == '3') break;
        else puts("Error: Invalid choice");
    }

    /* ---- 5. Đóng socket, gửi FIN cho server ---- */
    close(sock);
    puts("Connection closed. Goodbye!");
    return 0;
}

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "protocol.h"

#define SAVE_DIR "received_files"
#define ERR_MSG "Error: String contains non-alphanumeric characters"

/**
* @brief Gửi một gói phản hồi có độ dài cố định `REPLY_LEN` byte tới client.
*
* Hàm chép chuỗi `s` vào bộ đệm cố định `REPLY_LEN` byte (phần dư đệm bằng byte `0`)
* và truyền đủ toàn bộ bộ đệm qua socket `fd` bằng `send_all()`.
*
* @param[in]  fd  Mô tả socket TCP của client đích.
* @param[in]  s   Chuỗi nội dung phản hồi cần gửi.
*
* @return Kết quả gửi dữ liệu (int):
*         - `0`: Gửi thành công đủ `REPLY_LEN` byte.
*         - `-1`: Xảy ra lỗi khi ghi lên socket.
*/
int reply(int fd, const char *s) {
    char r[REPLY_LEN] = ""; // mảng cố định 64 byte, khởi tạo toàn bộ bằng '\0'
    snprintf(r, sizeof(r), "%s", s); // chép chuỗi s vào đầu mảng r (phần dư giữ nguyên byte 0)
    return send_all(fd, r, sizeof(r)); // gửi đủ đúng 64 byte để client recv_all() không bị lệch gói
}

/**
* @brief Xử lý yêu cầu gửi chuỗi (`MSG_STR`) từ client.
*
* Hàm nhận chuỗi độ dài `n` từ socket `fd`, kiểm tra xem chuỗi chỉ gồm chữ cái và chữ số
* hay không. Nếu không hợp lệ thì gửi `ERR_MSG`; nếu hợp lệ thì tính mã băm MD5, tách riêng
* phần chữ cái và phần chữ số rồi gửi về client bằng 2 lần gọi `reply()` riêng biệt.
*
* @param[in]  fd   Mô tả socket TCP của client.
* @param[in]  tag  Chuỗi nhãn định danh client dạng `[IP:port]` để in log.
* @param[in]  n    Độ dài chuỗi (byte) mà client khai báo sẽ gửi.
*
* @return Trạng thái xử lý (int):
*         - `0`: Xử lý và gửi phản hồi thành công.
*         - `-1`: Kích thước không hợp lệ hoặc lỗi truyền/nhận dữ liệu trên socket.
*/
int handle_string(int fd, const char *tag, long n) {
    // str: chứa xâu client gửi lên; md5: chuỗi MD5 32 ký tự viết hoa; letters/digits: tách chữ cái và chữ số từ md5
    // *p: con trỏ duyệt từng ký tự của str để kiểm tra hợp lệ
    char str[BUFF_SIZE + 1], md5[33], letters[33], digits[33], *p;

    // B1: Kiểm tra độ dài hợp lệ (0..1024) và nhận đủ n byte xâu từ client
    if (n < 0 || n > BUFF_SIZE || recv_all(fd, str, (size_t)n) < 0) return -1;
    str[n] = '\0'; // đánh dấu kết thúc chuỗi
    printf("%s Received string: \"%s\"\n", tag, str);

    // B2: Kiểm tra từng ký tự; chỉ chấp nhận chữ cái (a-z, A-Z) và chữ số (0-9)
    for (p = str; isalnum((unsigned char)*p); p++); // dừng lại ở ký tự đầu tiên không phải chữ/số hoặc '\0'
    if (*p) { // nếu *p khác '\0' tức là gặp dấu cách hoặc ký tự đặc biệt -> báo lỗi (chỉ gửi 1 gói reply)
        printf("-> %s. Error message sent.\n", ERR_MSG);
        return reply(fd, ERR_MSG);
    }

    // B3: Xâu hợp lệ -> băm MD5, tách chữ/số riêng và in log tại server
    md5_hex(str, (size_t)n, md5);
    split_md5(md5, letters, digits);
    printf("MD5 : %s\nLetters : %s\nDigits : %s\n", md5, letters, digits);

    // B4: Gửi 2 xâu letters và digits về client bằng 2 lần gửi riêng biệt (mỗi lần 64 byte)
    return reply(fd, letters) < 0 || reply(fd, digits) < 0 ? -1 : 0;
}

/**
* @brief Xử lý yêu cầu gửi tệp (`MSG_FILE`) từ client.
*
* Hàm kiểm tra kích thước tệp, nhận dữ liệu theo từng khối `CHUNK_SIZE` để vừa ghi xuống
* `received_files/<IP>_<port>_<ten>` vừa tính mã băm MD5 và phát hiện tệp văn bản/nhị phân.
* Nếu là tệp văn bản thì in toàn bộ nội dung ra màn hình server, cuối cùng gửi chuỗi MD5 về client.
*
* @param[in]      fd   Mô tả socket TCP của client.
* @param[in]      tag  Chuỗi nhãn định danh client dạng `[IP:port]` để in log.
* @param[in,out]  m    Con trỏ tới header `struct message` chứa tên và kích thước tệp (được đảm bảo kết thúc `'\0'` cho `m->name`).
* @param[in]      a    Con trỏ tới cấu trúc địa chỉ IPv4/cổng của client gửi tệp.
*
* @return Trạng thái xử lý (int):
*         - `0`: Nhận tệp, lưu trữ và gửi mã MD5 phản hồi thành công.
*         - `-1`: Kích thước tệp không hợp lệ hoặc lỗi truyền/nhận trên socket.
*/
int handle_file(int fd, const char *tag, struct message *m, struct sockaddr_in *a) {
    // path: đường dẫn lưu tệp trên server; buf: bộ đệm nhận từng khối 8KB (CHUNK_SIZE)
    // md5: chuỗi MD5 32 ký tự do server tự tính; *base: tên tệp gốc sau dấu '/' cuối cùng
    char path[512], buf[CHUNK_SIZE], md5[33], *base;
    long left;      // số byte còn lại chưa nhận của tệp
    size_t k, i;    // k: số byte nhận trong lượt hiện tại; i: biến duyệt byte kiểm tra file text/nhị phân
    int text = 1;   // cờ giả định ban đầu là tệp văn bản (1 = text, 0 = nhị phân)
    FILE *f;
    EVP_MD_CTX *c;  // ngữ cảnh (trạng thái) dùng để băm MD5 cuốn chiếu từng khối 8KB

    // B1: Kiểm tra kích thước tệp (< 10MB), tách tên tệp gốc và tạo đường dẫn lưu
    if (m->size < 0 || m->size >= MAX_FILE_SIZE) return -1;
    m->name[sizeof(m->name) - 1] = '\0'; // đảm bảo chuỗi tên tệp luôn có '\0' ở cuối
    base = strrchr(m->name, '/');        // tìm dấu '/' cuối cùng; nếu không có thì base == NULL
    base = base ? base + 1 : m->name;    // chỉ lấy tên tệp gốc, bỏ phần đường dẫn thư mục (nếu có)
    mkdir(SAVE_DIR, 0755);               // tạo thư mục received_files nếu chưa tồn tại
    snprintf(path, sizeof(path), SAVE_DIR "/%s_%d_%s", inet_ntoa(a->sin_addr), ntohs(a->sin_port), base);

    // mở tệp ở chế độ ghi nhị phân
    if ((f = fopen(path, "wb")) == NULL) perror("Error: "); 

    // B2: Khởi tạo bộ băm MD5, rồi nhận từng khối 8KB để vừa ghi tệp, vừa băm và kiểm tra loại tệp
    c = EVP_MD_CTX_new();
    EVP_DigestInit_ex(c, EVP_md5(), NULL);
    for (left = m->size; left > 0; left -= (long)k) { // lặp tới khi nhận đủ m->size byte
        k = left < CHUNK_SIZE ? (size_t)left : CHUNK_SIZE; // lượt cuối chỉ nhận đúng phần byte còn thiếu
        
        if (recv_all(fd, buf, k) < 0) { // lỗi mạng hoặc client ngắt giữa chừng -> dọn tài nguyên và trả -1
            if (f) fclose(f);
            EVP_MD_CTX_free(c);
            return -1;
        }

        if (f) fwrite(buf, 1, k, f);     // ghi k byte vừa nhận xuống tệp
        EVP_DigestUpdate(c, buf, k);     // cập nhật k byte này vào phép băm MD5
        
        for (i = 0; i < k; i++)
            if ((unsigned char)buf[i] < 32 && !isspace((unsigned char)buf[i])) text = 0; /* co byte dieu khien -> file nhi phan */
    }
    if (f) fclose(f);
    md5_end(c, md5); // chốt ra chuỗi MD5 32 ký tự hex viết hoa và giải phóng c

    // B3: In thông tin tệp đã lưu; nếu là file text thì mở lại và in toàn bộ nội dung ra màn hình server
    printf("%s Received file: \"%s\"\nSaved at : %s\nFile size : %ld bytes\n", tag, base, path, m->size);
    if (text && (f = fopen(path, "r")) != NULL) {
        printf("----------------------- FILE CONTENT -----------------------\n");
        while ((k = fread(buf, 1, sizeof(buf), f)) > 0) fwrite(buf, 1, k, stdout);
        printf("\n----------------------- END CONTENT ------------------------\n");
        fclose(f);
    }

    // B4: In mã MD5 tại server và gửi nguyên chuỗi MD5 (64 byte, không tách) về cho client đối chiếu
    printf("MD5 : %s\n", md5);
    return reply(fd, md5);
}

/**
* @brief Nhận header thông điệp và điều phối xử lý một yêu cầu đầy đủ của client.
*
* Hàm đọc cấu trúc `struct message` từ socket `fd`, tạo nhãn `[IP:port]` rồi gọi
* `handle_string()` nếu loại là `MSG_STR` hoặc `handle_file()` nếu loại là `MSG_FILE`.
*
* @param[in]  fd  Mô tả socket TCP của client.
* @param[in]  a   Con trỏ tới cấu trúc địa chỉ IPv4/cổng của client.
*
* @return Trạng thái xử lý (int):
*         - `0`: Xử lý yêu cầu thành công.
*         - `-1`: Client đóng kết nối, loại thông điệp không hợp lệ hoặc xảy ra lỗi I/O.
*/
int handle(int fd, struct sockaddr_in *a) {
    struct message m; // nhận header yêu cầu từ client (chứa type, size, name)
    char tag[40];     // chuỗi nhãn "[IP:port]" để in kèm trong log

    // B1: Đọc đúng kích thước struct message; nếu client đóng kết nối hoặc lỗi thì trả -1
    if (recv_all(fd, &m, sizeof(m)) < 0) return -1;
    snprintf(tag, sizeof(tag), "[%s:%d]", inet_ntoa(a->sin_addr), ntohs(a->sin_port));

    // B2: Điều phối sang hàm xử lý tương ứng theo m.type
    if (m.type == MSG_STR) return handle_string(fd, tag, m.size);
    if (m.type == MSG_FILE) return handle_file(fd, tag, &m, a);
    return -1; // loại thông điệp không hợp lệ
}

int main(int argc, char *argv[]) {
    // listenfd: socket lắng nghe kết nối mới; connfd: socket riêng cho từng client sau accept()
    // maxfd: giá trị fd lớn nhất hiện có để truyền vào select(); opt: bật SO_REUSEADDR
    int listenfd, connfd, fd, maxfd, opt = 1;
    long port;
    char *end; // kiểm tra chuỗi port không chứa ký tự rác phía sau
    socklen_t len;
    fd_set allset, rset; // allset: tập tất cả fd đang quản lý; rset: bản sao đưa vào select() mỗi lượt
    struct sockaddr_in servaddr, cliaddr, addr[FD_SETSIZE]; // addr[fd] lưu IP:port của từng client theo số hiệu fd

    // Kiểm tra đúng cú pháp ./server <PortNumber> và cổng hợp lệ trong dải 1..65535
    if (argc != 2 || (port = strtol(argv[1], &end, 10)) < 1 || port > 65535 || *end) {
        fprintf(stderr, "Usage: %s PortNumber\n", argv[0]);
        return 1;
    }
    setvbuf(stdout, NULL, _IOLBF, 0); /* in log ngay moi dong, ke ca khi stdout la pipe */
    //Step 1: Construct socket
    if ((listenfd = socket(AF_INET, SOCK_STREAM, 0)) < 0) { perror("Error: "); return 1; }
    setsockopt(listenfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)); // cho phép dùng lại cổng ngay khi khởi động lại server
    //Step 2: Bind address to socket
    bzero(&servaddr, sizeof(servaddr));
    servaddr.sin_family = AF_INET;
    servaddr.sin_addr.s_addr = htonl(INADDR_ANY); // lắng nghe trên mọi giao diện mạng
    servaddr.sin_port = htons(port);              // đổi cổng sang thứ tự byte mạng (big-endian)
    if (bind(listenfd, (struct sockaddr *)&servaddr, sizeof(servaddr))) { perror("Error: "); return 1; }
    //Step 3: Listen request from client
    if (listen(listenfd, 10)) { perror("Error: "); return 1; } // tối đa 10 kết nối chờ trong hàng đợi
    printf("TCP server started at port %ld. Waiting for clients...\n", port);

    //Step 4: Phuc vu nhieu client bang select() (slide 30: multiplexing server)
    FD_ZERO(&allset);           // xóa sạch tập theo dõi
    FD_SET(listenfd, &allset);  // ban đầu chỉ theo dõi socket lắng nghe listenfd
    maxfd = listenfd;
    for (;;) {
        rset = allset; // copy lại vì select() sẽ ghi đè lên rset chỉ giữ các fd sẵn sàng
        if (select(maxfd + 1, &rset, NULL, NULL, NULL) < 0) {
            if (errno == EINTR) continue; // bị tín hiệu ngắt giữa chừng -> tiếp tục chờ
            perror("Error: ");
            return 1;
        }
        // Nếu listenfd sẵn sàng -> có client mới gọi connect() tới
        if (FD_ISSET(listenfd, &rset)) { /* ket noi moi */
            len = sizeof(cliaddr);
            if ((connfd = accept(listenfd, (struct sockaddr *)&cliaddr, &len)) >= 0) {
                if (connfd >= FD_SETSIZE) { // vượt giới hạn fd mà fd_set hỗ trợ -> từ chối
                    close(connfd);
                } else {
                    addr[connfd] = cliaddr;   // lưu lại IP:port của client này theo chỉ số connfd
                    FD_SET(connfd, &allset);  // đưa connfd vào tập theo dõi cho các lượt select() sau
                    if (connfd > maxfd) maxfd = connfd; // cập nhật maxfd
                    printf("[%s:%d] Client connected.\n", inet_ntoa(cliaddr.sin_addr), ntohs(cliaddr.sin_port));
                }
            }
        }
        // Duyệt tất cả các socket client đang sẵn sàng có dữ liệu gửi lên
        for (fd = 0; fd <= maxfd; fd++) { /* client co du lieu */
            if (fd == listenfd || !FD_ISSET(fd, &rset)) continue;
            if (handle(fd, &addr[fd]) < 0) { // client đóng kết nối hoặc gửi sai giao thức -> dọn dẹp
                printf("[%s:%d] Client disconnected.\n", inet_ntoa(addr[fd].sin_addr), ntohs(addr[fd].sin_port));
                close(fd);
                FD_CLR(fd, &allset); // gỡ fd khỏi tập theo dõi
            }
        }
    }
}

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "protocol.h"

#define MENU "\nMENU\n-----------------------------------\n1. Send any string\n2. Send file content\n3. Exit\nYour choice: "

int sockfd;

/**
* @brief Thông báo mất kết nối tới server và thoát chương trình ngay lập tức.
*
* Hàm in thông báo lỗi kết nối ra màn hình chuẩn rồi kết thúc tiến trình
* với mã thoát `1`.
*/
// bất cứ khi nào send_all hoặc recv_all trả về -1
void die(void) {
    printf("Error: Connection to server lost.\n");
    exit(1);
}

/**
* @brief Hiển thị lời nhắc và đọc một dòng văn bản từ bàn phím.
*
* Hàm in chuỗi `prompt`, đọc tối đa `BUFF_SIZE` ký tự từ `stdin` vào `line`
* và loại bỏ các ký tự xuống dòng (`'\r'`, `'\n'`) ở cuối chuỗi.
*
* @param[in]   prompt  Chuỗi lời nhắc hiển thị trước khi nhập.
* @param[out]  line    Bộ đệm nhận dòng dữ liệu đã chuẩn hóa (tối thiểu `BUFF_SIZE + 1` byte).
*
* @return Độ dài dòng đã đọc (int >= 0), hoặc `-1` nếu gặp hết dữ liệu đầu vào (EOF / Ctrl+D).
*/
int readline(const char *prompt, char *line) {
    printf("%s", prompt);
    fflush(stdout);
    if (!fgets(line, BUFF_SIZE + 1, stdin)) return -1;
    line[strcspn(line, "\r\n")] = '\0';
    return (int)strlen(line);
}

/**
* @brief Thực hiện chế độ 1: gửi chuỗi lên server và đối chiếu mã băm MD5.
*
* Hàm lặp đọc từng chuỗi từ bàn phím và gửi qua socket `sockfd` bằng gói `MSG_STR`.
* Nếu server không báo lỗi, hàm nhận 2 phản hồi gồm phần chữ cái và phần chữ số của MD5,
* tự tính lại MD5 cục bộ để đối chiếu và in kết quả (`Match` / `Mismatch`).
* Vòng lặp dừng khi người dùng nhập xâu rỗng hoặc gặp EOF.
*
* @return Trạng thái kết thúc (int):
*         - `0`: Người dùng nhập xâu rỗng để quay lại menu chính.
*         - `-1`: Hết dữ liệu đầu vào (EOF).
*/
int send_string(void) {
    //r1 là reply1: nếu server báo lỗi thì r1 là error; nếu xâu hợp lệ thì r1 chứa phần letters
    //r2 là reply2: chỉ nhận khi xâu hợp lệ và chứa digits ở máy
    // md5, letters, digits là do client tự tính
    char line[BUFF_SIZE + 1], r1[REPLY_LEN], r2[REPLY_LEN], md5[33], letters[33], digits[33];
    struct message m = {MSG_STR, 0, ""};
    int n;

    while ((n = readline("Enter string: ", line)) > 0) { // n > 0 là có chữ
        m.size = n; // báo cho server xâu sắp gửi dài n byte

        //gửi header m lên server(type: str, size: n byte); 
        //gửi tiếp đúng n byte của line
        //chờ nhận đúng 64 byte phản hồi vào r1
        if (send_all(sockfd, &m, sizeof(m)) < 0 || send_all(sockfd, line, (size_t)n) < 0 || recv_all(sockfd, r1, REPLY_LEN) < 0) die();
        
        // so 5 kí tự đầu của r1 xem có phải là Error không
        if (!strncmp(r1, "Error", 5)) { 
            printf("%s\n", r1);
            continue;
        }

        //Bây giờ xâu đã hợp lệ -> r1 chính là letters
        //gọi recv_all lần nữa để lấy 64 byte tiếp theo (Digits) vào r2
        if (recv_all(sockfd, r2, REPLY_LEN) < 0) die();

        // client băm line, tách chữ/số riêng 
        md5_hex(line, (size_t)n, md5); 
        split_md5(md5, letters, digits);
        printf("Letters: %s\nDigits : %s\nCheck : %s\n", r1, r2, !strcmp(r1, letters) && !strcmp(r2, digits) ? "Match" : "Mismatch");
    }
    return n;
}

/**
* @brief Thực hiện chế độ 2: kiểm tra tệp, gửi nội dung theo khối 8KB và đối chiếu MD5.
*
* Hàm đọc đường dẫn tệp từ bàn phím, kiểm tra tệp tồn tại, là tệp thường và có kích thước
* nhỏ hơn `MAX_FILE_SIZE` (10MB). Sau đó gửi header `MSG_FILE` cùng dữ liệu theo từng khối
* `CHUNK_SIZE` kết hợp băm MD5 cục bộ, nhận mã MD5 từ server và in kết quả đối chiếu.
*
* @return Trạng thái xử lý (int):
*         - `0`: Hoàn tất gửi tệp hoặc gặp lỗi đầu vào hợp lệ để quay lại menu chính.
*         - `-1`: Hết dữ liệu đầu vào (EOF) khi nhập đường dẫn.
*/
int send_file(void) {
    // path: đường dẫn tệp người dùng nhập; buf: bộ đệm đọc/gửi từng khối 8KB (CHUNK_SIZE)
    // reply: nhận chuỗi MD5 64 byte từ server; md5: chuỗi MD5 32 ký tự do client tự tính
    // *base: trỏ tới tên tệp gốc (sau dấu '/' cuối cùng trong path)
    char path[BUFF_SIZE + 1], buf[CHUNK_SIZE], reply[REPLY_LEN], md5[33], *base;

    struct message m = {MSG_FILE, 0, ""}; // header báo cho server biết sắp gửi tệp
    struct stat st; // stat(path, &st) là hàm của hệ điều hành dùng để lấy thông tin của tệp tại path và cho vào st
    long sent = 0;  // đếm tổng số byte đã đọc và gửi thực tế
    size_t k;       // số byte đọc được trong mỗi lần fread()
    FILE *f;
    EVP_MD_CTX *c;  // giữ kết quả băm trung gian, mỗi lần nhận thêm 8KB mới, 8kb đó sẽ được băm tiếp vào kết quả trung gian hiện có trong c
   
    // B1: Đọc đường dẫn tệp từ bàn phím và kiểm tra hợp lệ trước khi gửi
    int n = readline("Enter file path: ", path);

    if (n < 0) return -1; // gặp EOF (Ctrl+D) -> trả -1 để main() thoát chương trình

    if (n == 0) { printf("Error: File path is empty.\n"); return 0; } // đường dẫn rỗng -> quay lại menu

    if (stat(path, &st) < 0) { printf("Error: File '%s' not found.\n", path); return 0; } // tệp không tồn tại

    if (!S_ISREG(st.st_mode)) { printf("Error: '%s' is not a regular file.\n", path); return 0; } // phải là tệp thường (không phải thư mục)

    if (st.st_size >= MAX_FILE_SIZE) { printf("Error: File size must be less than 10MB.\n"); return 0; } // kích thước phải < 10MB

    if ((f = fopen(path, "rb")) == NULL) { printf("Error: Cannot open '%s': %s.\n", path, strerror(errno)); return 0; } // mở đọc nhị phân

    // B2: Tách tên tệp gốc và gửi header MSG_FILE lên server
    base = strrchr(path, '/'); // tìm dấu '/' cuối cùng; nếu không có thì base == NULL
    m.size = st.st_size;       // báo trước cho server biết tổng số byte tệp sắp gửi

    snprintf(m.name, sizeof(m.name), "%.255s", base ? base + 1 : path); // chép tên tệp vào m.name (bỏ đường dẫn thư mục)
    if (send_all(sockfd, &m, sizeof(m)) < 0) die(); // gửi struct message header; lỗi thì ngắt kết nối

    // B3: Khởi tạo bộ băm MD5, rồi vừa đọc từng khối 8KB vừa gửi lên server và nạp băm
    c = EVP_MD_CTX_new(); // xin cấp phát 1 bộ nhớ trạng thái c để chuẩn bị băm
    EVP_DigestInit_ex(c, EVP_md5(), NULL); //cài đặt c chạy theo thuật toán MD5, đưa trạng thái băm về điểm xuất phát

    // đọc tối đa 8KB mỗi lượt cho đến hết tệp, k là số byte thực tế đọc được trong lượt này 
    // ví dụ 20 000 byte thì số byte thực tế ở 4 lượt là 8192 8192 3616 0 -> thoát vòng khi k = 0
    while ((k = fread(buf, 1, sizeof(buf), f)) > 0) { 
        if (send_all(sockfd, buf, k) < 0) die(); // gửi đúng k byte vừa đọc lên server
        EVP_DigestUpdate(c, buf, k);             // đưa k byte này vào phép c để cập nhật tiến độ băm MD5
        sent += (long)k;                         // cộng dồn số byte đã gửi
    }
    fclose(f);
    md5_end(c, md5); // chốt ra chuỗi MD5 32 ký tự hex viết hoa lưu vào md5 và giải phóng c

    // B4: Kiểm tra lại số byte thực tế đã gửi so với kích thước ban đầu st.st_size
    if (sent != st.st_size) { /* file doi kich thuoc luc dang gui: server cho sai so byte, phai ngat */
        printf("Error: File changed while reading. Connection closed.\n");
        exit(1);
    }
    printf("Sent %ld bytes of file '%s' to server.\n", sent, path);

    // B5: Nhận đúng 64 byte mã MD5 từ server và đối chiếu toàn vẹn với md5 client tự tính
    if (recv_all(sockfd, reply, REPLY_LEN) < 0) die();
    printf("MD5: %s\nCheck: %s\n", reply, strcmp(reply, md5) == 0 ? "Match" : "Mismatch");
    return 0;
}

int main(int argc, char *argv[]) {
    char choice[BUFF_SIZE + 1], *end;
    long port;
    struct sockaddr_in servaddr;

    if (argc != 3 || (port = strtol(argv[2], &end, 10)) < 1 || port > 65535 || *end) {
        fprintf(stderr, "Usage: %s IPAddress PortNumber\n", argv[0]);
        return 1;
    }
    //Step 1: Construct socket
    if ((sockfd = socket(AF_INET, SOCK_STREAM, 0)) < 0) { perror("Error: "); return 1; }
    //Step 2: Specify server's address
    bzero(&servaddr, sizeof(servaddr));
    servaddr.sin_family = AF_INET;
    servaddr.sin_port = htons(port);
    if (inet_pton(AF_INET, argv[1], &servaddr.sin_addr) != 1) {
        fprintf(stderr, "Error: Invalid IP address '%s'\n", argv[1]);
        return 1;
    }
    //Step 3: Connect server
    if (connect(sockfd, (struct sockaddr *)&servaddr, sizeof(servaddr))) { perror("Error: "); return 1; }

    //Step 4: Communicate with server theo MENU, den khi chon 3 hoac het du lieu (EOF)
    while (readline(MENU, choice) >= 0 && strcmp(choice, "3")) {
        if (!strcmp(choice, "1") && send_string() < 0) break;
        else if (!strcmp(choice, "2") && send_file() < 0) break;
        else if (strcmp(choice, "1") && strcmp(choice, "2") && *choice) printf("Invalid choice.\n");
    }
    printf("Connection closed. Goodbye!\n");
    close(sockfd);
    return 0;
}

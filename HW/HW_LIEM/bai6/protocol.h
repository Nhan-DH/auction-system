/* Header dùng chung cho client.c và server.c:
 * định nghĩa format gói tin, hàm gửi/nhận đủ dữ liệu và các hàm xử lý MD5.
 */
#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <openssl/evp.h>

#define BUFF_SIZE 1024                   /* độ dài tối đa của xâu client gửi lên */
#define CHUNK_SIZE 8192                  /* dữ liệu file được gửi/nhận từng khối 8 KB */
#define MAX_FILE_SIZE (10 * 1024 * 1024) /* file phải nhỏ hơn 10 MB */
#define REPLY_LEN 64                     /* mỗi phản hồi dùng đúng 64 byte */
#define MSG_STR 1                        /* loại yêu cầu gửi xâu */
#define MSG_FILE 2                       /* loại yêu cầu gửi file */

/**
* Phần thông tin đầu mỗi yêu cầu mà client gửi cho server.
* Server đọc đúng số byte bằng kích thước struct này trước, để xác định sắp tới là str hay file và phần dữ liệu dài bao nhiêu byte
*
*/
struct message {
    int type;       /* loại yêu cầu: MSG_STR hoặc MSG_FILE */
    long size;      /* số byte dữ liệu sẽ gửi ngay sau struct này */
    char name[256]; /* tên file, chỉ cần dùng khi type = MSG_FILE */
};

/* TCP là dòng byte, không giữ ranh giới giữa các lần gửi.
 * Vì vậy send() có thể gửi chưa hết dữ liệu; lặp lại đến khi gửi đủ n byte.
 */
static inline int send_all(int fd, const void *buf, size_t n) {
    const char *p = buf; /* p trỏ tới phần dữ liệu chưa gửi */
    while (n > 0) { // n là số byte còn lại
        ssize_t k = send(fd, p, n, MSG_NOSIGNAL); // k là số byte gửi thành công trong lần này
        if (k < 0 && errno == EINTR) continue; /* bị ngắt giữa chừng thì thử lại */
        if (k <= 0) return -1; /* lỗi hoặc không gửi được byte nào */
        p += k;                /* chuyển tới byte chưa gửi tiếp theo */
        n -= (size_t)k;        /* cập nhật số byte còn phải gửi */
    }
    return 0; /* đã gửi đủ toàn bộ dữ liệu */
}

/* Nhận đúng n byte từ TCP; recv() có thể nhận ít hơn yêu cầu nên phải lặp.
 * Trả về -1 nếu có lỗi hoặc bên kia đóng kết nối trước khi nhận đủ.
 */
static inline int recv_all(int fd, void *buf, size_t n) {
    char *p = buf; /* p trỏ tới vị trí tiếp theo cần ghi dữ liệu nhận được */
    while (n > 0) {
        ssize_t k = recv(fd, p, n, 0); /* nhận phần byte còn thiếu */
        if (k < 0 && errno == EINTR) continue; /* bị ngắt giữa chừng thì thử lại */
        if (k <= 0) return -1; /* 0: bên kia đóng kết nối; âm: có lỗi */
        p += k;                /* chuyển tới vị trí chưa nhận tiếp theo */
        n -= (size_t)k;        /* cập nhật số byte còn phải nhận */
    }
    return 0; /* đã nhận đủ n byte */
}

/* 
 * Dùng khi toàn bộ dữ liệu đã nằm gọn trong RAM (str)
 */
static inline void md5_hex(const void *data, size_t len, char out[33]) {
    unsigned char d[EVP_MAX_MD_SIZE];
    unsigned int n = 0, i;
    EVP_Digest(data, len, d, &n, EVP_md5(), NULL); /* lấy các byte của mã MD5 */
    for (i = 0; i < n; i++) snprintf(out + 2 * i, 3, "%02X", d[i]); /* mỗi byte thành 2 ký tự hex */
}

/* 
 * Dùng khi file lớn (tối đa 10MB), không thể nạp hết vào RAM để gọi md5_hex() một lần
 * mà phải băm từng mảnh 8KB
 */
static inline void md5_end(EVP_MD_CTX *c, char out[33]) {
    unsigned char d[EVP_MAX_MD_SIZE];
    unsigned int n = 0, i;
    EVP_DigestFinal_ex(c, d, &n); /* hoàn tất băm và lấy kết quả */
    EVP_MD_CTX_free(c);           /* context không dùng lại được sau khi kết thúc */
    for (i = 0; i < n; i++) snprintf(out + 2 * i, 3, "%02X", d[i]); /* mỗi byte thành 2 ký tự hex */
}

/* 
 * Sau khi băm xong, tách chuỗi MD5 hex thành 2 chuỗi: chữ cái A-F và chữ số 0-9.
 * Hai vùng letters và digits cần đủ chỗ chứa tối đa 32 ký tự cộng '\0'.
 */
static inline void split_md5(const char *md5, char *letters, char *digits) {
    for (; *md5; md5++) {
        if (isdigit((unsigned char)*md5)) *digits++ = *md5; /* ký tự số đưa vào digits */
        else *letters++ = *md5; /* các ký tự A-F đưa vào letters */
    }
    *letters = *digits = '\0'; /* kết thúc cả hai chuỗi */
}

#endif

/*
 * client.c - Client chat TCP đa luồng (BÀI LÀM CỦA SINH VIÊN)
 *
 * Cú pháp: ./client IPAddress PortNumber
 *
 * Đã cung cấp sẵn: biến toàn cục, hàm say() (in + flush), tách token,
 * main() (kết nối, tạo luồng nhận, vòng lặp đọc stdin).
 *
 * SINH VIÊN PHẢI HOÀN THIỆN các hàm đánh dấu TODO. Xem đề bài, mục 3 và 5.
 * Ghi lên socket và in ra màn hình đều phải được khóa mutex.
 */
#include <arpa/inet.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include "common.h"

static int g_fd = -1;
pthread_mutex_t g_wlock = PTHREAD_MUTEX_INITIALIZER;  /* khóa ghi socket */
static pthread_mutex_t g_plock = PTHREAD_MUTEX_INITIALIZER;  /* khóa in ra màn hình */

/* In một dòng và flush ngay (ĐÃ CUNG CẤP).
 * Lưu ý: khi bị chấm tự động, stdout là pipe nên phải flush sau mỗi dòng. */
static void say(const char *fmt, ...)
{
    va_list ap;

    pthread_mutex_lock(&g_plock);
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
    fflush(stdout);
    pthread_mutex_unlock(&g_plock);
}

/* Tách token (ĐÃ CUNG CẤP). Trả 1 nếu có, 0 nếu hết, -1 nếu quá dài. */
int take_token(char **s, char *out, size_t cap)
{
    size_t n;

    while (**s == ' ')
        (*s)++;
    if (**s == '\0')
        return 0;
    n = strcspn(*s, " ");
    if (n >= cap)
        return -1;
    memcpy(out, *s, n);
    out[n] = '\0';
    *s += n;
    return 1;
}

/* Trả 1 nếu chỉ còn khoảng trắng (ĐÃ CUNG CẤP). */
int at_end(char *s)
{
    while (*s == ' ')
        s++;
    return *s == '\0';
}

/* ------------------------------------------------------------------ */
/* Gửi lệnh lên server                                                  */
/* ------------------------------------------------------------------ */

/* TODO 1: Gửi một frame lên server qua g_fd. Phải khóa g_wlock quanh send_msg().
 *   Trả 0 nếu thành công, -1 nếu lỗi. */
int send_cmd(const char *hdr, const void *body, size_t blen)
{
    int rc;

    pthread_mutex_lock(&g_wlock);
    rc = send_msg(g_fd, hdr, body, blen);
    pthread_mutex_unlock(&g_wlock);
    return rc;
}

/* ------------------------------------------------------------------ */
/* Nhận và hiển thị frame từ server                                     */
/* ------------------------------------------------------------------ */

/* TODO 2: Xử lý một frame nhận được từ server (plain đã giải mã, hủy bằng caller).
 *   Dùng split_msg() để tách header và body, rồi nhận dạng header:
 *
 *   "OK <msg>"                       -> say("[OK] %s", msg)
 *   "ERR <code> <msg>"               -> say("[ERR %d] %s", code, msg)
 *   "MSG <from> <nội dung>"          -> say("[MSG] %s: %s", from, nội_dung)
 *   "FILE <from> <tên> <size>" + body-> ghi body vào downloads/<from>_<tên>
 *                                       (tạo thư mục downloads nếu chưa có, dùng
 *                                       mkdir(DOWNLOAD_DIR, 0755)), rồi
 *                                       say("[FILE] %s: %s (%zu bytes) -> %s",
 *                                           from, tên, size, đường_dẫn)
 *   Lỗi khác (không khớp, size không bằng độ dài body, ...): say("[ERR] ...").
 *
 *   Gợi ý: sscanf(header, "MSG %63s %n", from, &n) — %n cho biết vị trí bắt đầu
 *   nội dung tin nhắn. Đừng quên kiểm tra tên từ server không chứa '/' hoặc '\\'. */
void handle_incoming(unsigned char *plain, size_t plen)
{
    char header[MAX_HEADER_LEN + 1];
    const unsigned char *body = NULL;
    size_t blen = 0;

    if (split_msg(plain, plen, header, sizeof header, &body, &blen) != 0) {
        say("[ERR] Frame tu server khong hop le");
        return;
    }

    if (strncmp(header, "OK ", 3) == 0) {
        say("[OK] %s", header + 3);
    } else if (strcmp(header, "OK") == 0) {
        say("[OK]");
    } else if (strncmp(header, "ERR ", 4) == 0) {
        int code = 0, n = 0;
        if (sscanf(header, "ERR %d %n", &code, &n) == 1 && n > 0)
            say("[ERR %d] %s", code, header + n);
        else
            say("[ERR] %s", header + 4);
    } else if (strncmp(header, "MSG ", 4) == 0) {
        char from[64];
        int n = 0;
        if (sscanf(header, "MSG %63s %n", from, &n) == 1 &&
            n > 0 && header[n] != '\0')
            say("[MSG] %s: %s", from, header + n);
        else
            say("[ERR] Dinh dang tin nhan khong hop le");
    } else if (strncmp(header, "FILE ", 5) == 0) {
        char from[64], fname[MAX_FNAME_LEN + 1], extra[2];
        char path[512];
        size_t fsize = 0;
        FILE *f;

        if (sscanf(header, "FILE %63s %128s %zu %1s", from, fname, &fsize, extra) != 3) {
            say("[ERR] Dinh dang FILE khong hop le");
            return;
        }
        if (strchr(from, '/') || strchr(from, '\\') ||
            strchr(fname, '/') || strchr(fname, '\\') ||
            strcmp(from, ".") == 0 || strcmp(from, "..") == 0 ||
            strcmp(fname, ".") == 0 || strcmp(fname, "..") == 0) {
            say("[ERR] Ten file hoac nguoi gui khong hop le");
            return;
        }
        if (fsize != blen) {
            say("[ERR] Kich thuoc file khong khop");
            return;
        }

        mkdir(DOWNLOAD_DIR, 0755);
        snprintf(path, sizeof path, "%s/%s_%s", DOWNLOAD_DIR, from, fname);
        f = fopen(path, "wb");
        if (!f) {
            say("[ERR] Khong tao duoc file: %s", path);
            return;
        }
        if (blen > 0 && fwrite(body, 1, blen, f) != blen) {
            fclose(f);
            say("[ERR] Loi ghi file: %s", path);
            return;
        }
        fclose(f);
        say("[FILE] %s: %s (%zu bytes) -> %s", from, fname, fsize, path);
    } else {
        say("[ERR] Phan hoi khong hop le: %s", header);
    }
}

/* TODO 3: Luồng nhận (chạy nền suốt đời của chương trình).
 *   Lặp: recv_msg(g_fd, &plain, &plen)
 *     RECV_OK      -> handle_incoming(plain, plen); free(plain)
 *     RECV_BAD     -> say("[ERR] ...") rồi tiếp tục
 *     còn lại      -> say("[ERR] Mat ket noi toi server"); exit(1);
 *   Trả về NULL khi kết thúc (thực tế không tới được). */
void *recv_thread(void *arg)
{
    (void)arg;

    for (;;) {
        unsigned char *plain = NULL;
        size_t plen = 0;
        int rc = recv_msg(g_fd, &plain, &plen);

        if (rc == RECV_OK) {
            handle_incoming(plain, plen);
            free(plain);
        } else if (rc == RECV_BAD) {
            say("[ERR] Khong giai ma duoc frame tu server");
        } else {
            say("[ERR] Mat ket noi toi server");
            exit(1);
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Xử lý lệnh nhập từ bàn phím                                          */
/* ------------------------------------------------------------------ */

/* TODO 4: Xử lý một dòng lệnh đã bỏ '\n'. Trả 1 nếu cần thoát chương trình.
 *   Các lệnh (đề bài mục 5.2):
 *     /register <user> <pass>  -> gửi "REGISTER <user> <pass>"
 *     /login <user> <pass>     -> gửi "LOGIN <user> <pass>"
 *     /list                    -> gửi "LIST"
 *     /msg <user> <nội dung>   -> gửi "MSG <user> <nội dung>" (nội dung 1..1024 byte)
 *     /file <user> <đường_dẫn> -> đọc file ảnh và gửi "FILE <user> <tên> <size>" + dữ liệu
 *     /quit                    -> trả 1
 *   Kiểm tra cục bộ và báo "[ERR] ..." (không gửi gì) khi:
 *     - sai cú pháp (thiếu/thừa tham số, lệnh không bắt đầu bằng '/' hoặc không có trong danh sách)
 *     - /file: đuôi không thuộc png/jpg/jpeg/gif/bmp (không phân biệt hoa thường),
 *              không mở được file, file rỗng, file > 10 MiB, tên file > 128 byte
 *     - /msg: nội dung rỗng hoặc > 1024 byte
 *   Nếu send_cmd() lỗi: say("[ERR] Mat ket noi toi server") và trả 1. */
int handle_command(char *line)
{
    char *p = line;
    char cmd[32];
    char hdr[MAX_HEADER_LEN + 1];

    if (line[0] != '/') {
        say("[ERR] Lenh phai bat dau bang '/'");
        return 0;
    }
    if (take_token(&p, cmd, sizeof cmd) != 1) {
        say("[ERR] Lenh khong hop le");
        return 0;
    }

    if (strcmp(cmd, "/register") == 0) {
        char user[64], pass[64];
        if (take_token(&p, user, sizeof user) != 1 ||
            take_token(&p, pass, sizeof pass) != 1 ||
            !at_end(p)) {
            say("[ERR] Cu phap: /register <user> <pass>");
            return 0;
        }
        snprintf(hdr, sizeof hdr, "REGISTER %s %s", user, pass);
        if (send_cmd(hdr, NULL, 0) != 0) {
            say("[ERR] Mat ket noi toi server");
            return 1;
        }
    } else if (strcmp(cmd, "/login") == 0) {
        char user[64], pass[64];
        if (take_token(&p, user, sizeof user) != 1 ||
            take_token(&p, pass, sizeof pass) != 1 ||
            !at_end(p)) {
            say("[ERR] Cu phap: /login <user> <pass>");
            return 0;
        }
        snprintf(hdr, sizeof hdr, "LOGIN %s %s", user, pass);
        if (send_cmd(hdr, NULL, 0) != 0) {
            say("[ERR] Mat ket noi toi server");
            return 1;
        }
    } else if (strcmp(cmd, "/list") == 0) {
        if (!at_end(p)) {
            say("[ERR] Cu phap: /list");
            return 0;
        }
        if (send_cmd("LIST", NULL, 0) != 0) {
            say("[ERR] Mat ket noi toi server");
            return 1;
        }
    } else if (strcmp(cmd, "/msg") == 0) {
        char user[64];
        size_t tlen;

        if (take_token(&p, user, sizeof user) != 1 || *p != ' ') {
            say("[ERR] Cu phap: /msg <user> <noi dung>");
            return 0;
        }
        p++; /* bỏ một dấu cách sau <user> */
        tlen = strlen(p);
        if (tlen == 0 || tlen > MAX_TEXT_LEN) {
            say("[ERR] Noi dung tin nhan phai tu 1 den 1024 byte");
            return 0;
        }
        snprintf(hdr, sizeof hdr, "MSG %s %.*s", user, (int)tlen, p);
        if (send_cmd(hdr, NULL, 0) != 0) {
            say("[ERR] Mat ket noi toi server");
            return 1;
        }
    } else if (strcmp(cmd, "/file") == 0) {
        char user[64], filepath[1024];
        const char *slash, *base, *dot;
        struct stat st;
        size_t fsize;
        unsigned char *buf;
        FILE *f;
        int rc;

        if (take_token(&p, user, sizeof user) != 1 ||
            take_token(&p, filepath, sizeof filepath) != 1 ||
            !at_end(p)) {
            say("[ERR] Cu phap: /file <user> <duong_dan>");
            return 0;
        }
        slash = strrchr(filepath, '/');
        base = slash ? slash + 1 : filepath;
        if (base[0] == '\0' || strlen(base) > MAX_FNAME_LEN || strchr(base, '\\')) {
            say("[ERR] Ten file khong hop le");
            return 0;
        }
        dot = strrchr(base, '.');
        if (!dot || (strcasecmp(dot + 1, "png") != 0 &&
                     strcasecmp(dot + 1, "jpg") != 0 &&
                     strcasecmp(dot + 1, "jpeg") != 0 &&
                     strcasecmp(dot + 1, "gif") != 0 &&
                     strcasecmp(dot + 1, "bmp") != 0)) {
            say("[ERR] Chi ho tro gui file anh (png, jpg, jpeg, gif, bmp)");
            return 0;
        }
        if (stat(filepath, &st) != 0 || !S_ISREG(st.st_mode)) {
            say("[ERR] Khong mo duoc file: %s", filepath);
            return 0;
        }
        if (st.st_size <= 0) {
            say("[ERR] File rong: %s", filepath);
            return 0;
        }
        if ((uint64_t)st.st_size > MAX_FILE_SIZE) {
            say("[ERR] File vuot qua kich thuoc toi da 10 MiB");
            return 0;
        }
        fsize = (size_t)st.st_size;
        f = fopen(filepath, "rb");
        if (!f) {
            say("[ERR] Khong mo duoc file: %s", filepath);
            return 0;
        }
        buf = malloc(fsize);
        if (!buf) {
            fclose(f);
            say("[ERR] Khong du bo nho de doc file");
            return 0;
        }
        if (fread(buf, 1, fsize, f) != fsize) {
            free(buf);
            fclose(f);
            say("[ERR] Loi doc file: %s", filepath);
            return 0;
        }
        fclose(f);

        snprintf(hdr, sizeof hdr, "FILE %s %s %zu", user, base, fsize);
        rc = send_cmd(hdr, buf, fsize);
        free(buf);
        if (rc != 0) {
            say("[ERR] Mat ket noi toi server");
            return 1;
        }
    } else if (strcmp(cmd, "/quit") == 0) {
        if (!at_end(p)) {
            say("[ERR] Cu phap: /quit");
            return 0;
        }
        return 1;
    } else {
        say("[ERR] Lenh khong ton tai: %s", cmd);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* main (ĐÃ CUNG CẤP)                                                   */
/* ------------------------------------------------------------------ */

int main(int argc, char **argv)
{
    struct sockaddr_in addr;
    pthread_t tid;
    char line[4096];
    long port;
    char *end;

    if (argc != 3) {
        fprintf(stderr, "Usage: %s IPAddress PortNumber\n", argv[0]);
        return 1;
    }
    port = strtol(argv[2], &end, 10);
    if (*end != '\0' || port < 1 || port > 65535) {
        say("[ERR] Cong khong hop le: %s", argv[2]);
        return 1;
    }

    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, argv[1], &addr.sin_addr) != 1) {
        say("[ERR] Dia chi IPv4 khong hop le: %s", argv[1]);
        return 1;
    }

    signal(SIGPIPE, SIG_IGN);
    g_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (g_fd < 0 || connect(g_fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        say("[ERR] Khong ket noi duoc toi %s:%s", argv[1], argv[2]);
        return 1;
    }
    say("[INFO] Da ket noi toi %s:%s", argv[1], argv[2]);

    pthread_create(&tid, NULL, recv_thread, NULL);
    pthread_detach(tid);

    while (fgets(line, sizeof line, stdin)) {
        size_t n = strlen(line);

        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
            line[--n] = '\0';
        if (n == 0)
            continue;
        if (handle_command(line))
            break;
    }
    return 0;
}

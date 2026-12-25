#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/stat.h>
#include <errno.h>
#include <stdint.h>
#include <openssl/evp.h>

#define MAX_STR_LEN   1024
#define MAX_LINE      1280
#define MD5_HEX_LEN   32
#define CHUNK_SIZE    8192
#define MAX_FILE_SIZE (10 * 1024 * 1024)
#define BUF_SIZE 1024

static int send_all(int fd, const void *buf, size_t n)
{
    const char *p = buf;

    while (n > 0) {
        ssize_t k = send(fd, p, n, MSG_NOSIGNAL);
        if (k < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        p += k;
        n -= (size_t)k;
    }
    return 0;
}

static int recv_all(int fd, void *buf, size_t n)
{
    char *p = buf;

    while (n > 0) {
        ssize_t k = recv(fd, p, n, 0);
        if (k < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (k == 0)
            return -1;
        p += k;
        n -= (size_t)k;
    }
    return 0;
}

static int recv_line(int fd, char *buf, size_t cap)
{
    size_t len = 0;

    if (cap == 0)
        return -1;
    for (;;) {
        char c;
        if (recv_all(fd, &c, 1) < 0)
            return -1;
        if (c == '\n')
        
            break;
        if (len + 1 >= cap)
            return -1;
        buf[len++] = c;
    }
    while (len > 0 && buf[len - 1] == '\r')
        len--;
    buf[len] = '\0';
    return 0;
}

static void to_hex(const unsigned char *d, char *out)
{
    for (int i = 0; i < 16; i++)
        sprintf(out + 2 * i, "%02X", d[i]);
}

static int md5_buffer_hex(const void *data, size_t len, char *out)
{
    unsigned char d[16];
    unsigned int n;

    if (EVP_Digest(data, len, d, &n, EVP_md5(), NULL) != 1)
        return -1;
    to_hex(d, out);
    return 0;
}

static int md5_file_hex(const char *path, char *out)
{
    unsigned char buf[CHUNK_SIZE], d[16];
    unsigned int n;
    size_t k;
    FILE *fp = fopen(path, "rb");
    EVP_MD_CTX *c;

    if (fp == NULL)
        return -1;
    c = EVP_MD_CTX_new();
    EVP_DigestInit_ex(c, EVP_md5(), NULL);
    while ((k = fread(buf, 1, sizeof(buf), fp)) > 0)
        EVP_DigestUpdate(c, buf, k);
    EVP_DigestFinal_ex(c, d, &n);
    EVP_MD_CTX_free(c);
    fclose(fp);
    to_hex(d, out);
    return 0;
}

static void split_md5(const char *md5, char *letters, char *digits)
{
    int l = 0, d = 0;

    for (int i = 0; md5[i] != '\0'; i++) {
        if (md5[i] >= '0' && md5[i] <= '9')
            digits[d++] = md5[i];
        else
            letters[l++] = md5[i];
    }
    letters[l] = '\0';
    digits[d] = '\0';
}

static size_t strip_newline(char* s)
{
    size_t n = strlen(s);

    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r')) {
        s[--n] = '\0';
    }
    return n;
}

static void die_connection_lost(void)
{
    printf("\nError: Connection to server lost.\n");
    exit(1);
}

static int mode_send_string(int fd)
{
    char line[MAX_STR_LEN + 2], header[64];

    for (;;) {
        char r1[MAX_LINE], r2[MAX_LINE], md5[MD5_HEX_LEN + 1], letters[MD5_HEX_LEN + 1], digits[MD5_HEX_LEN + 1];
        size_t len;

        printf("Enter string: ");
        fflush(stdout);
        if (fgets(line, sizeof(line), stdin) == NULL) {
            return -1;
        }
        if ((len = strip_newline(line)) == 0) {
            return 0;
        }

        snprintf(header, sizeof(header), "STR %zu\n", len);
        if (send_all(fd, header, strlen(header)) < 0 || send_all(fd, line, len) < 0 || recv_line(fd, r1, sizeof(r1)) < 0) {
            die_connection_lost();
        }
        if (strncmp(r1, "Error", 5) == 0) {
            printf("%s\n", r1);
            continue;
        }
        if (recv_line(fd, r2, sizeof(r2)) < 0) {
            die_connection_lost();
        }
        printf("Letters: %s\nDigits : %s\n", r1, r2);

        int match = md5_buffer_hex(line, len, md5) == 0;
        if (match) {
            split_md5(md5, letters, digits);
            match = strcmp(r1, letters) == 0 && strcmp(r2, digits) == 0;
        }
        printf("Check  : %s\n", match ? "Match" : "Mismatch");
    }
}
static int mode_send_file(int fd)
{
    char path[1024], header[1200], buf[CHUNK_SIZE], reply[MAX_LINE], local[MD5_HEX_LEN + 1] = "";
    struct stat st;
    const char* base;
    long long sent = 0;
    size_t n;
    FILE* fp;

    printf("Enter file path: ");
    fflush(stdout);
    if (fgets(path, sizeof(path), stdin) == NULL) {
        return -1;
    }
    if (strip_newline(path) == 0) {
        printf("Error: File path is empty.\n");
        return 0;
    }

    if (stat(path, &st) < 0) {
        printf("Error: File '%s' not found.\n", path);
        return 0;
    }
    if (!S_ISREG(st.st_mode)) {
        printf("Error: '%s' is not a regular file.\n", path);
        return 0;
    }
    if (st.st_size >= MAX_FILE_SIZE) {
        printf("Error: File size must be less than 10MB.\n");
        return 0;
    }
    if ((fp = fopen(path, "rb")) == NULL) {
        printf("Error: Cannot open '%s': %s.\n", path, strerror(errno));
        return 0;
    }

    base = strrchr(path, '/');
    base = (base != NULL) ? base + 1 : path;
    snprintf(header, sizeof(header), "FILE %lld %s\n", (long long)st.st_size, base);
    if (send_all(fd, header, strlen(header)) < 0) {
        die_connection_lost();
    }
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) {
        if (send_all(fd, buf, n) < 0) {
            die_connection_lost();
        }
        sent += (long long)n;
    }
    fclose(fp);
    if (sent != st.st_size) {
        printf("Error: File changed while reading. Connection closed.\n");
        exit(1);
    }
    printf("Sent %lld bytes of file '%s' to server.\n", sent, path);

    if (recv_line(fd, reply, sizeof(reply)) < 0) {
        die_connection_lost();
    }
    if (strncmp(reply, "Error", 5) == 0) {
        printf("%s\n", reply);
        return 0;
    }
    md5_file_hex(path, local);
    printf("MD5: %s\nCheck: %s\n", reply, strcmp(reply, local) == 0 ? "Match" : "Mismatch");
    return 0;
}

int main(int argc, char *argv[])
{

    if (argc != 3) {
        fprintf(stderr, "Usage: %s <server_ip> <port>\n", argv[0]);
        exit(EXIT_FAILURE);
    }

    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        perror("socket");
        exit(EXIT_FAILURE);
    }

    struct sockaddr_in serv_addr;
    memset(&serv_addr, 0, sizeof(serv_addr));
    serv_addr.sin_family = AF_INET;
    char *endp;
    long port = strtol(argv[2], &endp, 10);
    if (*argv[2] == '\0' || *endp != '\0' || port < 1 || port > 65535) {
        fprintf(stderr, "Cong khong hop le: %s\n", argv[2]);
        close(sock);
        exit(EXIT_FAILURE);
    }
    serv_addr.sin_port = htons((uint16_t)port);

    if (inet_pton(AF_INET, argv[1], &serv_addr.sin_addr) != 1) {
        fprintf(stderr, "Dia chi IP khong hop le: %s\n", argv[1]);
        close(sock);
        exit(EXIT_FAILURE);
    }

    if (connect(sock, (struct sockaddr *)&serv_addr, sizeof(serv_addr)) < 0) {
        perror("connect");
        close(sock);
        exit(EXIT_FAILURE);
    }
    printf("Da ket noi toi %s:%s. Go chu roi Enter de gui (Ctrl+D de thoat)\n",
           argv[1], argv[2]);

    char choice[32];
    for (;;) {
        printf("\n1. Send string\n2. Send file\n0. Exit\nChoice: ");
        fflush(stdout);
        if (fgets(choice, sizeof(choice), stdin) == NULL)
            break;
        strip_newline(choice);

        if (strcmp(choice, "1") == 0) {
            if (mode_send_string(sock) < 0)
                break;
        } else if (strcmp(choice, "2") == 0) {
            if (mode_send_file(sock) < 0)
                break;
        } else if (strcmp(choice, "0") == 0 || strcmp(choice, "quit") == 0) {
            break;
        } else if (choice[0] != '\0') {
            printf("Invalid choice.\n");
        }
    }

    close(sock);
    return 0;
}

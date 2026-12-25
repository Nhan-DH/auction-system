/* net.c - lop nhap/xuat khung tin tren TCP stream */
#define _GNU_SOURCE
#include "proto.h"
#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* Gui du n byte: send() co the gui thieu nen phai lap; bo qua EINTR; MSG_NOSIGNAL de khong bi SIGPIPE */
ssize_t send_all(int fd, const void *buf, size_t n)
{
    const uint8_t *p = buf;
    size_t left = n;

    while (left > 0) {
        ssize_t k = send(fd, p, left, MSG_NOSIGNAL);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return -1;
        p += k;
        left -= (size_t)k;
    }
    return (ssize_t)n;
}

/* Nhan du n byte: tra ve n; 0 neu doi phuong dong truoc khi gui byte nao; -1 neu loi hoac dong giua chung */
ssize_t recv_all(int fd, void *buf, size_t n)
{
    uint8_t *p = buf;
    size_t got = 0;

    while (got < n) {
        ssize_t k = recv(fd, p + got, n - got, 0);
        if (k < 0 && errno == EINTR) continue;
        if (k < 0) return -1;
        if (k == 0) return got == 0 ? 0 : -1;
        got += (size_t)k;
    }
    return (ssize_t)n;
}

/* Dung khung: header 16 byte (big-endian) + payload. CRC32 tinh tren 12 byte dau cua header noi payload */
size_t build_frame(uint8_t *out, uint8_t type, uint16_t wnd, uint32_t seq,
                   const void *payload, uint32_t len)
{
    uint32_t crc;

    if (len > 0) memmove(out + HDR_LEN, payload, len); /* payload co the nam san trong out + HDR_LEN */
    out[0] = type;
    out[1] = 0;
    put16(out + 2, wnd);
    put32(out + 4, seq);
    put32(out + 8, len);
    crc = crc32_calc(out, 12, 0);
    crc = crc32_calc(out + HDR_LEN, len, crc);
    put32(out + 12, crc);
    return HDR_LEN + len;
}

int send_frame(int fd, uint8_t type, uint16_t wnd, uint32_t seq,
               const void *payload, uint32_t len)
{
    uint8_t f[HDR_LEN + MAX_PAYLOAD];
    size_t n;

    if (len > MAX_PAYLOAD) return -1;
    n = build_frame(f, type, wnd, seq, payload, len);
    return send_all(fd, f, n) == (ssize_t)n ? 0 : -1;
}

/* Nhan tron mot khung. Khung sai CRC van doc het payload de luong byte khong bi lech */
int recv_frame(int fd, frame_hdr_t *h, uint8_t *payload)
{
    uint8_t hdr[HDR_LEN];
    uint32_t crc;
    ssize_t r = recv_all(fd, hdr, HDR_LEN);

    if (r == 0) return RF_EOF;
    if (r < 0) return RF_ERR;
    h->type = hdr[0];
    h->flags = hdr[1];
    h->wnd = get16(hdr + 2);
    h->seq = get32(hdr + 4);
    h->len = get32(hdr + 8);
    if (h->len > MAX_PAYLOAD) return RF_PROTO;
    if (h->len > 0 && recv_all(fd, payload, h->len) <= 0) return RF_ERR;
    crc = crc32_calc(hdr, 12, 0);
    crc = crc32_calc(payload, h->len, crc);
    return crc == get32(hdr + 12) ? RF_OK : RF_CRC;
}

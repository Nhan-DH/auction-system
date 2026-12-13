#include "network.h"
#include "protocol.h"
#include <signal.h>
bool start_net(void) {
#ifdef _WIN32
    WSADATA w;
    return WSAStartup(MAKEWORD(2, 2), &w) == 0;
#else
    signal(SIGPIPE, SIG_IGN);
    return true;
#endif
}
bool nonblocking(Socket fd) {
#ifdef _WIN32
    u_long n = 1;
    return ioctlsocket(fd, FIONBIO, &n) == 0;
#else
    int f = fcntl(fd, F_GETFL, 0);
    return f >= 0 && fcntl(fd, F_SETFL, f | O_NONBLOCK) == 0;
#endif
}
bool would_block(void) {
#ifdef _WIN32
    int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS || e == WSAEINTR;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR || errno == EINPROGRESS;
#endif
}
void discard(Stream *s) {
    if (s->fd != BAD)
        closesocket(s->fd);
    free(s->in.data);
    free(s->out.data);
    *s = (Stream){.fd = BAD};
}
static bool append(Buffer *b, const void *data, size_t len) {
    size_t need = b->size + len;
    if (need > b->capacity) {
        size_t cap = need + 4096;
        unsigned char *tmp = realloc(b->data, cap);
        if (!tmp)
            return false;
        b->data = tmp;
        b->capacity = cap;
    }
    memcpy(b->data + b->size, data, len);
    b->size = need;
    return true;
}
static void consume(Buffer *b, size_t len) {
    b->size -= len;
    memmove(b->data, b->data + len, b->size);
}
void enqueue(Stream *s, J *obj) {
    char *data = encode_message(obj);
    if (!data) {
        s->failed = true;
        return;
    }
    size_t len = strlen(data);
    uint32_t prefix = htonl((uint32_t)len);
    if (s->out.size + len + 4 > RESPONSE_LIMIT || !append(&s->out, &prefix, 4) ||
        !append(&s->out, data, len))
        s->failed = true;
    free(data);
}
void flush_stream(Stream *s) {
    if (!s->out.size)
        return;
    int n = send(s->fd, (const char *)s->out.data, (int)s->out.size, 0);
    if (n > 0)
        consume(&s->out, n);
    else if (!n || !would_block())
        s->failed = true;
}
// One recv may contain a partial header, multiple frames, or both.
void receive_stream(Stream *s, size_t limit, void (*handle)(Stream *, J *)) {
    char chunk[32768];
    int n = recv(s->fd, chunk, sizeof chunk, 0);
    if (n <= 0) {
        if (!n || !would_block())
            s->failed = true;
        return;
    }
    if (!append(&s->in, chunk, n)) {
        s->failed = true;
        return;
    }
    while (!s->failed && s->in.size >= 4) {
        uint32_t size;
        memcpy(&size, s->in.data, 4);
        size = ntohl(size);
        if (!size || size > limit) {
            s->failed = true;
            return;
        }
        if (s->in.size < size + 4)
            return;
        J *d = decode_message((char *)s->in.data + 4, size);
        consume(&s->in, size + 4);
        if (!json_is_object(d)) {
            json_decref(d);
            s->failed = true;
            return;
        }
        s->last = now_ms();
        handle(s, d);
        json_decref(d);
    }
}

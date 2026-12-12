#ifndef AURA_NET_H
#define AURA_NET_H
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET Socket;
typedef WSAPOLLFD Watch;
#define BAD INVALID_SOCKET
#define poll WSAPoll
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
typedef int Socket;
typedef struct pollfd Watch;
#define BAD (-1)
#define closesocket close
#endif
#include "common.h"
typedef struct {
    unsigned char *data;
    size_t size, capacity;
} Buffer;
typedef struct {
    Socket fd;
    Buffer in, out;
    bool failed;
    Int last;
} Stream;
bool start_net(void);
bool nonblocking(Socket fd);
bool would_block(void);
void discard(Stream *s);
void enqueue(Stream *s, J *obj);
void flush_stream(Stream *s);
void receive_stream(Stream *s, size_t limit, void (*handle)(Stream *, J *));
#endif

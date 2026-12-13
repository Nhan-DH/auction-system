#include "network.h"
#include "client_network.h"
#include "client_handler.h"
static Stream server = {.fd = BAD};
static Int next_try, next_ping;
static bool connecting;
static int port;
static char host[64];

Str connection_host(void) { return host; }
int connection_port(void) { return port; }
static bool set_endpoint(Str ip, int number) {
    struct in_addr addr;
    if (number < 1 || number > 65535 || strlen(ip) >= sizeof host || inet_pton(AF_INET, ip, &addr) != 1)
        return false;
    snprintf(host, sizeof host, "%s", ip);
    port = number;
    return true;
}
bool connection_init(Str ip, int number) { return start_net() && set_endpoint(ip, number); }
void connection_close(void) {
    discard(&server);
    connecting = false;
}
static void disconnect_server(void) {
    connection_close();
    next_try = mono() + 2000;
    client_disconnected();
}
bool connection_change(Str ip, int number) {
    if (!set_endpoint(ip, number))
        return false;
    connection_close();
    next_try = 0;
    client_disconnected();
    return true;
}
bool connection_send(J *message) {
    if (server.fd == BAD || connecting || server.failed || !message)
        return false;
    enqueue(&server, message);
    return !server.failed;
}
static void incoming(Stream *s, J *d) {
    (void)s;
    client_receive(d);
}
static void dial(void) {
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    next_try = mono() + 2500;
    if (inet_pton(AF_INET, host, &a.sin_addr) != 1)
        return;
    Socket fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd == BAD)
        return;
    if (!nonblocking(fd) || (connect(fd, (struct sockaddr *)&a, sizeof a) && !would_block())) {
        closesocket(fd);
        return;
    }
    server = (Stream){.fd = fd, .last = now_ms()};
    connecting = true;
}
void connection_poll(void) {
    if (server.fd == BAD) {
        if (mono() >= next_try)
            dial();
    } else {
        Watch w = {server.fd, POLLIN | ((connecting || server.out.size) ? POLLOUT : 0), 0};
        int count = poll(&w, 1, 0);
        if (count < 0 && !would_block())
            server.failed = true;
        if (w.revents & (POLLERR | POLLHUP | POLLNVAL))
            server.failed = true;
        if (!server.failed && connecting && (w.revents & POLLOUT)) {
            int error = 0;
#ifdef _WIN32
            int len = sizeof error;
#else
            socklen_t len = sizeof error;
#endif
            if (getsockopt(server.fd, SOL_SOCKET, SO_ERROR, (void *)&error, &len) || error)
                server.failed = true;
            connecting = false;
            next_ping = mono() + 9000;
        }
        if (!server.failed && (w.revents & POLLIN))
            receive_stream(&server, RESPONSE_LIMIT, incoming);
        if (connected() && mono() >= next_ping) {
            J *ping = operation_request("ping", "");
            connection_send(ping);
            json_decref(ping);
            next_ping = mono() + 9000;
        }
        if (!server.failed && (w.revents & POLLOUT))
            flush_stream(&server);
        if (server.failed || now_ms() - server.last > 30000) {
            disconnect_server();
        }
    }
}

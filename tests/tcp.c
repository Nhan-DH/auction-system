// Two real TCP connections. The server runs separately with a fresh DB.
#include "network.h"
#include <assert.h>
static Socket join_server(int port) {
    Socket fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in target = {0};
    target.sin_family = AF_INET;
    target.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &target.sin_addr);
    assert(fd != BAD && connect(fd, (struct sockaddr *)&target, sizeof target) == 0);
    return fd;
}
static void write_all(Socket fd, const void *buf, int count) {
    const char *p = buf;
    while (count > 0) {
        int n = send(fd, p, count, 0);
        assert(n > 0);
        p += n;
        count -= n;
    }
}
static void read_all(Socket fd, void *buf, int count) {
    char *p = buf;
    while (count > 0) {
        Watch w = {fd, POLLIN, 0};
        assert(poll(&w, 1, 4000) > 0);
        int n = recv(fd, p, count, 0);
        assert(n > 0);
        p += n;
        count -= n;
    }
}
static J *response(Socket fd) {
    uint32_t len;
    read_all(fd, &len, 4);
    len = ntohl(len);
    assert(len > 0 && len < 16777216);
    char *p = malloc(len);
    assert(p);
    read_all(fd, p, len);
    J *d = json_loadb(p, len, 0, NULL);
    free(p);
    assert(d);
    return d;
}
static void login(Socket fd, Str name) {
    Stream temp = {.fd = BAD};
    J *d = json_pack("{s:s,s:s,s:s}", "op", "login", "user", name, "pass", "Demo123");
    enqueue(&temp, d);
    json_decref(d);
    d = json_pack("{s:s,s:s}", "op", "open", "id", "1");
    enqueue(&temp, d);
    json_decref(d);
    write_all(fd, temp.out.data, 2);
    write_all(fd, temp.out.data + 2, (int)temp.out.size - 2);
    discard(&temp);
    for (;;) {
        J *state = response(fd);
        assert(!is(state, "type", "error"));
        bool ok = is(state, "view", "1") && flag(json_array_get(get(state, "rooms"), 0), "active");
        json_decref(state);
        if (ok)
            return;
    }
}
static bool success(Socket fd, Str name) {
    for (;;) {
        J *d = response(fd);
        bool error = is(d, "type", "error"),
             won = is(json_array_get(get(d, "rooms"), 0), "leader", name);
        json_decref(d);
        if (error || won)
            return won;
    }
}
int main(int argc, char **argv) {
    assert(start_net() && argc == 2);
    int port = atoi(argv[1]);
    Socket a = join_server(port), b = join_server(port);
    login(a, "minh");
    login(b, "lan");
    Stream s = {.fd = BAD};
    J *bid = json_pack("{s:s,s:s,s:i}", "op", "bid", "id", "1", "v", 4500000);
    enqueue(&s, bid);
    json_decref(bid);
    write_all(a, s.out.data, (int)s.out.size);
    write_all(b, s.out.data, (int)s.out.size);
    discard(&s);
    bool first = success(a, "minh"), second = success(b, "lan");
    assert(first != second);
    Socket c = join_server(port);
    login(c, first ? "minh" : "lan");
    for (;;) {
        J *d = response(first ? a : b);
        bool kicked = get(d, "notes") && !get(get(d, "me"), "name");
        json_decref(d);
        if (kicked)
            break;
    }
    closesocket(c);
    closesocket(b);
    closesocket(a);
    puts("TCP framing, concurrent bids and session replacement OK");
    return 0;
}

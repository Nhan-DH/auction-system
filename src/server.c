#include "net.h"
#include "storage.h"
typedef struct Peer {
    Stream stream;
    Session session;
    struct Peer *next;
} Peer;
static Peer *clients;
static Engine engine;
static sqlite3 *db;
static void publish(bool persist) {
    if (persist)
        save_db(db, &engine);
    for (Peer *p = clients; p; p = p->next) {
        J *state = snapshot(&engine, &p->session, now_ms());
        enqueue(&p->stream, state);
        json_decref(state);
    }
}
static void dispatch(Stream *s, J *d) {
    Peer *p = (Peer *)s;
    Int t = now_ms();
    if (tick(&engine, t))
        publish(true);
    J *reply = NULL;
    if (is(d, "op", "ping"))
        reply = json_pack("{s:s,s:I}", "type", "pong", "now", (json_int_t)t);
    else if (is(d, "op", "image")) {
        Str id = text(d, "id");
        reply = json_pack("{s:s,s:s,s:s}", "type", "image", "id", id, "jpeg", text(engine.images, id));
    } else {
        Str error = command(&engine, &p->session, d, t);
        if (!error) {
            publish(true);
            return;
        }
        reply = json_pack("{s:s,s:s}", "type", "error", "text", error);
    }
    enqueue(s, reply);
    json_decref(reply);
}
static void attach(Socket listener) {
    Socket fd = accept(listener, NULL, NULL);
    if (fd == BAD)
        return;
    Peer *p = calloc(1, sizeof *p);
    if (!p || !nonblocking(fd)) {
        closesocket(fd);
        free(p);
        return;
    }
    p->stream.fd = fd;
    p->stream.last = now_ms();
    p->next = clients;
    clients = p;
    p->session.next = engine.sessions;
    engine.sessions = &p->session;
    J *state = snapshot(&engine, &p->session, now_ms());
    enqueue(&p->stream, state);
    json_decref(state);
}
int main(int argc, char **argv) {
    int port = argc > 1 ? atoi(argv[1]) : 5050;
    Str ip = argc > 3 ? argv[3] : "127.0.0.1";
    if (!start_net() || port < 1 || port > 65535)
        return 1;
    Socket listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener == BAD || !nonblocking(listener))
        return 1;
    int yes = 1;
#ifdef _WIN32
    setsockopt(listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&yes, sizeof yes);
#else
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
#endif
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1 ||
        bind(listener, (struct sockaddr *)&addr, sizeof addr) || listen(listener, 128)) {
        fprintf(stderr, "Cannot listen on %s:%d\n", ip, port);
        return 1;
    }
    init_engine(&engine);
    db = load_db(&engine, argc > 2 ? argv[2] : "aura.db");
    seed(&engine, now_ms(), !getenv("AURA_EMPTY"));
    tick(&engine, now_ms());
    save_db(db, &engine);
    printf("Aura TCP %s:%d\n", ip, port);
    fflush(stdout);
    size_t cap = 0;
    Watch *fds = NULL;
    for (;;) {
        size_t n = 1;
        for (Peer *p = clients; p; p = p->next)
            n++;
        if (n > cap) {
            cap = n * 2;
            Watch *tmp = realloc(fds, cap * sizeof *fds);
            if (!tmp)
                return 1;
            fds = tmp;
        }
        fds[0] = (Watch){listener, POLLIN, 0};
        size_t i = 1;
        for (Peer *p = clients; p; p = p->next)
            fds[i++] = (Watch){p->stream.fd, POLLIN | (p->stream.out.size ? POLLOUT : 0), 0};
        if (poll(fds, n, 120) < 0) {
            if (would_block())
                continue;
            return 1;
        }
        if (tick(&engine, now_ms()))
            publish(true);
        i = 1;
        for (Peer *p = clients; p; p = p->next) {
            Stream *s = &p->stream;
            short flags = fds[i++].revents;
            if (flags & POLLIN)
                receive_stream(s, 600000, dispatch);
            if (flags & POLLOUT)
                flush_stream(s);
            if ((flags & (POLLHUP | POLLERR | POLLNVAL)) || now_ms() - s->last >= 30000)
                s->failed = true;
        }
        // Remove disconnected clients only after processing all ready descriptors.
        Peer **link = &clients;
        Session **session = &engine.sessions;
        bool removed = false;
        while (*link) {
            Peer *p = *link;
            if (p->stream.failed) {
                *link = p->next;
                *session = p->session.next;
                json_decref(p->session.notes);
                discard(&p->stream);
                free(p);
                removed = true;
            } else {
                link = &p->next;
                session = &p->session.next;
            }
        }
        if (removed)
            publish(false);
        if (fds[0].revents & POLLIN)
            attach(listener);
    }
}

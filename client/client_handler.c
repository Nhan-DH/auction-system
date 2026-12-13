#include "client_handler.h"
#include "client_network.h"

static ClientEvents events;
void client_poll(void) { connection_poll(); }
void client_observe(ClientEvents callbacks) { events = callbacks; }
Str client_host(void) { return connection_host(); }
int client_port(void) { return connection_port(); }
bool client_configure(Str ip, int port) { return connection_change(ip, port); }

static bool submit(J *d) {
    bool ok = connected() && connection_send(d);
    json_decref(d);
    return ok;
}
static void send_action(J *d) {
    if (!submit(d))
        events.message("Chưa kết nối đến máy chủ");
}
void client_action(Str name, Str id) { send_action(operation_request(name, id)); }
void client_bid(Str id, Int price) { send_action(bid_request(id, price)); }
void client_create(const RoomSpec *r) { send_action(room_request(r)); }
bool client_auth(bool reg, const Identity *id, Str pass) { return submit(auth_request(reg, id, pass)); }
void client_disconnected(void) {
    bool was_connected = connected();
    replace_state(NULL);
    events.state_changed(true);
    if (was_connected) {
        events.auth_result(FIELD_NONE, "Đã mất kết nối. Hãy thử lại khi máy chủ sẵn sàng.");
        events.message("Mất kết nối. Hãy đăng nhập lại khi máy chủ sẵn sàng.");
    }
}
void client_receive(J *d) {
    if (is(d, "type", "error")) {
        if (is(d, "op", "login") || is(d, "op", "register")) {
            Field field = FIELD_NONE;
            for (int i = 1; i < FIELD_COUNT; i++)
                if (is(d, "field", field_key(i)))
                    field = i;
            events.auth_result(field, text(d, "text"));
        } else
            events.message(text(d, "text"));
        return;
    }
    if (is(d, "type", "image")) {
        events.image(text(d, "id"), text(d, "jpeg"));
        return;
    }
    if (is(d, "type", "pong")) {
        sync_clock(number(d, "now"));
        return;
    }
    if (!is(d, "type", "state"))
        return;
    bool reset = !is(d, "view", view()) || !is(get(d, "me"), "name", current());
    bool signed_in = !*current() && *text(get(d, "me"), "name");
    replace_state(d);
    if (signed_in)
        events.auth_result(FIELD_NONE, NULL);
    events.state_changed(reset);
    J *notes = get(d, "notes");
    if (json_array_size(notes)) {
        char *buf = NULL;
        size_t used = 0, i;
        J *v;
        json_array_foreach(notes, i, v) {
            if (!json_is_string(v))
                continue;
            size_t len = json_string_length(v);
            char *tmp = realloc(buf, used + len + 2);
            if (!tmp)
                break;
            buf = tmp;
            if (used)
                buf[used++] = '\n';
            memcpy(buf + used, json_string_value(v), len + 1);
            used += len;
        }
        if (buf)
            events.message(buf);
        free(buf);
    }
}

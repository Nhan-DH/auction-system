#include "handler.h"
#include "protocol.h"
#include "auth.h"

J *handle_request(Engine *e, Session *c, J *d, Int t) {
    Str op = text(d, "op");
    if (eq(op, "ping"))
        return json_pack("{s:s,s:I}", "type", "pong", "now", (json_int_t)t);
    if (eq(op, "image")) {
        Str id = text(d, "id");
        return json_pack("{s:s,s:s,s:s}", "type", "image", "id", id, "jpeg", text(e->images, id));
    }
    if (eq(op, "login") || eq(op, "register")) {
        Validation result = authenticate(e, c, d);
        return result.message ? error_response(op, result.field, result.message) : NULL;
    }
    if (eq(op, "logout")) {
        c->user[0] = c->view[0] = 0;
        return NULL;
    }
    Str error = command(e, c, d, t);
    return error ? error_response(op, FIELD_NONE, error) : NULL;
}
